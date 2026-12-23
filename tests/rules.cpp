// How one turn ends if both players choose at random, for tests/rules.py: from the tree, exactly, and
// from games with real cards.   rules <cards0> <cards1> <coins0> <coins1> <games>
#include <cstdlib>
#include "../src/game.hpp"
using namespace coup;

int main(int argc, char** argv) {
  if (argc < 6) return 1;
  const int c0 = std::atoi(argv[1]), c1 = std::atoi(argv[2]), m0 = std::atoi(argv[3]), m1 = std::atoi(argv[4]), games = std::atoi(argv[5]);
  std::map<std::string, double> exact, played;
  const auto name = [](const Cards& c) {
    std::string s;
    for (int r = 0; r < ROLES; r++) s += std::string(c[r], char('0' + r));
    return s;
  };
  Random random{1};
  const int sets = (int)cardSets(4 - c0 - c1).size();
  double all = 0;
  std::vector<double> weight;
  for (int f = 0; f < sets; f++) {  // the cards that are face up are as random as the others
    weight.push_back(drawChance(cardSets(4 - c0 - c1)[f], Cards{}, Cards{}, Cards{}, -1));
    all += weight.back();
  }
  for (int f = 0; f < sets; f++) {
    const Turn& T = turnAt(c0, c1, f, m0, m1);
    std::vector<double> reach[2];
    for (int p = 0; p < 2; p++)
      for (size_t k = 0; k < T.slots[p].size(); k++) {
        const Slot& s = T.slots[p][k];
        double r = (int)k < hands(T.cards[p]) ? 1 : reach[p][s.parent];
        if (s.option >= 0) r /= T.decisions[p][T.slots[p][s.parent].decision].last - T.decisions[p][T.slots[p][s.parent].decision].first;
        reach[p].push_back(r);
      }
    const auto note = [&](const Ending& e, const Cards& h0, const Cards& h1, double chance) {
      int a = m0, b = m1;
      settle(e.paid, a, b);
      exact[e.winner >= 0 ? "won by " + std::to_string(e.winner) : std::to_string(a) + "-" + std::to_string(b) + " " + name(h0) + " " + name(h1)] += chance * weight[f] / all;
    };
    for (const Ending& e : T.endings)
      for (int k = T.nodes[e.node].first[0]; k < T.nodes[e.node].last[0]; k++) {
        const Slot& s = T.slots[0][k];
        for (int i = s.pair0; i < s.pair1; i++) {
          const Pair& q = T.pairs[0][i];
          const double chance = T.deal[q.start] * q.chance * reach[0][k] * reach[1][q.other];
          const Cards& theirs = T.slots[1][q.other].cards;
          if (!e.keep()) note(e, s.cards, theirs, chance);
          else {
            const Decision& d = T.decisions[0][s.hand];
            for (int o = d.first; o < d.last; o++) note(e, cardSets(c0)[T.action[o]], theirs, chance / (d.last - d.first));
          }
        }
      }
  }
  RandomPlayer player;
  for (int i = 0; i < games; i++) {
    double u = random.uniform() * all;
    int f = 0;
    while (f + 1 < sets && (u -= weight[f]) > 0) f++;
    Game g(random, c0, c1, f, m0, m1);
    while (!g.over && g.winner < 0) g.choose(player.choose(g, random), random);
    if (g.winner >= 0) {
      played["won by " + std::to_string(g.winner)]++;
      continue;
    }
    g.nextTurn();
    played[std::to_string(g.coins[0]) + "-" + std::to_string(g.coins[1]) + " " + name(g.held(0)) + " " + name(g.held(1))]++;
  }
  for (const auto& x : exact) std::printf("%s,%.12g,%.0f\n", x.first.c_str(), x.second, played[x.first]);
  for (const auto& x : played)
    if (!exact.count(x.first)) std::printf("%s,0,%.0f\n", x.first.c_str(), x.second);
}
