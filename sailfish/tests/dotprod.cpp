// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../kernel/dotprod.h"
#include <cassert>

using idroid::isa_compat::dotprod;

int main() {
  __uint128_t regs[32]{};
  const __uint128_t ones = ~__uint128_t{0} / 255;
  const __uint128_t words = ones / 0x01010101;
  regs[1] = ones * 255;
  regs[2] = ones * 2;
  regs[0] = regs[1];
  // UDOT at the two watchOS fault sites, including unsigned wraparound.
  assert(dotprod(0x6e819440, regs) && regs[0] == words * 2039);
  assert(dotprod(0x6e819444, regs) && regs[4] == words * 2040);
  assert(dotprod(0x4e819444, regs) && regs[4] == words * 2032);
  // SDOT v0.2s, v2.8b, v31.4b[3], negative sum and clearing upper lanes.
  regs[31] = __uint128_t{0x80808080} << 96;
  regs[0] = 0;
  assert(dotprod(0x0fbfe840, regs) && regs[0] == 0xfffffc00fffffc00ULL);
  // Vm aliases Vd. All lanes read the original selected word.
  for (unsigned i = 0; i < 4; ++i) {
    regs[1] = __uint128_t{0x01010101} << (32 * i);
    const auto original = regs[1];
    assert(dotprod(0x6f81e041 | ((i & 1) << 21) | ((i & 2) << 10), regs));
    assert(regs[1] == original + 8 * words);
  }
  assert(!dotprod(0x6e819040, regs));
  assert(!dotprod(0x6f81e441, regs));
}
