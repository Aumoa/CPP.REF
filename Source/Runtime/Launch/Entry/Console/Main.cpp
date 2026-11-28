#include "Launch.h"

int main(int argc, char* argv[])
{
    return libe::LaunchApplication(argc > 0
        ? std::span<const char* const>(argv + 1, static_cast<std::size_t>(argc - 1))
        : std::span<const char* const>());
}
