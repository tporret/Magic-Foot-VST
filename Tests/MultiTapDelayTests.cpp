#include "dsp/MultiTapDelay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <vector>

namespace
{
bool near(float actual, float expected, float tolerance = 0.0001f)
{
    return std::abs(actual - expected) <= tolerance;
}

MultiTapDelay::Parameters singleTapParameters(float delayMilliseconds)
{
    MultiTapDelay::Parameters parameters;
    parameters.taps[0] = { delayMilliseconds, 1.0f, 0.0f, true };
    parameters.mix = 1.0f;
    return parameters;
}

bool testDelayTiming()
{
    auto parameters = singleTapParameters(10.0f);
    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);

    std::array<float, 32> samples {};
    samples[0] = 1.0f;
    float* channels[] { samples.data() };
    delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);

    for (std::size_t sample = 0; sample < samples.size(); ++sample)
        if (!near(samples[sample], sample == 10 ? 1.0f : 0.0f))
            return false;

    return true;
}

bool testFeedbackRepeats()
{
    auto parameters = singleTapParameters(10.0f);
    parameters.feedback = 0.5f;

    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);

    std::array<float, 40> samples {};
    samples[0] = 1.0f;
    float* channels[] { samples.data() };
    delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);

    return near(samples[10], 1.0f)
        && near(samples[20], 0.5f)
        && near(samples[30], 0.25f);
}

bool testDisabledTapAfterWrap()
{
    auto params = singleTapParameters(100);
    MultiTapDelay delay;
    delay.prepare(1000, params);
    std::array<float, 1> left { 1 }, right { 0.5f };
    float* impulse[] { left.data(), right.data() };
    delay.process(impulse, 2, 2, 1, params);
    params.taps[0].enabled = false;
    std::vector<float> offLeft(2750), offRight(2750);
    float* off[] { offLeft.data(), offRight.data() };
    delay.process(off, 2, 2, 2750, params);
    params.taps[0].enabled = true;
    std::array<float, 120> onLeft {}, onRight {};
    float* on[] { onLeft.data(), onRight.data() };
    delay.process(on, 2, 2, 120, params);
    return onLeft == std::array<float, 120>{} && onRight == onLeft;
}

bool testIndependentSignedFeedback()
{
    auto parameters = singleTapParameters(10.0f);
    parameters.taps[0].feedbackTimeMilliseconds = 15.0f;
    parameters.feedback = -0.5f;
    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);
    std::array<float, 50> samples {};
    samples[0] = 1.0f;
    float* channels[] { samples.data() };
    delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);
    if (!near(samples[10], 1.0f) || !near(samples[20], 0.0f)
        || !near(samples[25], -0.5f) || !near(samples[40], 0.25f))
        return false;
    parameters.taps[0].feedbackTimeMilliseconds = 15.5f;
    delay.prepare(1000.0, parameters);
    samples.fill(0);
    samples[0] = 1;
    delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);
    return near(samples[25], -0.25f) && near(samples[26], -0.25f);
}

bool testParallelTapFeedbackIsolation()
{
    auto parameters = singleTapParameters(10.0f);
    parameters.feedback = 0.5f;
    parameters.taps[1] = { 20.0f, 1.0f, 0.0f, true };
    parameters.taps[1].feedback = 0.0f;

    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);

    std::array<float, 50> samples {};
    samples[0] = 1.0f;
    float* channels[] { samples.data() };
    delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);

    return near(samples[20], 1.5f)
        && near(samples[30], 0.25f)
        && near(samples[40], 0.125f);
}

bool testDryWetMix()
{
    auto parameters = singleTapParameters(10.0f);
    parameters.mix = 0.25f;

    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);

    std::array<float, 20> samples {};
    samples[0] = 1.0f;
    float* channels[] { samples.data() };
    delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);

    return near(samples[0], 0.75f) && near(samples[10], 0.25f);
}

