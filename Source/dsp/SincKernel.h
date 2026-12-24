#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace dsp
{
struct SincKernel
{
    static constexpr int halfKernel = 32, phases = 256, historySize = 512;
    static void makeKernel(std::vector<float>& table, double cutoff)
    {
        constexpr double pi = 3.14159265358979323846;
        constexpr int taps = 2 * halfKernel;
        table.resize((phases + 1) * taps);
        for (int phase = 0; phase <= phases; ++phase)
        {
            double sum = 0;
            for (int tap = 0; tap < taps; ++tap)
            {
                const auto x = tap - halfKernel + 1 - static_cast<double>(phase) / phases;
                const auto a = pi * x / halfKernel;
                const auto window = 0.42 + 0.5 * std::cos(a) + 0.08 * std::cos(2 * a);
                const auto sinc = std::abs(x) < 1.0e-12 ? 2 * cutoff : std::sin(2 * pi * cutoff * x) / (pi * x);
                table[static_cast<std::size_t>(phase * taps + tap)] = static_cast<float>(sinc * window);
                sum += sinc * window;
            }
            for (int tap = 0; tap < taps; ++tap)
                table[static_cast<std::size_t>(phase * taps + tap)] /= static_cast<float>(sum);
        }
    }

    static float interpolate(const std::array<float, historySize>& history,
                             std::int64_t newest, double position, const std::vector<float>& kernel)
    {
        constexpr int taps = 2 * halfKernel;
        const auto integer = static_cast<std::int64_t>(std::floor(position));
        const auto phase = (position - static_cast<double>(integer)) * phases;
        const auto firstPhase = std::min(phases - 1, static_cast<int>(phase));
        const auto fraction = static_cast<float>(phase - firstPhase);
        const auto* first = kernel.data() + firstPhase * taps;
        const auto* second = first + taps;
        float result = 0;
        for (int tap = 0; tap < taps; ++tap)
        {
            const auto index = integer + tap - halfKernel + 1;
            if (index >= 0 && index <= newest && newest - index < historySize)
                result += history[static_cast<std::size_t>(index) % historySize]
                    * (first[tap] + fraction * (second[tap] - first[tap]));
        }
        return result;
    }
};
}
