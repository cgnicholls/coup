// What is known at the start of a turn.
#pragma once
#include "turn.hpp"

namespace coup {

struct Position {  // player 0 is about to act
  int cards[2] = {2, 2}, faceUp = 0, coins[2] = {1, 2};
  // How likely each player would have played this way so far with each hand, up to a common factor.
  float range[2][15];
  // The chance of a pair of hands is the chance of being dealt them, times both ranges, times this
  // correction: after an exchange, the two hands are no longer independent apart from the deal.
  float adjust[225];

  // In a real game: which player is the agent, and what does it know about its opponent?
  int me = 0;
  bool promised = false;  // false: the opponent's range is known (as at the start of the game, or in self-play)
  float promise[15];      // what the last plan allowed each of the opponent's hands
  float likely[15];       // how much the agent expects each of them, relative to the likeliest
  float variety = 0;      // how many hands that amounts to, as a share of all

  Position() {
    for (auto& r : range) std::fill(r, r + 15, 1.f);
    std::fill(adjust, adjust + 225, 1.f);
    std::fill(promise, promise + 15, 0.f);
    std::fill(likely, likely + 15, 0.f);
  }
  const Turn& turn() const { return turnAt(cards[0], cards[1], faceUp, coins[0], coins[1]); }
  int hidden() const { return cards[0] + cards[1]; }
  bool settled() const { return winsAtOnce(coins[0], cards[1]); }

  // Take over these chances of every pair of hands: find ranges that give every single hand its right
  // chance, by adjusting one player's after the other's, and leave the rest to `adjust`.
  void setChances(const double* joint) {
    const std::vector<float>& deal = turn().deal;
    const int n0 = hands(cards[0]), n1 = hands(cards[1]);
    double want0[15] = {}, want1[15] = {}, a[15], b[15], sum = 0, sum2 = 0;
    for (int i = 0; i < n0; i++)
      for (int j = 0; j < n1; j++) {
        want0[i] += joint[i * n1 + j];
        want1[j] += joint[i * n1 + j];
        sum += joint[i * n1 + j];
      }
    if (sum <= 0) return;
    std::fill(b, b + 15, 1.);
    for (int round = 0; round < 12; round++) {
      for (int i = 0; i < n0; i++) {
        double d = 0;
        for (int j = 0; j < n1; j++) d += deal[i * n1 + j] * b[j];
        a[i] = d > 0 ? want0[i] / sum / d : 0;
      }
      for (int j = 0; j < n1; j++) {
        double d = 0;
        for (int i = 0; i < n0; i++) d += deal[i * n1 + j] * a[i];
        b[j] = d > 0 ? want1[j] / sum / d : 0;
      }
    }
    const double most0 = *std::max_element(a, a + n0), most1 = *std::max_element(b, b + n1);
    for (int i = 0; i < 15; i++) range[0][i] = i < n0 ? float(a[i] / most0) : 0;
    for (int j = 0; j < 15; j++) range[1][j] = j < n1 ? float(b[j] / most1) : 0;
    const auto product = [&](int i, int j) { return (double)deal[i * n1 + j] * range[0][i] * range[1][j]; };
    for (int i = 0; i < n0; i++)
      for (int j = 0; j < n1; j++) sum2 += product(i, j);
    for (int i = 0; i < n0; i++)
      for (int j = 0; j < n1; j++) adjust[i * n1 + j] = product(i, j) > 1e-12 * sum2 ? float(joint[i * n1 + j] / sum * sum2 / product(i, j)) : 1.f;
  }
};

}  // namespace coup
