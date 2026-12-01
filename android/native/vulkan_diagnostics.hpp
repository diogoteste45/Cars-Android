#pragma once

#include <string>
#include <string_view>
#include <vulkan/vulkan.h>

namespace cars::android {
class VulkanDiagnostics {
public:
    explicit VulkanDiagnostics(const std::string& directory);
    ~VulkanDiagnostics();
    VulkanDiagnostics(const VulkanDiagnostics&) = delete;
    VulkanDiagnostics& operator=(const VulkanDiagnostics&) = delete;

    bool ready() const { return fd_ >= 0; }
    void record(std::string_view event, std::string_view detail) const;
    void probe(PFN_vkGetInstanceProcAddr load) const;
    bool checkDriverMaps(const std::string& driver, const std::string& library = "libvulkan_freedreno.so") const;
    std::string readDxvkLog(const std::string& file) const;

private:
    int fd_;
};
}
