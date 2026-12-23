// The search: working out how to play one turn.
//
// The whole turn is solved at once, for every hand either player could hold, by counterfactual regret
// minimisation (CFR). In every round each player finds out how much each of their choices would have
// gained against the other's current strategy, and from then on makes the choices they regret not
// having made more often. The average of all these strategies approaches an equilibrium.
//
// What happens after the turn is left to the value network. It says what every hand is worth at each
// ending of the turn, given how likely all the hands are by then. That depends on the strategies, so
// the network is asked again every other round.
//
// In a real game the agent does not know how its opponent plays, so it can't know how likely the
// opponent's hands are. A new plan must not leave them better off than the last plan had allowed, or
// an opponent could have aimed for this position. See keepPromises().
//
// Up to LANES positions are solved side by side, one in each lane of the SIMD registers.
#pragma once
#include <cmath>
#include "network.hpp"

namespace coup {

#ifndef LANES  // GCC splits long vectors badly, Clang doesn't
#if defined(__clang__)
#define LANES 16
#else
#define LANES REGISTER
#endif
#endif
typedef float V __attribute__((vector_size(LANES * 4)));
inline V all(float x) { return x - V{}; }
inline V positive(V a) { return a > 0.f ? a : V{}; }

struct Random {  // splitmix64
  uint64_t state;
  uint64_t bits() {
    uint64_t z = state += 0x9e3779b97f4a7c15;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
  }
  double uniform() { return (bits() >> 11) * 0x1p-53; }
  int below(int n) { return int(uniform() * n); }
  double normal() { return std::sqrt(-2 * std::log(1 - uniform())) * std::cos(6.283185307179586 * uniform()); }
};

// ---------- what is known at the start of a turn ----------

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
};

// ---------- the search ----------

class Search {
 public:
  // Rounds of CFR, and rounds between questions to the network, by number of hidden cards (2 to 4).
  int rounds[5] = {0, 0, 400, 200, 200};
  int askEvery[5] = {0, 0, 1, 2, 2};
  bool promises = true;  // whether to work out what the plan promises each hand (self-play doesn't need it)

  // Of the questions put to the network, keep this many from every search, to be studied in training.
  int samples = 0;
  struct Sample { int lane; Position position; };
  std::vector<Sample> sampled;
  Random random{1};

  // The agent's beliefs allow for a little random play of its own and a lot of its opponent's, so that
  // they stay sensible after moves that nobody was expected to make.
  static constexpr float SLIP = 0.002f, OPPONENT_SLIP = 0.5f;

  explicit Search(const Networks& n) : networks(n) {}

  // Solve positions that share the same turn(), at most LANES of them.
  void solve(const std::vector<const Position*>& positions) {
    lanes = (int)positions.size();
    T = &positions[0]->turn();
    prepare(positions);
    const int hidden = T->cards[0] + T->cards[1], last = rounds[hidden], every = askEvery[hidden];
    questions = last / every + 1;
    asked = 0;
    ask();
    for (int t = 1; t <= last; t++) {
      learn<0>(t);
      learn<1>(t);
      if (t < last && (t == 1 || t % every == 0)) ask();
    }
    ask(true);
  }

  const Turn& turn() const { return *T; }
  int used() const { return lanes; }  // number of positions
  std::vector<V> plan;  // the strategies found: the probability of every option

  // What a hand of player p is worth, on average over the search.
  float value(int lane, int p, int hand) const {
    return against[p][hand][lane] > 1e-25f ? total[p][hand][lane] / (totalWeight * against[p][hand][lane]) : 0.f;
  }
  // How much both players together could still gain by changing their plans for this turn, if the
  // values after the turn are right. Zero in an equilibrium. Call it before follow().
  V gap() {
    V gain{}, sum = all(1e-30f);
    for (int h = 0; h < count[0]; h++) sum += known[0][h] * against[0][h];
    for (int p = 0; p < 2; p++) {
      reachSlots(1 - p, plan.data(), known[1 - p]);
      p == 0 ? bestReply<0>() : bestReply<1>();
      for (int h = 0; h < count[p]; h++) gain += known[p][h] * val[p][h];
    }
    return gain / sum;
  }

  // ---------- moving on to the next turn ----------

