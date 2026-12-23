// Everything that can happen in one turn of two-player Coup, worked out in advance.
//
// A turn is a tree of PUBLIC situations (nodes): what was done, claimed, blocked and challenged, and
// which cards were turned face up. What the players hide from each other is kept apart. At every node
// each player has a list of private situations (slots): the cards they could be holding there, and any
// they have just drawn. Every slot comes from one slot at the node before.
//
// Nothing is sampled. Deals, replacement cards and exchanges are all folded into the chances stored
// with the endings of the turn: for every pair of slots, how likely the cards drawn on the way were,
// given both hands at the start.
//
// Within a turn, player 0 is the one whose turn it is and player 1 is the other.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace coup {

// ---------- cards ----------

enum Role { DUKE, ASSASSIN, CAPTAIN, AMBASSADOR, CONTESSA, ROLES };
constexpr int COPIES = 3;                 // three cards of every role
using Cards = std::array<int8_t, ROLES>;  // how many of each role

// All sets of one card (5), two cards (15) and three cards (35). A hand is a number in this list.
inline const std::vector<Cards>& cardSets(int size) {
  static const auto all = [] {
    std::array<std::vector<Cards>, 4> s;
    s[0] = {Cards{}};
    for (int n = 1; n < 4; n++)
      for (Cards c : s[n - 1]) {
        int highest = 0;
        for (int r = 0; r < ROLES; r++)
          if (c[r]) highest = r;
        for (int r = highest; r < ROLES; r++) {
          c[r]++;
          s[n].push_back(c);
          c[r]--;
        }
      }
    return s;
  }();
  return all[size];
}
inline int size(const Cards& c) { return c[0] + c[1] + c[2] + c[3] + c[4]; }
inline int numberOf(const Cards& c) {
  const auto& s = cardSets(size(c));
  return int(std::find(s.begin(), s.end(), c) - s.begin());
}
constexpr int hands(int cards) { return cards == 2 ? 15 : 5; }

// ---------- actions and coins ----------

enum Action { INCOME, FOREIGN_AID, COUP, TAX, ASSASSINATE, STEAL, EXCHANGE, ACTIONS, NOTHING = -1 };
constexpr int COINS = 13;  // nobody can hold more than 12

inline bool affordable(int action, int mine, int theirs) {
  if (mine >= 10) return action == COUP;
  if (action == COUP) return mine >= 7;
  if (action == ASSASSINATE) return mine >= 3;
  if (action == STEAL) return theirs >= 1;
  return true;
}
// Coins after an action has gone through (NOTHING if it was blocked or was a bluff that was caught).
inline void settle(int action, int& mine, int& theirs) {
  switch (action) {
    case INCOME: mine += 1; break;
    case FOREIGN_AID: mine += 2; break;
    case TAX: mine += 3; break;
    case COUP: mine -= 7; break;
    case ASSASSINATE: mine -= 3; break;  // paid even if the Contessa blocks it
    case STEAL: {
      const int taken = std::min(2, theirs);
      mine += taken;
      theirs -= taken;
    }
  }
}
// With 7 coins against one card, a Coup wins on the spot.
inline bool winsAtOnce(int coins, int cardsAgainst) { return coins >= 7 && cardsAgainst == 1; }

// ---------- the tree ----------

enum Question {
  CHOOSE_ACTION,    // 0: one of the actions above
  ON_FOREIGN_AID,   // 1: 0 let it pass, 1 block it as the Duke
  ON_TAX,           // 1: 0 let it pass, 1 challenge
  ON_ASSASSINATE,   // 1: 0 lose a card, 1 block it as the Contessa, 2 challenge
  ON_STEAL,         // 1: 0 let it pass, 1 block it as the Captain, 2 as the Ambassador, 3 challenge
  ON_STEAL_PROVEN,  // 1: the same after losing a challenge, so without option 3
  ON_EXCHANGE,      // 1: 0 let it pass, 1 challenge
  ON_BLOCK,         // 0: 0 accept the block, 1 challenge it
  LOSE_CARD,        // either: the role to turn face up
  KEEP_CARDS,       // 0: the hand to keep after an exchange
  NO_QUESTION       // the turn is over
};

