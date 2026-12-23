// A game with real cards, and the players who can take part in it. Every turn is a walk down its tree.
#pragma once
#include <string>
#include "search.hpp"

namespace coup {

struct Game {
  // by seat; seat 0 moves first, and gets one coin less for it
  int cards[2], hand[2], coins[2];
  int faceUp, mover = 0, winner = -1, turns = 0;
  // where the current turn has got to; for the slots, player 0 is the one whose turn it is
  const Turn* turn;
  int node, slot[2];
  bool over;  // the turn has ended: call nextTurn()

  explicit Game(Random& random) : Game(random, 2, 2, 0, 1, 2) {}
  // Start in the middle of a game, with random hands.
  Game(Random& random, int cards0, int cards1, int faceUp, int coins0, int coins1) : cards{cards0, cards1}, coins{coins0, coins1}, faceUp(faceUp) {
    const std::vector<float>& deal = turnAt(cards0, cards1, faceUp, coins0, coins1).deal;
    double u = random.uniform();
    size_t i = 0;
    while (i + 1 < deal.size() && (u -= deal[i]) > 0) i++;
    hand[0] = int(i / hands(cards1));
    hand[1] = int(i % hands(cards1));
    start();
  }
  const Node& at() const { return turn->nodes[node]; }
  int seatOf(int player) const { return player == 0 ? mover : 1 - mover; }
  int toChoose() const { return seatOf(at().player); }  // the seat of the player who has to decide
  const Cards& held(int seat) const { return turn->slots[seat != mover][slot[seat != mover]].cards; }
  const Cards& shown() const { return cardSets(4 - at().cards[0] - at().cards[1])[at().faceUp]; }
  // What that player can choose from (see Question).
  const Decision& decision() const {
    const Slot& s = turn->slots[at().player][slot[at().player]];
    return turn->decisions[at().player][at().question == KEEP_CARDS ? s.hand : s.decision];
  }

  void choose(int action, Random& random) {
    if (at().question == KEEP_CARDS) {
      hand[mover] = action;
      over = true;
      return;
    }
    // After a challenge there are two ways to go on, but only one that fits the cards.
    for (int c = node + 1;; c++) {
      const Node& n = turn->nodes[c];
      if (n.parent != node || n.action != action || find(n, 0, -1) < 0 || find(n, 1, -1) < 0) continue;
      const int drawn = n.draws ? draw(n, random) : -1, s0 = find(n, 0, drawn), s1 = find(n, 1, drawn);
      node = c;
      slot[0] = s0;
      slot[1] = s1;
      break;
    }
    if (at().ending < 0) return;
    const Ending& e = turn->endings[at().ending];
    if (e.winner >= 0) winner = seatOf(e.winner);
    over = !e.keep();
    for (int p = 0; p < 2; p++)
      if (p == 1 || !e.keep()) hand[seatOf(p)] = turn->slots[p][slot[p]].hand;
  }
  void nextTurn() {
    settle(turn->endings[at().ending].paid, coins[mover], coins[1 - mover]);
    for (int p = 0; p < 2; p++) cards[seatOf(p)] = at().cards[p];
    faceUp = at().faceUp;
    mover = 1 - mover;
    turns++;
    start();
  }

 private:
  void start() {
    turn = &turnAt(cards[mover], cards[1 - mover], faceUp, coins[mover], coins[1 - mover]);
    node = 0;
    slot[0] = hand[mover];
    slot[1] = hand[1 - mover];
    over = false;
  }
  // The slot of player p at node n that the current one leads to, when these cards are drawn (-1: any).
  int find(const Node& n, int p, int drawn) const {
    for (int k = n.first[p]; k < n.last[p]; k++)
      if (turn->slots[p][k].parent == slot[p] && (drawn < 0 || n.drawer != p || turn->slots[p][k].drawn == drawn)) return k;
    return -1;
  }
  int draw(const Node& n, Random& random) const {
    Cards deck, drawn{};
    for (int r = 0; r < ROLES; r++) deck[r] = int8_t(COPIES - shown()[r] - held(0)[r] - held(1)[r] + (r == n.returned));
    for (int i = 0; i < n.draws; i++) {
      int u = random.below(size(deck)), r = 0;
      while (u >= deck[r]) u -= deck[r++];
      deck[r]--;
      drawn[r]++;
    }
    return numberOf(drawn);
  }
};

// Chooses an option with the given probabilities.
template <class F>
int pick(const Game& g, F probability, Random& random) {
  const Decision& d = g.decision();
  double z = 0;
  for (int o = d.first; o < d.last; o++) z += probability(o);
  double u = random.uniform() * z;
  int o = d.first;
  while (o + 1 < d.last && ((u -= probability(o)) > 0 || probability(o) <= 0)) o++;
  return g.turn->action[o];
}

struct Player {
  std::string name;
  int seat = 0;
  virtual ~Player() {}
  virtual void newGame(int s) { seat = s; }
  virtual void turnStarts(const Game&) {}
  virtual int choose(const Game& g, Random& random) = 0;
  virtual void turnEnds(const Game&) {}
};

// The agent: before every turn it works out a plan for whatever may happen in it, and for all hands.
struct Agent : Player {
  Search search;
  Position known;
  bool planned = false;
  explicit Agent(const Networks& networks) : search(networks) { name = "Agent"; }
  void newGame(int s) override {
    seat = s;
    known = Position();
    known.me = s;
  }
  void turnStarts(const Game& g) override {
    planned = !(g.mover == seat && known.settled());  // nothing to plan if a Coup wins the game
    if (!planned) return;
    search.solve({&known});
    search.follow();
  }
  int choose(const Game& g, Random& random) override {
    return planned ? pick(g, [&](int o) { return search.plan[o][0]; }, random) : COUP;
  }
  void turnEnds(const Game& g) override { known = search.next(0, g.at().ending, true); }
};

struct RandomPlayer : Player {
  RandomPlayer() { name = "Random"; }
  int choose(const Game& g, Random& random) override {
    return pick(g, [](int) { return 1.; }, random);
  }
};

// Players who go by rules of thumb. They differ in a few habits.
struct SimplePlayer : Player {
  struct Habits {
    double bluff = 0;      // chance of claiming a role they don't have, when its action looks good
    double bluffBlock = 0; // chance of blocking without the card
    double challenge = 0;  // chance of challenging any claim
    double suspicion = 0;  // they also challenge claims that are less likely than this, by the cards they can see
    int always = NOTHING;  // an action they take whenever they can afford it
  } habits;
  SimplePlayer(const char* n, Habits h) : habits(h) { name = n; }

