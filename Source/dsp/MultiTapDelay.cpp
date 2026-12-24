#include "MultiTapDelay.h"

#include <algorithm>
#include <cmath>

void MultiTapDelay::prepare(double newSampleRate, const Parameters& initialParameters)
{
    sampleRate = std::max(1.0, newSampleRate);
    smoothingSamples = std::max(1, static_cast<int>(std::round(sampleRate * 0.02)));

    const auto bufferSize = static_cast<std::size_t>(
        std::ceil(sampleRate * maximumDelayMilliseconds / 1000.0) + 2.0);
    for (auto& channelBuffers : delayBuffers)
        for (auto& buffer : channelBuffers)
            buffer.assign(bufferSize, 0.0f);

    for (std::size_t tap = 0; tap < tapCount; ++tap)
    {
        delayTimeSmoothers[tap].reset(initialParameters.taps[tap].delayMilliseconds);
        feedbackTimeSmoothers[tap].reset(std::clamp(
            initialParameters.taps[tap].feedbackTimeMilliseconds >= 0.0f
                ? initialParameters.taps[tap].feedbackTimeMilliseconds
                : initialParameters.taps[tap].delayMilliseconds,
            1.0f, maximumDelayMilliseconds));
        tapLevelSmoothers[tap].reset(initialParameters.taps[tap].level);
        tapPanSmoothers[tap].reset(initialParameters.taps[tap].pan);
        tapEnableSmoothers[tap].reset(initialParameters.taps[tap].enabled ? 1.0f : 0.0f);
        tapFeedbackSmoothers[tap].reset(
            std::clamp(initialParameters.taps[tap].feedback, 0.0f, 1.0f));
        lfoRateSmoothers[tap].reset(std::clamp(initialParameters.taps[tap].lfoRateHz,
                                               minimumLfoRateHz, maximumExtendedLfoRateHz));
        lfoDepthSmoothers[tap].reset(std::clamp(initialParameters.taps[tap].lfoDepthMilliseconds,
                                                0.0f, maximumLfoDepthMilliseconds));
        lfoPhaseSmoothers[tap].reset(std::clamp(initialParameters.taps[tap].lfoPhaseDegrees,
                                                0.0f, 360.0f));
    }

    feedbackSmoother.reset(std::clamp(initialParameters.feedback, -0.99f, 0.99f));
    mixSmoother.reset(initialParameters.mix);
    // Delay High crossover is not published; 3 kHz is provisional.
    highRatioCoefficient = feedbackFilterCoefficient(3000.0f);
    setRoutingAndFilter(initialParameters, 0);
    reset();
}

float MultiTapDelay::waveformValue(Waveform waveform, double cycle)
{
    const auto t = cycle - std::floor(cycle);
    switch (waveform)
    {
        case Waveform::triangle:
            return static_cast<float>(t < 0.25 ? 4.0 * t : t < 0.75 ? 2.0 - 4.0 * t : 4.0 * t - 4.0);
        case Waveform::sawUp:
            return static_cast<float>(t < 0.5 ? 2.0 * t : 2.0 * t - 2.0);
        case Waveform::sawDown:
            return static_cast<float>(t < 0.5 ? -2.0 * t : 2.0 - 2.0 * t);
        case Waveform::sine:
            break;
    }
    return static_cast<float>(std::sin(6.28318530717958647692 * t));
}

void MultiTapDelay::reset()
{
    for (auto& channelBuffers : delayBuffers)
        for (auto& buffer : channelBuffers)
            std::fill(buffer.begin(), buffer.end(), 0.0f);

    writePosition = 0;
    lfoCycles.fill(0.0);
    lowCutState = {};
    highCutState = {};
    highRatioState = {};
    tapLowState = {};
    tapHighState = {};
}

float MultiTapDelay::feedbackFilterCoefficient(float hz) const
{
    const auto cutoff = std::min<double>(std::clamp(hz, 20.0f, maximumFeedbackCutHz),
                                        sampleRate * 0.45);
    return static_cast<float>(-std::expm1(-6.283185307179586 * cutoff / sampleRate));
}

