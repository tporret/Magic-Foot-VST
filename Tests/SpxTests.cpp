#include "SpxPresets.h"
#include "dsp/SpxEffects.h"
#include "SpxTestFixtures.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
#include <vector>

namespace
{
thread_local bool trackAllocations = false;
thread_local std::size_t allocationCount = 0;
}

void* operator new(std::size_t size)
{
    if (trackAllocations) ++allocationCount;
    if (auto* memory = std::malloc(std::max(std::size_t { 1 }, size))) return memory;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }

namespace
{
constexpr double pi = 3.14159265358979323846;
using Audio = std::array<std::vector<float>, 2>;

Audio signal(double rate, double seconds, double frequency = 0, double burstSeconds = 0)
{
    const auto size = static_cast<std::size_t>(rate * seconds);
    Audio audio { std::vector<float>(size), std::vector<float>(size) };
    if (frequency == 0)
        audio[0][0] = 0.5f;
    else
        for (std::size_t i = 0; i < size; ++i)
            if (burstSeconds == 0 || static_cast<double>(i) / rate < burstSeconds)
                audio[0][i] = 0.3f * static_cast<float>(std::sin(2 * pi * frequency * static_cast<double>(i) / rate));
    audio[1] = audio[0];
    return audio;
}

void process(spx::Effects& engine, Audio& audio, const spx::Values& values, int block = 128,
             int inputs = 2, int outputs = 2)
{
    for (std::size_t offset = 0; offset < audio[0].size(); offset += static_cast<std::size_t>(block))
    {
        float* channels[] { audio[0].data() + offset, audio[1].data() + offset };
        engine.process(channels, inputs, outputs,
                       std::min(block, static_cast<int>(audio[0].size() - offset)), values);
    }
}

Audio render(const Audio& source, double rate, const spx::Values& values, int block = 128)
{
    auto audio = source;
    spx::Effects engine;
    engine.prepare(rate, values);
    process(engine, audio, values, block);
    return audio;
}

double energy(const Audio& audio, std::size_t start, std::size_t end)
{
    double sum = 0;
    for (const auto& channel : audio)
        for (auto i = start; i < std::min(end, channel.size()); ++i)
            sum += static_cast<double>(channel[i]) * channel[i];
    return sum;
}

double tonePower(const Audio& audio, double rate, double frequency, std::size_t start)
{
    double real = 0, imaginary = 0;
    for (auto i = start; i < audio[0].size(); ++i)
    {
        const auto angle = 2 * pi * frequency * static_cast<double>(i) / rate;
        real += audio[0][i] * std::cos(angle);
        imaginary += audio[0][i] * std::sin(angle);
    }
    return real * real + imaginary * imaginary;
}

bool testClockSleep()
{
    auto v = spx::defaultValues();
    v[spx::modEnabled] = 1;
    v[spx::modMode] = 0;
    v[spx::revEnabled] = v[spx::vintageClock] = 0;
    spx::Effects fx;
    fx.prepare(48000, v);
    float l[128]{}, r[128]{};
    float* channels[] {l,r};
    auto render = [&](int blocks, float input)
    {
        while (blocks-- > 0)
        {
            std::fill_n(l,128,input);
            std::fill_n(r,128,input);
            fx.process(channels,2,2,128,v);
        }
    };
    render(1,0.1f);
    if (!fx.clockRunning(false,false) || fx.clockRunning(false,true)) return false;
    v[spx::vintageClock] = 1;
    render(1,0.1f);
    if (!fx.clockRunning(false,false) || !fx.clockRunning(false,true)) return false;
    render(100,0.1f);
    if (fx.clockRunning(false,false) || !fx.clockRunning(false,true)) return false;
    v[spx::modEnabled] = 0;
    render(80,0.1f);
    if (!fx.clockRunning(false,true)) return false;
    render(650,0.1f);
    if (fx.clockRunning(false,true)) return false;
    v[spx::modEnabled] = 1;
    for (int i=0;i<100;++i)
    {
        render(1,0);
        for (int j=0;j<128;++j)
            if (l[j] != 0 || r[j] != 0) return false;
    }
    return fx.clockRunning(false,true);
}

bool testBypass()
{
    const auto source = signal(48000, 0.1, 773);
    auto values = spx::defaultValues();
    if (render(source, 48000, values) != source) return false;
    values[spx::modEnabled] = values[spx::revEnabled] = 1;
    values[spx::modMix] = values[spx::revMix] = 0;
    if (render(source, 48000, values) != source) return false;
    spx::Effects engine;
    engine.prepare(48000, values);
    auto mono = source;
    std::fill(mono[1].begin(), mono[1].end(), 9.0f);
    process(engine, mono, values, 128, 1, 2);
    return mono == source;
}

bool testResetAndBlocks()
{
    const auto source = signal(48000, 0.3, 193);
    auto values = spx::defaultValues();
    values[spx::modEnabled] = values[spx::revEnabled] = 1;
    values[spx::modDepth] = 85;
    values[spx::vintageClock] = 1;
    spx::Effects engine;
    engine.prepare(48000, values);
    auto first = source, second = source;
    process(engine, first, values, 17);
    engine.reset();
    process(engine, second, values, 257);
    return first == second && energy(first, 0, first[0].size()) > 0;
}

bool testChorusDelay()
{
    constexpr double rate = 44100;
    const auto impulse = signal(rate, 0.05);
    auto values = spx::defaultValues();
    values[spx::modEnabled] = 1;
    values[spx::modMode] = 4;
    values[spx::modMix] = 100;
    values[spx::modDepth] = 0;
    const auto peakAt = [&](float delayMs)
    {
        values[spx::modDelay] = delayMs;
        const auto audio = render(impulse, rate, values);
        const auto& left = audio[0];
        const auto peak = std::max_element(left.begin(), left.end());
        return *peak > 0.05f ? static_cast<int>(peak - left.begin()) : -1;
    };
    const auto early = peakAt(2), late = peakAt(28);
    return early >= 0 && std::abs((late - early) - 0.026 * rate) <= 1;
}

bool testModHighPassThru()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = 1;
    values[spx::modMode] = 2;
    values[spx::modDepth] = 0;
    values[spx::modMix] = 100;
    values[spx::symHighPass] = 800;
    spx::Effects engine;
    engine.prepare(44100, values);
    const Audio dc { std::vector<float>(11025, 0.1f), std::vector<float>(11025, 0.1f) };
    auto filtered = dc, thru = dc;
    process(engine, filtered, values);
    values[spx::symHighPass] = 0;
    process(engine, thru, values);
    Audio silence { std::vector<float>(4096), std::vector<float>(4096) };
    process(engine, silence, values);
    auto previous = filtered[0].back();
    for (const auto sample : thru[0])
    {
        if (std::abs(sample - previous) > 0.002f) return false;
        previous = sample;
    }
    return std::abs(filtered[0].back()) < 1e-5f && std::abs(previous - 0.1f) < 1e-5f
        && energy(silence, 1024, 4096) < 1e-10;
}