  // Suppose both players follow the plan, except that they choose at random with these chances.
  void follow(const V slip[2]) {
    for (int p = 0; p < 2; p++)
      for (const Decision& d : T->decisions[p])
        for (int o = d.first; o < d.last; o++) moves[o] = (1.f - slip[p]) * plan[o] + slip[p] / (float)(d.last - d.first);
    for (int p = 0; p < 2; p++) reachSlots(p, moves.data(), known[p]);
  }
  void follow() {  // as the agent believes
    V slip[2];
    for (int l = 0; l < LANES; l++)
      for (int p = 0; p < 2; p++) slip[p][l] = p == me[l] ? SLIP : OPPONENT_SLIP;
    follow(slip);
  }
  // Suppose they play just as in the last question to the network.
  void followAsked() {
    moves = asking;
    for (int p = 0; p < 2; p++) reachSlots(p, moves.data(), askingStart[p]);
  }
  // Then: the chance that the turn ends this way (not normalised) ...
  V chanceOf(const Ending& e) const {
    const Node& n = T->nodes[e.node];
    V sum{};
    for (int k = n.first[0]; k < n.last[0]; k++) sum += meet<0>(T->slots[0][k]) * reach[0][k];
    return sum;
  }
  // ... and the position at the start of the next turn if it does. `live`: the agent has only its own
  // range to go by and makes promises; otherwise both ranges are taken to be known.
  Position next(int lane, int ending, bool live) const {
    const Ending& e = T->endings[ending];
    const Node& n = T->nodes[e.node];
    Position x;
    int c[2] = {coins[0][lane], coins[1][lane]};
    settle(e.paid, c[0], c[1]);
    for (int p = 0; p < 2; p++) {  // the players change places
      x.cards[p] = n.cards[1 - p];
      x.coins[p] = c[1 - p];
    }
    x.faceUp = n.faceUp;
    x.me = 1 - me[lane];
    const int n0 = hands(x.cards[0]), n1 = hands(x.cards[1]);
    double joint[225] = {};  // chance of every pair of hands
    for (int k = n.first[0]; k < n.last[0]; k++) {
      const Slot& s = T->slots[0][k];
      const double r = reach[0][k][lane];
      if (r <= 0) continue;
      for (int i = s.pair0; i < s.pair1; i++) {
        const Pair& q = T->pairs[0][i];
        const double j = r * q.chance * odds[q.start][lane] * reach[1][q.other][lane];
        double* to = &joint[T->slots[1][q.other].hand * n1];
        if (!e.keep) to[s.hand] += j;
        else
          for (int o = T->decisions[0][s.hand].first; o < T->decisions[0][s.hand].last; o++) to[T->action[o]] += j * moves[o][lane];
      }
    }
    split(joint, x.turn().deal, n0, n1, x);
    if (!live) return x;

    const int o = 1 - me[lane], theirs = 1 - x.me;  // the opponent's number in this turn, and in the next
    const float* mine = x.range[x.me];
    const std::vector<float>& deal = x.turn().deal;
    double chance[15] = {}, sum = 0, all = 0, squares = 0, top = 0;
    for (int i = 0; i < n0; i++)
      for (int j = 0; j < n1; j++) chance[theirs == 0 ? i : j] += deal[i * n1 + j] * x.adjust[i * n1 + j] * mine[theirs == 0 ? j : i];
    for (int h = 0; h < hands(x.cards[theirs]); h++) {
      const size_t k = (size_t)ending * 15 + h;
      x.promise[h] = promiseWeight[o][k][lane] > 1e-20f ? promiseSum[o][k][lane] / promiseWeight[o][k][lane] : worth[o][k][lane];
      const double b = belief[o][k][lane], ratio = chance[h] > 1e-20 ? b / chance[h] : 0;
      all += chance[h];
      sum += b;
      squares += b * ratio;
      top = std::max(top, ratio);
      x.likely[h] = (float)ratio;
    }
    for (float& y : x.likely) y = top > 0 ? float(y / top) : 0;
    x.variety = all > 0 && squares > 0 ? float(sum * sum / (all * squares)) : 0;
    std::fill(x.range[theirs], x.range[theirs] + 15, 1.f);
    x.promised = true;
    return x;
  }

 private:
  static constexpr float DISCOUNT = 1.5f;  // after round t, old regrets shrink by t^1.5 / (t^1.5 + 1)
  static constexpr float RECENCY = 2.f;    // round t counts t^2 times in all averages
  static float weightOf(int t) { return std::pow(t * 0.01f, RECENCY); }

