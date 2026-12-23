// Prints what the network says about the positions in a file of lessons, for tests/network.py.
#include "../src/network.hpp"
using namespace coup;

int main(int argc, char** argv) {
  Networks networks;
  FILE* f = argc > 2 ? std::fopen(argv[2], "rb") : nullptr;
  if (!f || !networks.load(argv[1])) return 1;
  struct { uint8_t cards[2], faceUp, coins[2], unused[3]; float chance[2][15], value[2][15]; } s;
  while (std::fread(&s, sizeof s, 1, f) == 1) {
    float x[30], y[30];
    const int n0 = hands(s.cards[0]), n = n0 + hands(s.cards[1]), state = publicState(s.faceUp, s.coins[0], s.coins[1]);
    for (int h = 0; h < n; h++) x[h] = h < n0 ? s.chance[0][h] : s.chance[1][h - n0];
    networks.evaluate(s.cards[0], s.cards[1], x, &state, 1, y);
    for (int h = 0; h < n; h++) std::printf("%.6f ", y[h]);
    std::printf("\n");
  }
}
