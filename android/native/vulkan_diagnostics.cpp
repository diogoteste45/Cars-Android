#include "vulkan_diagnostics.hpp"

#include <android/log.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <sys/stat.h>
#include <fstream>
#include <set>
#include <vector>

namespace cars::android {
namespace {
std::string json(std::string_view value) {
    std::string out = "\"";
    constexpr char hex[] = "0123456789abcdef";
    for (const unsigned char c : value) {
        if (c == '\\' || c == '"') {
            out += '\\';
            out += char(c);
        } else if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else out += char(c);
    }
    return out + '"';
}

std::string version(uint32_t v) {
    return std::to_string(VK_API_VERSION_MAJOR(v)) + "." +
           std::to_string(VK_API_VERSION_MINOR(v)) + "." +
           std::to_string(VK_API_VERSION_PATCH(v));
}

template<typename T>
T symbol(PFN_vkGetInstanceProcAddr load, VkInstance instance, const char* name) {
    return reinterpret_cast<T>(load(instance, name));
}

template<typename T, typename Enumerate>
std::vector<T> enumerate(const VulkanDiagnostics& log, const char* name, Enumerate call) {
    for (int retry = 0; retry < 3; ++retry) {
        uint32_t count = 0;
        VkResult result = call(&count, static_cast<T*>(nullptr));
        if (result == VK_SUCCESS && count == 0) return {};
        if (result == VK_SUCCESS) {
            std::vector<T> items(count);
            result = call(&count, items.data());
            if (result == VK_SUCCESS) {
                items.resize(count);
                return items;
            }
        }
        log.record(name, "VkResult=" + std::to_string(result));
        if (result != VK_INCOMPLETE) break;
    }
    return {};
}

bool has(const std::vector<VkExtensionProperties>& extensions, std::string_view name) {
    return std::any_of(extensions.begin(), extensions.end(),
        [name](const auto& extension) { return extension.extensionName == name; });
}

std::string names(const std::vector<VkExtensionProperties>& extensions) {
    std::string out;
    for (const auto& extension : extensions) {
        if (!out.empty()) out += ' ';
        out += extension.extensionName;
    }
    return out;
}
}

VulkanDiagnostics::VulkanDiagnostics(const std::string& directory)
    : fd_(open((directory + "/vulkan.jsonl").c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600)) {}

VulkanDiagnostics::~VulkanDiagnostics() {
    if (fd_ >= 0) close(fd_);
}

void VulkanDiagnostics::record(std::string_view event, std::string_view detail) const {
    std::string line = "{\"evento\":" + json(event) + ",\"detalhe\":" + json(detail) + "}\n";
    std::string_view remaining(line);
    while (!remaining.empty()) {
        const auto count = write(fd_, remaining.data(), remaining.size());
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            __android_log_print(ANDROID_LOG_ERROR, "CarsRecomp", "Falha ao gravar diagnóstico: %d", errno);
            return;
        }
        remaining.remove_prefix(count);
    }
    if (fsync(fd_) != 0)
        __android_log_print(ANDROID_LOG_ERROR, "CarsRecomp", "Falha ao sincronizar diagnóstico: %d", errno);
}

