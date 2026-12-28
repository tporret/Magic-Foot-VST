#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace mastering
{
// MagicFoot streaming adaptation of RigX Ceiling. One linked gain for L/R.
// The detector is centred eight samples back. A 96-sample attack ramp
// finishes before the peak emerges from the 128-sample audio delay.
class Ceiling
{
public:
    static constexpr int latency = 128;
    void prepare(double sampleRate)
    {
        rate = sampleRate;
        for (int p=0; p<3; ++p)
        {
            double sum = 0;
            for (int k=0; k<16; ++k)
            {
                const double x = 3.141592653589793*(k-7-.25*(p+1));
                fir[p][k] = static_cast<float>(std::sin(x)/x*(.42+.5*std::cos(x/8)+.08*std::cos(x/4)));
                sum += fir[p][k];
            }
            for (auto& w : fir[p]) w /= static_cast<float>(sum);
        }
        reset();
    }

    void reset() noexcept
    {
        pipeline = {};
        history.fill(1.f);
        first = end = time = cursor = 0;
        gainSum = ramp;
        gain = applied = 1;
    }

    void configure(float db, float ms) noexcept
    {
        limit = std::pow(10.f, std::clamp(db,-12.f,0.f)*.05f);
        release = static_cast<float>(-std::expm1(-1000.0/(rate*std::clamp(ms,10.f,1500.f))));
    }

    float tick(float& left, float& right) noexcept
    {
        float peak = 0;
        for (int ch=0; ch<2; ++ch)
        {
            auto& data = pipeline[ch];
            data[time&255] = ch ? right : left;
            peak = std::max(peak,std::abs(data[(time-8)&255]));
            for (const auto& phase : fir)
            {
                float y = 0;
                for (int k=0; k<16; ++k) y += phase[k]*data[(time-k)&255];
                peak = std::max(peak,std::abs(y));
            }
        }
        // Monotone deque holds the peak through the full detector support.
        while (first != end && time-queue[first&255].stamp > latency) ++first;
        while (first != end && queue[(end-1)&255].value <= peak) --end;
        queue[end++&255] = {peak,time};
        const float target = std::min(1.f,limit*.997f/std::max(queue[first&255].value,1.e-9f));
        gain = std::min(target,gain+release*(target-gain));
        gainSum += static_cast<double>(gain)-history[cursor];
        history[cursor] = gain;
        cursor = (cursor+1)%ramp;
        applied = static_cast<float>(gainSum/ramp);
        left = std::clamp(applied*pipeline[0][(time-latency)&255],-limit,limit);
        right = std::clamp(applied*pipeline[1][(time-latency)&255],-limit,limit);
        ++time;
        return applied;
    }

private:
    static constexpr int ramp = 96;
    struct Peak { float value; std::uint64_t stamp; };
    std::array<Peak,256> queue {};
    std::array<std::array<float,256>,2> pipeline {};
    std::array<float,ramp> history {};
    float fir[3][16] {};
    std::uint64_t time = 0, first = 0, end = 0, cursor = 0;
    double rate = 48000, gainSum = ramp;
    float applied = 1, gain = 1, limit = .89125094f, release = .0002f;
};
}