  const Networks& networks;
  const Turn* T = nullptr;
  int lanes = 0, count[2], coins[2][LANES], me[LANES];
  int questions = 0, asked = 0;

  V odds[225];                      // chance of every pair of hands, before the players' ranges
  V known[2][15];                   // the ranges as given
  V start[2][15];                   // the ranges the search currently works with
  V against[2][15];                 // for every hand: total chance of the other player's hands
  std::vector<V> reach[2];          // by slot: the chance that the player's own choices lead there
  std::vector<V> val[2];            // by slot: value, times the chance that everything else leads there
  std::vector<V> gain;              // the same by option
  std::vector<V> now;               // the current strategies
  std::vector<V> regret, latest;    // of every option: sum over the rounds (never negative), and last round's
  std::vector<V> sum;               // of the strategies so far
  std::vector<V> worth[2];          // [ending * 15 + hand]: what the hands are worth after the turn
  std::vector<V> belief[2];         // [ending * 15 + hand]: how likely they are there
  std::vector<V> settled;           // by ending: 1 if the outcome of the game is clear
  std::vector<V> moves;             // the strategies that follow() assumes
  std::vector<V> asking;            // the strategies in the last question to the network
  V askingStart[2][15];
  std::vector<V> promiseSum[2], promiseWeight[2];
  V total[2][15];
  float totalWeight = 0;
  std::vector<V> atDecision;

  void prepare(const std::vector<const Position*>& positions) {
    for (int p = 0; p < 2; p++) count[p] = hands(T->cards[p]);
    for (int l = 0; l < LANES; l++) {
      const Position& x = *positions[std::min(l, lanes - 1)];  // unused lanes repeat the last position
      me[l] = x.me;
      for (int i = 0; i < count[0] * count[1]; i++) odds[i][l] = T->deal[i] * x.adjust[i];
      for (int p = 0; p < 2; p++) {
        coins[p][l] = x.coins[p];
        const float most = std::max(1e-20f, *std::max_element(x.range[p], x.range[p] + count[p]));
        for (int h = 0; h < count[p]; h++) {
          known[p][h][l] = x.range[p][h] / most;
          promise[p][h][l] = x.promise[h];
          likely[p][h][l] = x.likely[h];
        }
        guarded[p][l] = x.promised && p != x.me;
      }
      target[l] = x.variety > 0 ? std::max(0.2f, std::min(0.4f, 0.5f * x.variety)) : 0.25f;
    }
    for (int p = 0; p < 2; p++)
      for (int h = 0; h < count[p]; h++) {
        start[p][h] = known[p][h];
        against[p][h] = total[p][h] = V{};
        for (int g = 0; g < count[1 - p]; g++) against[p][h] += p == 0 ? odds[h * count[1] + g] * known[1][g] : odds[g * count[1] + h] * known[0][g];
      }
    totalWeight = 0;
    preparePromises();

    const size_t options = T->action.size(), ends = T->endings.size() * 15;
    for (auto* x : {&regret, &latest, &sum, &gain, &moves, &now, &plan}) x->assign(options, V{});
    for (int p = 0; p < 2; p++) {
      for (const Decision& d : T->decisions[p])
        for (int o = d.first; o < d.last; o++) now[o] = all(1.f / (d.last - d.first));
      reach[p].assign(T->slots[p].size(), V{});
      val[p].assign(T->slots[p].size(), V{});
      belief[p].assign(ends, V{});
      worth[p].assign(ends, V{});
      if (promises) promiseSum[p].assign(ends, V{}), promiseWeight[p].assign(ends, V{});
    }
    atDecision.assign(T->decisions[0].size(), V{});

    // endings where the game is over, or where the next player wins at once
    settled.assign(T->endings.size(), V{});
    for (size_t e = 0; e < T->endings.size(); e++)
      for (int l = 0; l < LANES; l++) {
        int c[2] = {coins[0][l], coins[1][l]}, winner = T->endings[e].winner;
        settle(T->endings[e].paid, c[0], c[1]);
        if (winner < 0 && winsAtOnce(c[1], T->nodes[T->endings[e].node].cards[0])) winner = 1;
        if (winner < 0) continue;
        settled[e][l] = 1;
        for (int p = 0; p < 2; p++)
          for (int h = 0; h < 15; h++) worth[p][e * 15 + h][l] = p == winner ? 1.f : -1.f;
      }
  }

  // ---------- one round of CFR ----------

