// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdlib>
#include <cstdint>
#include <cstring>

namespace idroid::bluetooth {
inline bool enabled() {
  const char* model = getenv("IDROID_BT_CONTROLLER");
  return model && (!strcmp(model, "BCM4387C2") || !strcmp(model, "android") || !strcmp(model, "panel") ||
                   !strcmp(model, "usb") || !strcmp(model, "panel-usb"));
}
// In development CarPlay sessions the radio is the already paired Android
// phone. Publish its controller address consistently in IOKit and HCI.
inline bool paired_phone(uint8_t (&bytes)[6]) {
  const char* mode = getenv("IDROID_IAP_IN");
  const char* value = getenv("IDROID_PAIRED_PHONE");
  if (!mode || strcmp(mode, "1") || !value || strlen(value) != 12) return false;
  for (int i = 0; i < 12; ++i) {
    char c = value[i];
    if (c >= 'a' && c <= 'f') c -= 'a' - 'A';
    int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (digit < 0) return false;
    bytes[i / 2] = (i % 2) ? bytes[i / 2] | digit : digit << 4;
  }
  constexpr uint8_t zero[6]{}, invalid[] = {255,255,255,255,255,255};
  return memcmp(bytes, zero, 6) && memcmp(bytes, invalid, 6);
}
int connect_radio();
void closing(int fd);
int open_endpoint(const char* path, int flags);
}

#include <atomic>
#include <cstring>

namespace idroid::bluetooth {

// Set once before launchd, only for a boot with the optional Bluetooth link.
inline const char* socket_path = nullptr;
inline std::atomic<bool> wireless_iap{false};
inline bool daemon(const char* path) { return !strcmp(path, "/usr/sbin/bluetoothd"); }
bool supported(const char* machine, const char* build, const char* socket);

// bluetoothd's VIRT transport on 24B156 opens two paths derived from this
// prefix. See the transport observations in tiann/iDroid#1684.
inline constexpr char kTransport[] = "BT_HCI_TRANSPORT=VIRT:VIRT:/dev/idroid-hci";
inline constexpr char kCommands[] = "/dev/idroid-hci-in";
inline constexpr char kEvents[] = "/dev/idroid-hci-out";

int open_endpoint(bool commands, int flags);

}  // namespace idroid::bluetooth
