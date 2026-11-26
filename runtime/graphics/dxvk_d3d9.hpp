#pragma once

#include <memory>

struct IDirect3D9;

namespace dfd::graphics {

// As referências COM criadas pelo chamador devem ser liberadas antes do backend.
class DxvkD3d9 {
public:
    explicit DxvkD3d9(const char* library_path);
    ~DxvkD3d9();

    DxvkD3d9(const DxvkD3d9&) = delete;
    DxvkD3d9& operator=(const DxvkD3d9&) = delete;

    // Ponteiro emprestado e válido durante a vida do backend.
    IDirect3D9& native() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
