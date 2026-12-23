// Self-play: positions and what every hand is worth in them, for the value network to learn from.
//
//   selfplay <strategy, or - for none> <lessons> <seed> <n4> <n3> <n2> [positions to start from]
//
// Studies n4 positions with four hidden cards, then n3 with three, then n2 with two. Each is searched
// with both players' ranges known. The lesson is what each hand was worth on average over the search.
// The game then moves on to positions that could come next, which wait to be studied in their turn.
//
// The network has to be right not only where good players go, but wherever a search may ask. So one of
// the players often moves at random, one question that the search put to the network is studied as
// well, and some positions are made up. Positions to start from, if given, are those where an
// exploiter took the last few networks (see exploit.cpp). They make up 70% of all that are studied.
#include <chrono>
#include <mutex>
#include "parallel.hpp"
using namespace coup;

struct Lesson {
  uint8_t cards[2], faceUp, coins[2], unused[3];
  float chance[2][15];  // how likely every hand is
  float value[2][15];   // what it is worth
};

// Make some roles, and some hands, more or less likely at random.
static void disturb(float* range, int cards, double byRole, double byHand, Random& random) {
  double role[ROLES];
  for (double& r : role) r = byRole * random.normal();
  for (int h = 0; h < hands(cards); h++) {
    double x = byHand * random.normal();
    for (int r = 0; r < ROLES; r++) x += role[r] * cardSets(cards)[h][r];
    range[h] *= (float)std::exp(x);
  }
}
static Position madeUp(int hidden, Random& random) {
  Position x;
  x.cards[0] = hidden == 4 ? 2 : hidden == 2 ? 1 : 1 + random.below(2);
  x.cards[1] = hidden - x.cards[0];
  x.faceUp = random.below((int)cardSets(4 - hidden).size());
  do {
    x.coins[0] = random.below(COINS);
    x.coins[1] = random.below(COINS);
  } while (x.settled());
  for (int p = 0; p < 2; p++) disturb(x.range[p], x.cards[p], 1.5 * random.uniform(), 0.6 * random.uniform(), random);
  return x;
}

// Positions waiting to be studied, by public state. States that have come up more often are chosen more
// often, but only by the square root, or rare numbers of coins would be neglected.
class Waiting {
  static constexpr size_t MOST = 200;  // of any one state
  struct State {
    std::vector<Position> positions;
    double seen = 0;
    double weight() const { return positions.empty() ? 0 : std::sqrt(seen); }
  };
  struct Tree {
    std::map<int, State> states;
    double weight() const {
      double sum = 0;
      size_t n = 0;
      for (const auto& s : states) sum += s.second.weight(), n += s.second.positions.size();
      return n >= LANES ? sum : sum / 1000;  // rather trees with enough positions to fill a batch
    }
  };
  std::map<const Turn*, Tree> trees;

  template <class M>
  static auto& choose(M& map, Random& random) {
    double sum = 0;
    for (const auto& x : map) sum += x.second.weight();
    double u = random.uniform() * sum;
    auto at = map.begin(), last = at;
    for (; at != map.end(); ++at) {
      if (at->second.weight() <= 0) continue;
      last = at;
      if ((u -= at->second.weight()) <= 0) break;
    }
    return last->second;
  }

 public:
  size_t size = 0;

  void add(const Position& x, Random& random) {
    State& s = trees[&x.turn()].states[publicState(x.faceUp, x.coins[0], x.coins[1])];
    s.seen++;
    if (s.positions.size() == MOST) s.positions[random.below(MOST)] = x;
    else s.positions.push_back(x), size++;
  }
  // Up to LANES positions that can be searched together.
  std::vector<Position> take(bool remove, Random& random) {
    std::vector<Position> batch;
    if (size == 0) return batch;
    Tree& tree = choose(trees, random);
    while ((int)batch.size() < LANES && tree.weight() > 0) {
      State& s = choose(tree.states, random);
      Position& x = s.positions[random.below((int)s.positions.size())];
      batch.push_back(x);
      if (!remove) continue;
      x = s.positions.back();
      s.positions.pop_back();
      size--;
    }
    return batch;
  }
};

// After a search: positions that could come next.
static std::vector<Position> moveOn(Search& search, Random& random) {
  std::vector<Position> found;
  V slip[2];
  for (int l = 0; l < LANES; l++) {
    for (int p = 0; p < 2; p++) slip[p][l] = random.below(2) ? 0.02f : 0.1f;
    if (random.below(2)) slip[random.below(2)][l] = 1;  // one player goes anywhere, the other sticks to the plan
  }
  search.follow(slip);
  const Turn& T = search.turn();
  std::vector<V> chance;
  for (const Ending& e : T.endings) chance.push_back(e.winner < 0 ? search.chanceOf(e) : V{});
  std::vector<std::pair<int, int>> chosen;
  const auto choose = [&](int lane, auto allowed) {
    double sum = 0;
    for (size_t e = 0; e < chance.size(); e++) sum += allowed(e) ? chance[e][lane] : 0;
    double u = random.uniform() * sum;
    for (size_t e = 0; e < chance.size() && sum > 0; e++)
      if (allowed(e) && chance[e][lane] > 0 && (u -= chance[e][lane]) <= 0) return chosen.push_back({lane, (int)e});
  };
  for (int l = 0; l < search.used(); l++) {
    choose(l, [](size_t) { return true; });
    // Most turns cost somebody a card. Follow the quiet ones too, or late positions with many cards
    // would hardly ever be seen.
    if (random.uniform() < 0.8)
      choose(l, [&](size_t e) {
        const Node& n = T.nodes[T.endings[e].node];
        return n.cards[0] + n.cards[1] == T.cards[0] + T.cards[1];
      });
  }
  // The players' beliefs allow for few mistakes, whatever was played.
  for (int l = 0; l < LANES; l++)
    for (int p = 0; p < 2; p++) slip[p][l] = random.uniform() < 0.75 ? Search::SLIP : (float)std::pow(10, -3.5 + 3 * random.uniform());
  search.follow(slip);
  for (const auto& [lane, e] : chosen) {
    const Position x = search.next(lane, e, false);
    if (!x.settled()) found.push_back(x);
  }
  for (const auto& s : search.sampled) found.push_back(s.position);
  search.sampled.clear();
  return found;
}