bool testClockBandwidth()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = 1;
    values[spx::modMode] = 2;
    values[spx::modDepth] = 0;
    values[spx::modMix] = 100;
    const auto low = signal(48000, 0.15, 1000);
    const auto high = signal(48000, 0.15, 14000);
    const auto modernLow = render(low, 48000, values);
    const auto modernHigh = render(high, 48000, values);
    values[spx::vintageClock] = 1;
    const auto vintageLow = render(low, 48000, values);
    const auto vintageHigh = render(high, 48000, values);
    const auto base = energy(low, 1000, low[0].size());
    const auto lowRatio = energy(vintageLow, 1000, low[0].size()) / base;
    const auto modernRatio = energy(modernLow, 1000, low[0].size()) / base;
    const auto highRatio = energy(vintageHigh, 1000, high[0].size())
        / energy(modernHigh, 1000, high[0].size());
    std::cout << "Clock: 1k energy modern=" << modernRatio << " vintage=" << lowRatio
              << ", vintage/modern 14k=" << highRatio << '\n';
    return lowRatio > 0.98 && lowRatio < 1.02 && modernRatio > 0.98 && modernRatio < 1.02
        && highRatio < 0.001;
}

bool testPitch()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = 1;
    values[spx::modMode] = 3;
    values[spx::modMix] = 100;
    values[spx::pitch1] = 12;
    values[spx::fine1] = 0;
    values[spx::pitchLevel2] = 0;
    const auto audio = render(signal(44100, 0.6, 440), 44100, values);
    const auto shifted = tonePower(audio, 44100, 880, 8820);
    const auto original = tonePower(audio, 44100, 440, 8820);
    std::cout << "Pitch: 880/440 power=" << shifted / std::max(1.0e-12, original) << '\n';
    return shifted > 100 * original && shifted > 10;
}

bool testEnhancedModulation()
{
    for (double rate : {44100., 48000., 96000.})
    {
        auto v = spx::defaultValues();
        v[spx::modEnabled] = 1;
        v[spx::modMix] = 100;
        v[spx::modMode] = 3;
        v[spx::pitchEngine] = 1;
        v[spx::pitch1] = 12;
        v[spx::fine1] = 0;
        v[spx::pitchLevel2] = 0;
        auto source = signal(rate, 0.6, 440);
        const auto hq = render(source, rate, v, 127);
        const auto start = static_cast<std::size_t>(rate*0.2);
        const auto up = tonePower(hq,rate,880,start);
        if (!(up > 10 && up > 100*tonePower(hq,rate,440,start))) return false;

        v[spx::pitchEngine] = 2;
        v[spx::pitch1] = 0;
        v[spx::fine1] = -8;
        v[spx::pitchLevel2] = 100;
        const auto difference = [](const Audio& a)
        {
            double power = 0;
            for (std::size_t i=0; i<a[0].size(); ++i)
            {
                const double d = a[0][i]-a[1][i];
                power += d*d;
            }
            return power;
        };
        if (!(difference(render(source,rate,v)) > 1)) return false;
        v[spx::microWidth] = 0;
        if (difference(render(source,rate,v)) != 0) return false;
        v[spx::microCross] = 100;
        v[spx::pitchFeedback1] = 99;
        v[spx::pitchFeedback2] = -99;
        spx::Effects fx;
        fx.prepare(rate,v);
        allocationCount = 0;
        trackAllocations = true;
        process(fx,source,v);
        v[spx::pitchDelay1] = 1000;
        process(fx,source,v);
        v[spx::pitchEngine] = 1;
        process(fx,source,v);
        trackAllocations = false;
        if (allocationCount || !std::isfinite(energy(source,0,source[0].size()))) return false;

        v[spx::modMode] = 1;
        v[spx::modDepth] = 80;
        source = signal(rate, 0.3, 523);
        for (int i=1; i<=4; ++i)
        {
            v[spx::phaseStages] = static_cast<float>(i);
            v[spx::phaseVoice] = static_cast<float>(i%2);
            v[spx::modFeedback] = i%2 ? -95.f : 95.f;
            v[spx::phaseOffset] = 0;
            if (difference(render(source,rate,v)) != 0) return false;
            v[spx::phaseOffset] = 120;
            fx.prepare(rate,v);
            auto a = source;
            trackAllocations = true;
            process(fx,a,v,63);
            trackAllocations = false;
            if (allocationCount || !(difference(a) > 1) || a != render(source,rate,v,256)) return false;
        }
    }
    return true;
}

