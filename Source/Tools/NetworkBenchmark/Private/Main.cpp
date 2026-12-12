#include "Benchmark.h"
#include <charconv>
#include <cstdio>
#include <string_view>

namespace
{
    size_t Parse(std::string_view text, size_t limit)
    {
        size_t value = 0;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        if (result.ec != std::errc{} || result.ptr != end || value == 0 || value > limit)
        {
            throw std::invalid_argument("Benchmark argument out of range.");
        }
        return value;
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc >= 5 && argc <= 8)
        {
            const std::string_view role = argv[1];
            const benchmark::Load load
            {
                .Clients = Parse(argv[2], 32),
                .Actors = Parse(argv[3], 1024),
            };
            if (role == "churn" && (argc == 5 || argc == 6) && load.Actors >= load.Clients)
            {
                const auto cycles = Parse(argv[4], 100000);
                if (cycles < 2)
                {
                    throw std::invalid_argument("Churn needs at least two cycles.");
                }
                const auto seed = argc == 6 ? static_cast<uint32_t>(Parse(argv[5], UINT32_MAX)) : 0u;
                benchmark::RunChurn(load, cycles, seed);
                return 0;
            }
            if (role == "clients" && (argc == 5 || argc == 6))
            {
                benchmark::RunClients(load, static_cast<uint16_t>(Parse(argv[4], 65535)), argv[5]);
                return 0;
            }
            if (role == "server" && (argc == 7 || argc == 8))
            {
                const std::string_view mode = argv[6];
                if (mode == "full" || mode == "quantized")
                {
                    benchmark::RunServer(load, Parse(argv[4], 2'592'000), Parse(argv[5], load.Actors),
                        mode == "quantized", argv[7]);
                    return 0;
                }
            }
        }
        throw std::invalid_argument("Use Scripts/BenchmarkNetwork.py to start both processes.");
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
