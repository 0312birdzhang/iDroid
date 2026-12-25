// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone native Vulkan identity and compute/readback probe; no window or guest.
#include <vulkan/vulkan.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VK_CHECK(call) do { VkResult r = (call); if (r != VK_SUCCESS) { \
    fprintf(stderr, "%s: VkResult %d\n", #call, r); exit(1); } } while (0)

// Compare a pool slice with the same bytes addressed through a full mapping.
static int check_offsets(int fd, size_t bytes, volatile uint32_t *base) {
    const size_t offsets[] = {0, 128 * 1024, 512 * 1024};
    const size_t window = 64 * 1024;
    volatile uint32_t *whole = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (whole == MAP_FAILED) { perror("full mmap"); return 1; }
    int failed = 0;
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        size_t index = offsets[i] / sizeof(*base);
        uint32_t expected = 11 * (i + 1);
        base[0] = 11;
        base[index] = expected;
        volatile uint32_t *part = mmap(NULL, window, PROT_READ | PROT_WRITE, MAP_SHARED, fd, offsets[i]);
        if (part == MAP_FAILED) { perror("slice mmap"); failed = 1; continue; }
        uint32_t full = whole[index], partial = part[0];
        part[0] = 99;
        uint32_t first = base[0], target = base[index];
        printf("offset=%zu expected=%u partial=%u full=%u after write: base=%u target=%u\n",
               offsets[i], expected, partial, full, first, target);
        if (partial != expected || full != expected || target != 99 || (index && first != 11)) failed = 1;
        munmap((void *)part, window);
    }
    munmap((void *)whole, bytes);
    return failed;
}

