// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

namespace idroid::gpulink {

// A reply carries at most one descriptor. Close every installed descriptor on a
// malformed or truncated reply, including ones received before MSG_CTRUNC.
inline bool reply_fd(msghdr& message, int& result) {
  result = -1;
  bool valid = !(message.msg_flags & (MSG_TRUNC | MSG_CTRUNC));
  for (cmsghdr* item = CMSG_FIRSTHDR(&message); item;
       item = CMSG_NXTHDR(&message, item)) {
    if (item->cmsg_level != SOL_SOCKET || item->cmsg_type != SCM_RIGHTS) continue;
    if (item->cmsg_len < CMSG_LEN(0)) {
      valid = false;
      continue;
    }
    const size_t bytes = item->cmsg_len - CMSG_LEN(0);
    if (bytes % sizeof(int)) valid = false;
    for (size_t offset = 0; offset + sizeof(int) <= bytes; offset += sizeof(int)) {
      int fd;
      std::memcpy(&fd, CMSG_DATA(item) + offset, sizeof fd);
      if (result < 0) result = fd;
      else {
        ::close(fd);
        valid = false;
      }
    }
  }
  if (!valid && result >= 0) {
    ::close(result);
    result = -1;
  }
  return valid;
}

}  // namespace idroid::gpulink
