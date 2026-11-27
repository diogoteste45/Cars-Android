#include "hle.hpp"
#include "software_d3d9.hpp"
#include <cstdlib>

namespace {
struct Window final : dfd::hle::WindowBackend {
    void* create(const char*, int, int, int, int) override { return this; }
    void pump() override {}
    void destroy(void*) override {}
};

bool inspect(const std::uint32_t* frame, unsigned width, unsigned height, void* count) {
    if (width != 640 || height != 480) return false;
    const auto i = (*static_cast<unsigned*>(count))++;
    return (frame[100 * width + 100] & 0xffffffu) == 0x00ff00u &&
           (frame[0] & 0xffffffu) == ((2 * i) << 16 | (255 - 2 * i));
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    setenv("DFD_VERIFY", "1", 1);
    setenv("DFD_VERIFY_TRIANGLE", "1", 1);
    setenv("DFD_EXPECT_MUL", "2", 1);
    unsigned frames = 0;
    Window window;
    dfd::software::set_present(inspect, &frames);
    const int result = dfd::hle::run_guest(argv[1], "", window);
    return result == 0 && frames == 90 ? 0 : 1;
}
