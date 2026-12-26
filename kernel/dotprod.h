// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstring>

namespace idroid::isa_compat {

// Advanced SIMD SDOT/UDOT, vector and by-element forms. H:L selects
// a group of four bytes in Vm, even when the destination is only 64 bits.
inline bool dotprod(uint32_t insn, __uint128_t* regs) {
  const bool indexed = (insn & 0x9fc0f400u) == 0x0f80e000u;
  if (!indexed && (insn & 0x9fe0fc00u) != 0x0e809400u) return false;
  const unsigned rd = insn & 31;
  const unsigned lanes = (insn >> 30) & 1 ? 4 : 2;
  const unsigned index = ((insn >> 10) & 2) | ((insn >> 21) & 1);
  const bool u = insn & (1u << 29);
  auto byte = [u](uint8_t x) -> int { return u ? x : static_cast<int8_t>(x); };
  uint8_t n[16], m[16];
  uint32_t d[4]{};
  memcpy(n, &regs[(insn >> 5) & 31], sizeof n);
  memcpy(m, &regs[(insn >> 16) & 31], sizeof m);
  memcpy(d, &regs[rd], lanes * sizeof(*d));
  for (unsigned i = 0; i < lanes; ++i) {
    const unsigned base = 4 * (indexed ? index : i);
    for (unsigned j = 0; j < 4; ++j)
      d[i] += byte(n[4 * i + j]) * byte(m[base + j]);
  }
  memcpy(&regs[rd], d, sizeof d);
  return true;
}

}  // namespace idroid::isa_compat
