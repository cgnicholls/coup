// The value network: what is every hand worth at the start of a turn, given the public facts and how
// likely each hand is? The answer is between -1 (sure to lose) and +1 (sure to win).
//
// Every public state (coins and face-up cards) has a learned vector of its own. The first layer adds a
// weighted sum of the hand probabilities to it; after that comes an ordinary network with ReLUs. There
// is a separate network for each number of cards left. A strategy file can hold several complete sets,
// trained apart from each other, whose answers are averaged.
//
// train.py writes these files. Every row of weights is stored as a scale and whole numbers: 16 bits each,
// or 8 for the vectors of the public states, which make up most of the file.
#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include "turn.hpp"

namespace coup {

// Vector types of GCC and Clang, as wide as the registers of the processor.
#if defined(__AVX512F__)
constexpr int REGISTER = 16;
#elif defined(__AVX__)
constexpr int REGISTER = 8;
#else
constexpr int REGISTER = 4;
#endif
typedef float Register __attribute__((vector_size(REGISTER * 4)));
// A line of the processor's cache. Memory that starts on a line is faster to load.
template <class T>
struct alignas(64) Line { T x[64 / sizeof(T)]; };

inline int publicState(int faceUp, int coins0, int coins1) { return (faceUp * COINS + coins0) * COINS + coins1; }

// The weights of one layer, for the product y = x w with many rows x at a time. They are kept in strips
// of 16 outputs, so that the inner loop is nothing but multiply-adds on whole registers.
struct Matrix {
  static constexpr int STRIP = 16, PARTS = STRIP / REGISTER, ROWS = 4;
  int in = 0, out = 0, strips = 0;
  std::vector<Register> w;  // [strip][input][part]
#ifdef __AMX_BF16__
  std::vector<Line<uint16_t>> packed;  // see amx.hpp
#endif

  Matrix(int in, int out) : in(in), out(out), strips((out + STRIP - 1) / STRIP), w((size_t)strips * in * PARTS) {}
  float& at(int i, int o) { return reinterpret_cast<float*>(w.data())[((size_t)(o / STRIP) * in + i) * STRIP + o % STRIP]; }

  void multiply(const float* x, int rows, float* y) const {  // x: [rows][in], y: [rows][strips * 16]
    for (int r = 0; r < rows; r += ROWS) {
      const float* q[ROWS];
      for (int k = 0; k < ROWS; k++) q[k] = x + (size_t)std::min(r + k, rows - 1) * in;
      for (int s = 0; s < strips; s++) {
        const Register* v = &w[(size_t)s * in * PARTS];
        Register sum[ROWS][PARTS] = {};
        for (int i = 0; i < in; i++, v += PARTS)
          for (int k = 0; k < ROWS; k++)
            for (int j = 0; j < PARTS; j++) sum[k][j] += q[k][i] * v[j];
        for (int k = 0; k < ROWS && r + k < rows; k++) std::memcpy(y + ((size_t)(r + k) * strips + s) * STRIP, sum[k], sizeof sum[k]);
      }
    }
  }
};

}  // namespace coup

#ifdef __AMX_BF16__
#include "amx.hpp"
#endif

namespace coup {

class Network {
  struct Layer {
    Matrix weights;
    std::vector<float> offsets;
  };
  int inputs = 0, width = 0;
  std::vector<float> states;  // [public state][width]
  std::vector<Layer> layers;

 public:
  bool exists() const { return !layers.empty(); }

  // Read from a strategy file in memory, moving p along. Returns false if the file is broken.
  bool read(const uint8_t*& p, const uint8_t* end, int hands, int publicStates) {
    const auto take = [&](void* to, size_t n) {
      if ((size_t)(end - p) < n) return false;
      std::memcpy(to, p, n);
      p += n;
      return true;
    };
    int32_t shape[2];  // width, number of hidden layers
    if (!take(shape, 8) || shape[0] < 16 || shape[0] > 4096 || shape[0] % 16 || shape[1] < 1 || shape[1] > 16) return false;
    inputs = hands;
    width = shape[0];
    const auto takeRow = [&](auto type, int n, auto set) {
      float scale;
      std::vector<decltype(type)> row(n);
      if (!take(&scale, 4) || !take(row.data(), n * sizeof type)) return false;
      for (int k = 0; k < n; k++) set(k, scale * row[k]);
      return true;
    };
    states.resize((size_t)publicStates * width);
    for (int s = 0; s < publicStates; s++)
      if (!takeRow(int8_t(), width, [&](int k, float x) { states[(size_t)s * width + k] = x; })) return false;
    layers.clear();
    for (int l = 0; l <= shape[1]; l++) {
      Matrix m(l == 0 ? inputs : width, l == shape[1] ? inputs : width);
      for (int i = 0; i < m.in; i++)
        if (!takeRow(int16_t(), m.out, [&](int k, float x) { m.at(i, k) = x; })) return false;
      std::vector<float> b(m.out);
      if (!take(b.data(), b.size() * 4)) return false;
#ifdef __AMX_BF16__
      amx::pack(m);
#endif
      layers.push_back({std::move(m), std::move(b)});
    }
    return true;
  }