struct Node {
  int question = NO_QUESTION, player = -1;       // what is decided here, and by whom
  int parent = -1, action = -1;                  // the node before this one, and what was chosen there
  int truth = -1;                                // after a challenge: was the claim true?
  int claim = -1;                                // the role claimed, where a claim is on the table
  int first[2], last[2];                         // each player's slots
  int cards[2], faceUp;                          // cards left, and the set of cards that are face up
  int drawer = -1, draws = 0, returned = -1;     // cards drawn on the way here, after returning one of this role
  int ending = -1;
};
struct Slot {
  int parent;            // the slot this one comes from (at the start of the turn: itself)
  int option = -1;       // the player's own choice that led here, or -1 if it was not their choice
  int decision = -1;     // what this player decides here
  int hand = -1;         // at an ending: the hand afterwards (in an exchange: the decision which cards to keep)
  int pair0 = 0, pair1 = 0;  // at an ending: the range of pairs with slots of the other player
  float weight = 1;      // in an exchange: chance of the draw, averaged over the other player's hands
  int8_t drawn = 0;      // the set of cards just drawn
  Cards cards;           // cards held
};
struct Decision { int first, last; };               // the range of options to choose from
struct Pair { float chance; int16_t other, start; };  // the other player's slot; both hands at the start of the turn
struct Ending {
  int node;
  int paid;              // the action that went through, for the coins
  int winner;            // the player who has won the game, or -1 if it goes on
  int keep0 = 0, keep1 = 0;  // after an exchange: player 0's decisions which cards to keep, one for each set of cards
  bool keep() const { return keep1 > keep0; }
};

struct Turn {
  int cards[2], faceUp;
  std::vector<float> deal;             // chance of every pair of hands at the start: [hand of 0][hand of 1]
  std::vector<Node> nodes;             // parents come before children
  std::vector<Slot> slots[2];
  std::vector<Decision> decisions[2];
  std::vector<int8_t> action;          // what each option stands for (see Question)
  std::vector<Ending> endings;
  std::vector<Pair> pairs[2];

  // The option that means `a` in a decision, or -1.
  int optionFor(const Decision& d, int a) const {
    for (int o = d.first; o < d.last; o++)
      if (action[o] == a) return o;
    return -1;
  }
};

// ---------- chances of drawing cards ----------

inline double choose(int n, int k) {
  double c = n >= k;
  for (int i = 0; i < k; i++) c = c * (n - i) / (i + 1);
  return c;
}
// Chance that cards drawn from the deck are exactly the set `d`. The deck is what is neither held nor
// face up, plus a card of role `returned` if one was put back first.
inline double drawChance(const Cards& d, const Cards& held, const Cards& heldByOther, const Cards& faceUp, int returned) {
  double ways = 1;
  int deck = 0;
  for (int r = 0; r < ROLES; r++) {
    const int left = COPIES - held[r] - heldByOther[r] - faceUp[r] + (r == returned);
    if (left < d[r]) return 0;
    ways *= choose(left, d[r]);
    deck += left;
  }
  return ways / choose(deck, size(d));
}

// ---------- building the tree ----------

class TurnBuilder {
  struct Holding {  // a slot in the making
    Cards cards;
    int start;      // hand at the start of the turn
    int from;       // slot at the last node
    int drawn;
  };
  struct Spot {     // a public situation on the way to the next node
    Node at;        // at.parent is the last node; the rest is filled in as things happen
    Cards faceUp;
    std::vector<Holding> held[2];
    std::vector<double> chance;  // [holding of 0][holding of 1]: chance of the cards drawn so far
  };
  Turn& T;

  // What follows when the player to decide at the last node chooses `action`.
  static Spot after(Spot s, int action, int truth = -1) {
    s.at.action = action;
    s.at.truth = truth;
    s.at.claim = s.at.returned = s.at.drawer = -1;
    s.at.draws = 0;
    return s;
  }
  // Player p's holdings become `next`, each made from an earlier one; `chance(holding, other player's cards)`.
  template <class F>
  static void change(Spot& s, int p, const std::vector<std::pair<int, Holding>>& next, F chance) {
    const size_t n1 = s.held[1].size();
    std::vector<double> c;
    if (p == 0)
      for (const auto& [i, h] : next)
        for (size_t j = 0; j < n1; j++) c.push_back(s.chance[i * n1 + j] * chance(h, s.held[1][j].cards));
    else
      for (size_t i = 0; i < s.held[0].size(); i++)
        for (const auto& [j, h] : next) c.push_back(s.chance[i * n1 + j] * chance(h, s.held[0][i].cards));
    s.chance = c;
    s.held[p].clear();
    for (const auto& x : next) s.held[p].push_back(x.second);
  }
  static double certain(const Holding&, const Cards&) { return 1; }