bool testInfinity()
{
    for (double rate : {44100., 48000., 96000.})
    {
        auto v = spx::defaultValues();
        v[spx::revEnabled] = v[spx::revEngine] = 1;
        v[spx::revMix] = v[spx::revErBalance] = 100;
        v[spx::revTime] = 37;
        v[spx::vintageClock] = rate == 48000 ? 1.f : 0.f;
        const auto n = static_cast<std::size_t>(rate);
        auto burst = signal(rate, .6, 330);
        auto silence = signal(rate,1);
        silence[0][0] = silence[1][0] = 0;
        auto early = silence, late = silence, release = silence, reset = silence;
        auto solo = signal(rate,1,880);
        spx::Effects fx;
        fx.prepare(rate,v);
        allocationCount = 0;
        trackAllocations = true;
        process(fx,burst,v,63);
        v[spx::infinityFreeze] = 1;
        process(fx,early,v,127);
        v[spx::vintageClock] = 1-v[spx::vintageClock];
        v[spx::infinitySize] = 200;
        process(fx,solo,v);
        process(fx,late,v);
        trackAllocations = false;
        const double first = energy(early,n/4,n), last = energy(late,n/4,n);
        std::cout << "Infinity " << rate << " Hz held energy " << first << " -> " << last << '\n';
        if (allocationCount || !std::isinf(spx::Effects::tailSeconds(v))
            || !(first > .001 && last > first*.5 && last < first*2)) return false;
        // Once settled, input must be excluded even at full wet.
        if (tonePower(solo,rate,880,n/4) > .001 * n * energy(solo,n/4,n)) return false;
        double stereo = 0;
        for (std::size_t i=0;i<n;++i)
        {
            const auto d = late[0][i]-late[1][i];
            stereo += d*d;
            if (!(std::abs(late[0][i]) < 1.05f && std::abs(late[1][i]) < 1.05f)) return false;
        }
        if (!(stereo > .001)) return false;
        v[spx::infinityFreeze] = 0;
        v[spx::revTime] = 0;
        process(fx,release,v);
        if (!std::isfinite(spx::Effects::tailSeconds(v))
            || !(energy(release,n/2,n) < last*.01)) return false;
        process(fx,burst,v);
        fx.reset();
        process(fx,reset,v);
        if (energy(reset,0,n) != 0) return false;
        // The host may see infinity, but the internal bypass drain must end.
        v[spx::infinityFreeze] = 1;
        v[spx::revEnabled] = 0;
        if (!std::isfinite(spx::Effects::tailSeconds(v))) return false;
        for (int k=0; k<2; ++k) process(fx,reset,v);
        if (fx.clockRunning(true,false) || fx.clockRunning(true,true)) return false;
    }
    return true;
}

bool testReverbDecayAndGate()
{
    auto values = spx::defaultValues();
    values[spx::revEnabled] = 1;
    values[spx::revMix] = 100;
    values[spx::revPreDelay] = 0;
    values[spx::revErBalance] = 100;
    values[spx::revTime] = 0;
    auto source = signal(44100, 1.4);
    const auto shortTail = render(source, 44100, values);
    values[spx::revTime] = 37; // Four seconds, not a linear normalized time.
    const auto longTail = render(source, 44100, values);
    const auto shortEnergy = energy(shortTail, 22050, source[0].size());
    const auto longEnergy = energy(longTail, 22050, source[0].size());
    values[spx::revMode] = 2;
    values[spx::revRoomSize] = 1;
    values[spx::revFeedback] = 0;
    const auto gated = render(source, 44100, values);
    values[spx::revMode] = 3;
    const auto reverse = render(source, 44100, values);
    std::cout << "Reverb: short/long late energy=" << shortEnergy << "/" << longEnergy << '\n';
    return longEnergy > shortEnergy * 100
        && energy(gated, 0, 6615) > 0 && energy(gated, 6615, gated[0].size()) < 1.0e-12
        && energy(reverse, 2205, 5000) > energy(reverse, 0, 2205);
}

bool testModesAndAutomation()
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto values = spx::defaultValues();
        values[spx::modEnabled] = values[spx::revEnabled] = 1;
        values[spx::revLowRatio] = 2.4f;
        values[spx::revTime] = 83;
        values[spx::pitchFeedback1] = -99;
        values[spx::pitchFeedback2] = 99;
        auto audio = signal(rate, 0.7, 173);
        spx::Effects engine;
        engine.prepare(rate, values);
        for (std::size_t offset = 0, iteration = 0; offset < audio[0].size(); offset += 64, ++iteration)
        {
            if (iteration % 100 == 0)
            {
                values[spx::modMode] = static_cast<float>((iteration / 100) % 6);
                values[spx::revMode] = static_cast<float>((iteration / 100) % 4);
                values[spx::vintageClock] = 1 - values[spx::vintageClock];
                values[spx::modDepth] = iteration % 200 == 0 ? 100.0f : 0.0f;
            }
            float* channels[] { audio[0].data() + offset, audio[1].data() + offset };
            engine.process(channels, 2, 2, std::min(64, static_cast<int>(audio[0].size() - offset)), values);
        }
        for (const auto& channel : audio)
            for (const auto value : channel)
                if (!std::isfinite(value) || std::abs(value) > 8)
                    return false;
    }
    return true;
}

bool testDampingAndEq()
{
    auto values = spx::defaultValues();
    values[spx::revEnabled] = 1;
    values[spx::revMix] = values[spx::revErBalance] = 100;
    values[spx::revPreDelay] = 0;
    values[spx::revHighRatio] = 1;
    const auto source = signal(44100, 0.8, 8000, 0.02);
    const auto bright = render(source, 44100, values);
    values[spx::revHighRatio] = 0.1f;
    const auto dark = render(source, 44100, values);
    const auto ratio = energy(dark, 11025, source[0].size()) / energy(bright, 11025, source[0].size());
    std::cout << "Damping: dark/bright 8k late energy=" << ratio << '\n';
    if (ratio > 0.25) return false;
    values = spx::defaultValues();
    values[spx::modEnabled] = 1;
    values[spx::modMode] = 2;
    values[spx::modMix] = 100;
    values[spx::modDepth] = 0;
    const auto tone = signal(44100, 0.15, spx::physicalValue(spx::peakFrequency, values[spx::peakFrequency]));
    const auto flat = render(tone, 44100, values);
    values[spx::peakGain] = 12;
    const auto boosted = render(tone, 44100, values);
    const auto gain = energy(boosted, 2205, tone[0].size()) / energy(flat, 2205, tone[0].size());
    return gain > 15 && gain < 17;
}

