// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

struct AMediaCodec;

// Single owner, called serially. A false return leaves the encoder closed.
// Use a hardware component name from MediaCodecList, or the system AVC default.
class HwAvc {
 public:
  HwAvc() = default;
  ~HwAvc() { close(); }
  HwAvc(const HwAvc&) = delete;
  HwAvc& operator=(const HwAvc&) = delete;
  bool open(int width, int height, int fps = 60, int bitrate = 0, const char* codecName = nullptr);
  struct Timing {
    int64_t acquireUs, copyUs, queueUs, outputUs;
  };
  // Full-range NV12. The result is one Annex B access unit with SPS/PPS on IDRs.
  // Supply monotonically increasing microsecond timestamps, starting at >= 0.
  bool encode(const uint8_t* y, int yStride, const uint8_t* uv, int uvStride,
              int64_t ptsUs, bool forceIdr, std::vector<uint8_t>& annexB, int timeoutMs = 80,
              Timing* timing = nullptr);
  void close();
  const char* name() const { return name_; }

 private:
  bool fail(const char* stage, int code = 0);
  bool configure(int fps, int bitrate, const char* codecName, bool hints);
  AMediaCodec* codec_ = nullptr;
  bool started_ = false, first_ = true;
  char name_[128]{};
  int width_ = 0, height_ = 0, stride_ = 0, slice_ = 0;
  std::vector<uint8_t> sps_, pps_;
};