int main(int argc, char **argv) {
    int offsets = argc == 2 && strcmp(argv[1], "--dma-buf-offsets") == 0;
    int shared = offsets || (argc == 3 && strcmp(argv[2], "--dma-buf") == 0);
    int address_test = shared || (argc == 3 && strcmp(argv[2], "--address") == 0);
    if (argc != 2 && !address_test) {
        fprintf(stderr, "usage: %s compute.spv [--address|--dma-buf] | --dma-buf-offsets\n", argv[0]); return 2;
    }
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "idroid-native-probe", .apiVersion = VK_API_VERSION_1_2 };
    VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app };
    VkInstance instance;
    VK_CHECK(vkCreateInstance(&ici, NULL, &instance));
    uint32_t count = 0;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, NULL));
    if (!count) { fprintf(stderr, "No Vulkan devices\n"); return 1; }
    VkPhysicalDevice *devices = calloc(count, sizeof(*devices));
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, devices));
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devices[i], &p);
        printf("device=%s type=%u vendor=%04x deviceID=%04x API=%u.%u.%u driver=%08x\n",
            p.deviceName, p.deviceType, p.vendorID, p.deviceID,
            VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion),
            VK_VERSION_PATCH(p.apiVersion), p.driverVersion);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ||
            p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) gpu = devices[i];
    }
    free(devices);
    if (!gpu) { fprintf(stderr, "No hardware Vulkan device; software is not a pass\n"); return 1; }
    VkPhysicalDeviceVulkan12Features v12 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceFeatures2 f = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &v12 };
    vkGetPhysicalDeviceFeatures2(gpu, &f);
    if (address_test && !v12.bufferDeviceAddress) {
        fprintf(stderr, "bufferDeviceAddress is unavailable\n"); return 1;
    }
    printf("shaderInt64=%u logicOp=%u dualSrcBlend=%u shaderOutputLayer=%u shaderOutputViewportIndex=%u bufferDeviceAddress=%u descriptorIndexing=%u\n",
        f.features.shaderInt64, f.features.logicOp, f.features.dualSrcBlend,
        v12.shaderOutputLayer, v12.shaderOutputViewportIndex,
        v12.bufferDeviceAddress, v12.descriptorIndexing);
    uint32_t extension_count = 0;
    VK_CHECK(vkEnumerateDeviceExtensionProperties(gpu, NULL, &extension_count, NULL));
    VkExtensionProperties *extensions = calloc(extension_count, sizeof(*extensions));
    VK_CHECK(vkEnumerateDeviceExtensionProperties(gpu, NULL, &extension_count, extensions));
    for (uint32_t i = 0; i < extension_count; ++i) printf("extension=%s\n", extensions[i].extensionName);
    free(extensions);
    VkPhysicalDeviceMemoryProperties mem;
    vkGetPhysicalDeviceMemoryProperties(gpu, &mem);
    for (uint32_t i = 0; i < mem.memoryTypeCount; ++i)
        printf("memoryType[%u]=0x%x heap=%u\n", i, mem.memoryTypes[i].propertyFlags, mem.memoryTypes[i].heapIndex);
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nq, NULL);
    VkQueueFamilyProperties *queues = calloc(nq, sizeof(*queues));
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &nq, queues);
    uint32_t family = 0;
    while (family < nq && !(queues[family].queueFlags & VK_QUEUE_COMPUTE_BIT)) ++family;
    free(queues);
    if (family == nq) { fprintf(stderr, "No compute queue\n"); return 1; }
    float priority = 1;
    VkDeviceQueueCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &priority };
    VkPhysicalDeviceVulkan12Features enabled12 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .bufferDeviceAddress = address_test ? VK_TRUE : VK_FALSE };
    VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = address_test ? &enabled12 : NULL,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci };
    const char *enabled_extensions[] = { VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
        VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME };
    if (shared) {
        dci.enabledExtensionCount = 2;
        dci.ppEnabledExtensionNames = enabled_extensions;
    }
    VkDevice device;
    VK_CHECK(vkCreateDevice(gpu, &dci, NULL, &device));
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);
    // Address mode: two 64-bit pointers, then 256 source and 256 result words.
    const VkDeviceSize bytes = offsets ? 16 * 1024 * 1024 : (address_test ? 4 + 512 : 256) * sizeof(uint32_t);
    VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = bytes, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            (address_test ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0) };
    const VkExternalMemoryHandleTypeFlagBits handle = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkExternalMemoryBufferCreateInfo external = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, .handleTypes = handle };
    if (shared) bci.pNext = &external;
    VkBuffer buffer;
    VK_CHECK(vkCreateBuffer(device, &bci, NULL, &buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, buffer, &req);
    uint32_t memory_type = 0;
    const VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    while (memory_type < mem.memoryTypeCount && (!(req.memoryTypeBits & (1u << memory_type)) ||
        (mem.memoryTypes[memory_type].propertyFlags & flags) != flags)) ++memory_type;
    if (memory_type == mem.memoryTypeCount) { fprintf(stderr, "No coherent mapped buffer memory\n"); return 1; }
    VkMemoryAllocateFlagsInfo allocation_flags = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT };
    VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = address_test ? &allocation_flags : NULL,
        .allocationSize = req.size, .memoryTypeIndex = memory_type };
    VkMemoryDedicatedAllocateInfo dedicated = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .buffer = buffer };
    VkExportMemoryAllocateInfo export_info = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, .handleTypes = handle, .pNext = &dedicated };
    if (shared) allocation_flags.pNext = &export_info;
    VkDeviceMemory memory;
    VK_CHECK(vkAllocateMemory(device, &mai, NULL, &memory));
    VK_CHECK(vkBindBufferMemory(device, buffer, memory, 0));
    uint32_t *mapped;
    VK_CHECK(vkMapMemory(device, memory, 0, bytes, 0, (void **)&mapped));
    int fd = -1;
    if (shared) {
        PFN_vkGetMemoryFdKHR get_fd = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(device, "vkGetMemoryFdKHR");
        if (!get_fd) return 1;
        VkMemoryGetFdInfoKHR info = { .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
            .memory = memory, .handleType = handle };
        VK_CHECK(get_fd(device, &info, &fd));
    }
    if (offsets) {
        int failed = check_offsets(fd, bytes, mapped);
        close(fd);
        vkUnmapMemory(device, memory);
        vkDestroyBuffer(device, buffer, NULL);
        vkFreeMemory(device, memory, NULL);
        vkDestroyDevice(device, NULL);
        vkDestroyInstance(instance, NULL);
        return failed;
    }
    memset(mapped, 0, bytes);
    if (address_test) {
        VkBufferDeviceAddressInfo address_info = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buffer };
        VkDeviceAddress address = vkGetBufferDeviceAddress(device, &address_info);
        if (!address) { fprintf(stderr, "No buffer device address\n"); return 1; }
        uint64_t addresses[] = { address + 16, address + 16 + 256 * sizeof(uint32_t) };
        // The child uses only a fresh mapping of the exported fd, never Vulkan.
        pid_t child = shared ? fork() : 0;
        if (child < 0) { perror("fork"); return 1; }
        if (!child) {
            if (shared) {
                mapped = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
                if (mapped == MAP_FAILED) _exit(2);
                close(fd);
            }
            mapped[0] = (uint32_t)addresses[0];
            mapped[1] = (uint32_t)(addresses[0] >> 32);
            mapped[2] = (uint32_t)addresses[1];
            mapped[3] = (uint32_t)(addresses[1] >> 32);
            for (uint32_t i = 0; i < 256; ++i) mapped[4 + i] = i * 17u + 3u;
            if (shared) _exit(0);
        } else {
            int status;
            if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) ||
                memcmp(mapped, addresses, sizeof addresses)) {
                fprintf(stderr, "DMA-BUF child mapping or address visibility failed\n");
                return 1;
            }
            puts("DMA-BUF child wrote both GPU pointers");
        }
        printf("address table: source=0x%llx result=0x%llx\n",
            (unsigned long long)addresses[0], (unsigned long long)addresses[1]);
    }
    FILE *file = fopen(argv[1], "rb");
    if (!file) { perror(argv[1]); return 1; }
    fseek(file, 0, SEEK_END); long length = ftell(file); rewind(file);
    if (length <= 0 || length % 4) { fprintf(stderr, "Invalid SPIR-V size\n"); return 1; }
    uint32_t *code = malloc((size_t)length);
    if (fread(code, 1, (size_t)length, file) != (size_t)length) return 1;
    fclose(file);
    VkShaderModuleCreateInfo smci = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = (size_t)length, .pCode = code };
    VkShaderModule shader;
    VK_CHECK(vkCreateShaderModule(device, &smci, NULL, &shader)); free(code);
    VkDescriptorSetLayoutBinding binding = { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT };
    VkDescriptorSetLayoutCreateInfo slci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &binding };
    VkDescriptorSetLayout set_layout;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
    VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &set_layout };
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(device, &plci, NULL, &layout));
    VkComputePipelineCreateInfo cpci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = shader, .pName = "main" }, .layout = layout };
    VkPipeline pipeline;
    VK_CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpci, NULL, &pipeline));
    VkDescriptorPoolSize pool_size = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &pool_size };
    VkDescriptorPool pool;
    VK_CHECK(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
    VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout };
    VkDescriptorSet set;
    VK_CHECK(vkAllocateDescriptorSets(device, &dsai, &set));
    VkDescriptorBufferInfo dbi = { buffer, 0, bytes };
    VkWriteDescriptorSet write = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi };
    vkUpdateDescriptorSets(device, 1, &write, 0, NULL);
    VkCommandPoolCreateInfo cpi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family };
    VkCommandPool command_pool;
    VK_CHECK(vkCreateCommandPool(device, &cpi, NULL, &command_pool));
    VkCommandBufferAllocateInfo cbai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = command_pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    VkCommandBuffer command;
    VK_CHECK(vkAllocateCommandBuffers(device, &cbai, &command));
    VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VK_CHECK(vkBeginCommandBuffer(command, &begin));
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
    vkCmdDispatch(command, 4, 1, 1);
    VkMemoryBarrier barrier = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
        0, 1, &barrier, 0, NULL, 0, NULL);
    VK_CHECK(vkEndCommandBuffer(command));
    VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &command };
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence;
    VK_CHECK(vkCreateFence(device, &fci, NULL, &fence));
    VK_CHECK(vkQueueSubmit(queue, 1, &submit, fence));
    VK_CHECK(vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull));
    uint32_t wrong = 0;
    if (shared) {
        mapped = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
        close(fd);
        if (mapped == MAP_FAILED) { perror("DMA-BUF readback"); return 1; }
    }
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t input = address_test ? i * 17u + 3u : i;
        uint32_t value = mapped[(address_test ? 260 : 0) + i];
        if (value != input * 1664525u + 1013904223u) ++wrong;
    }
    printf("compute%s: 256 GPU writes, %u wrong values\n",
        address_test ? " through pointers loaded from a buffer" : "", wrong);
    vkDestroyFence(device, fence, NULL);
    vkDestroyCommandPool(device, command_pool, NULL);
    vkDestroyDescriptorPool(device, pool, NULL);
    vkDestroyPipeline(device, pipeline, NULL);
    vkDestroyPipelineLayout(device, layout, NULL);
    vkDestroyDescriptorSetLayout(device, set_layout, NULL);
    vkDestroyShaderModule(device, shader, NULL);
    if (shared) munmap(mapped, bytes);
    vkUnmapMemory(device, memory);
    vkDestroyBuffer(device, buffer, NULL);
    vkFreeMemory(device, memory, NULL);
    vkDestroyDevice(device, NULL);
    vkDestroyInstance(instance, NULL);
    return wrong ? 1 : 0;
}
