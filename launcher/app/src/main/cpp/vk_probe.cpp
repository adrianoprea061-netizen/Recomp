// Vulkan capability probe: creates an instance, lists physical devices and their memory heaps.
// It does not render anything. Compiles to a stub when the Vulkan header or library is unavailable.
#include <cstdint>
#include <string>
#include <vector>
#if defined(__has_include)
#  if __has_include(<vulkan/vulkan.h>)
#    include <vulkan/vulkan.h>
#    define RT_VK_HEADER 1
#  endif
#endif

static std::string ascii(const char* s) { std::string o; for (; *s; ++s) o += ((unsigned char)*s < 0x80) ? *s : '?'; return o; }

std::string vk_probe() {
#if defined(RT_VK_HEADER) && defined(RT_VK_LINKED)
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "armrecomp-probe";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = vkCreateInstance(&ci, nullptr, &inst);
    if (r != VK_SUCCESS) return "vkCreateInstance failed (VkResult " + std::to_string((int)r) + ")";
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n);
    if (n) vkEnumeratePhysicalDevices(inst, &n, devs.data());
    static const char* kTypes[] = {"other", "integrated GPU", "discrete GPU", "virtual GPU", "CPU"};
    std::string out = "Vulkan instance OK, " + std::to_string(n) + " physical device(s)\n";
    for (uint32_t i = 0; i < n; ++i) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[i], &p);
        VkPhysicalDeviceMemoryProperties m;
        vkGetPhysicalDeviceMemoryProperties(devs[i], &m);
        uint32_t v = p.apiVersion;
        out += "- " + ascii(p.deviceName) + " (" + (p.deviceType < 5 ? kTypes[p.deviceType] : "unknown") + ")\n";
        out += "  API " + std::to_string(v >> 22) + "." + std::to_string((v >> 12) & 0x3FF) + "." + std::to_string(v & 0xFFF) +
               ", vendor 0x" + [&] { char b[16]; snprintf(b, sizeof b, "%x", p.vendorID); return std::string(b); }() +
               ", driver 0x" + [&] { char b[16]; snprintf(b, sizeof b, "%x", p.driverVersion); return std::string(b); }() + "\n";
        for (uint32_t h = 0; h < m.memoryHeapCount; ++h)
            out += "  heap " + std::to_string(h) + ": " + std::to_string((unsigned long long)(m.memoryHeaps[h].size >> 20)) + " MB" +
                   ((m.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) ? " (device-local)" : "") + "\n";
        out += "  maxImageDimension2D " + std::to_string(p.limits.maxImageDimension2D) + ", maxBoundDescriptorSets " +
               std::to_string(p.limits.maxBoundDescriptorSets) + "\n";
    }
    vkDestroyInstance(inst, nullptr);
    return out;
#else
    return "Vulkan probe unavailable: headers or libvulkan were not found at build time.";
#endif
}