bool testParallelAndAllocation()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = values[spx::revEnabled] = 1;
    values[spx::routing] = 1;
    const auto source = signal(44100, 0.25, 197);
    const auto parallel = render(source, 44100, values);
    values[spx::revEnabled] = 0;
    values[spx::routing] = 0;
    const auto modulation = render(source, 44100, values);
    values[spx::modEnabled] = 0;
    values[spx::revEnabled] = 1;
    const auto reverb = render(source, 44100, values);
    // Default mixes (50% + 25%) stay under full wet, so each branch keeps its own Mix: out = mod + rev - dry.
    for (std::size_t channel = 0; channel < 2; ++channel)
        for (std::size_t i = 0; i < source[0].size(); ++i)
            if (std::abs(parallel[channel][i] - (modulation[channel][i] + reverb[channel][i] - source[channel][i])) > 0.00001f)
                return false;
    values[spx::modEnabled] = 1;
    spx::Effects engine;
    engine.prepare(44100, values);
    auto audio = source;
    allocationCount = 0;
    trackAllocations = true;
    process(engine, audio, values, 64);
    trackAllocations = false;
    return allocationCount == 0;
}

using spxTest::raw;
using spxTest::symphonicPatch;
using spxTest::message;

bool testPresetMapping()
{
    auto patch = symphonicPatch();
    spx::Values values {};
    std::string error;
    if (!spx::mapPatch(patch, values, error) || !error.empty()
        || std::abs(values[spx::modRate] - 40) > 0.0001f || std::abs(values[spx::modDelay] - 432.1f) > 0.001f
        || values[spx::modWave] != 1 || values[spx::modMix] != 73
        || values[spx::lowShelfGain] != 12 || values[spx::peakGain] != -12)
        return false;
    const auto before = values;
    raw(patch, 0x12, 101, 2);
    if (spx::mapPatch(patch, values, error) || error.empty() || values != before) return false;
    patch = {};
    patch.effectKind = patch.data[1] = 9;
    raw(patch, 0, 5, 2);
    raw(patch, 0x14, 67, 2);
    raw(patch, 0x1e, 23);
    raw(patch, 0x23, 101);
    raw(patch, 0x28, 100);
    if (!spx::mapPatch(patch, values, error) || values[spx::revTime] != 67
        || std::abs(values[spx::revLowRatio] - 2.4f) > 0.0001f
        || spx::physicalValue(spx::revTime, values[spx::revTime]) != 20
        || spx::physicalValue(spx::revLowPass, values[spx::revLowPass]) != 0)
        return false;
    for (const auto kind : { 0x0a, 0x0b, 0x0c })
    {
        patch = {};
        patch.effectKind = patch.data[1] = static_cast<std::uint8_t>(kind);
        raw(patch, 0x10, 1234, 2);
        raw(patch, 0x12, 49, 2);
        raw(patch, 0x14, 199, 2);
        raw(patch, 0x16, 1);
        raw(patch, 0x22, 18);
        raw(patch, 0x25, 9);
        raw(patch, 0x27, 101);
        if (!spx::mapPatch(patch, values, error) || values[spx::revFeedback] != -50
            || values[spx::revErNumber] != 19 || values[spx::revMode] != static_cast<float>(kind - 9)
            || std::abs(values[spx::revRoomSize] - 20) > 0.0001f)
            return false;
    }
    patch = {};
    patch.effectKind = patch.data[1] = 0x19;
    raw(patch, 0, 198, 2);
    raw(patch, 0x10, 1234, 2);
    raw(patch, 0x12, 0, 2);
    raw(patch, 0x14, 10000, 2);
    raw(patch, 0x16, 9);
    raw(patch, 0x1e, 24);
    raw(patch, 0x1f, 100);
    raw(patch, 0x20, 75);
    raw(patch, 0x21, 126);
    if (!spx::mapPatch(patch, values, error) || values[spx::modMode] != 3
        || values[spx::pitch1] != 12 || values[spx::fine1] != 50 || values[spx::pitchLevel1] != 50
        || values[spx::pitchPan1] != 63 || values[spx::pitchFeedback1] != -99
        || values[spx::pitchFeedback2] != 99 || values[spx::pitchDelay2] != 1000)
        return false;
    return true;
}

bool testCombinedMapping()
{
    for (const bool serial : { false, true })
    {
        auto patch = spxTest::combinedPatch(serial);
        spx::CombinedPatch values;
        std::string error;
        if (!spx::mapCombinedPatch(patch, values, error) || !error.empty()
            || values.serial != serial || values.delayLeftMs != 100 || values.delayRightMs != 150
            || values.feedbackTimeMs != 200 || std::abs(values.feedback + 0.5f) > 0.0001f
            || values.mix != 1 || values.balance != 0.5f
            || values.reverb[spx::revPreDelay] != 10 || values.reverb[spx::revTime] != 17
            || std::abs(values.reverb[spx::revHighRatio] - 0.6f) > 0.0001f)
            return false;
        const auto before = values.feedback;
        raw(patch, 0x2b, 11);
        if (spx::mapCombinedPatch(patch, values, error) || error.empty() || values.feedback != before)
            return false;
    }
    return true;
}

bool testWetOnlyReverbTransition()
{
    auto values = spx::defaultValues();
    values[spx::revEnabled] = 1;
    values[spx::revMix] = 100;
    spx::Effects engine;
    engine.prepare(48000, values);
    values[spx::revType] = 1;
    std::array<float, 257> left {}, right {};
    left.back() = right.back() = 1;
    float* channels[] { left.data(), right.data() };
    allocationCount = 0;
    trackAllocations = true;
    engine.process(channels, 2, 2, static_cast<int>(left.size()), values, true);
    trackAllocations = false;
    return allocationCount == 0 && std::abs(left.back()) < 0.00001f
        && std::abs(right.back()) < 0.00001f;
}