static Lesson lessonFrom(const Search& search, int lane, const Position& x) {
  Lesson s{};
  s.faceUp = (uint8_t)x.faceUp;
  const std::vector<float>& deal = x.turn().deal;
  const int n0 = hands(x.cards[0]), n1 = hands(x.cards[1]);
  double sum = 0, balance = 0, chance[2][15] = {};
  for (int i = 0; i < n0; i++)
    for (int j = 0; j < n1; j++) {
      const double c = (double)deal[i * n1 + j] * x.adjust[i * n1 + j] * x.range[0][i] * x.range[1][j];
      chance[0][i] += c;
      chance[1][j] += c;
      sum += c;
    }
  for (int p = 0; p < 2; p++) {
    s.cards[p] = (uint8_t)x.cards[p];
    s.coins[p] = (uint8_t)x.coins[p];
    for (int h = 0; h < hands(x.cards[p]); h++) {
      s.chance[p][h] = float(chance[p][h] / sum);
      s.value[p][h] = search.value(lane, p, h);
      balance += s.chance[p][h] * s.value[p][h] / 2;
    }
  }
  for (int p = 0; p < 2; p++)  // what one player expects to win, the other expects to lose
    for (int h = 0; h < hands(x.cards[p]); h++) s.value[p][h] -= (float)balance;
  return s;
}

int main(int argc, char** argv) {
  Networks networks;
  FILE* out = argc >= 7 ? std::fopen(argv[2], "wb") : nullptr;
  if (!out || (std::string(argv[1]) != "-" && !networks.load(argv[1]))) {
    std::printf("usage: selfplay <strategy, or - for none> <lessons> <seed> <n4> <n3> <n2> [positions to start from]\n");
    return 1;
  }
  Random random{std::strtoull(argv[3], nullptr, 10) * 1000};
  Waiting waiting[5], given[5];
  if (FILE* f = argc > 7 ? std::fopen(argv[7], "rb") : nullptr) {
    for (Position x; std::fread(&x, sizeof x, 1, f) == 1;) given[x.hidden()].add(x, random);
    std::fclose(f);
  }
  SearchPool pool(networks);
  std::mutex mutex;
  for (int hidden = 4; hidden >= 2; hidden--) {
    const auto begin = std::chrono::steady_clock::now();
    long left = std::atol(argv[8 - hidden]), n = 0;
    double gap = 0;
    if (left <= 0) continue;
    if (hidden == 4)
      for (int i = 0; i < 8 * LANES; i++) waiting[4].add(Position(), random);  // the start of the game
    for (long i = 0; i < std::max(1000L, left / 20); i++) waiting[hidden].add(madeUp(hidden, random), random);

    parallel(pool.size(), pool.size(), [&](size_t i, int w) {
      Search& search = pool[w];
      search.promises = false;
      search.samples = 1;
      for (int c = 2; c <= 4; c++) search.rounds[c] = 100, search.askEvery[c] = 2;  // enough to learn from
      std::unique_lock<std::mutex> lock(mutex);
      Random mine{random.bits() + i};
      while (left > 0) {
        const bool fromGiven = given[hidden].size > 0 && mine.uniform() < 0.7;
        std::vector<Position> batch = (fromGiven ? given : waiting)[hidden].take(!fromGiven, mine);
        left -= batch.size();
        lock.unlock();
        std::vector<const Position*> positions;
        for (Position& x : batch) {
          if (fromGiven)  // their neighbourhood too
            for (int p = 0; p < 2; p++) disturb(x.range[p], x.cards[p], 0, 0.3 * mine.uniform(), mine);
          positions.push_back(&x);
        }
        std::vector<Lesson> lessons;
        std::vector<Position> found;
        double g = 0;
        if (!batch.empty()) {
          search.solve(positions);
          for (size_t lane = 0; lane < batch.size(); lane++) lessons.push_back(lessonFrom(search, (int)lane, batch[lane]));
          const V each = search.gap();
          for (size_t lane = 0; lane < batch.size(); lane++) g += each[lane];
          found = moveOn(search, mine);
        } else std::this_thread::sleep_for(std::chrono::milliseconds(1));  // the others have all there is
        lock.lock();
        for (const Position& x : found) waiting[x.hidden()].add(x, mine);
        std::fwrite(lessons.data(), sizeof(Lesson), lessons.size(), out);
        n += (long)lessons.size();
        gap += g;
      }
    });
    std::printf("%d cards: %ld positions in %.0f s, plans %.4f from equilibrium\n", hidden, n, std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count(), gap / n);
    std::fflush(stdout);
  }
  std::fclose(out);
}
