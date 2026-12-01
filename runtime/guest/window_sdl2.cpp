// Backend de janela SDL2. O DXVK Native trata HWND como SDL_Window* quando DXVK_WSI_DRIVER=SDL2.
#include "hle.hpp"
#include <SDL.h>
#include <memory>
#include <stdexcept>

namespace cars::hle {
namespace {
struct Sdl2Window final : WindowBackend {
    Sdl2Window() {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
    }
    ~Sdl2Window() override { SDL_Quit(); }
    void* create(const char* title, int x, int y, int w, int h) override {
        auto* window = SDL_CreateWindow(title, x < 0 ? SDL_WINDOWPOS_UNDEFINED : x, y < 0 ? SDL_WINDOWPOS_UNDEFINED : y, w, h, SDL_WINDOW_VULKAN | SDL_WINDOW_SHOWN);
        if (!window) throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
        return window;
    }
    void pump() override { SDL_Event e; while (SDL_PollEvent(&e)) if (e.type == SDL_QUIT) throw GuestExit{0}; }
    void destroy(void* n) override { SDL_DestroyWindow(static_cast<SDL_Window*>(n)); }
};
}
std::unique_ptr<WindowBackend> make_sdl2_window() { return std::make_unique<Sdl2Window>(); }
}
