// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../kernel/avc_client.h"
#include <chrono>
#include <cstdio>

int main() {
    using namespace idroid::avc;
    using namespace std::chrono;
    int64_t pts = 123456789;
    for (int h : {720, 1080}) {
        int w = h * 16 / 9, stride = w + 16;
        std::vector<uint8_t> y(stride*h), uv(stride*h/2, 128), out;
        for (size_t i = 0; i < uv.size(); i += 2) {
            uv[i] = 88;
            uv[i+1] = 168;
        }
        long long total = 0, worst = 0;
        for (int i = 0; i < 62; ++i) {
            memset(y.data(), 48, y.size());
            for (int row = 0; row < h; ++row) memset(y.data()+row*stride+i*16, 196, 128);
            auto start = steady_clock::now();
            bool force = i == 31;
            if (!encode(w, h, y.data(), stride, uv.data(), stride, pts, force, out)) {
                fprintf(stderr, "%dp frame %d failed\n", h, i);
                return 1;
            }
            pts += 16667;
            long long us = duration_cast<microseconds>(steady_clock::now()-start).count();
            bool nal[32]{};
            for (size_t j = 3; j < out.size(); ++j)
                if (!out[j-3] && !out[j-2] && out[j-1] == 1) nal[out[j]&31] = true;
            if (force || !i) {
                fprintf(stderr, "%dp frame %d %lldus SPS=%d PPS=%d IDR=%d\n", h, i, us, nal[7], nal[8], nal[5]);
                if (!nal[7] || !nal[8] || !nal[5]) return 2;
            } else {
                total += us;
                worst = std::max(worst, us);
            }
            if (!nal[1] && !nal[5]) return 3;
            if (fwrite(out.data(), 1, out.size(), stdout) != out.size()) return 4;
        }
        fprintf(stderr, "%dp normal mean=%lldus worst=%lldus\n", h, total/60, worst);
    }
    encoder().channel.reset();
    return fflush(stdout) != 0;
}