void MultiTapDelay::setRoutingAndFilter(const Parameters& parameters, int rampSamples)
{
    const auto update = [rampSamples](SmoothedValue& smoother, float value)
    {
        if (rampSamples == 0)
            smoother.reset(value);
        else
            smoother.setTarget(value, rampSamples);
    };
    update(cascadeSmoother, parameters.routing != Routing::parallel ? 1.0f : 0.0f);
    update(joinChainsSmoother, parameters.routing == Routing::series ? 1.0f : 0.0f);
    update(lowCutCoefficient, feedbackFilterCoefficient(parameters.feedbackLowCutHz));
    update(lowCutMix, parameters.feedbackLowCutHz > 0.0f ? 1.0f : 0.0f);
    update(highCutCoefficient, parameters.feedbackHighCutHz > 0.0f
        ? feedbackFilterCoefficient(parameters.feedbackHighCutHz) : 1.0f);
    update(highRatio, std::clamp(parameters.feedbackHighRatio, 0.1f, 1.0f));
    for (std::size_t tap = 0; tap < tapCount; ++tap)
    {
        const auto& tapParameters = parameters.taps[tap];
        update(tapLowCoefficient[tap], feedbackFilterCoefficient(tapParameters.lowCutHz));
        update(tapLowMix[tap], tapParameters.lowCutHz > 0.0f ? 1.0f : 0.0f);
        update(tapHighCoefficient[tap], tapParameters.highCutHz > 0.0f
            ? feedbackFilterCoefficient(tapParameters.highCutHz) : 1.0f);
    }
}

