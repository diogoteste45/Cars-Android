#include "dxvk_d3d9.hpp"

#include <d3d9.h>
#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Uso: cars_dxvk_probe <caminho para a biblioteca D3D9 do DXVK Native>\n";
        return 2;
    }

    try {
        const cars::graphics::DxvkD3d9 backend(argv[1]);
        auto& d3d = backend.native();
        const UINT count = d3d.GetAdapterCount();
        if (!count) {
            std::cerr << "DXVK Native inicializado sem adaptadores D3D9 disponíveis.\n";
            return 1;
        }

        std::cout << "Adaptadores D3D9: " << count << '\n';
        bool ok = true;
        for (UINT adapter = 0; adapter < count; ++adapter) {
            D3DADAPTER_IDENTIFIER9 info{};
            const HRESULT result = d3d.GetAdapterIdentifier(adapter, 0, &info);
            if (FAILED(result)) {
                std::cerr << "Falha ao identificar adaptador " << adapter
                          << " (HRESULT 0x" << std::hex << static_cast<unsigned>(result)
                          << std::dec << ")\n";
                ok = false;
                continue;
            }
            std::cout << adapter << " | " << info.Description << " | PCI "
                      << std::hex << info.VendorId << ':' << info.DeviceId << std::dec << '\n';
        }
        return ok ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
