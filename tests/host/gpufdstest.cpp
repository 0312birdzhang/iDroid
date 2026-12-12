// SPDX-License-Identifier: GPL-3.0-or-later
// Linux/Android host: c++ -std=c++17 tests/host/gpufdstest.cpp -o gpufdstest
#include "../../kernel/gpu_fds.h"
#include <cassert>
#include <dirent.h>
#include <fcntl.h>
#include <cstdio>

static int descriptors() {
  DIR* directory = opendir("/proc/self/fd");
  assert(directory);
  int count = 0;
  while (readdir(directory)) ++count;
  closedir(directory);
  return count;
}

static void check(int count, size_t capacity, bool accepted, bool truncate_data = false) {
  int sockets[2];
  assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0);
  int source = open("/dev/null", O_RDONLY | O_CLOEXEC);
  assert(source >= 0);
  const int before = descriptors();
  char data[2] = {};
  iovec payload{data, sizeof data};
  alignas(cmsghdr) char control[CMSG_SPACE(4 * sizeof(int))] = {};
  msghdr sent{};
  sent.msg_iov = &payload;
  sent.msg_iovlen = 1;
  if (count) {
    sent.msg_control = control;
    sent.msg_controllen = CMSG_SPACE(count * sizeof(int));
    cmsghdr* item = CMSG_FIRSTHDR(&sent);
    item->cmsg_level = SOL_SOCKET;
    item->cmsg_type = SCM_RIGHTS;
    item->cmsg_len = CMSG_LEN(count * sizeof(int));
    for (int i = 0; i < count; ++i)
      std::memcpy(CMSG_DATA(item) + i * sizeof(int), &source, sizeof source);
  }
  assert(sendmsg(sockets[0], &sent, 0) == sizeof data);
  msghdr received{};
  payload.iov_len = truncate_data ? 1 : sizeof data;
  received.msg_iov = &payload;
  received.msg_iovlen = 1;
  received.msg_control = control;
  received.msg_controllen = capacity;
  assert(recvmsg(sockets[1], &received, MSG_CMSG_CLOEXEC) > 0);
  int fd = -1;
  assert(idroid::gpulink::reply_fd(received, fd) == accepted);
  if (accepted && count) {
    assert(fd >= 0 && (fcntl(fd, F_GETFD) & FD_CLOEXEC));
    close(fd);
  } else assert(fd == -1);
  assert(descriptors() == before);
  close(source);
  close(sockets[0]);
  close(sockets[1]);
}

int main() {
  for (int i = 0; i < 100; ++i) {
    check(0, CMSG_SPACE(sizeof(int)), true);
    check(1, CMSG_SPACE(sizeof(int)), true);
    check(2, CMSG_SPACE(2 * sizeof(int)), false);
    check(4, CMSG_SPACE(sizeof(int)), false);
    check(1, 0, false);
    check(1, CMSG_SPACE(sizeof(int)), false, true);
  }
  std::puts("GPU reply descriptors: 600 socket transfers PASS, no fd leaks");
}