void MultiTapDelay::process(float* const* channels, int numInputChannels,
                            int numOutputChannels, int numSamples,
                            const Parameters& parameters, bool wetOnly)
{
    if (channels == nullptr || numInputChannels <= 0 || numOutputChannels <= 0
        || numSamples <= 0
        || delayBuffers[0][0].empty())
        return;

    const auto stereoInput = numInputChannels > 1;
    const auto stereoOutput = numOutputChannels > 1;
    const auto samplesPerMillisecond = static_cast<float>(sampleRate / 1000.0);
    const auto secondsPerSample = 1.0 / sampleRate;

    feedbackSmoother.setTarget(std::clamp(parameters.feedback, -0.99f, 0.99f),
                               smoothingSamples);
    mixSmoother.setTarget(std::clamp(parameters.mix, 0.0f, 1.0f), smoothingSamples);
    setRoutingAndFilter(parameters, smoothingSamples);

    for (std::size_t tap = 0; tap < tapCount; ++tap)
    {
        const auto& tapParameters = parameters.taps[tap];
        delayTimeSmoothers[tap].setTarget(
            std::clamp(tapParameters.delayMilliseconds, 1.0f, maximumDelayMilliseconds),
            smoothingSamples);
        feedbackTimeSmoothers[tap].setTarget(
            std::clamp(tapParameters.feedbackTimeMilliseconds >= 0.0f
                           ? tapParameters.feedbackTimeMilliseconds : tapParameters.delayMilliseconds,
                       1.0f, maximumDelayMilliseconds), smoothingSamples);
        tapLevelSmoothers[tap].setTarget(std::clamp(tapParameters.level, 0.0f, 1.0f),
                                          smoothingSamples);
        tapPanSmoothers[tap].setTarget(std::clamp(tapParameters.pan, -1.0f, 1.0f),
                                        smoothingSamples);
        tapEnableSmoothers[tap].setTarget(tapParameters.enabled ? 1.0f : 0.0f,
                                           smoothingSamples);
        tapFeedbackSmoothers[tap].setTarget(
            std::clamp(tapParameters.feedback, 0.0f, 1.0f), smoothingSamples);
        lfoRateSmoothers[tap].setTarget(
            std::clamp(tapParameters.lfoRateHz, minimumLfoRateHz, maximumExtendedLfoRateHz),
            smoothingSamples);
        lfoDepthSmoothers[tap].setTarget(
            std::clamp(tapParameters.lfoDepthMilliseconds, 0.0f, maximumLfoDepthMilliseconds),
            smoothingSamples);
        lfoPhaseSmoothers[tap].setTarget(
            std::clamp(tapParameters.lfoPhaseDegrees, 0.0f, 360.0f), smoothingSamples);
    }

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto feedback = feedbackSmoother.getNextValue();
        const auto mix = mixSmoother.getNextValue();
        const auto cascade = cascadeSmoother.getNextValue();
        const auto joinChains = joinChainsSmoother.getNextValue();
        const auto low = lowCutCoefficient.getNextValue();
        const auto lowMix = lowCutMix.getNextValue();
        const auto high = highCutCoefficient.getNextValue();
        const auto ratio = highRatio.getNextValue();

        std::array<float, tapCount> tapLevels {};
        std::array<float, tapCount> tapEnableAmounts {};
        std::array<float, tapCount> tapPanLeft {};
        std::array<float, tapCount> tapPanRight {};
        std::array<float, tapCount> tapDelaysInSamples {};
        std::array<float, tapCount> feedbackDelaysInSamples {};
        const auto cycles = lfoCycles;

        for (std::size_t tap = 0; tap < tapCount; ++tap)
        {
            tapLevels[tap] = tapLevelSmoothers[tap].getNextValue();
            tapEnableAmounts[tap] = tapEnableSmoothers[tap].getNextValue();
            // Unity-centre balance law: a centred or hard-panned tap at level 1 matches the dry level.
            const auto pan = tapPanSmoothers[tap].getNextValue();
            tapPanLeft[tap] = std::min(1.0f, 1.0f - pan);
            tapPanRight[tap] = std::min(1.0f, 1.0f + pan);
            auto delayMs = delayTimeSmoothers[tap].getNextValue();
            const auto rate = lfoRateSmoothers[tap].getNextValue();
            const auto depth = lfoDepthSmoothers[tap].getNextValue();
            const auto phase = lfoPhaseSmoothers[tap].getNextValue();
            const auto& tapParameters = parameters.taps[tap];
            const auto source = tapParameters.lfoSyncTap >= 0
                && tapParameters.lfoSyncTap < static_cast<int>(tapCount)
                ? static_cast<std::size_t>(tapParameters.lfoSyncTap) : tap;
            if (depth > 0.0f && tapEnableAmounts[tap] > 0.0f)
                delayMs += depth * waveformValue(tapParameters.lfoWaveform, cycles[source] + phase / 360.0);
            auto& cycle = lfoCycles[tap];
            cycle += std::min(rate * secondsPerSample, 1.0);
            if (cycle >= 1.0)
                cycle -= 1.0;

            tapDelaysInSamples[tap] = std::max(1.0f,
                std::clamp(delayMs, 1.0f, maximumDelayMilliseconds) * samplesPerMillisecond);
            const auto feedbackTime = feedbackTimeSmoothers[tap].getNextValue();
            feedbackDelaysInSamples[tap] = parameters.taps[tap].feedbackTimeMilliseconds < 0.0f
                ? tapDelaysInSamples[tap] : std::max(1.0f, feedbackTime * samplesPerMillisecond);
        }

        const auto inputLeft = channels[0][sample];
        const auto inputRight = stereoInput ? channels[1][sample] : inputLeft;

        float wetLeft = 0.0f;
        float wetRight = 0.0f;
        auto stageLeft = inputLeft;
        auto stageRight = inputRight;

        for (std::size_t tap = 0; tap < tapCount; ++tap)
        {
            if (tap == tapCount / 2)
            {
                stageLeft = inputLeft + (stageLeft - inputLeft) * joinChains;
                stageRight = inputRight + (stageRight - inputRight) * joinChains;
            }
            const auto enable = tapEnableAmounts[tap];
            if (enable <= 0.0f)
            {
                delayBuffers[0][tap][writePosition] = 0.0f;
                if (stereoInput)
                    delayBuffers[1][tap][writePosition] = 0.0f;
                continue;
            }

            const auto tapLow = tapLowCoefficient[tap].getNextValue();
            const auto tapLowAmount = tapLowMix[tap].getNextValue();
            const auto tapHigh = tapHighCoefficient[tap].getNextValue();
            const auto filterTap = [&](std::size_t channel, float x)
            {
                auto& lowState = tapLowState[channel][tap];
                auto& highState = tapHighState[channel][tap];
                lowState += tapLow * (x - lowState);
                const auto afterLowCut = x - tapLowAmount * lowState;
                highState = tapHigh < 1.0f ? highState + tapHigh * (afterLowCut - highState) : afterLowCut;
                return highState;
            };
            const auto separateFeedback = parameters.taps[tap].feedbackTimeMilliseconds >= 0.0f;
            const auto delayedLeft = filterTap(0, readDelayedSample(0, tap, tapDelaysInSamples[tap]));
            const auto delayedRight = stereoInput
                ? filterTap(1, readDelayedSample(1, tap, tapDelaysInSamples[tap]))
                : delayedLeft;
            const auto feedbackLeft = !separateFeedback
                ? delayedLeft : readDelayedSample(0, tap, feedbackDelaysInSamples[tap]);
            const auto feedbackRight = stereoInput
                ? (!separateFeedback
                    ? delayedRight : readDelayedSample(1, tap, feedbackDelaysInSamples[tap]))
                : feedbackLeft;

            const auto monoTap = stereoInput
                ? 0.5f * (delayedLeft + delayedRight)
                : delayedLeft;
            const auto level = monoTap * tapLevels[tap] * enable;

            if (stereoOutput)
            {
                wetLeft += level * tapPanLeft[tap];
                wetRight += level * tapPanRight[tap];
            }
            else
            {
                wetLeft += level;
            }

            const auto tapFeedback = feedback
                * tapFeedbackSmoothers[tap].getNextValue() * enable;
            const auto filterFeedback = [&](std::size_t channel, float delayed)
            {
                auto& lowState = lowCutState[channel][tap];
                auto& highState = highCutState[channel][tap];
                lowState += low * (delayed - lowState);
                const auto afterLowCut = delayed - lowMix * lowState;
                highState = high < 1.0f ? highState + high * (afterLowCut - highState) : afterLowCut;
                // High shelf: keep the band below the crossover, scale the rest by the ratio.
                auto& dampState = highRatioState[channel][tap];
                dampState += highRatioCoefficient * (highState - dampState);
                return ratio >= 1.0f ? highState : dampState + ratio * (highState - dampState);
            };
            const auto feedLeft = inputLeft + (stageLeft - inputLeft) * cascade;
            delayBuffers[0][tap][writePosition] = feedLeft
                + filterFeedback(0, feedbackLeft) * tapFeedback;
            stageLeft += (delayedLeft - stageLeft) * enable;
            if (stereoInput)
            {
                const auto feedRight = inputRight + (stageRight - inputRight) * cascade;
                delayBuffers[1][tap][writePosition] = feedRight
                    + filterFeedback(1, feedbackRight) * tapFeedback;
                stageRight += (delayedRight - stageRight) * enable;
            }
        }

        channels[0][sample] = wetOnly ? wetLeft : inputLeft * (1.0f - mix) + wetLeft * mix;
        if (stereoOutput)
            channels[1][sample] = wetOnly ? wetRight : inputRight * (1.0f - mix) + wetRight * mix;

        if (++writePosition == delayBuffers[0][0].size())
            writePosition = 0;
    }
}