  int choose(const Game& g, Random& random) override {
    const Cards& mine = g.held(seat);
    const Decision& d = g.decision();
    const auto can = [&](int a) { return g.turn->optionFor(d, a) >= 0; };
    const auto chance = [&](double p) { return random.uniform() < p; };
    const auto doubt = [&](int role) { return chance(habits.challenge) || likelihood(g, role) < habits.suspicion; };
    switch (g.at().question) {
      case CHOOSE_ACTION: {
        const auto claim = [&](int action, int role) { return can(action) && (mine[role] || chance(habits.bluff)); };
        if (can(COUP)) return COUP;
        if (can(habits.always)) return habits.always;
        if (claim(ASSASSINATE, ASSASSIN)) return ASSASSINATE;
        if (g.coins[1 - seat] >= 2 && claim(STEAL, CAPTAIN)) return STEAL;
        if (claim(TAX, DUKE)) return TAX;
        if (mine[AMBASSADOR] && chance(0.5)) return EXCHANGE;
        return chance(0.6) ? FOREIGN_AID : INCOME;
      }
      case ON_FOREIGN_AID: return mine[DUKE] || chance(habits.bluffBlock);
      case ON_ASSASSINATE:
        if (mine[CONTESSA]) return 1;
        if (doubt(ASSASSIN)) return 2;
        if (!can(0)) return habits.bluffBlock > 0 ? 1 : 2;
        return chance(habits.bluffBlock);
      case ON_STEAL:
      case ON_STEAL_PROVEN:
        if (mine[CAPTAIN]) return 1;
        if (mine[AMBASSADOR]) return 2;
        if (can(3) && doubt(CAPTAIN)) return 3;
        return chance(habits.bluffBlock);
      case ON_TAX:
      case ON_EXCHANGE:
      case ON_BLOCK: return doubt(g.at().claim);
      default: {  // lose the least useful card, or keep the most useful ones, preferably different
        static constexpr int USE[ROLES] = {5, 3, 4, 1, 2};
        int best = -1, most = -100;
        for (int o = d.first; o < d.last; o++) {
          const int a = g.turn->action[o];
          int use = g.at().question == LOSE_CARD ? -USE[a] : 0;
          if (g.at().question == KEEP_CARDS)
            for (int r = 0; r < ROLES; r++) use += cardSets(g.at().cards[0])[a][r] ? 2 * USE[r] + 3 : 0;
          if (use > most) most = use, best = a;
        }
        return best;
      }
    }
  }
  // Chance that the opponent holds this role, going by the cards that can be seen.
  double likelihood(const Game& g, int role) const {
    const int unseen = ROLES * COPIES - size(g.held(seat)) - size(g.shown()), left = COPIES - g.held(seat)[role] - g.shown()[role];
    double none = 1;
    for (int k = 0; k < size(g.held(1 - seat)); k++) none *= std::max(0., double(unseen - left - k)) / (unseen - k);
    return 1 - none;
  }
};

inline std::vector<std::unique_ptr<Player>> simplePlayers() {
  std::vector<std::unique_ptr<Player>> all;
  all.emplace_back(new RandomPlayer);
  const auto add = [&](const char* name, SimplePlayer::Habits h) { all.emplace_back(new SimplePlayer(name, h)); };
  //                                   bluff, bluff a block, challenge, suspicion, always
  add("Honest",                        {0,    0,             0,         0,         NOTHING});
  add("Honest, challenges everything", {0,    0,             1,         0,         NOTHING});
  add("Always claims the Duke",        {0,    1,             0,         0,         TAX});
  add("Always steals",                 {1,    1,             0,         0,         STEAL});
  add("Assassin rush",                 {0.5,  1,             0,         0,         ASSASSINATE});
  add("Compulsive liar",               {1,    1,             0.2,       0,         NOTHING});
  add("Card counter",                  {0.35, 0.45,          0.05,      0.3,       NOTHING});
  return all;
}

}  // namespace coup
