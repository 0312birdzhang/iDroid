// SPDX-License-Identifier: GPL-3.0-or-later
// g++ -std=c++14 -pthread sailfish/tests/panel-frames.cpp -o /tmp/panel-frames
#include "../../kernel/panel_frames.h"
#include <cstdlib>
#include <cassert>
#include <cstring>
#include <thread>
#include <unistd.h>

int main() {
    using namespace panel_frames;
    static Frames frames{};
    constexpr unsigned count = 20000, bytes = 65536;
    int pipefd[2];
    if (pipe(pipefd)) return 1;
    std::thread producer([&] {
        unsigned back = 1;
        for (unsigned i = 1; i <= count; ++i) {
            auto& slot = frames.slots[back];
            slot.sequence = i;
            memset(slot.pixels, i, bytes);
            if (frames.publish(back) && write(pipefd[1], "!", 1) != 1) abort();
        }
        close(pipefd[1]);
    });
    unsigned front = 2, last = 0;
    char signal;
    while (read(pipefd[0], &signal, 1) == 1) {
        auto* slot = frames.take(front);
        assert(slot && slot->sequence > last);
        last = slot->sequence;
        std::this_thread::yield();
        for (unsigned j = 0; j < bytes; ++j) assert(slot->pixels[j] == (last & 255));
    }
    producer.join();
    close(pipefd[0]);
    assert(last == count);
}