float MultiTapDelay::readDelayedSample(int channel, std::size_t tap,
                                       float delayInSamples) const
{
    const auto& buffer = delayBuffers[static_cast<std::size_t>(channel)][tap];
    auto readPosition = static_cast<double>(writePosition) - delayInSamples;
    if (readPosition < 0.0)
        readPosition += static_cast<double>(buffer.size());

    const auto indexA = static_cast<std::size_t>(readPosition);
    const auto indexB = indexA + 1 == buffer.size() ? 0 : indexA + 1;
    const auto fraction = static_cast<float>(readPosition - static_cast<double>(indexA));

    return buffer[indexA] + (buffer[indexB] - buffer[indexA]) * fraction;
}

void MultiTapDelay::SmoothedValue::reset(float initialValue)
{
    currentValue = initialValue;
    targetValue = initialValue;
    step = 0.0f;
    samplesRemaining = 0;
}

void MultiTapDelay::SmoothedValue::setTarget(float newTarget, int numSmoothingSamples)
{
    if (newTarget == targetValue)
        return;

    targetValue = newTarget;
    samplesRemaining = std::max(1, numSmoothingSamples);
    step = (targetValue - currentValue) / static_cast<float>(samplesRemaining);
}

float MultiTapDelay::SmoothedValue::getNextValue()
{
    if (samplesRemaining > 0)
    {
        currentValue += step;
        if (--samplesRemaining == 0)
            currentValue = targetValue;
    }

    return currentValue;
}