  // How likely player p's own choices are to lead to every slot.
  void reachSlots(int p, const V* strategy, const V* from) {
    V* r = reach[p].data();
    for (int h = 0; h < count[p]; h++) r[h] = from[h];
    for (size_t k = count[p]; k < T->slots[p].size(); k++) {
      const Slot& s = T->slots[p][k];
      r[k] = s.option < 0 ? r[s.parent] : r[s.parent] * strategy[s.option];
    }
  }
  // For a slot of player p at an ending: the chance that the deal, the draws and the other player lead there.
  template <int p>
  V meet(const Slot& s) const {
    const Pair* q = T->pairs[p].data();
    const V* r = reach[1 - p].data();
    V a{}, b{}, c{}, d{};  // four sums, so that no addition has to wait for the one before
    int i = s.pair0;
    for (; i + 4 <= s.pair1; i += 4) {
      a += q[i].chance * odds[q[i].start] * r[q[i].other];
      b += q[i + 1].chance * odds[q[i + 1].start] * r[q[i + 1].other];
      c += q[i + 2].chance * odds[q[i + 2].start] * r[q[i + 2].other];
      d += q[i + 3].chance * odds[q[i + 3].start] * r[q[i + 3].other];
    }
    for (; i < s.pair1; i++) a += q[i].chance * odds[q[i].start] * r[q[i].other];
    return (a + b) + (c + d);
  }
  // The value of every slot of player p at the endings of the turn. In an exchange player 0 chooses
  // cards by the current strategy, or as well as possible if `best`. `weight` is for the promises.
  template <int p, bool best>
  void valueEndings(float weight) {
    V* v = val[p].data();
    std::fill(val[p].begin(), val[p].end(), V{});
    std::fill(gain.begin(), gain.end(), V{});
    const auto note = [&](size_t at, V value, V chance) {
      if (!promises || best) return;
      promiseSum[p][at] += weight * value;
      promiseWeight[p][at] += weight * chance;
    };
    for (size_t e = 0; e < T->endings.size(); e++) {
      const Node& n = T->nodes[T->endings[e].node];
      const V* w = &worth[p][e * 15];
      if (p == 1 || !T->endings[e].keep) {
        for (int k = n.first[p]; k < n.last[p]; k++) {
          const Slot& s = T->slots[p][k];
          const V chance = meet<p>(s);
          v[k] = chance * w[s.hand];
          note(e * 15 + s.hand, v[k], chance);
        }
        continue;
      }
      const int d0 = T->slots[0][n.first[0]].hand, d1 = d0 + T->endings[e].decisions;
      for (int d = d0; d < d1; d++) {
        const Decision& c = T->decisions[0][d];
        V y = best ? w[T->action[c.first]] : V{};
        for (int o = c.first; o < c.last; o++) {
          const V z = w[T->action[o]];
          if (best) y = z > y ? z : y;
          else y += now[o] * z;
        }
        atDecision[d] = y;
      }
      V chance[70] = {};
      for (int k = n.first[0]; k < n.last[0]; k++) {
        const Slot& s = T->slots[0][k];
        const V z = meet<0>(s);
        chance[s.hand - d0] += z;
        v[k] = z * atDecision[s.hand];
      }
      for (int d = d0; d < d1; d++)
        for (int o = T->decisions[0][d].first; o < T->decisions[0][d].last; o++) {
          gain[o] = chance[d - d0] * w[T->action[o]];
          note(e * 15 + T->action[o], gain[o], chance[d - d0]);
        }
    }
  }