  // Player p turns out to hold a card of this role, or not to.
  static void only(Spot& s, int p, int role, bool holds) {
    std::vector<std::pair<int, Holding>> next;
    for (size_t i = 0; i < s.held[p].size(); i++)
      if ((s.held[p][i].cards[role] > 0) == holds) next.push_back({(int)i, s.held[p][i]});
    change(s, p, next, certain);
  }
  static void turnUp(Spot& s, int p, int role) {
    only(s, p, role, true);
    for (Holding& h : s.held[p]) h.cards[role]--;
    s.faceUp[role]++;
    s.at.cards[p]--;
  }
  // Player p puts back a card of role `returned` (-1: none) and draws n cards.
  static void draw(Spot& s, int p, int n, int returned) {
    std::vector<std::pair<int, Holding>> next;
    for (size_t i = 0; i < s.held[p].size(); i++)
      for (int d = 0; d < (int)cardSets(n).size(); d++) {
        Holding h = s.held[p][i];
        if (returned >= 0) h.cards[returned]--;
        bool possible = true;
        for (int r = 0; r < ROLES; r++) possible &= (h.cards[r] += cardSets(n)[d][r]) + s.faceUp[r] <= COPIES;
        h.drawn = d;
        if (possible) next.push_back({(int)i, h});
      }
    change(s, p, next, [&](const Holding& h, const Cards& other) {
      Cards had = h.cards;
      for (int r = 0; r < ROLES; r++) had[r] += (r == returned) - cardSets(n)[h.drawn][r];
      return drawChance(cardSets(n)[h.drawn], had, other, s.faceUp, returned);
    });
    s.at.drawer = p;
    s.at.draws = n;
    s.at.returned = returned;
  }

  // Turn the spot into a node.
  Node& add(Spot& s, int question, int player) {
    Node& n = s.at;
    n.question = question;
    n.player = player;
    n.faceUp = numberOf(s.faceUp);
    for (int p = 0; p < 2; p++) {
      n.first[p] = (int)T.slots[p].size();
      for (Holding& h : s.held[p]) {
        Slot x;
        x.parent = h.from;
        x.cards = h.cards;
        x.drawn = (int8_t)h.drawn;
        if (n.parent >= 0 && T.nodes[n.parent].player == p) x.option = T.optionFor(T.decisions[p][T.slots[p][h.from].decision], n.action);
        h.from = (int)T.slots[p].size();
        h.drawn = 0;
        T.slots[p].push_back(x);
      }
      n.last[p] = (int)T.slots[p].size();
    }
    T.nodes.push_back(n);
    s.at.parent = (int)T.nodes.size() - 1;
    return T.nodes.back();
  }
  // Player p has to choose one of `options` things; legal(cards held, option).
  template <class F>
  void ask(Spot& s, int question, int p, int options, int claim, F legal) {
    s.at.claim = claim;
    const Node n = add(s, question, p);
    for (int k = n.first[p]; k < n.last[p]; k++) {
      Decision d{(int)T.action.size(), 0};
      for (int a = 0; a < options; a++)
        if (legal(T.slots[p][k].cards, a)) T.action.push_back((int8_t)a);
      d.last = (int)T.action.size();
      T.slots[p][k].decision = (int)T.decisions[p].size();
      T.decisions[p].push_back(d);
    }
  }
  void ask(Spot& s, int question, int p, int options, int claim = -1) {
    ask(s, question, p, options, claim, [](const Cards&, int) { return true; });
  }

