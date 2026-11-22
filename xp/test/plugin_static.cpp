#include <stdexcept>
#include <string>

static struct startup {
    int value;
    startup() : value(37) {}
} initialized;

extern "C" __declspec(dllexport) int xp_static(void) {
    if (initialized.value != 37) return 1;
    try {
        throw std::runtime_error("guest C++");
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()) != "guest C++") return 2;
    }
    return 0;
}
