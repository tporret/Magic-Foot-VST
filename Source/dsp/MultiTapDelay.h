#pragma once

#include <array>
#include <cstddef>
#include <vector>

class MultiTapDelay
{
public:
    static constexpr std::size_t tapCount = 8;
    static constexpr float maximumDelayMilliseconds = 2700.0f;
    static constexpr float minimumLfoRateHz = 0.05f;
    static constexpr float maximumLfoRateHz = 10.0f;
    static constexpr float maximumExtendedLfoRateHz = 40.0f;
    static constexpr float maximumLfoDepthMilliseconds = 20.0f;
    static constexpr float maximumFeedbackCutHz = 20000.0f;

    enum class Routing { parallel, series, dualSeries };
    enum class Waveform { sine, triangle, sawUp, sawDown };

    struct TapParameters
    {
        float delayMilliseconds = 250.0f;
        float level = 0.0f;
        float pan = 0.0f;
        bool enabled = false;
        float feedback = 1.0f;
        float lfoRateHz = 0.5f;
        float lfoDepthMilliseconds = 0.0f;
        float lfoPhaseDegrees = 0.0f;
        Waveform lfoWaveform = Waveform::sine;
        // Index of the tap whose LFO cycle (rate and running position) this tap follows; -1 = own.
        int lfoSyncTap = -1;
        // Per-tap one-pole filters on the tap output and its feedback; 0 = Thru.
        float lowCutHz = 0.0f;
        float highCutHz = 0.0f;
        // Negative means follow the (possibly modulated) output tap.
        float feedbackTimeMilliseconds = -1.0f;
    };

    struct Parameters
    {
        std::array<TapParameters, tapCount> taps {};
        float feedback = 0.0f;
        float mix = 0.0f;
        Routing routing = Routing::parallel;
        float feedbackLowCutHz = 0.0f;
        float feedbackHighCutHz = 0.0f;
        // Magicstomp "Delay High": gain of the feedback above a fixed crossover (1 = flat).
        float feedbackHighRatio = 1.0f;
    };

    void prepare(double newSampleRate, const Parameters& initialParameters);
    void reset();
    void process(float* const* channels, int numInputChannels, int numOutputChannels,
                 int numSamples,
                 const Parameters& parameters, bool wetOnly = false);

private:
    class SmoothedValue
    {
    public:
        void reset(float initialValue);
        void setTarget(float newTarget, int smoothingSamples);
        float getNextValue();

    private:
        float currentValue = 0.0f;
        float targetValue = 0.0f;
        float step = 0.0f;
        int samplesRemaining = 0;
    };

    float readDelayedSample(int channel, std::size_t tap, float delayInSamples) const;
    float feedbackFilterCoefficient(float hz) const;
    void setRoutingAndFilter(const Parameters& parameters, int rampSamples);
    static float waveformValue(Waveform waveform, double cycle);

    double sampleRate = 44100.0;
    int smoothingSamples = 1;
    std::array<std::array<std::vector<float>, tapCount>, 2> delayBuffers;
    std::size_t writePosition = 0;

    std::array<SmoothedValue, tapCount> delayTimeSmoothers;
    std::array<SmoothedValue, tapCount> feedbackTimeSmoothers;
    std::array<SmoothedValue, tapCount> tapLevelSmoothers;
    std::array<SmoothedValue, tapCount> tapPanSmoothers;
    std::array<SmoothedValue, tapCount> tapEnableSmoothers;
    std::array<SmoothedValue, tapCount> tapFeedbackSmoothers;
    std::array<SmoothedValue, tapCount> lfoRateSmoothers;
    std::array<SmoothedValue, tapCount> lfoDepthSmoothers;
    std::array<SmoothedValue, tapCount> lfoPhaseSmoothers;
    std::array<double, tapCount> lfoCycles {};
    SmoothedValue feedbackSmoother;
    SmoothedValue mixSmoother;
    SmoothedValue cascadeSmoother, joinChainsSmoother;
    SmoothedValue lowCutCoefficient, lowCutMix, highCutCoefficient;
    std::array<std::array<float, tapCount>, 2> lowCutState {}, highCutState {};
    SmoothedValue highRatio;
    float highRatioCoefficient = 1.0f;
    std::array<std::array<float, tapCount>, 2> highRatioState {};
    std::array<SmoothedValue, tapCount> tapLowCoefficient, tapLowMix, tapHighCoefficient;
    std::array<std::array<float, tapCount>, 2> tapLowState {}, tapHighState {};
};