  // The turn is over: note the chance of every pair of slots.
  void finish(Spot& s, int question, int paid, int winner) {
    Node& n = add(s, question, question == KEEP_CARDS ? 0 : -1);
    n.ending = (int)T.endings.size();
    T.endings.push_back({(int)T.nodes.size() - 1, paid, winner});
    const size_t n1 = s.held[1].size();
    for (int p = 0; p < 2; p++)
      for (size_t i = 0; i < s.held[p].size(); i++) {
        Slot& x = T.slots[p][n.first[p] + i];
        if (size(x.cards) <= 2) x.hand = numberOf(x.cards);
        x.pair0 = (int)T.pairs[p].size();
        for (size_t j = 0; j < s.held[1 - p].size(); j++) {
          const double c = p == 0 ? s.chance[i * n1 + j] : s.chance[j * n1 + i];
          const int a = s.held[0][p == 0 ? i : j].start, b = s.held[1][p == 0 ? j : i].start;
          if (c > 0) T.pairs[p].push_back({(float)c, (int16_t)(n.first[1 - p] + j), (int16_t)(a * hands(T.cards[1]) + b)});
        }
        x.pair1 = (int)T.pairs[p].size();
      }
  }
  void end(Spot s, int paid) { finish(s, NO_QUESTION, paid, -1); }
  void win(Spot s, int winner) { finish(s, NO_QUESTION, NOTHING, winner); }
  // After an exchange, player 0 chooses which cards to keep. Only the cards in hand matter for that, not
  // which of them were drawn, so slots with the same cards share one decision.
  void keep(Spot s) {
    finish(s, KEEP_CARDS, EXCHANGE, -1);
    const Node& n = T.nodes.back();
    T.endings.back().keep0 = (int)T.decisions[0].size();
    std::map<Cards, int> shared;
    for (int k = n.first[0]; k < n.last[0]; k++) {
      Slot& x = T.slots[0][k];
      const auto [at, isNew] = shared.try_emplace(x.cards, (int)T.decisions[0].size());
      if (isNew) {
        Decision d{(int)T.action.size(), 0};
        for (int h = 0; h < hands(n.cards[0]); h++) {
          bool possible = true;
          for (int r = 0; r < ROLES; r++) possible &= cardSets(n.cards[0])[h][r] <= x.cards[r];
          if (possible) T.action.push_back((int8_t)h);
        }
        d.last = (int)T.action.size();
        T.decisions[0].push_back(d);
      }
      x.hand = at->second;
      x.weight = 0;
      for (int e = x.pair0; e < x.pair1; e++) x.weight += T.pairs[0][e].chance / (n.last[1] - n.first[1]);
    }
    T.endings.back().keep1 = (int)T.decisions[0].size();
  }

  // ---------- the rules ----------

  // Player p loses a card of their choice; `then` says what happens next.
  template <class F>
  void lose(Spot s, int p, F then) {
    if (s.at.cards[p] == 1) return win(s, 1 - p);
    ask(s, LOSE_CARD, p, ROLES, -1, [](const Cards& c, int r) { return c[r] > 0; });
    for (int r = 0; r < ROLES; r++) {
      Spot t = after(s, r);
      turnUp(t, p, r);
      if (std::any_of(t.chance.begin(), t.chance.end(), [](double c) { return c > 0; })) then(t);
    }
  }
  // Option `action` is to challenge player p's claim to hold `role`.
  template <class F, class G>
  void challenge(const Spot& s, int action, int p, int role, F claimWasTrue, G caughtLying) {
    Spot yes = after(s, action, 1), no = after(s, action, 0);
    only(yes, p, role, true);
    if (s.at.cards[1 - p] == 1) win(yes, p);
    else {
      draw(yes, p, 1, role);  // the card that was shown goes back into the deck and is replaced
      lose(yes, 1 - p, claimWasTrue);
    }
    only(no, p, role, false);
    caughtLying(no);
  }
  // Player 1 claims `role` to block. The actions are those that count as paid if the block stands and if it doesn't.
  void block(Spot s, int role, int ifBlocked, int ifNot) {
    ask(s, ON_BLOCK, 0, 2, role);
    end(after(s, 0), ifBlocked);
    challenge(s, 1, 1, role, [&](Spot t) { end(t, ifBlocked); }, [&](Spot t) {
      if (role == CONTESSA) win(t, 0);  // one card for the lie, the other to the assassin
      else lose(t, 1, [&](Spot u) { end(u, ifNot); });
    });
  }