bool testSysEx()
{
    const auto patch = symphonicPatch();
    auto bytes = spxTest::dump(patch);
    std::vector<Ub99Bank::Patch> patches;
    std::string error;
    if (!spx::parseSysEx(bytes.data(), bytes.size(), patches, error)
        || patches.size() != 1 || patches[0].data != patch.data)
        return false;
    const auto validBytes = bytes;
    bytes[30] ^= 1;
    if (spx::parseSysEx(bytes.data(), bytes.size(), patches, error) || error.empty()
        || patches.size() != 1 || patches[0].data != patch.data) return false;
    bytes = validBytes;
    bytes.resize(bytes.size() - 15);
    if (spx::parseSysEx(bytes.data(), bytes.size(), patches, error)) return false;
    bytes = validBytes;
    bytes[2] = 0;
    if (spx::parseSysEx(bytes.data(), bytes.size(), patches, error)) return false;
    bytes.clear();
    message(bytes, 0x30, 0, 0);
    bytes.insert(bytes.end(), validBytes.begin(), validBytes.end());
    if (spx::parseSysEx(bytes.data(), bytes.size(), patches, error)) return false;
    message(bytes, 0x30, 0x10, 0);
    return spx::parseSysEx(bytes.data(), bytes.size(), patches, error);
}

double sideEnergy(const Audio& audio, std::size_t start)
{
    double sum = 0;
    for (auto i = start; i < audio[0].size(); ++i)
        sum += static_cast<double>(audio[0][i] - audio[1][i]) * (audio[0][i] - audio[1][i]);
    return sum;
}

// Max/min ratio of left-channel RMS over 10 ms frames (a 1 kHz tone spans whole periods per frame).
double rmsSpread(const Audio& audio, std::size_t start, std::size_t frame)
{
    double lowest = 1.0e30, highest = 0;
    for (auto offset = start; offset + frame <= audio[0].size(); offset += frame)
    {
        double sum = 0;
        for (auto i = offset; i < offset + frame; ++i) sum += static_cast<double>(audio[0][i]) * audio[0][i];
        lowest = std::min(lowest, sum);
        highest = std::max(highest, sum);
    }
    return std::sqrt(highest / std::max(lowest, 1.0e-30));
}

bool testSymphonicStereo()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = 1;
    values[spx::modMode] = 0;
    values[spx::modMix] = 100;
    values[spx::modRate] = 3;
    values[spx::modDepth] = 80;
    const auto source = signal(48000, 1.0, 1000);
    const auto start = static_cast<std::size_t>(4800);
    const auto modulated = render(source, 48000, values);
    if (sideEnergy(source, 0) != 0 || sideEnergy(modulated, start) < 1.0e-3 * energy(modulated, start, source[0].size())
        || rmsSpread(modulated, start, 480) < 1.05)
        return false;
    values[spx::modDepth] = 0;
    const auto still = render(source, 48000, values);
    if (rmsSpread(still, start, 480) > 1.005) return false;
    // Wet HPF / LPF damping only touches the modulation path.
    values[spx::modDepth] = 80;
    values[spx::symLowPass] = 300;
    const auto damped = render(source, 48000, values);
    return energy(damped, start, source[0].size()) < 0.25 * energy(modulated, start, source[0].size());
}

bool testReverbSymphonicParallel()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = values[spx::revEnabled] = 1;
    values[spx::routing] = 3;
    values[spx::parallelMix] = 80;
    values[spx::parallelBalance] = 40;
    values[spx::modDepth] = 70;
    const auto source = signal(44100, 0.4, 330, 0.2);
    const auto both = render(source, 44100, values);
    values[spx::revEnabled] = 0;
    const auto symOnly = render(source, 44100, values);
    values[spx::revEnabled] = 1;
    values[spx::modEnabled] = 0;
    const auto revOnly = render(source, 44100, values);
    // out = dry + sym * symWet(dry) + rev * revWet(dry): Symphonic wet never reaches the reverb input.
    double error = 0;
    for (std::size_t channel = 0; channel < 2; ++channel)
        for (std::size_t i = 0; i < source[0].size(); ++i)
            error = std::max(error, static_cast<double>(std::abs(
                both[channel][i] + source[channel][i] - symOnly[channel][i] - revOnly[channel][i])));
    if (error > 1.0e-5 || energy(symOnly, 0, source[0].size()) == energy(source, 0, source[0].size())
        || energy(revOnly, 0, source[0].size()) == energy(source, 0, source[0].size()))
        return false;
    // Serial routing feeds the Symphonic wet into the reverb, so the identity must break there.
    values[spx::modEnabled] = 1;
    values[spx::routing] = 0;
    values[spx::modMix] = values[spx::revMix] = 50;
    const auto serial = render(source, 44100, values);
    error = 0;
    for (std::size_t i = 0; i < source[0].size(); ++i)
        error = std::max(error, static_cast<double>(std::abs(serial[0][i] + source[0][i] - symOnly[0][i] - revOnly[0][i])));
    return error > 1.0e-3;
}

Audio renderAmp(const Audio& source, const amp::Values& values, int block = 128)
{
    auto audio = source;
    amp::Engine engine;
    engine.prepare(48000, values);
    for (std::size_t offset = 0; offset < audio[0].size(); offset += static_cast<std::size_t>(block))
    {
        float* channels[] { audio[0].data() + offset, audio[1].data() + offset };
        engine.process(channels, 2, 2, std::min(block, static_cast<int>(audio[0].size() - offset)), values);
    }
    return audio;
}

amp::Values ampTestValues()
{
    auto values = amp::defaultValues();
    values[amp::enabled] = 1;
    values[amp::type] = 8; // Clean 1: level-dependent saturation
    values[amp::gain] = 4;
    values[amp::cabinet] = 0;
    return values;
}

double harmonicRatio(const Audio& audio, double frequency, std::size_t start)
{
    double harmonics = 0;
    for (int n = 2; n <= 7; ++n) harmonics += tonePower(audio, 48000, frequency * n, start);
    return harmonics / tonePower(audio, 48000, frequency, start);
}