  // Player p learns from playing against the other player's current strategy.
  template <int p>
  void learn(int t) {
    constexpr int other = 1 - p;
    const float weight = weightOf(t), d = std::pow((float)t, DISCOUNT);
    const V fade = all(d / (d + 1));
    reachSlots(other, now.data(), start[other]);
    addToAverage(other, weight);
    valueEndings<p, false>(weight);

    // from the endings back to the start: update the regrets, and pass the values on
    if (p == 0)
      for (const Ending& e : T->endings)
        if (e.keep)
          for (int i = 0, k = T->slots[0][T->nodes[e.node].first[0]].hand; i < e.decisions; i++) update(T->decisions[0][k + i], fade);
    V* v = val[p].data();
    for (int k = (int)T->slots[p].size(); k-- > 0;) {
      const Slot& s = T->slots[p][k];
      if (s.decision >= 0) v[k] = update(T->decisions[p][s.decision], fade);
      if (k >= count[p]) (s.option >= 0 ? gain[s.option] : v[s.parent]) += v[k];
    }
    for (int h = 0; h < count[p]; h++) total[p][h] += weight * v[h];
    if (p == 0) totalWeight += weight;

    // the next strategy: options in proportion to their regret, as if the latest regrets came once more
    for (const Decision& c : T->decisions[p]) {
      V z{};
      for (int o = c.first; o < c.last; o++) z += now[o] = positive(regret[o] + latest[o]);
      normalise(c, now.data(), z, all(3e-8f));
    }
    keepPromises(p, t, fade);
  }
  V update(const Decision& d, V fade) {
    V value{};
    for (int o = d.first; o < d.last; o++) value += now[o] * gain[o];
    for (int o = d.first; o < d.last; o++) {
      latest[o] = gain[o] - value;
      regret[o] = positive(regret[o] * fade + latest[o]);
    }
    return value;
  }
  // Divide by the sum z, or choose evenly where there is nothing to divide.
  static void normalise(const Decision& d, V* x, V z, V tiny) {
    const V even = all(1.f / (d.last - d.first)), by = 1.f / (z + 1e-30f);
    const auto some = z > tiny;
    for (int o = d.first; o < d.last; o++) {
      const V y = x[o] * by;
      x[o] = some ? y : even;
    }
  }
  // Every decision counts by how likely the player is to get there (after reachSlots).
  void addToAverage(int p, float weight) {
    const V least = all(weight * 1e-7f);
    const auto add = [&](const Decision& d, V w) {
      for (int o = d.first; o < d.last; o++) sum[o] += w * now[o];
    };
    for (size_t k = 0; k < T->slots[p].size(); k++)
      if (T->slots[p][k].decision >= 0) add(T->decisions[p][T->slots[p][k].decision], weight * reach[p][k] + least);
    if (p == 1) return;
    for (const Ending& e : T->endings) {
      if (!e.keep) continue;
      const Node& n = T->nodes[e.node];
      const int d0 = T->slots[0][n.first[0]].hand;
      for (int i = 0; i < e.decisions; i++) atDecision[d0 + i] = least;
      for (int k = n.first[0]; k < n.last[0]; k++) atDecision[T->slots[0][k].hand] += weight * T->slots[0][k].weight * reach[0][k];
      for (int i = 0; i < e.decisions; i++) add(T->decisions[0][d0 + i], atDecision[d0 + i]);
    }
  }
  void average() {
    plan = sum;
    for (const auto& decisions : T->decisions)
      for (const Decision& d : decisions) {
        V z{};
        for (int o = d.first; o < d.last; o++) z += sum[o];
        normalise(d, plan.data(), z, all(1e-25f));
      }
  }
  // The best reply of player p to the other player's reaches.
  template <int p>
  void bestReply() {
    valueEndings<p, true>(0);
    V* v = val[p].data();
    for (int k = (int)T->slots[p].size(); k-- > 0;) {
      const Slot& s = T->slots[p][k];
      if (s.decision >= 0) {
        const Decision& d = T->decisions[p][s.decision];
        v[k] = gain[d.first];
        for (int o = d.first + 1; o < d.last; o++) v[k] = gain[o] > v[k] ? gain[o] : v[k];
      }
      if (k >= count[p]) (s.option >= 0 ? gain[s.option] : v[s.parent]) += v[k];
    }
  }

  // ---------- keeping promises ----------
  //
  // Each of the opponent's hands may either play this turn or collect what the last plan had promised
  // it, and learns by regret which is better. So the plan is made against those hands that would
  // profit from it, and has to leave them no better off. (This is the "gadget game" of CFR-D and
  // DeepStack.) Two things are different here, because the promises come from a network and are not
  // quite right:
  //   * All promises are shifted by one common amount, found along the way, such that a certain
  //     share of the hands (20% to 40%) prefers to play.
  //   * The plan is made half against those hands, and half against the hands that are likely.

  static constexpr float TRUST = 0.5f, STEP = 0.1f;
  V guarded[2];                       // 1 where this player is the opponent and has been promised something
  V promise[2][15], likely[2][15];
  V playing[2][15];                   // how much of every hand plays, currently
  V playingSum[2][15];
  V regretPlaying[2][15], regretLeaving[2][15];
  float playingWeight[2];
  V shift, target, trust;

