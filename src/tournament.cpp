// The agent against simple strategies.
//
//   tournament <strategy> [games against each opponent, 1000]
//
// All games against an opponent are played side by side, one turn at a time, so that searches can
// share batches. The agent moves first in half of them.
#include <cstdlib>
#include "game.hpp"
#include "parallel.hpp"
using namespace coup;

struct Match {
  Random random;
  Game game;
  Position known;  // what the agent knows
  std::unique_ptr<Player> opponent;
  int seat;        // the agent's

  Match(uint64_t seed, int seat, std::unique_ptr<Player> o) : random{seed * 1000003}, game(random), opponent(std::move(o)), seat(seat) {
    known.me = seat;
    opponent->newGame(1 - seat);
  }
  bool finished() const { return game.winner >= 0 || game.turns >= 200; }
  // Play one turn. `plan(option)` is the agent's strategy for it.
  template <class F>
  void playTurn(F plan) {
    while (!game.over && game.winner < 0) game.choose(game.toChoose() == seat ? pick(game, plan, random) : opponent->choose(game, random), random);
  }
};

int main(int argc, char** argv) {
  Networks networks;
  if (argc < 2 || !networks.load(argv[1])) {
    std::printf("usage: tournament <strategy> [games against each opponent, 1000]\n");
    return 1;
  }
  const int games = argc > 2 ? std::max(2, std::atoi(argv[2])) : 1000;
  SearchPool pool(networks);
  std::printf("%-31s games won by the agent, moving first / second / overall\n", "opponent");
  for (size_t o = 0; o < simplePlayers().size(); o++) {
    std::vector<Match> matches;
    for (int i = 0; i < games; i++) matches.emplace_back(i + 1, i % 2, std::move(simplePlayers()[o]));
    for (;;) {
      std::vector<const Position*> positions;
      std::vector<std::vector<Match*>> playing;  // the games that are in each position (all start in the same)
      for (Match& m : matches) {
        if (m.finished()) continue;
        if (m.game.mover == m.seat && m.known.settled()) {
          m.playTurn([&](int option) { return m.game.turn->action[option] == COUP; });
          continue;
        }
        if (m.game.turns > 0 || positions.size() < 2) {
          positions.push_back(&m.known);
          playing.emplace_back();
        }
        playing[m.game.turns > 0 ? playing.size() - 1 : m.seat].push_back(&m);
      }
      if (positions.empty()) break;
      pool.solve(positions, [&](Search& search, int lane, int i) {
        for (Match* m : playing[i]) {
          m->playTurn([&](int option) { return search.plan[option][lane]; });
          if (m->game.winner >= 0) continue;
          m->known = search.next(lane, m->game.at().ending, true);
          m->game.nextTurn();
        }
      });
    }
    double won[2] = {}, played[2] = {};
    for (const Match& m : matches) {
      played[m.seat]++;
      won[m.seat] += m.game.winner < 0 ? 0.5 : m.game.winner == m.seat;
    }
    const double p = (won[0] + won[1]) / games;
    std::printf("%-31s %5.1f%% %5.1f%% %5.1f%% +-%.1f\n", matches[0].opponent->name.c_str(), 100 * won[0] / played[0], 100 * won[1] / played[1], 100 * p,
                196 * std::sqrt(p * (1 - p) / games));
    std::fflush(stdout);
  }
}
