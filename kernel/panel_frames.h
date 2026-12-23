// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <sys/mman.h>

namespace panel_frames {
constexpr uint32_t magic = 0x48534449; // IDSH, IDNP word 3 and frame notification
constexpr uint32_t capacity = 12 * 1024 * 1024; // includes 1170x2532 BGRA
constexpr uint32_t pending = 4;
struct Slot {
  uint32_t format, width, height, sequence;
  alignas(64) uint8_t pixels[capacity];
};
struct Frames {
  // Initially the producer owns 1, consumer owns 2 and the mailbox owns 0.
  // Exchange transfers exclusive ownership, including when replacing an unread
  // picture. Only the clean -> pending transition needs a socket notification.
  uint32_t mailbox;
  Slot slots[3];
  bool publish(unsigned& back) {
    unsigned old = __atomic_exchange_n(&mailbox, back | pending, __ATOMIC_ACQ_REL);
    back = old & 3;
    return !(old & pending);
  }
  const Slot* take(unsigned& front) {
    unsigned old = __atomic_exchange_n(&mailbox, front, __ATOMIC_ACQ_REL);
    front = old & 3;
    return (old & pending) && front < 3 ? &slots[front] : nullptr;
  }
};
static_assert(__atomic_always_lock_free(4, nullptr), "requires process-shared atomic exchange");
struct Mapping {
  Frames* frames = nullptr;
  bool attach(int fd) {
    void* p = mmap(nullptr, sizeof(Frames), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) return false;
    frames = static_cast<Frames*>(p);
    return true;
  }
  ~Mapping() { if (frames) munmap(frames, sizeof(Frames)); }
};
}
