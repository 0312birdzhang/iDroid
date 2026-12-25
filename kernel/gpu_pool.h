// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <sys/mman.h>
#include <sys/stat.h>

#include <map>
#include <utility>

#include "vm.h"

namespace idroid::gpu {

// Protected by g_lock. PoolTake sends a fresh fd for each block, possibly
// referring to the same DMA-BUF. The live mapping pins its inode after close.
class PoolMappings {
  struct Piece {
    uint64_t base, size, refs;
  };
  using Pieces = std::map<std::pair<dev_t, ino_t>, Piece>;
  Pieces pieces_;
  std::map<uint64_t, Pieces::iterator> blocks_;

 public:
  uint64_t take(int fd, uint64_t block, uint64_t delta, uint64_t length) {
    struct stat st{};
    if (fstat(fd, &st) || st.st_size <= 0 || st.st_size > (1LL << 32) ||
        !length || delta > uint64_t(st.st_size) || length > uint64_t(st.st_size) - delta ||
        blocks_.count(block)) return 0;
    const uint64_t size = st.st_size;
    const auto key = std::make_pair(st.st_dev, st.st_ino);
    auto it = pieces_.find(key);
    if (it == pieces_.end()) {
      // Some DRM exporters ignore nonzero mmap offsets. Map the entire
      // piece once and apply the suballocation offset only to the guest VA.
      const uint64_t base = vm::allocate(size);
      if (!base) return 0;
      if (mmap(reinterpret_cast<void*>(base), size, PROT_READ | PROT_WRITE,
               MAP_SHARED | MAP_FIXED, fd, 0) == MAP_FAILED) {
        vm::release(base, size);
        return 0;
      }
      it = pieces_.emplace(key, Piece{base, size, 0}).first;
    } else if (it->second.size != size) {
      return 0;
    }
    blocks_.emplace(block, it);
    ++it->second.refs;
    return it->second.base + delta;
  }

  bool give(uint64_t block) {
    auto entry = blocks_.find(block);
    if (entry == blocks_.end()) return false;
    auto it = entry->second;
    blocks_.erase(entry);
    if (--it->second.refs == 0) {
      vm::release(it->second.base, it->second.size);
      pieces_.erase(it);
    }
    return true;
  }

  void release_all() {
    for (const auto& [key, piece] : pieces_) vm::release(piece.base, piece.size);
    forget_after_vm_reset();
  }

  void forget_after_vm_reset() {
    blocks_.clear();
    pieces_.clear();
  }
};

}  // namespace idroid::gpu