bool testStereoPan()
{
    auto parameters = singleTapParameters(10.0f);
    parameters.taps[0].pan = -1.0f;
    parameters.taps[1] = { 12.0f, 1.0f, 0.0f, true };
    parameters.taps[2] = { 14.0f, 1.0f, 0.5f, true };

    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);

    std::array<float, 16> left {};
    std::array<float, 16> right {};
    left[0] = 1.0f;
    right[0] = 1.0f;
    float* channels[] { left.data(), right.data() };
    delay.process(channels, 2, 2, static_cast<int>(left.size()), parameters);

    // Unity-centre balance law: hard and centre pans both match the dry level.
    return near(left[10], 1.0f) && near(right[10], 0.0f)
        && near(left[12], 1.0f) && near(right[12], 1.0f)
        && near(left[14], 0.5f) && near(right[14], 1.0f);
}

bool testMonoToStereo()
{
    auto parameters = singleTapParameters(10.0f);
    parameters.taps[0].pan = -1.0f;
    parameters.taps[1] = { 15.0f, 1.0f, 1.0f, true };
    parameters.mix = 0.5f;

    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);

    std::array<float, 32> left {};
    std::array<float, 32> right;
    right.fill(3.0f); // Output-only channel must not be used as input.
    left[0] = 1.0f;
    float* channels[] { left.data(), right.data() };
    delay.process(channels, 1, 2, static_cast<int>(left.size()), parameters);

    for (std::size_t sample = 0; sample < left.size(); ++sample)
    {
        if (!near(left[sample], sample == 0 || sample == 10 ? 0.5f : 0.0f)
            || !near(right[sample], sample == 0 || sample == 15 ? 0.5f : 0.0f))
            return false;
    }

    return true;
}

bool testIndependentModulation()
{
    auto parameters = singleTapParameters(20.0f);
    parameters.taps[0].pan = -1.0f;
    parameters.taps[0].lfoRateHz = 2.0f;
    parameters.taps[0].lfoDepthMilliseconds = 4.0f;
    parameters.taps[1] = { 20.0f, 1.0f, 1.0f, true };
    parameters.taps[1].lfoRateHz = 1.0f;
    parameters.taps[1].lfoDepthMilliseconds = 6.0f;
    parameters.taps[1].lfoPhaseDegrees = 90.0f;

    MultiTapDelay delay;
    delay.prepare(1000.0, parameters);
    const auto render = [&](auto& left, auto& right)
    {
        for (std::size_t i = 0; i < left.size(); ++i)
            left[i] = static_cast<float>(i) / 1000.0f;
        // A ramp exposes the fractional read position directly.
        float* first[] { left.data(), right.data() };
        float* second[] { left.data() + 173, right.data() + 173 };
        delay.process(first, 1, 2, 173, parameters);
        delay.process(second, 1, 2, static_cast<int>(left.size()) - 173, parameters);
    };

    std::array<float, 501> left {}, right {}, resetLeft {}, resetRight {};
    render(left, right);
    delay.reset();
    render(resetLeft, resetRight);

    return near(left[125], 0.101f)
        && near(left[375], 0.359f)
        && near(right[125], 0.100757f)
        && near(right[500], 0.486f)
        && left == resetLeft && right == resetRight;
}

bool testModulationLimits()
{
    const auto checkClampedDelay = [](float base, float phase, int expectedDelay)
    {
        auto parameters = singleTapParameters(base);
        parameters.taps[0].lfoRateHz = 0.05f;
        parameters.taps[0].lfoDepthMilliseconds = 20.0f;
        parameters.taps[0].lfoPhaseDegrees = phase;
        MultiTapDelay delay;
        delay.prepare(1000.0, parameters);
        std::array<float, 5500> samples {};
        samples[2750] = 1.0f; // Place the impulse after the delay buffer wraps.
        float* channels[] { samples.data() };
        delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);
        for (std::size_t i = 0; i < samples.size(); ++i)
            if (!near(samples[i], i == static_cast<std::size_t>(2750 + expectedDelay) ? 1.0f : 0.0f))
                return false;
        return true;
    };

    return checkClampedDelay(1.0f, 270.0f, 1) && checkClampedDelay(2700.0f, 0.0f, 2700);
}