 public:
  TurnBuilder(Turn& turn, int cards0, int cards1, int faceUp, int coins0, int coins1) : T(turn) {
    Spot s;
    s.faceUp = cardSets(4 - cards0 - cards1)[faceUp];
    T.cards[0] = s.at.cards[0] = cards0;
    T.cards[1] = s.at.cards[1] = cards1;
    T.faceUp = faceUp;
    for (int p = 0; p < 2; p++)
      for (int h = 0; h < hands(T.cards[p]); h++) s.held[p].push_back({cardSets(T.cards[p])[h], h, h, 0});
    double all = 0;
    for (const Holding& a : s.held[0])
      for (const Holding& b : s.held[1]) {
        const double c = drawChance(a.cards, Cards{}, Cards{}, s.faceUp, -1) * drawChance(b.cards, a.cards, Cards{}, s.faceUp, -1);
        s.chance.push_back(c > 0);
        T.deal.push_back((float)c);
        all += c;
      }
    for (float& c : T.deal) c /= (float)all;

    const auto can = [&](int a) { return affordable(a, coins0, coins1); };
    const auto over = [&](int paid) { return [this, paid](Spot t) { end(t, paid); }; };
    const auto lies = [&](Spot t) { lose(t, 0, [&](Spot u) { end(u, NOTHING); }); };  // player 0 is caught bluffing
    ask(s, CHOOSE_ACTION, 0, ACTIONS, -1, [&](const Cards&, int a) { return can(a); });

    if (can(INCOME)) end(after(s, INCOME), INCOME);
    if (can(FOREIGN_AID)) {
      Spot t = after(s, FOREIGN_AID);
      ask(t, ON_FOREIGN_AID, 1, 2);
      end(after(t, 0), FOREIGN_AID);
      block(after(t, 1), DUKE, NOTHING, FOREIGN_AID);
    }
    if (can(COUP)) lose(after(s, COUP), 1, over(COUP));
    if (can(TAX)) {
      Spot t = after(s, TAX);
      ask(t, ON_TAX, 1, 2, DUKE);
      end(after(t, 0), TAX);
      challenge(t, 1, 0, DUKE, over(TAX), lies);
    }
    if (can(ASSASSINATE)) {
      Spot t = after(s, ASSASSINATE);
      // with one card left, giving in would lose the game, so it is not worth listing
      ask(t, ON_ASSASSINATE, 1, 3, ASSASSIN, [&](const Cards&, int a) { return a > 0 || cards1 == 2; });
      if (cards1 == 2) lose(after(t, 0), 1, over(ASSASSINATE));
      block(after(t, 1), CONTESSA, ASSASSINATE, NOTHING);
      // whoever challenges and is wrong has one card left, and nothing to lose by claiming the Contessa
      challenge(t, 2, 0, ASSASSIN, [&](Spot u) { block(u, CONTESSA, ASSASSINATE, NOTHING); }, lies);
    }
    if (can(STEAL)) {
      const auto pass = [&](const Spot& t) {
        end(after(t, 0), STEAL);
        block(after(t, 1), CAPTAIN, NOTHING, STEAL);
        block(after(t, 2), AMBASSADOR, NOTHING, STEAL);
      };
      Spot t = after(s, STEAL);
      ask(t, ON_STEAL, 1, 4, CAPTAIN);
      pass(t);
      challenge(t, 3, 0, CAPTAIN, [&](Spot u) {
        ask(u, ON_STEAL_PROVEN, 1, 3, CAPTAIN);
        pass(u);
      }, lies);
    }
    if (can(EXCHANGE)) {
      Spot t = after(s, EXCHANGE);
      ask(t, ON_EXCHANGE, 1, 2, AMBASSADOR);
      Spot swap = after(t, 0);
      draw(swap, 0, 2, -1);
      keep(swap);
      // An Ambassador that was challenged goes back, and is replaced before two more cards are drawn.
      // Nobody decides anything in between, so that is the same as drawing three.
      Spot yes = after(t, 1, 1), no = after(t, 1, 0);
      only(yes, 0, AMBASSADOR, true);
      lose(yes, 1, [&](Spot u) {
        draw(u, 0, 3, AMBASSADOR);
        keep(u);
      });
      only(no, 0, AMBASSADOR, false);
      lies(no);
    }
  }
};

// The turn that starts with these cards and coins. All of them are built once, at the first call.
inline const Turn& turnAt(int cards0, int cards1, int faceUp, int coins0, int coins1) {
  // only what the coins allow makes a difference to the tree
  const auto kind = [](int mine, int theirs) { return 2 * ((mine >= 3) + (mine >= 7) + (mine >= 10)) + (theirs >= 1); };
  struct All {
    std::unique_ptr<Turn> t[2][2][15][8];
    explicit All(decltype(kind) kind) {
      for (int a = 1; a <= 2; a++)
        for (int b = 1; b <= 2; b++)
          for (int f = 0; f < (int)cardSets(4 - a - b).size(); f++)
            for (int mine : {0, 3, 7, 10})
              for (int theirs : {0, 1}) {
                auto& turn = t[a - 1][b - 1][f][kind(mine, theirs)];
                turn.reset(new Turn);
                TurnBuilder(*turn, a, b, f, mine, theirs);
              }
    }
  };
  static const All all(kind);
  return *all.t[cards0 - 1][cards1 - 1][faceUp][kind(coins0, coins1)];
}

}  // namespace coup