void VulkanDiagnostics::probe(PFN_vkGetInstanceProcAddr load) const {
    Dl_info origin{};
    if (dladdr(reinterpret_cast<void*>(load), &origin) && origin.dli_fname)
        record("vkGetInstanceProcAddr", origin.dli_fname);
    auto loader_version = symbol<PFN_vkEnumerateInstanceVersion>(load, nullptr, "vkEnumerateInstanceVersion");
    uint32_t api = VK_API_VERSION_1_0;
    if (loader_version) {
        const auto result = loader_version(&api);
        if (result != VK_SUCCESS) {
            record("vkEnumerateInstanceVersion", "VkResult=" + std::to_string(result));
            api = VK_API_VERSION_1_0;
        }
    }
    record("API do loader", version(api));

    auto instance_extensions = symbol<PFN_vkEnumerateInstanceExtensionProperties>(
        load, nullptr, "vkEnumerateInstanceExtensionProperties");
    auto create = symbol<PFN_vkCreateInstance>(load, nullptr, "vkCreateInstance");
    if (!instance_extensions || !create) {
        record("Sonda", "Símbolos globais Vulkan indisponíveis");
        return;
    }
    const auto supported = enumerate<VkExtensionProperties>(*this, "vkEnumerateInstanceExtensionProperties",
        [&](auto* count, auto* data) { return instance_extensions(nullptr, count, data); });
    record("Extensões da instância", names(supported));
    for (const char* required : {"VK_KHR_surface", "VK_KHR_android_surface"}) {
        if (!has(supported, required)) record("Extensão WSI ausente", required);
    }

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "CarsRecomp sonda";
    app.apiVersion = api;
    record("API solicitada (sonda)", version(app.apiVersion));
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    const VkResult result = create(&info, nullptr, &instance);
    if (result != VK_SUCCESS) {
        record("vkCreateInstance (sonda)", "VkResult=" + std::to_string(result));
        return;
    }
    auto destroy = symbol<PFN_vkDestroyInstance>(load, instance, "vkDestroyInstance");
    struct Instance {
        VkInstance value;
        PFN_vkDestroyInstance destroy;
        ~Instance() { if (destroy) destroy(value, nullptr); }
    } scoped{instance, destroy};
    auto physical = symbol<PFN_vkEnumeratePhysicalDevices>(load, instance, "vkEnumeratePhysicalDevices");
    auto device_extensions = symbol<PFN_vkEnumerateDeviceExtensionProperties>(
        load, instance, "vkEnumerateDeviceExtensionProperties");
    auto props = symbol<PFN_vkGetPhysicalDeviceProperties>(load, instance, "vkGetPhysicalDeviceProperties");
    auto props2 = symbol<PFN_vkGetPhysicalDeviceProperties2>(load, instance, "vkGetPhysicalDeviceProperties2");
    if (!physical || !props || !device_extensions) {
        record("Sonda", "Símbolos Vulkan da instância indisponíveis");
        return;
    }
    const auto devices = enumerate<VkPhysicalDevice>(*this, "vkEnumeratePhysicalDevices (sonda)",
        [&](auto* count, auto* data) { return physical(instance, count, data); });
    record("Dispositivos", std::to_string(devices.size()));
    for (auto device : devices) {
        VkPhysicalDeviceProperties properties{};
        props(device, &properties);
        const auto extensions = enumerate<VkExtensionProperties>(*this, "vkEnumerateDeviceExtensionProperties",
            [&](auto* count, auto* data) { return device_extensions(device, nullptr, count, data); });
        std::string description = std::string(properties.deviceName) + " API=" +
            version(properties.apiVersion) + " driverVersion=" + std::to_string(properties.driverVersion) +
            " vendorID=" + std::to_string(properties.vendorID) + " deviceID=" + std::to_string(properties.deviceID);
        if (props2 && api >= VK_API_VERSION_1_1 &&
            (properties.apiVersion >= VK_API_VERSION_1_2 || has(extensions, "VK_KHR_driver_properties"))) {
            VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 extended{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
            props2(device, &extended);
            description += std::string(" driverName=") + driver.driverName + " driverInfo=" + driver.driverInfo;
        }
        record("Dispositivo", description);
        record("Extensões do dispositivo", names(extensions));
    }

}

bool VulkanDiagnostics::checkDriverMaps(const std::string& driver, const std::string& library) const {
    std::ifstream maps("/proc/self/maps");
    if (!maps) return false;
    std::set<std::string> libraries;
    for (std::string line; std::getline(maps, line);) {
        const auto start = line.find('/');
        if (start == std::string::npos) continue;
        auto path = line.substr(start);
        if (path.find("vulkan") != std::string::npos || path.find("adrenotools") != std::string::npos)
            libraries.insert(std::move(path));
    }
    const std::string expected = driver + "/" + library;
    struct stat expected_file{};
    const bool expected_exists = !driver.empty() && stat(expected.c_str(), &expected_file) == 0;
    bool found = driver.empty();
    for (const auto& path : libraries) {
        record("Biblioteca mapeada", path);
        if (path.find(library) == std::string::npos) continue;
        struct stat mapped_file{};
        const bool same_file = expected_exists && stat(path.c_str(), &mapped_file) == 0 &&
            expected_file.st_dev == mapped_file.st_dev && expected_file.st_ino == mapped_file.st_ino;
        if (!same_file) {
            record("Isolamento", "Driver inesperado: " + path);
            return false;
        }
        found = true;
    }
    record("Isolamento", found ? "Driver esperado confirmado nos mapas" : "Driver customizado ausente dos mapas");
    return found;
}

std::string VulkanDiagnostics::readDxvkLog(const std::string& file) const {
    std::ifstream input(file);
    if (!input) {
        record("Log DXVK", "Arquivo indisponível");
        return {};
    }
    std::string reason;
    for (std::string line; std::getline(input, line);) {
        constexpr std::string_view requirement = "does not support required feature";
        const auto skip = line.find("Skipping: ");
        if (skip != std::string::npos) {
            reason = line.substr(skip + std::string_view("Skipping: ").size());
            record("Dispositivo recusado", reason);
        }
        if (const auto feature = line.find(requirement); feature != std::string::npos)
            record("Recurso requerido ausente", line.substr(feature));
        if (const auto warning = line.find("[ATENÇÃO] requisito relaxado: "); warning != std::string::npos)
            record("Requisito relaxado", line.substr(warning));
        if (line.find("API solicitada pelo DXVK") != std::string::npos)
            record("API solicitada (DXVK)", line);
        if (line.find("VkResult=") != std::string::npos)
            record("Falha Vulkan no DXVK", line);
    }
    return reason;
}
}