bool testRoutingMatrices()
{
    const auto check = [](MultiTapDelay::Routing routing, std::array<int, 4> arrivals)
    {
        auto parameters = singleTapParameters(10.0f);
        parameters.routing = routing;
        parameters.taps[2] = { 20.0f, 1.0f, 0.0f, true };
        parameters.taps[4] = { 40.0f, 1.0f, 0.0f, true };
        parameters.taps[5] = { 80.0f, 1.0f, 0.0f, true };
        MultiTapDelay delay;
        delay.prepare(1000.0, parameters);
        std::array<float, 160> samples {}, expected {};
        samples[0] = 1.0f;
        for (auto arrival : arrivals)
            expected[static_cast<std::size_t>(arrival)] = 1.0f;
        float* channels[] { samples.data() };
        delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);
        return samples == expected;
    };

    return check(MultiTapDelay::Routing::parallel, { 10, 20, 40, 80 })
        && check(MultiTapDelay::Routing::series, { 10, 30, 70, 150 })
        && check(MultiTapDelay::Routing::dualSeries, { 10, 30, 40, 120 });
}

bool testFeedbackFilters()
{
    const auto render = [](bool lowCut)
    {
        auto parameters = singleTapParameters(10.0f);
        parameters.feedback = 0.5f;
        constexpr float halfPoleHz = 110.3178f;
        if (lowCut)
            parameters.feedbackLowCutHz = halfPoleHz;
        else
            parameters.feedbackHighCutHz = halfPoleHz;

        MultiTapDelay delay;
        delay.prepare(1000.0, parameters);
        std::array<float, 30> samples {};
        samples[0] = 1.0f;
        float* channels[] { samples.data() };
        delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);
        return samples;
    };

    const auto low = render(true);
    const auto high = render(false);
    return near(low[10], 1.0f) && near(high[10], 1.0f)
        && near(low[20], 0.25f) && near(high[20], 0.25f)
        && near(low[21], -0.125f) && near(high[21], 0.125f);
}

// Delay High shelves the recirculated highs only: the repeat keeps its DC sum but loses its peak.
bool testFeedbackHighRatio()
{
    const auto render = [](float ratio)
    {
        auto parameters = singleTapParameters(10.0f);
        parameters.feedback = 0.9f;
        parameters.feedbackHighRatio = ratio;
        MultiTapDelay delay;
        delay.prepare(48000.0, parameters);
        std::vector<float> samples(1440);
        samples[0] = 1.0f;
        float* channels[] { samples.data() };
        delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters);
        return samples;
    };
    const auto flat = render(1.0f), dark = render(0.1f);
    float darkSum = 0;
    for (std::size_t i = 960; i < 1440; ++i) darkSum += dark[i];
    return near(flat[480], 1.0f) && near(dark[480], 1.0f) && near(flat[960], 0.9f)
        && dark[960] < 0.5f * flat[960] && near(darkSum, 0.9f, 0.01f);
}

// Steady-state wet gain of a single 1 ms tap for a sine at frequency hz.
float tapGain(const MultiTapDelay::Parameters& parameters, double hz)
{
    constexpr double sampleRate = 48000.0;
    constexpr int length = 9600;
    std::vector<float> samples(length), unused(length);
    for (int i = 0; i < length; ++i)
        samples[static_cast<std::size_t>(i)] = static_cast<float>(std::sin(6.283185307179586 * hz * i / sampleRate));
    MultiTapDelay delay;
    delay.prepare(sampleRate, parameters);
    float* channels[] { samples.data(), unused.data() };
    delay.process(channels, 1, 1, length, parameters, true);
    double sum = 0;
    for (int i = length / 2; i < length; ++i)
        sum += samples[static_cast<std::size_t>(i)] * samples[static_cast<std::size_t>(i)];
    return static_cast<float>(std::sqrt(2.0 * sum / (length / 2)));
}