  void preparePromises() {
    shift = trust = V{};
    for (int p = 0; p < 2; p++) {
      playingWeight[p] = 0;
      V a{}, b = all(1e-30f);
      for (int h = 0; h < count[p]; h++) {
        playing[p][h] = all(1);
        playingSum[p][h] = regretPlaying[p][h] = regretLeaving[p][h] = V{};
        a += against[p][h];
        b += against[p][h] * likely[p][h];
      }
      for (int h = 0; h < count[p]; h++) likely[p][h] *= target * a / b;  // the same share of all hands
      trust = guarded[p] > 0.f ? (b > 1e-20f ? all(TRUST) : V{}) : trust;
    }
  }
  bool anyGuarded(int p) const {
    for (int l = 0; l < LANES; l++)
      if (guarded[p][l] > 0) return true;
    return false;
  }
  void keepPromises(int p, int t, V fade) {
    if (!anyGuarded(p)) return;
    V share{}, whole = all(1e-30f);
    for (int h = 0; h < count[p]; h++) {
      const V f = playing[p][h];
      const V play = val[p][h] / (against[p][h] + 1e-30f), leave = promise[p][h] + shift, value = f * play + (1.f - f) * leave;
      const auto on = (guarded[p] > 0.f) & (against[p][h] > 1e-15f);
      const V a = positive(regretPlaying[p][h] * fade + play - value), b = positive(regretLeaving[p][h] * fade + leave - value);
      regretPlaying[p][h] = on ? a : regretPlaying[p][h];
      regretLeaving[p][h] = on ? b : regretLeaving[p][h];
      const V g = a / (a + b + 1e-30f), g1 = a + b > 1e-12f ? g : all(1);
      playing[p][h] = on ? g1 : f;
      playingSum[p][h] += weightOf(t) * playing[p][h];
      share += against[p][h] * playing[p][h];
      whole += against[p][h];
      const V mixed = (1.f - trust) * playing[p][h] + trust * likely[p][h];
      start[p][h] = guarded[p] > 0.f ? mixed : known[p][h];
    }
    playingWeight[p] += weightOf(t);
    const V moved = shift + STEP / std::sqrt((float)t) * (share / whole - target);
    shift = guarded[p] > 0.f ? moved : shift;
  }

  // ---------- asking the network ----------

