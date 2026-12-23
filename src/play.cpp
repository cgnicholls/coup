// Play against the agent in the terminal.
//
//   play <strategy> [hints]
//
// With hints, every choice shows your chance of winning after it, if you go on to play perfectly
// against an opponent whose habits you know as well as the agent's own.
#include <chrono>
#include <iostream>
#include "exploiter.hpp"
#include "words.hpp"
using namespace coup;

static std::string number(int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

int main(int argc, char** argv) {
  Networks networks;
  if (argc < 2 || !networks.load(argv[1])) {
    std::printf("usage: play <strategy> [hints]\n");
    return 1;
  }
  const bool hints = argc > 2;
  Random random{(uint64_t)std::chrono::system_clock::now().time_since_epoch().count()};
  Agent agent(networks);
  int won = 0, lost = 0;
  for (int me = 0;; me = 1 - me) {  // you take turns to move first
    Game g(random);
    agent.newGame(1 - me);
    std::printf("\nA new game. %s first, with one coin instead of two.\n", me == 0 ? "You move" : "The agent moves");
    while (g.winner < 0) {
      const std::string gone = g.faceUp || size(g.shown()) ? "   Face up: " + inWords(g.shown()) : "";
      std::printf("\n%s turn. You have %s and %s; the agent has %s and %s.%s\n", g.mover == me ? "Your" : "The agent's", inWords(g.held(me)).c_str(), number(g.coins[me], "coin").c_str(),
                  number(g.cards[1 - me], "card").c_str(), number(g.coins[1 - me], "coin").c_str(), gone.c_str());
      agent.turnStarts(g);
      Spot best;
      if (hints && agent.planned) {
        best.at = agent.known;
        best.read(agent.search, 0);
        best.reply(best.expected);
      }
      while (!g.over && g.winner < 0) {
        const Node at = g.at();
        const Decision d = g.decision();
        int a;
        if (g.toChoose() != me) {
          a = agent.choose(g, random);
          std::printf("  Agent: %s\n", at.question == KEEP_CARDS ? "exchange cards" : inWords(at, a).c_str());
        } else {
          if (at.question == KEEP_CARDS) std::printf("  You now hold %s.\n", inWords(g.held(me)).c_str());
          for (int o = d.first; o < d.last; o++) {
            const int role = claimedBy(at.question, g.turn->action[o]);
            std::printf("  %d  %s%s", o - d.first + 1, inWords(at, g.turn->action[o]).c_str(), role >= 0 && !g.held(me)[role] ? " (a bluff)" : "");
            if (hints && agent.planned) std::printf("   %.0f%%", 100 * best.chanceOfWinning(o));
            std::printf("\n");
          }
          int choice = 0;
          while (choice < 1 || choice > d.last - d.first) {
            std::printf("> ");
            std::fflush(stdout);
            std::string line;
            if (!std::getline(std::cin, line) || line == "q") return 0;
            choice = std::atoi(line.c_str());
          }
          a = g.turn->action[d.first + choice - 1];
        }
        g.choose(a, random);
        if (g.at().truth == 1) std::printf("  The claim was true. The card goes back into the deck and is replaced.\n");
        if (g.at().truth == 0) std::printf("  That was a bluff.\n");
      }
      if (g.winner >= 0) break;
      agent.turnEnds(g);
      g.nextTurn();
    }
    (g.winner == me ? won : lost)++;
    std::printf("\n%s The agent had %s. You have won %d and lost %d.\n", g.winner == me ? "You win!" : "The agent wins.", inWords(g.held(1 - me)).c_str(), won, lost);
  }
}
