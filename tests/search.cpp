// Checks of the search:   test_search <strategy>
#include "../src/search.hpp"
using namespace coup;

static int failures = 0;
static void check(bool ok, const char* what, double x) {
  std::printf("%-74s %8.2g  %s\n", what, x, ok ? "ok" : "WRONG");
  failures += !ok;
}

int main(int argc, char** argv) {
  Networks networks;
  if (argc < 2 || !networks.load(argv[1])) return 1;
  Search search(networks);
  Random random{3};
  double early = 0, late = 0, balance = 0, leak = 0, wrong = 0;
  const int n = 16;
  for (int i = 0; i < n; i++) {
    Position x;
    x.cards[0] = 1 + i % 2;
    x.cards[1] = 1 + i / 2 % 2;
    x.faceUp = random.below((int)cardSets(4 - x.hidden()).size());
    x.coins[0] = random.below(7);
    x.coins[1] = random.below(COINS);
    for (auto& r : x.range)
      for (float& y : r) y = (float)std::exp(random.normal());
    for (int rounds : {10, 1000}) {
      search.rounds[x.hidden()] = rounds;
      search.askEvery[x.hidden()] = 1;
      search.solve({&x});
      (rounds == 10 ? early : late) += search.gap()[0] / n;
    }

    const Turn& T = search.turn();
    const int n0 = hands(T.cards[0]), n1 = hands(T.cards[1]);
    const auto chance = [&](int a, int b) { return (double)T.deal[a * n1 + b] * x.range[0][a] * x.range[1][b]; };
    double sum = 0, both = 0;
    for (int a = 0; a < n0; a++)
      for (int b = 0; b < n1; b++) {
        sum += chance(a, b);
        both += chance(a, b) * (search.value(0, 0, a) + search.value(0, 1, b));
      }
    balance += std::fabs(both / sum) / n;

    const V none[2] = {};
    search.follow(none);
    double all = 0, most = *std::max_element(x.range[0], x.range[0] + n0) * *std::max_element(x.range[1], x.range[1] + n1);
    for (const Ending& e : T.endings) all += search.chanceOf(e)[0];
    leak = std::max(leak, std::fabs(all * most / sum - 1));

    // After Income the players change places, and player 0's hands count by how likely they were to choose it.
    for (size_t e = 0; e < T.endings.size(); e++) {
      const Node& at = T.nodes[T.endings[e].node];
      if (at.parent != 0 || at.action != INCOME) continue;
      const Position y = search.next(0, (int)e, false);
      double want[15][15], got[15][15], w = 0, g = 0;
      for (int a = 0; a < n0; a++)
        for (int b = 0; b < n1; b++) {
          w += want[a][b] = chance(a, b) * search.plan[T.optionFor(T.decisions[0][T.slots[0][a].decision], INCOME)][0];
          g += got[a][b] = (double)y.turn().deal[b * n0 + a] * y.adjust[b * n0 + a] * y.range[0][b] * y.range[1][a];
        }
      for (int a = 0; a < n0 && w > 1e-6 * sum; a++)
        for (int b = 0; b < n1; b++) wrong = std::max(wrong, std::fabs(want[a][b] / w - got[a][b] / g));
    }
  }
  check(early < 0.1, "what the players could gain by changing their plans, after 10 rounds", early);
  check(late < 0.01, "the same after 1,000 rounds (not zero, since the network isn't smooth)", late);
  check(balance < 0.005, "what one player expects to win, minus what the other expects to lose", balance);
  check(leak < 1e-4, "chances of all endings together, minus one", leak);
  check(wrong < 1e-4, "chances of the hands after Income, compared with a direct calculation", wrong);

#ifdef __AMX_BF16__
  if (amx::available()) {
    Matrix m(37, 48);
    for (int i = 0; i < m.in; i++)
      for (int o = 0; o < m.out; o++) m.at(i, o) = (float)random.normal();
    amx::pack(m);
    std::vector<float> x(21 * m.in), y(32 * m.out), z(32 * m.out);
    for (float& a : x) a = (float)random.normal();
    m.multiply(x.data(), 21, y.data());
    amx::multiply(m, x.data(), 21, z.data());
    double d = 0;
    for (int i = 0; i < 21 * m.out; i++) d = std::max(d, (double)std::fabs(y[i] - z[i]));
    check(d < 0.2, "difference between the two ways to multiply matrices", d);
  }
#endif
  std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
  return failures > 0;
}