  // x: [rows][hands], the probabilities of both players' hands, player 0's first; state: the public
  // state of every row; y: [rows][hands], the values of the same hands.
  void evaluate(const float* x, const int* state, int rows, float* y) const {
    constexpr int CHUNK = 128;
    static thread_local std::vector<Line<float>> memory[2];
    for (auto& m : memory) m.resize((size_t)CHUNK * (width / 16 + 1));
    float *a = memory[0][0].x, *b = memory[1][0].x;
    for (int start = 0; start < rows; start += CHUNK) {
      const int n = std::min(CHUNK, rows - start);
      const float* from = x + (size_t)start * inputs;
      for (size_t l = 0; l < layers.size(); l++) {
        const Matrix& m = layers[l].weights;
        const float* __restrict add = layers[l].offsets.data();
#ifdef __AMX_BF16__
        if (amx::available()) amx::multiply(m, from, n, b);
        else
#endif
          m.multiply(from, n, b);
        for (int r = 0; r < n; r++) {
          float* __restrict o = &b[(size_t)r * m.strips * Matrix::STRIP];
          if (l + 1 == layers.size()) {
            for (int k = 0; k < inputs; k++) y[(size_t)(start + r) * inputs + k] = o[k] + add[k];
            continue;
          }
          if (l == 0) {
            const float* __restrict s = &states[(size_t)state[start + r] * width];
            for (int k = 0; k < width; k++) o[k] += s[k];
          }
          for (int k = 0; k < width; k++) o[k] = o[k] + add[k] > 0 ? o[k] + add[k] : 0;
        }
        std::swap(a, b);
        from = a;
      }
    }
  }
};

class Networks {
  std::vector<std::array<Network, 4>> sets;

 public:
  // Without this network the search takes every hand to be worth 0, an even chance.
  bool exists(int cards0, int cards1) const { return !sets.empty() && sets[0][cards0 * 2 + cards1 - 3].exists(); }

  void evaluate(int cards0, int cards1, const float* x, const int* state, int rows, float* y) const {
    const int n = hands(cards0) + hands(cards1);
    static thread_local std::vector<float> one;
    one.resize((size_t)rows * n);
    std::fill(y, y + one.size(), 0.f);
    for (const auto& set : sets) {
      set[cards0 * 2 + cards1 - 3].evaluate(x, state, rows, one.data());
      for (size_t i = 0; i < one.size(); i++) y[i] += one[i] / sets.size();
    }
    for (int r = 0; r < rows; r++, x += n, y += n) {  // what one player expects to win, the other must expect to lose
      float balance = 0;
      for (int h = 0; h < n; h++) balance += x[h] * y[h] / 2;
      for (int h = 0; h < n; h++) y[h] = std::max(-1.f, std::min(1.f, y[h] - balance));
    }
  }

  bool read(const uint8_t* p, size_t n) {
    const uint8_t* end = p + n;
    int32_t head[2];  // "COUP", number of sets
    if (n < 8) return false;
    std::memcpy(head, p, 8);
    if (std::memcmp(head, "COUP", 4) || head[1] < 0 || head[1] > 64) return false;
    p += 8;
    sets.assign(head[1], {});
    for (auto& set : sets)
      for (int a = 1; a <= 2; a++)
        for (int b = 1; b <= 2; b++) {
          if (p >= end) return false;
          if (*p++ && !set[a * 2 + b - 3].read(p, end, hands(a) + hands(b), (int)cardSets(4 - a - b).size() * COINS * COINS)) return false;
        }
    return p == end;
  }
  bool load(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> all;
    uint8_t part[65536];
    for (size_t k; (k = std::fread(part, 1, sizeof part, f)) > 0;) all.insert(all.end(), part, part + k);
    std::fclose(f);
    return read(all.data(), all.size());
  }
};

}  // namespace coup
