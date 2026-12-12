// Backend de janela SDL2. O DXVK Native trata HWND como SDL_Window* quando DXVK_WSI_DRIVER=SDL2.
#include "hle.hpp"
#include "pad_keyboard.hpp"
#include <SDL.h>
#include <SDL_vulkan.h>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace cars::hle {
namespace {
struct Sdl2Window final : WindowBackend {
    SDL_GameController* controller = nullptr;

    void connect_controller() {
        if (controller || !SDL_WasInit(SDL_INIT_GAMECONTROLLER)) return;
        for (int index = 0; index < SDL_NumJoysticks(); ++index) {
            if (!SDL_IsGameController(index)) continue;
            controller = SDL_GameControllerOpen(index);
            if (controller) {
                std::cerr << "[INPUT] SDL controller connected\n";
                return;
            }
        }
    }

    Sdl2Window() {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
        if (SDL_Vulkan_LoadLibrary(nullptr) != 0) {
            const std::string error = SDL_GetError();
            SDL_Quit();
            throw std::runtime_error("SDL2 Vulkan initialization: " + error);
        }
        unsigned extension_count = 0;
        if (!SDL_Vulkan_GetInstanceExtensions(nullptr, &extension_count, nullptr) || !extension_count) {
            const std::string error = SDL_GetError();
            SDL_Vulkan_UnloadLibrary();
            SDL_Quit();
            throw std::runtime_error("SDL2 Vulkan instance extensions: " + error);
        }
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) connect_controller();
        else std::cerr << "[INPUT] " << SDL_GetError() << '\n';
        SDL_version version{};
        SDL_GetVersion(&version);
        std::cerr << "[WSI] DXVK_WSI_DRIVER=SDL2 SDL=" << unsigned(version.major) << '.'
                  << unsigned(version.minor) << '.' << unsigned(version.patch)
                  << " video=" << SDL_GetCurrentVideoDriver()
                  << " extensions=" << extension_count << '\n';
    }
    ~Sdl2Window() override {
        if (controller) SDL_GameControllerClose(controller);
        SDL_Vulkan_UnloadLibrary();
        SDL_Quit();
    }
    void* create(const char* title, int x, int y, int w, int h) override {
        auto* window = SDL_CreateWindow(title, x < 0 ? SDL_WINDOWPOS_UNDEFINED : x, y < 0 ? SDL_WINDOWPOS_UNDEFINED : y, w, h, SDL_WINDOW_VULKAN | SDL_WINDOW_SHOWN);
        if (!window) throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
        return window;
    }
    void pump() override {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) throw GuestExit{0};
            if (event.type == SDL_CONTROLLERDEVICEREMOVED && controller &&
                !SDL_GameControllerGetAttached(controller)) {
                SDL_GameControllerClose(controller);
                controller = nullptr;
                connect_controller();
            }
            if (event.type == SDL_CONTROLLERDEVICEADDED) connect_controller();
        }
    }
    void read_keyboard(std::array<std::uint8_t,256>& directinput,
                       std::array<std::uint8_t,256>& win32) override {
        struct Key { SDL_Scancode sdl; unsigned dik, vk; };
        static constexpr Key keys[] = {
            {SDL_SCANCODE_ESCAPE,0x01,0x1b}, {SDL_SCANCODE_RETURN,0x1c,0x0d},
            {SDL_SCANCODE_KP_ENTER,0x9c,0x0d}, {SDL_SCANCODE_SPACE,0x39,0x20},
            {SDL_SCANCODE_UP,0xc8,0x26}, {SDL_SCANCODE_LEFT,0xcb,0x25},
            {SDL_SCANCODE_RIGHT,0xcd,0x27}, {SDL_SCANCODE_DOWN,0xd0,0x28},
            {SDL_SCANCODE_W,0x11,'W'}, {SDL_SCANCODE_A,0x1e,'A'},
            {SDL_SCANCODE_S,0x1f,'S'}, {SDL_SCANCODE_D,0x20,'D'},
            {SDL_SCANCODE_C,0x2e,'C'}, {SDL_SCANCODE_LSHIFT,0x2a,0x10},
            {SDL_SCANCODE_TAB,0x0f,0x09}, {SDL_SCANCODE_BACKSPACE,0x0e,0x08},
        };
        pump();
        directinput.fill(0);
        win32.fill(0);
        const auto* held = SDL_GetKeyboardState(nullptr);
        unsigned mask = 0;
        if (controller) {
            auto button = [&](SDL_GameControllerButton id) {
                return SDL_GameControllerGetButton(controller, id) != 0;
            };
            auto axis = [&](SDL_GameControllerAxis id) {
                return SDL_GameControllerGetAxis(controller, id);
            };
            constexpr int deadzone = 10000;
            if (button(SDL_CONTROLLER_BUTTON_A) || button(SDL_CONTROLLER_BUTTON_START)) mask |= pad::A;
            if (button(SDL_CONTROLLER_BUTTON_B)) mask |= pad::B;
            if (button(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || axis(SDL_CONTROLLER_AXIS_LEFTX) < -deadzone) mask |= pad::Left;
            if (button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || axis(SDL_CONTROLLER_AXIS_LEFTX) > deadzone) mask |= pad::Right;
            if (button(SDL_CONTROLLER_BUTTON_DPAD_UP)) mask |= pad::Up;
            if (button(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) mask |= pad::Down;
            if (axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 4096) mask |= pad::RT;
            if (axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 4096) mask |= pad::LT;
            if (button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) mask |= pad::LB;
            if (button(SDL_CONTROLLER_BUTTON_X)) mask |= pad::X;
            if (button(SDL_CONTROLLER_BUTTON_Y)) mask |= pad::Y;
            if (button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) mask |= pad::RB;
            if (button(SDL_CONTROLLER_BUTTON_BACK)) mask |= pad::View;
            pad::apply(mask, directinput, win32);
        }
        for (const auto& key : keys) if (held[key.sdl]) {
            directinput[key.dik] = 0x80;
            win32[key.vk] = 0x80;
        }
    }
    void destroy(void* n) override { SDL_DestroyWindow(static_cast<SDL_Window*>(n)); }
};
}
std::unique_ptr<WindowBackend> make_sdl2_window() { return std::make_unique<Sdl2Window>(); }
}