bool testTapFilters()
{
    auto thru = singleTapParameters(1.0f);
    auto highCut = thru, lowCut = thru, both = thru;
    highCut.taps[0].highCutHz = 1000.0f;
    lowCut.taps[0].lowCutHz = 1000.0f;
    both.taps[0].lowCutHz = 1000.0f;
    both.taps[0].highCutHz = 1000.0f;
    if (!near(tapGain(thru, 100), 1.0f, 0.001f) || !near(tapGain(thru, 8000), 1.0f, 0.001f)
        || tapGain(highCut, 100) < 0.98f || tapGain(highCut, 8000) > 0.15f
        || tapGain(lowCut, 100) > 0.15f || tapGain(lowCut, 8000) < 0.9f
        || tapGain(both, 1000) > 0.6f)
        return false;

    // The tap filter sits inside the loop: each repeat is filtered once more, so peaks decay
    // faster than the plain 0.9^n feedback law (output-only filtering would keep the 0.81 ratio).
    auto feedback = singleTapParameters(10.0f);
    feedback.feedback = 0.9f;
    auto filtered = feedback;
    filtered.taps[0].highCutHz = 100.0f;
    const auto peakRatio = [](const MultiTapDelay::Parameters& parameters)
    {
        std::array<float, 40> samples {};
        samples[0] = 1.0f;
        float* channels[] { samples.data() };
        MultiTapDelay delay;
        delay.prepare(1000.0, parameters);
        delay.process(channels, 1, 1, static_cast<int>(samples.size()), parameters, true);
        const auto peak = [&samples](std::size_t start)
        { return *std::max_element(samples.begin() + static_cast<std::ptrdiff_t>(start),
                                   samples.begin() + static_cast<std::ptrdiff_t>(start + 10)); };
        return peak(30) / peak(10);
    };
    return near(peakRatio(feedback), 0.81f, 0.001f) && peakRatio(filtered) < 0.7f;
}

// A linear ramp through a modulated tap reveals the instantaneous delay in samples.
std::array<std::vector<float>, 2> delayTrace(const MultiTapDelay::Parameters& parameters)
{
    constexpr double sampleRate = 48000.0;
    constexpr int length = 24000;
    std::vector<float> left(length), right(length);
    for (int i = 0; i < length; ++i)
        left[static_cast<std::size_t>(i)] = static_cast<float>(i) / 48000.0f;
    std::vector<float> ramp = left;
    MultiTapDelay delay;
    delay.prepare(sampleRate, parameters);
    float* channels[] { left.data(), right.data() };
    delay.process(channels, 1, 2, length, parameters, true);
    std::array<std::vector<float>, 2> trace;
    for (int i = 2000; i < length; ++i)
    {
        const auto index = static_cast<std::size_t>(i);
        trace[0].push_back((ramp[index] - left[index]) * 48000.0f);
        trace[1].push_back((ramp[index] - right[index]) * 48000.0f);
    }
    return trace;
}