  // What are all hands worth after the turn, if both players follow their average strategies so far?
  void ask(bool last = false) {
    average();
    asking.resize(plan.size());
    for (const auto& decisions : T->decisions)
      for (const Decision& d : decisions)
        for (int o = d.first; o < d.last; o++) asking[o] = (1.f - SLIP) * plan[o] + SLIP / (d.last - d.first);
    for (int p = 0; p < 2; p++) {
      const bool mix = playingWeight[p] > 0;
      for (int h = 0; h < count[p]; h++) {
        askingStart[p][h] = known[p][h];
        if (mix) {
          const V mixed = (1.f - trust) * playingSum[p][h] / playingWeight[p] + trust * likely[p][h];
          askingStart[p][h] = guarded[p] > 0.f ? mixed : known[p][h];
        }
        askingStart[p][h] += 1e-6f;
      }
      reachSlots(p, asking.data(), askingStart[p]);
    }
    std::vector<V>& mass = endingMass;
    mass.assign(T->endings.size(), V{});
    for (size_t e = 0; e < T->endings.size(); e++)
      if (T->endings[e].winner < 0) mass[e] = believe(e);
    if (samples > 0 && !last) keepSamples();
    asked++;

    for (int a = 1; a <= 2; a++)
      for (int b = 1; b <= 2; b++) consult(a, b);

    // what one player expects to win, the other must expect to lose
    for (size_t e = 0; e < T->endings.size(); e++) {
      V z{};
      for (int p = 0; p < 2; p++)
        for (int h = 0; h < 15; h++) z += worth[p][e * 15 + h] * belief[p][e * 15 + h];
      z *= 0.5f * (1.f - settled[e]);
      for (int p = 0; p < 2; p++)
        for (int h = 0; h < 15; h++) worth[p][e * 15 + h] -= z;
    }
  }
  std::vector<V> endingMass;
  // How likely the hands are at an ending. Returns the chance of the ending itself.
  V believe(size_t e) {
    const V eps = all(1e-7f);
    const Node& n = T->nodes[T->endings[e].node];
    V *b0 = &belief[0][e * 15], *b1 = &belief[1][e * 15], mass{};
    for (int h = 0; h < 15; h++) b0[h] = b1[h] = V{};
    for (int k = n.first[0]; k < n.last[0]; k++) {
      const Slot& s = T->slots[0][k];
      const V r = reach[0][k] + eps;
      V z{};
      for (int i = s.pair0; i < s.pair1; i++) {
        const Pair& q = T->pairs[0][i];
        const V j = q.chance * odds[q.start] * r * (reach[1][q.other] + eps);
        z += j;
        b1[T->slots[1][q.other].hand] += j;
      }
      mass += z;
      if (!T->endings[e].keep) b0[s.hand] += z;
      else
        for (int o = T->decisions[0][s.hand].first; o < T->decisions[0][s.hand].last; o++) b0[T->action[o]] += z * asking[o];
    }
    const V by = 1.f / (mass + 1e-30f);
    for (int h = 0; h < 15; h++) {
      b0[h] *= by;
      b1[h] *= by;
    }
    return mass;
  }
  // The endings after which the player to act has a cards and the other b.
  void consult(int a, int b) {
    if (!networks.exists(a, b)) return;
    const int na = hands(a), nb = hands(b), n = na + nb;
    static thread_local std::vector<std::pair<int, int>> who;
    static thread_local std::vector<float> x, y;
    static thread_local std::vector<int> state;
    who.clear();
    state.clear();
    for (size_t e = 0; e < T->endings.size(); e++) {
      const Node& at = T->nodes[T->endings[e].node];
      if (T->endings[e].winner >= 0 || at.cards[1] != a || at.cards[0] != b) continue;
      for (int l = 0; l < lanes; l++) {
        if (settled[e][l] > 0) continue;
        int c[2] = {coins[0][l], coins[1][l]};
        settle(T->endings[e].paid, c[0], c[1]);
        who.push_back({(int)e, l});
        state.push_back(publicState(at.faceUp, c[1], c[0]));
      }
    }
    if (who.empty()) return;
    x.resize(who.size() * n);
    y.resize(who.size() * n);
    for (size_t i = 0; i < who.size(); i++)
      for (int h = 0; h < n; h++) x[i * n + h] = belief[h < na][who[i].first * 15 + (h < na ? h : h - na)][who[i].second];
    networks.evaluate(a, b, x.data(), state.data(), (int)who.size(), y.data());
    for (size_t i = 0; i < who.size(); i++)
      for (int h = 0; h < n; h++) worth[h < na][who[i].first * 15 + (h < na ? h : h - na)][who[i].second] = std::max(-1.f, std::min(1.f, y[i * n + h]));
  }

  // Put some of the questions aside, later ones more often. They are the positions in which the
  // network's answers matter, including endings that never come to pass.
  void keepSamples() {
    bool following = false;
    for (int l = 0; l < lanes; l++)
      for (int s = 0; s < samples; s++) {
        if (random.uniform() * questions * questions > 2 * (asked + 1)) continue;
        double z = 0;
        const auto weight = [&](size_t e) { return settled[e][l] > 0 ? 0. : std::cbrt((double)endingMass[e][l]); };
        for (size_t e = 0; e < T->endings.size(); e++) z += weight(e);
        double u = random.uniform() * z;
        size_t e = 0;
        while (e + 1 < T->endings.size() && (u -= weight(e)) > 0) e++;
        if (weight(e) <= 0) continue;
        if (!following) moves = asking;
        following = true;
        sampled.push_back({l, next(l, (int)e, false)});
      }
  }

  // Write the chances of all pairs of hands as deal x range x range x adjustment, with ranges that give
  // every single hand its right chance.
  static void split(const double* joint, const std::vector<float>& deal, int n0, int n1, Position& x) {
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
    for (int i = 0; i < 15; i++) x.range[0][i] = i < n0 ? float(a[i] / most0) : 0;
    for (int j = 0; j < 15; j++) x.range[1][j] = j < n1 ? float(b[j] / most1) : 0;
    const auto product = [&](int i, int j) { return (double)deal[i * n1 + j] * x.range[0][i] * x.range[1][j]; };
    for (int i = 0; i < n0; i++)
      for (int j = 0; j < n1; j++) sum2 += product(i, j);
    for (int i = 0; i < n0; i++)
      for (int j = 0; j < n1; j++) x.adjust[i * n1 + j] = product(i, j) > 1e-12 * sum2 ? float(joint[i * n1 + j] / sum * sum2 / product(i, j)) : 1.f;
  }
};

}  // namespace coup
