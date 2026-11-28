#include "dxvk_d3d9.hpp"

#include <d3d9.h>
#include <dlfcn.h>

#include <stdexcept>
#include <string>

namespace dfd::graphics {
struct DxvkD3d9::Impl {
    void* library = nullptr;
    IDirect3D9* d3d9 = nullptr;
    decltype(&Direct3DCreate9) create = nullptr;
    decltype(&Direct3DCreate9Ex) create_ex = nullptr;
    const char* (*last_error)() = nullptr;

    IDirect3D9* create_checked(unsigned sdk) const {
        auto* result = create(sdk);
        if (result) return result;
        const char* detail = last_error ? last_error() : nullptr;
        throw std::runtime_error(std::string("Direct3DCreate9 retornou nulo. ") +
            (detail && *detail ? detail : "Consulte o log do DXVK e o driver Vulkan."));
    }

    ~Impl() {
        if (d3d9) d3d9->Release();
        if (library) dlclose(library);
    }
};

DxvkD3d9::DxvkD3d9(const char* library_path) : impl_(std::make_unique<Impl>()) {
    if (!library_path || !*library_path)
        throw std::invalid_argument("Informe a biblioteca D3D9 do DXVK Native");

    impl_->library = dlopen(library_path, RTLD_NOW | RTLD_LOCAL);
    if (!impl_->library) {
        const char* error = dlerror();
        throw std::runtime_error(std::string("Falha ao carregar DXVK Native: ") +
                                 (error ? error : library_path));
    }

    dlerror();
    const auto create = reinterpret_cast<decltype(&Direct3DCreate9)>(
        dlsym(impl_->library, "Direct3DCreate9"));
    if (const char* error = dlerror()) {
        throw std::runtime_error(std::string("Falha ao resolver Direct3DCreate9: ") + error);
    }
    if (!create) throw std::runtime_error("Exportação Direct3DCreate9 indisponível");
    impl_->create = create;
    impl_->create_ex = reinterpret_cast<decltype(impl_->create_ex)>(dlsym(impl_->library, "Direct3DCreate9Ex"));

    impl_->last_error = reinterpret_cast<decltype(impl_->last_error)>(
        dlsym(impl_->library, "dfd_dxvk_last_error"));
    impl_->d3d9 = impl_->create_checked(D3D_SDK_VERSION);
}

DxvkD3d9::~DxvkD3d9() = default;

IDirect3D9* DxvkD3d9::create_instance(unsigned sdk_version) const {
    return impl_->create_checked(sdk_version);
}

std::int32_t DxvkD3d9::create_instance_ex(unsigned sdk_version, IDirect3D9Ex*& out) const {
    out = nullptr;
    if (!impl_->create_ex)
        throw std::runtime_error("Exportação Direct3DCreate9Ex indisponível");
    return static_cast<std::int32_t>(impl_->create_ex(sdk_version, &out));
}

IDirect3D9& DxvkD3d9::native() const noexcept {
    return *impl_->d3d9;
}
}
