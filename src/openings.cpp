// What the agent does on the first turn with every hand.
//
//   openings <strategy>
//
// Good strategies are not unique, so the numbers are averages over searches of different lengths.
#include "words.hpp"
using namespace coup;

int main(int argc, char** argv) {
  Networks networks;
  if (argc < 2 || !networks.load(argv[1])) {
    std::printf("usage: openings <strategy>\n");
    return 1;
  }
  Search search(networks);
  Position start;
  const Turn& T = start.turn();
  std::vector<double> plan(T.action.size(), 0.);
  double value[2][15] = {};
  const int lengths[] = {150, 175, 200, 225, 250, 300, 400, 600, 1000}, n = std::size(lengths);
  for (int rounds : lengths) {
    search.rounds[4] = rounds;
    search.solve({&start});
    for (size_t o = 0; o < plan.size(); o++) plan[o] += search.plan[o][0] / n;
    for (int p = 0; p < 2; p++)
      for (int h = 0; h < 15; h++) value[p][h] += search.value(0, p, h) / n;
  }
  const auto table = [&](int node, int p, const char* title) {
    const Node& at = T.nodes[node];
    const Decision& first = T.decisions[p][T.slots[p][at.first[p]].decision];
    std::printf("\n%s\n%-24s", title, "");
    for (int o = first.first; o < first.last; o++) {
      std::string name = at.question == CHOOSE_ACTION ? actionName(T.action[o]) : claimedBy(at.question, T.action[o]) >= 0 ? std::string("as ") + roleName(claimedBy(at.question, T.action[o])) : T.action[o] ? "challenge" : "let pass";
      std::printf("%14s", name.c_str());
    }
    std::printf("%14s\n", node == 0 ? "wins" : "");
    for (int k = at.first[p]; k < at.last[p]; k++) {
      const Decision& d = T.decisions[p][T.slots[p][k].decision];
      std::printf("%-24s", inWords(T.slots[p][k].cards).c_str());
      for (int o = d.first; o < d.last; o++) std::printf("%13.1f%%", 100 * plan[o]);
      if (node == 0) std::printf("%13.1f%%", 50 + 50 * value[0][k]);
      std::printf("\n");
    }
  };
  table(0, 0, "Moving first");
  for (size_t i = 1; i < T.nodes.size(); i++)
    if (T.nodes[i].parent == 0 && T.nodes[i].player == 1) table((int)i, 1, (std::string("Moving second, when the first player chooses ") + actionName(T.nodes[i].action)).c_str());
}
