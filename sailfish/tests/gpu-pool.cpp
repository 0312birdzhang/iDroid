// SPDX-License-Identifier: GPL-3.0-or-later
// Device test: link with libvulkan and run against the panel's Turnip ICD.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <unistd.h>
#include <vulkan/vulkan.h>

#include "../../kernel/gpu_pool.h"

constexpr uint64_t size = 16 << 20, block = 65536;
static unsigned live;

// Reserve a host range in place of ikernel's guest allocator.
namespace idroid::vm {
uint64_t allocate(uint64_t bytes, uint64_t, uint64_t, bool) {
  assert(bytes == size);
  void* p = mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  assert(p != MAP_FAILED);
  ++live;
  return reinterpret_cast<uint64_t>(p);
}
void release(uint64_t base, uint64_t bytes) {
  assert(live && bytes == size && !munmap(reinterpret_cast<void*>(base), bytes));
  --live;
}
}  // namespace idroid::vm

int main() {
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_1;
  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &app;
  VkInstance instance;
  assert(!vkCreateInstance(&info, nullptr, &instance));
  VkPhysicalDevice gpu;
  uint32_t count = 1;
  assert(!vkEnumeratePhysicalDevices(instance, &count, &gpu) && count);
  float priority = 1;
  VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue.queueCount = 1;
  queue.pQueuePriorities = &priority;
  const char* extensions[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
                              VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME};
  VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  deviceInfo.queueCreateInfoCount = 1;
  deviceInfo.pQueueCreateInfos = &queue;
  deviceInfo.enabledExtensionCount = 2;
  deviceInfo.ppEnabledExtensionNames = extensions;
  VkDevice device;
  assert(!vkCreateDevice(gpu, &deviceInfo, nullptr, &device));
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(gpu, &props);
  constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VkExportMemoryAllocateInfo exportInfo{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
  exportInfo.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
  VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &exportInfo, size, 0};
  while (alloc.memoryTypeIndex < props.memoryTypeCount &&
         (props.memoryTypes[alloc.memoryTypeIndex].propertyFlags & flags) != flags) ++alloc.memoryTypeIndex;
  assert(alloc.memoryTypeIndex < props.memoryTypeCount);
  VkDeviceMemory memory;
  assert(!vkAllocateMemory(device, &alloc, nullptr, &memory));
  void* data;
  assert(!vkMapMemory(device, memory, 0, size, 0, &data));
  auto bytes = static_cast<volatile unsigned char*>(data);
  auto getFd = reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(device, "vkGetMemoryFdKHR"));
  VkMemoryGetFdInfoKHR fdInfo{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, nullptr, memory,
                             VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
  int fd;
  assert(getFd && !getFd(device, &fdInfo, &fd));
  idroid::gpu::PoolMappings pool;
  assert(!pool.take(fd, 0, size, block) && !pool.take(fd, 0, UINT64_MAX, block));
  const uint64_t offsets[] = {0, 128 << 10, 512 << 10};
  volatile unsigned char* views[3];
  for (int i = 0; i < 3; ++i) bytes[offsets[i]] = 11 * (i + 1);
  // Report direct mmap as a control. Correct exporters may honor the offset.
  for (auto offset : offsets) {
    void* raw = mmap(nullptr, block, PROT_READ | PROT_WRITE, MAP_SHARED, fd, offset);
    if (raw == MAP_FAILED) continue;
    printf("direct mmap %lu KiB read %u\n", offset / 1024, *static_cast<volatile unsigned char*>(raw));
    assert(!munmap(raw, block));
  }
  for (int i : {2, 0, 1}) {
    const auto offset = offsets[i];
    int copy = dup(fd);
    views[i] = reinterpret_cast<volatile unsigned char*>(pool.take(copy, offset, offset, block));
    close(copy);
    assert(views[i] && live == 1 && *views[i] == 11 * (i + 1));
    printf("%lu KiB read %u\n", offset / 1024, *views[i]);
  }
  assert(!pool.take(fd, 0, 0, block));
  assert(pool.give(0) && !pool.give(0) && live == 1);
  *views[1] = 44;
  assert(pool.give(offsets[1]) && live == 1);
  *views[2] = 55;
  assert(bytes[0] == 11 && bytes[offsets[1]] == 44 && bytes[offsets[2]] == 55);
  assert(pool.give(offsets[2]) && live == 0);
  for (auto offset : offsets) assert(pool.take(fd, offset, offset, block));
  close(fd);
  pool.release_all();
  assert(!live && !pool.give(0));
  vkUnmapMemory(device, memory);
  vkFreeMemory(device, memory, nullptr);
  vkDestroyDevice(device, nullptr);
  vkDestroyInstance(instance, nullptr);
  puts("PASS: writes 11/44/55, last release and teardown");
}
