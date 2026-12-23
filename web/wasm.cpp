// The game in the browser: a small interface for JavaScript around the agent. Everything that has to do
// with rules, cards and strategy happens here; the page only shows it. State goes over as JSON.
#include "../src/exploiter.hpp"
#include "../src/words.hpp"
using namespace coup;

#define EXPORT(name) extern "C" __attribute__((export_name(#name)))

static Networks networks;
static Random random_{1};
static std::unique_ptr<Agent> agent;
static std::unique_ptr<Game> game;
static Spot coach;  // the best reply to the agent's plan: it knows the plan, never the cards
static int me;
static bool ready;  // the agent has planned this turn
static std::vector<uint8_t> inbox;
static std::string outbox;

template <class T, class F>
static std::string list(const T& all, F text) {
  std::string s = "[";
  for (const auto& x : all) s += (s.size() > 1 ? "," : "") + text(x);
  return s + "]";
}
static std::string number(double x) { return std::to_string(x); }
static std::string roles(const Cards& c) {
  std::vector<int> all;
  for (int r = 0; r < ROLES; r++) all.insert(all.end(), c[r], r);
  return list(all, [](int r) { return std::to_string(r); });
}

EXPORT(reserve) uint8_t* reserve(int n) {
  inbox.resize(n);
  return inbox.data();
}
EXPORT(load) int load(int n) {
  const bool ok = networks.read(inbox.data(), n);
  inbox = {};
  agent.reset(new Agent(networks));
  return ok;
}
// Shorter searches, for slow devices: rounds with four, three and two hidden cards.
EXPORT(setRounds) void setRounds(int four, int three, int two) {
  agent->search.rounds[4] = four;
  agent->search.rounds[3] = three;
  agent->search.rounds[2] = two;
}
EXPORT(newGame) void newGame(int seat, uint32_t seed0, uint32_t seed1) {
  random_ = Random{(uint64_t)seed1 << 32 | seed0};
  game.reset(new Game(random_));
  me = seat;
  agent->newGame(1 - seat);
  ready = false;
}
// Let the agent plan the turn that is about to start. This is the slow part.
EXPORT(think) void think() {
  agent->turnStarts(*game);
  if (agent->planned) {
    coach.at = agent->known;
    coach.read(agent->search, 0);
    coach.reply(coach.expected);
  }
  ready = true;
}
EXPORT(agentsChoice) int agentsChoice() { return agent->choose(*game, random_); }
EXPORT(choose) void choose(int action) { game->choose(action, random_); }
EXPORT(nextTurn) void nextTurn() {
  agent->turnEnds(*game);
  game->nextTurn();
  ready = false;
}
// Everything the page shows. Of the agent's cards, only what the player may know: how many there are, and
// how likely each role is, judging by the agent's play so far. Its hand comes once the game is over.
EXPORT(state) const char* state() {
  const Game& g = *game;
  const Node& at = g.at();
  const bool over = g.winner >= 0, asking = !over && !g.over;
  const auto both = [](int mine, int its) { return "[" + std::to_string(mine) + "," + std::to_string(its) + "]"; };
  std::string s = "{\"winner\":" + std::to_string(over ? g.winner != me : -1) + ",\"turn\":" + std::to_string(g.turns) + ",\"mover\":" + std::to_string(g.mover != me) +
                  ",\"coins\":" + both(g.coins[me], g.coins[1 - me]) + ",\"cards\":" + both(size(g.held(me)), size(g.held(1 - me))) + ",\"hand\":" + roles(g.held(me)) +
                  ",\"turnOver\":" + (g.over ? "true" : "false") + ",\"truth\":" + std::to_string(at.truth) + ",\"claim\":" + std::to_string(at.claim) + ",\"question\":" + std::to_string(at.question);
  if (over) s += ",\"agentsHand\":" + roles(g.held(1 - me));
  if (asking) {
    const Decision& d = g.decision();
    const bool mine = g.toChoose() == me;
    s += ",\"toChoose\":" + std::to_string(!mine);
    if (mine) {
      std::vector<int> options;
      for (int o = d.first; o < d.last; o++) options.push_back(o);
      s += ",\"options\":" + list(options, [&](int o) {
        const int a = g.turn->action[o];
        return "{\"a\":" + std::to_string(a) + (at.question == KEEP_CARDS ? ",\"keep\":" + roles(cardSets(at.cards[0])[a]) : "") +
               (ready && agent->planned && coach.mass[o] > 1e-12f ? ",\"wins\":" + number(coach.chanceOfWinning(o)) : "") + "}";
      });
    }
  }
  if (!over && agent->planned && ready) {
    const Position& x = coach.at;
    const int my = 1 - x.me, n1 = hands(x.cards[1]);
    int slot = g.slot[my];  // my hand at the start of the turn
    while (slot >= hands(x.cards[my])) slot = g.turn->slots[my][slot].parent;
    std::vector<double> holds(ROLES, 0.);
    double all = 0;
    for (int h = 0; h < hands(x.cards[x.me]); h++) {
      const int pair = my == 0 ? slot * n1 + h : h * n1 + slot;
      const double p = x.range[x.me][h] * x.turn().deal[pair] * x.adjust[pair];
      all += p;
      for (int r = 0; r < ROLES; r++) holds[r] += cardSets(x.cards[x.me])[h][r] ? p : 0;
    }
    s += ",\"agentHolds\":" + list(holds, [&](double p) { return number(p / all); });
  }
  outbox = s + "}";
  return outbox.c_str();
}