bool testAmpEqOrdering()
{
    const auto source = signal(48000, 0.5, 250);
    const auto start = static_cast<std::size_t>(9600);
    auto values = ampTestValues();
    const auto flat = renderAmp(source, values);
    auto pre = values;
    pre[amp::preEq2Freq] = 250;
    pre[amp::preEq2Gain] = 12;
    const auto preBoost = renderAmp(source, pre);
    // Pre-EQ drives the nonlinearity harder: more harmonics, and H1 grows by less than the linear 12 dB.
    const auto flatRatio = harmonicRatio(flat, 250, start), preRatio = harmonicRatio(preBoost, 250, start);
    const auto preFundamental = tonePower(preBoost, 48000, 250, start) / tonePower(flat, 48000, 250, start);
    if (!(flatRatio > 1.0e-6) || preRatio < 2 * flatRatio || preFundamental > 0.8 * std::pow(10.0, 1.2))
        return false;
    // Post-EQ is linear after saturation: identical to filtering the flat render with the same peak.
    auto post = values;
    post[amp::postEq2Freq] = 250;
    post[amp::postEq2Gain] = 12;
    post[amp::postEq2Q] = 2;
    const auto postBoost = renderAmp(source, post);
    amp::Engine::Biquad peak;
    peak.set(48000, amp::Engine::Biquad::Kind::peak, 250, 12, 2);
    double error = 0, peakLevel = 0;
    for (std::size_t i = 0; i < source[0].size(); ++i)
    {
        const auto expected = peak.process(flat[0][i]);
        error = std::max(error, static_cast<double>(std::abs(expected - postBoost[0][i])));
        peakLevel = std::max(peakLevel, static_cast<double>(std::abs(expected)));
    }
    return error < 1.0e-4 * std::max(1.0, peakLevel) && postBoost[0] == postBoost[1];
}

bool testAmpSafety()
{
    const auto source = signal(48000, 0.3, 147);
    auto values = ampTestValues();
    values[amp::enabled] = 0;
    if (renderAmp(source, values) != source) return false;
    values[amp::enabled] = 1;
    values[amp::cabinet] = 3;
    values[amp::gateThreshold] = 2;
    std::array<Audio, 2> renders;
    amp::Engine engine;
    engine.prepare(48000, values);
    for (std::size_t pass = 0; pass < 2; ++pass)
    {
        auto audio = source;
        const auto block = pass == 0 ? 17 : 256;
        allocationCount = 0;
        trackAllocations = true;
        for (std::size_t offset = 0; offset < audio[0].size(); offset += static_cast<std::size_t>(block))
        {
            float* channels[] { audio[0].data() + offset, audio[1].data() + offset };
            engine.process(channels, 2, 2, std::min(block, static_cast<int>(audio[0].size() - offset)), values);
        }
        trackAllocations = false;
        if (allocationCount != 0) return false;
        renders[pass] = std::move(audio);
        engine.reset();
    }
    if (renders[0] != renders[1]) return false;
    for (const auto& channel : renders[0])
        for (const auto sample : channel)
            if (!std::isfinite(sample)) return false;
    // Distinct voicings, and a bypassed speaker sim changes the spectrum.
    auto fuzz = values, overdrive = values, noCab = values;
    fuzz[amp::type] = 11;
    overdrive[amp::type] = 15;
    noCab[amp::cabinet] = 0;
    if (renderAmp(source, fuzz) == renderAmp(source, overdrive) || renderAmp(source, noCab) == renders[0])
        return false;
    auto extreme = values;
    extreme[amp::gain] = extreme[amp::master] = 10;
    extreme[amp::preEq1Gain] = extreme[amp::postEq1Gain] = 12;
    auto loud = source;
    for (auto& channel : loud) for (auto& sample : channel) sample *= 3;
    for (const auto& channel : renderAmp(loud, extreme))
        for (const auto sample : channel)
            if (!std::isfinite(sample) || std::abs(sample) > 100) return false;
    return true;
}

bool testSymphonicAndAmpMapping()
{
    const auto factory = spx::factoryPatches();
    std::string error;
    for (const auto& patch : factory)
    {
        spx::Values values {};
        spx::AmpPatch ampPatch;
        spx::CombinedPatch combined;
        if (int(spx::supportsPatch(patch)) + int(spx::supportsAmpPatch(patch))
                + int(spx::supportsCombinedPatch(patch)) != 1)
            return false;
        if (spx::supportsCombinedPatch(patch) ? !spx::mapCombinedPatch(patch, combined, error)
            : spx::supportsPatch(patch) ? !spx::mapPatch(patch, values, error)
                                        : !spx::mapAmpPatch(patch, ampPatch, error))
            return false;
    }
    spx::Values values {};
    Ub99Bank::RawFields fields;
    if (!spx::mapPatch(factory[1], values, error, &fields) || values[spx::routing] != 3
        || values[spx::modEnabled] != 1 || values[spx::revEnabled] != 1
        || std::abs(values[spx::revPreDelay] - 20) > 0.0001f || std::abs(values[spx::modRate] - 0.65f) > 0.0001f
        || std::abs(values[spx::modDelay] - 4) > 0.0001f || values[spx::modDepth] != 60
        || values[spx::parallelBalance] != 50 || values[spx::parallelMix] != 50 || fields.size() != 13)
        return false;
    spx::AmpPatch clean, lead;
    if (!spx::mapAmpPatch(factory[2], clean, error) || clean.values[amp::type] != 8 || clean.values[amp::cabinet] != 1
        || std::abs(clean.values[amp::gain] - 3) > 0.0001f || std::abs(clean.values[amp::postEq2Gain]) > 0.0001f
        || std::abs(clean.values[amp::postEq1Gain] - 1.2f) > 0.0001f
        || std::abs(clean.values[amp::postEq4Gain] - 1.2f) > 0.0001f)
        return false;
    if (!spx::mapAmpPatch(factory[4], lead, error) || lead.values[amp::type] != amp::distTypeIndex[8]
        || lead.values[amp::cabinet] != 0 || std::abs(lead.values[amp::preEq2Gain] - 4.8f) > 0.0001f
        || std::abs(lead.values[amp::preEq1Gain] + 3) > 0.0001f || std::abs(lead.values[amp::postEq1Gain]) > 0.0001f)
        return false;
    auto broken = factory[4];
    broken.data[32 + 0x16] = 15;
    if (spx::mapAmpPatch(broken, lead, error) || error.empty()) return false;
    // EQ Q is raw 0-99: 99 maps to the published 20.0 endpoint, 100 is out of range.
    auto q = factory[4];
    q.data[32 + 0x1f] = 99;
    if (!spx::mapAmpPatch(q, lead, error) || std::abs(lead.values[amp::postEq1Q] - 20) > 0.001f) return false;
    q.data[32 + 0x1f] = 100;
    if (spx::mapAmpPatch(q, lead, error)) return false;
    // MULTI Flange FB (0x41) and Delay High (0x4d) are mapped, not just validated.
    auto flange = factory[4];
    flange.effectKind = flange.data[1] = 0x3c;
    flange.data[32 + 0x41] = 32;
    flange.data[32 + 0x4d] = 7;
    if (!spx::mapAmpPatch(flange, lead, error) || lead.effects[spx::modMode] != 5
        || lead.effects[spx::modFeedback] != -35 || std::abs(lead.delayHighRatio - 0.8f) > 0.0001f)
        return false;
    flange.data[32 + 0x4d] = 10;
    if (spx::mapAmpPatch(flange, lead, error)) return false;
    flange.data[32 + 0x4d] = 7;
    flange.data[32 + 0x41] = 100;
    if (spx::mapAmpPatch(flange, lead, error)) return false;
    // Feedback regenerates the flange; the default 50% is the original fixed loop gain.
    auto flanger = spx::defaultValues();
    flanger[spx::modEnabled] = 1;
    flanger[spx::modMode] = 5;
    flanger[spx::modMix] = 100;
    auto regenerated = flanger;
    regenerated[spx::modFeedback] = 90;
    const auto audio = signal(48000, 0.2, 440);
    return render(audio, 48000, flanger) != render(audio, 48000, regenerated);
}