bool testLfoWaveformsAndSync()
{
    using Waveform = MultiTapDelay::Waveform;
    const auto parameters = [](Waveform waveform)
    {
        MultiTapDelay::Parameters result;
        result.taps[0] = { 10.0f, 1.0f, -1.0f, true };
        result.taps[0].lfoRateHz = 5.0f;
        result.taps[0].lfoDepthMilliseconds = 2.0f;
        result.taps[0].lfoWaveform = waveform;
        result.mix = 1.0f;
        return result;
    };
    const auto sine = delayTrace(parameters(Waveform::sine))[0];
    const auto triangle = delayTrace(parameters(Waveform::triangle))[0];
    const auto sawUp = delayTrace(parameters(Waveform::sawUp))[0];
    const auto sawDown = delayTrace(parameters(Waveform::sawDown))[0];
    constexpr float centre = 480.0f, depth = 96.0f;
    float shapeDifference = 0, triangleStep = 0, sawStep = 0, mirrorError = 0;
    for (std::size_t i = 1; i < sine.size(); ++i)
    {
        shapeDifference = std::max(shapeDifference, std::abs(sine[i] - triangle[i]));
        triangleStep = std::max(triangleStep, std::abs(triangle[i] - triangle[i - 1]));
        sawStep = std::max(sawStep, std::abs(sawUp[i] - sawUp[i - 1]));
        mirrorError = std::max(mirrorError, std::abs((sawUp[i] - centre) + (sawDown[i] - centre)));
    }
    // Saw up rises slowly and snaps back; count rising vs falling samples.
    int rising = 0, falling = 0;
    for (std::size_t i = 1; i < sawUp.size(); ++i)
        (sawUp[i] > sawUp[i - 1] ? rising : falling) += 1;
    const auto [low, high] = std::minmax_element(triangle.begin(), triangle.end());
    if (shapeDifference < 0.15f * depth || triangleStep > 0.1f || sawStep < 1.5f * depth
        || rising < 100 * falling || mirrorError > 0.05f
        || !near(*low, centre - depth, 0.5f) || !near(*high, centre + depth, 0.5f))
        return false;

    // Tap 2 follows tap 1's LFO: its own rate is ignored, its own phase/depth still apply.
    auto synced = parameters(Waveform::sine);
    synced.taps[1] = synced.taps[0];
    synced.taps[1].pan = 1.0f;
    synced.taps[1].lfoRateHz = 13.0f;
    synced.taps[1].lfoSyncTap = 0;
    auto free = synced;
    free.taps[1].lfoSyncTap = -1;
    const auto followed = delayTrace(synced);
    const auto independent = delayTrace(free);
    float syncError = 0, freeDifference = 0;
    for (std::size_t i = 0; i < followed[0].size(); ++i)
    {
        syncError = std::max(syncError, std::abs(followed[0][i] - followed[1][i]));
        freeDifference = std::max(freeDifference, std::abs(independent[0][i] - independent[1][i]));
    }
    synced.taps[1].lfoPhaseDegrees = 180.0f;
    const auto inverted = delayTrace(synced);
    float inversionError = 0;
    for (std::size_t i = 0; i < inverted[0].size(); ++i)
        inversionError = std::max(inversionError, std::abs((inverted[0][i] - centre) + (inverted[1][i] - centre)));
    return syncError < 0.05f && freeDifference > depth && inversionError < 0.05f;
}
}

int main()
{
    if (!testDisabledTapAfterWrap())
    {
        std::cerr << "Disabled tap replayed stale audio after wrap\n";
        return 1;
    }

    if (!testDelayTiming())
    {
        std::cerr << "Delay timing test failed\n";
        return 1;
    }

    if (!testFeedbackRepeats())
    {
        std::cerr << "Feedback repeat test failed\n";
        return 1;
    }

    if (!testIndependentSignedFeedback())
    {
        std::cerr << "Independent signed feedback test failed\n";
        return 1;
    }

    if (!testParallelTapFeedbackIsolation())
    {
        std::cerr << "Parallel tap feedback isolation test failed\n";
        return 1;
    }

    if (!testDryWetMix())
    {
        std::cerr << "Dry/wet mix test failed\n";
        return 1;
    }

    if (!testStereoPan())
    {
        std::cerr << "Stereo pan test failed\n";
        return 1;
    }

    if (!testMonoToStereo())
    {
        std::cerr << "Mono-to-stereo routing test failed\n";
        return 1;
    }

    if (!testIndependentModulation() || !testModulationLimits())
    {
        std::cerr << "Tap modulation test failed\n";
        return 1;
    }

    if (!testRoutingMatrices() || !testFeedbackFilters() || !testFeedbackHighRatio())
    {
        std::cerr << "Delay matrix or feedback filter test failed\n";
        return 1;
    }

    if (!testTapFilters())
    {
        std::cerr << "Per-tap filter test failed\n";
        return 1;
    }

    if (!testLfoWaveformsAndSync())
    {
        std::cerr << "LFO waveform/sync test failed\n";
        return 1;
    }

    std::cout << "Multi-tap delay tests passed\n";
    return 0;
}
