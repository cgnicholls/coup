// Optional: the matrix product of network.hpp with Intel's matrix instructions (AMX), which server
// processors have had since 2023. Self-play runs several times faster with it. Weights and inputs are
// rounded to 16-bit floats, which makes no difference to the strategy.
#pragma once
#include <immintrin.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace coup::amx {

inline bool available() {  // Linux hands out the tile registers on request
  static const bool yes = syscall(SYS_arch_prctl, 0x1023, 18) == 0;
  return yes;
}

// A tile of weights holds 32 inputs by 16 outputs, with pairs of inputs side by side.
inline void pack(Matrix& m) {
  const int tiles = (m.in + 31) / 32;
  m.packed.assign((size_t)m.strips * tiles * 16, {});
  for (int i = 0; i < m.in; i++)
    for (int o = 0; o < m.out; o++) {
      const __m128bh h = _mm_cvtneps_pbh(_mm_set_ss(m.at(i, o)));
      std::memcpy(&m.packed[((size_t)(o / 16) * tiles + i / 32) * 16 + i % 32 / 2].x[o % 16 * 2 + i % 2], &h, 2);
    }
}

// y needs room for a multiple of 16 rows.
inline void multiply(const Matrix& m, const float* x, int rows, float* y) {
  static thread_local bool configured = false;
  if (!configured) {  // eight tiles of 16 rows of 64 bytes
    alignas(64) struct { uint8_t palette = 1, start = 0, unused[14] = {}; uint16_t bytes[16] = {}; uint8_t rows[16] = {}; } c;
    for (int i = 0; i < 8; i++) c.bytes[i] = 64, c.rows[i] = 16;
    _tile_loadconfig(&c);
    configured = true;
  }
  const int tiles = (m.in + 31) / 32, padded = (rows + 15) / 16 * 16, out = m.strips * 16;
  static thread_local std::vector<Line<uint16_t>> a;  // the inputs: [row][tile]
  a.resize((size_t)padded * tiles);
  std::fill(a.begin() + (size_t)rows * tiles, a.end(), Line<uint16_t>{});
  const auto part = [](int left) { return (__mmask16)(left >= 16 ? 0xffff : left <= 0 ? 0 : (1 << left) - 1); };
  for (int r = 0; r < rows; r++)
    for (int i = 0; i < m.in; i += 32) {
      const float* q = x + (size_t)r * m.in + i;
      const __m512 low = _mm512_maskz_loadu_ps(part(m.in - i), q), high = _mm512_maskz_loadu_ps(part(m.in - i - 16), q + 16);
      _mm512_store_si512(&a[(size_t)r * tiles + i / 32], (__m512i)_mm512_cvtne2ps_pbh(high, low));
    }
  // up to 32 rows by 32 outputs at a time, in tiles 0 to 3
  for (int r = 0; r < padded; r += 32)
    for (int s = 0; s < m.strips; s += 2) {
      const bool two = r + 16 < padded, more = s + 1 < m.strips;
      _tile_zero(0);
      _tile_zero(1);
      _tile_zero(2);
      _tile_zero(3);
      for (int k = 0; k < tiles; k++) {
        _tile_loadd(4, &a[(size_t)r * tiles + k], tiles * 64);
        _tile_loadd(6, &m.packed[((size_t)s * tiles + k) * 16], 64);
        _tile_dpbf16ps(0, 4, 6);
        if (more) {
          _tile_loadd(7, &m.packed[((size_t)(s + 1) * tiles + k) * 16], 64);
          _tile_dpbf16ps(1, 4, 7);
        }
        if (two) {
          _tile_loadd(5, &a[(size_t)(r + 16) * tiles + k], tiles * 64);
          _tile_dpbf16ps(2, 5, 6);
          if (more) _tile_dpbf16ps(3, 5, 7);
        }
      }
      float* to = y + (size_t)r * out + s * 16;
      _tile_stored(0, to, out * 4);
      if (more) _tile_stored(1, to + 16, out * 4);
      if (two) _tile_stored(2, to + 16 * out, out * 4);
      if (two && more) _tile_stored(3, to + 16 * out + 16, out * 4);
    }
}

}  // namespace coup::amx