bool testCompressor()
{
    constexpr double rate = 48000;
    const auto run = [&](comp::Engine& engine, float amplitude, int samples, float* peak = nullptr)
    {
        auto identical = true;
        for (int i = 0; i < samples; ++i)
        {
            const auto x = amplitude * static_cast<float>(std::sin(2 * pi * 220 * i / rate));
            const auto y = engine.process(x);
            identical = identical && y == x;
            if (peak != nullptr && i > samples / 2) *peak = std::max(*peak, std::abs(y));
        }
        return identical;
    };
    auto values = comp::defaultValues();
    values[comp::enabled] = 1;
    values[comp::threshold] = -20;
    values[comp::ratio] = 9; // 4:1
    values[comp::knee] = 2;
    comp::Engine engine;
    engine.prepare(rate, values);
    // -40 dBFS sits below the knee: bit-exact unity.
    if (!run(engine, 0.01f, 4800) || engine.getGainReductionDb() != 0) return false;
    // -6 dBFS peak, 14 dB over: 4:1 -> ~10.5 dB of reduction once the attack settles.
    float peak = 0;
    run(engine, 0.5f, 9600, &peak);
    const auto reduction = engine.getGainReductionDb();
    if (reduction < 9 || reduction > 11.5f || std::abs(20 * std::log10(peak / 0.5f) + reduction) > 1) return false;
    // Release ballistics: reduction falls back gradually, then fully recovers.
    run(engine, 0.0f, 480);
    const auto released = engine.getGainReductionDb();
    if (released <= 0.5f || released >= reduction) return false;
    run(engine, 0.0f, 192000);
    if (engine.getGainReductionDb() != 0) return false;
    // Makeup gain applies the level.
    values[comp::level] = 6;
    engine.setParameters(values);
    peak = 0;
    run(engine, 0.01f, 9600, &peak);
    if (std::abs(peak / 0.01f - 2) > 0.05f) return false;
    // Disabled, or 1:1 with 0 dB level, is an exact bypass even for hot input.
    for (const auto bypass : { 0, 1 })
    {
        auto clean = values;
        if (bypass == 0) clean[comp::enabled] = 0;
        else clean[comp::ratio] = 0, clean[comp::level] = 0;
        comp::Engine transparent;
        transparent.prepare(rate, clean);
        if (!run(transparent, 0.9f, 9600)) return false;
    }
    // .ub9 mapping: published endpoints are VERIFIED_MANUAL, interior release steps PROVISIONAL_APPROX.
    spx::AmpPatch lead;
    std::string error;
    if (!spx::mapAmpPatch(spx::factoryPatches()[4], lead, error) || lead.compressor[comp::enabled] != 1
        || std::abs(lead.compressor[comp::threshold] + 20) > 0.001f || lead.compressor[comp::ratio] != 9
        || lead.compressor[comp::attack] != 10 || lead.compressor[comp::knee] != 2
        || lead.compressor[comp::level] != 4 || std::abs(lead.compressor[comp::release] - 284.4f) > 0.5f)
        return false;
    Ub99Bank::ScaledValue scaled;
    const auto release = [&](int raw)
    { return Ub99Bank::scale(0x3b, Ub99Bank::Field::compRelease, { raw, 0, 127 }, scaled); };
    if (!release(0) || std::abs(scaled.value - 5.8f) > 0.01f || scaled.provenance != Ub99Bank::Provenance::verifiedManual
        || !release(127) || std::abs(scaled.value - 11500) > 100 || scaled.provenance != Ub99Bank::Provenance::verifiedManual
        || !release(40) || scaled.provenance != Ub99Bank::Provenance::provisionalApprox
        || Ub99Bank::scale(0x2f, Ub99Bank::Field::compRelease, { 40, 0, 127 }, scaled))
        return false;
    // AMP MULTI (0x37) reads the same compressor offsets.
    spx::AmpPatch crunch;
    if (!spx::mapAmpPatch(spx::factoryPatches()[3], crunch, error) || !crunch.multi
        || crunch.compressor[comp::enabled] != 1 || std::abs(crunch.compressor[comp::threshold] + 30) > 0.001f
        || crunch.compressor[comp::ratio] != 5 || crunch.compressor[comp::attack] != 5
        || crunch.compressor[comp::knee] != 0 || crunch.compressor[comp::level] != 2
        || std::abs(crunch.compressor[comp::release] - 5.8f) > 0.01f
        || std::count_if(crunch.rawFields.begin(), crunch.rawFields.end(), [](const auto& f)
                         { return f.field >= Ub99Bank::Field::compThreshold && f.field <= Ub99Bank::Field::compLevel; }) != 6
        || !Ub99Bank::scale(0x37, Ub99Bank::Field::compRelease, { 40, 0, 127 }, scaled)
        || scaled.provenance != Ub99Bank::Provenance::provisionalApprox)
        return false;
    auto broken = spx::factoryPatches()[4];
    broken.data[32 + 0x34] = 16;
    return !spx::mapAmpPatch(broken, lead, error);
}

// Sustained guitar-like harmonic stack; 100%-wet level relative to dry over the settled tail.
double wetLevelDb(spx::Values values, double rate = 48000)
{
    const auto size = static_cast<std::size_t>(rate * 4);
    Audio source { std::vector<float>(size), std::vector<float>(size) };
    for (std::size_t i = 0; i < size; ++i)
        for (int n = 1; n <= 8; ++n)
            source[0][i] += 0.1f / static_cast<float>(n)
                * static_cast<float>(std::sin(2 * pi * 110.3 * n * static_cast<double>(i) / rate + n));
    source[1] = source[0];
    const auto wet = render(source, rate, values);
    const auto start = size / 2;
    return 10 * std::log10(energy(wet, start, size) / energy(source, start, size));
}

bool testWetLevels()
{
    auto passed = true;
    const auto check = [&](const char* name, const spx::Values& values, double low, double high)
    {
        const auto db = wetLevelDb(values);
        std::cout << "Wet level: " << name << " = " << db << " dB\n";
        passed = passed && db > low && db < high;
    };
    auto reverb = spx::defaultValues();
    reverb[spx::revEnabled] = 1;
    reverb[spx::revMix] = 100;
    check("reverb default", reverb, -2.5, 2.5);
    auto half = reverb;
    half[spx::revMix] = 50;
    check("reverb mix 50%", half, -4, 0.5);
    for (const auto balance : { 0.0f, 100.0f })
    {
        auto values = reverb;
        values[spx::revErBalance] = balance;
        check(balance == 0 ? "reverb ER only" : "reverb late only", values, -2.5, 2.5);
    }
    for (const auto type : { 1.0f, 2.0f, 3.0f })
    {
        auto values = reverb;
        values[spx::revType] = type;
        check("reverb type", values, -2.5, 2.5);
    }
    for (const auto mode : { 1.0f, 2.0f, 3.0f })
    {
        auto values = reverb;
        values[spx::revMode] = mode;
        check("early reflection mode", values, -3, 2.5);
    }
    for (const auto number : { 1.0f, 8.0f })
    {
        auto values = reverb;
        values[spx::revErNumber] = number;
        check("ER number", values, -2.5, 2.5);
    }
    // Up to 4 s; very long decays legitimately build up above dry on sustained input.
    for (const auto time : { 0.0f, 37.0f })
    {
        auto values = reverb;
        values[spx::revTime] = time;
        check("reverb time", values, -2.5, 2.5);
    }
    auto modulation = spx::defaultValues();
    modulation[spx::modEnabled] = 1;
    modulation[spx::modMix] = 100;
    for (int mode = 0; mode < 6; ++mode)
    {
        modulation[spx::modMode] = static_cast<float>(mode);
        check("modulation mode", modulation, -4.5, 2);
    }
    // A single centred Dual Pitch voice at 100% matches dry, like a hard-panned one.
    modulation[spx::modMode] = 3;
    modulation[spx::pitchPan1] = 0;
    modulation[spx::pitchLevel2] = 0;
    check("dual pitch centred voice", modulation, -2.5, 1);
    return passed;
}
void benchmark()
{
    auto values = spx::defaultValues();
    values[spx::modEnabled] = values[spx::revEnabled] = 1;
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        for (const auto silence : { false, true })
        {
            auto audio = signal(rate, 0.5, 173);
            if (silence) for (auto& channel : audio) std::fill(channel.begin(), channel.end(), 0.0f);
            spx::Effects engine;
            engine.prepare(rate, values);
            const auto start = std::chrono::steady_clock::now();
            process(engine, audio, values, 64);
            const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::cout << "DSP benchmark " << rate << " Hz / 64 samples / "
                      << (silence ? "silence" : "identical stereo") << ": " << seconds / 0.5 * 100
                      << "% of one realtime CPU budget (both clocks and modules)\n";
        }
    }
}
}

int main()
{
    const std::pair<const char*, bool (*)()> tests[] {
        { "wet levels", testWetLevels },
        { "combined patch mapping", testCombinedMapping },
        { "wet-only reverb transition", testWetOnlyReverbTransition },
        { "clock handoff and tail sleep", testClockSleep },
        { "bypass and mono routing", testBypass },
        { "reset and block-size invariance", testResetAndBlocks },
        { "clock bandwidth", testClockBandwidth },
        { "chorus delay timing", testChorusDelay },
        { "modulation high-pass to Thru", testModHighPassThru },
        { "pitch ratio", testPitch },
        { "enhanced pitch and phasing", testEnhancedModulation },
        { "Infinity stereo freeze, release and reset", testInfinity },
        { "reverb decay and gated support", testReverbDecayAndGate },
        { "modes and automation", testModesAndAutomation },
        { "frequency-dependent damping and EQ", testDampingAndEq },
        { "parallel routing and audio allocation", testParallelAndAllocation },
        { "preset mapping", testPresetMapping },
        { "SysEx validation", testSysEx },
        { "Symphonic stereo decorrelation", testSymphonicStereo },
        { "Reverb + Symphonic parallel routing", testReverbSymphonicParallel },
        { "amp pre/post EQ ordering", testAmpEqOrdering },
        { "amp bypass, reset, allocation and voicings", testAmpSafety },
        { "Symphonic and amp patch mapping", testSymphonicAndAmpMapping },
        { "MULTI compressor", testCompressor }
    };
    for (const auto& test : tests)
        if (!test.second())
        {
            std::cerr << "SPX " << test.first << " test failed\n";
            return 1;
        }
    benchmark();
    std::cout << "SPX behavioural DSP and preset tests passed\n";
}
