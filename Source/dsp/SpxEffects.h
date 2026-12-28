#pragma once

#include "SpxParameters.h"
#include "SincKernel.h"

#include <array>
#include <cstdint>
#include <vector>

namespace spx
{
// Behavioural hypotheses, not Yamaha ROM constants.
struct Tuning
{
    int voices = 4;
    float phaseSpreadCycles = 0.25f;
    float maximumDepthMs = 3;
    float crossfeed = 0.3f;
    std::array<float, 4> voiceBaseMs { 0, 0.7f, 1.3f, 2.1f };
    std::array<float, 8> combMs { 29.7f, 33.1f, 37.3f, 41.1f, 30.9f, 34.7f, 39.3f, 43.7f };
    std::array<float, 4> allpassMs { 5.1f, 1.7f, 6.7f, 2.3f };
    std::array<float, 19> reflectionMs {
        3.1f, 5.3f, 8.9f, 12.7f, 17.3f, 21.1f, 26.9f, 32.3f, 38.9f, 44.1f,
        50.3f, 57.7f, 63.1f, 70.9f, 77.3f, 83.9f, 89.3f, 94.7f, 99.1f
    };
    float lowCrossoverHz = 250, highCrossoverHz = 4000;
    std::array<float, 4> reverbTypeScale { 1, 0.65f, 0.85f, 0.75f };
    std::array<float, 6> earlyTypeScale { 0.6f, 1, 0.83f, 1, 0.75f, 0.9f };
    float reflectionCrossfeed = 0.2f, reflectionDiffusionMs = 0.8f;
    // Wet makeup so 100% wet sits near dry level on sustained material (measured, see SpxTests).
    float earlyMakeup = 2.2f, lateMakeup = 6.7f;
    float rawQScale = 0.1f;
    float pitchWindowSeconds = 0.04f, pitchModeStepSeconds = 0.006f;
    float gateDecayMinimumMs = 6, gateDecayMaximumMs = 44500;
};

class Effects
{
public:
    void prepare(double sampleRate, const Values& initial, const Tuning& tuning = {});
    void reset();
    void process(float* const* channels, int inputChannels, int outputChannels,
                 int numSamples, const Values& values, bool wetOnlyReverb = false);
    // Inspect only on the render thread or while stopped.
    bool clockRunning(bool rev, bool vintage) const
    {
        return (rev ? reverberation : modulation)[vintage ? 1 : 0].running;
    }
    static double tailSeconds(const Values& values);

private:
    struct Delay
    {
        std::vector<float> samples;
        std::size_t position = 0, valid = 0;
        void prepare(double sampleRate, double seconds);
        void reset();
        void push(float value);
        float read(float delaySamples) const;
        float cubic(float delaySamples) const;
    };

    struct Biquad
    {
        std::array<float, 5> coefficients { 1, 0, 0, 0, 0 };
        float z1 = 0, z2 = 0;
        void set(double sampleRate, float frequency, float gainDb, float q, int kind = 0);
        float process(float input);
        void reset();
    };

    struct Core
    {
        bool reverb = false;
        double sampleRate = 44100;
        Tuning tuning;
        Values current {}, target {}, calculated {};
        bool moving = false;
        std::array<double, 2> pitchExponent {}, pitchRatio {};
        std::array<float, 2> pitchFilter {};
        float smoothing = 0;
        int controlCounter = 0;
        double cycle = 0;
        std::array<double, 2> pitchCycles {};
        struct TapChange { float from = -1, to = 0, blend = 1; };
        std::array<TapChange, 2> tapChanges {};
        std::array<std::array<float, 12>, 2> phaseMemory {};
        std::array<float, 2> regeneration {};
        std::array<Delay, 2> modLines;
        Delay preDelay, reflections, tankPreDelay;
        // Classic combs and Infinity delay lines are mutually exclusive.
        std::array<Delay, 8> combs;
        std::array<float, 8> heldTimes {}, movingTimes {};
        float hold = 0;
        double orbit = 0;
        std::array<float, 2> infinityTank(float input);
        std::array<Delay, 4> allpasses;
        std::array<float, 8> combLow {}, combHigh {}, combTimes {}, lowGains {}, midGains {}, highGains {};
        std::array<float, 19> reflectionTimes {}, reflectionGains {}, reflectionFilter {}, reflectionState {};
        std::array<std::array<Biquad, 5>, 2> eq;
        float lowCoefficient = 0, highCoefficient = 0, highPassCoefficient = 0;
        float modHighPassMix = 0, lowPassCoefficient = 1, envelope = 0, gate = 0, gateHoldSamples = 0;
        float erFeedbackState = 0, erDamping = 1, erNormalization = 1;
        float envelopeCoefficient = 0, dynamicCoefficient = 1, gateThreshold = 0;
        float gateAttackCoefficient = 1, gateDecayCoefficient = 1, gateHoldLength = 0;
        std::array<float, 2> highPassState {}, lowPassState {}, dynamicState {}, pitchInputState {};
        void prepare(double rate, bool isReverb, const Values& initial, const Tuning& config);
        void reset();
        void updateControls();
        std::array<float, 2> process(float input);
        std::array<float, 2> modulate(float input);
        std::array<float, 2> reverberate(float input);
    };

    struct ResampledCore : dsp::SincKernel
    {
        Core core;
        double ratio = 1, nextCoreTime = 0;
        std::int64_t hostIndex = -1, coreIndex = -1;
        std::array<float, historySize> inputHistory {}, leftHistory {}, rightHistory {};
        std::vector<float> inputKernel, outputKernel;
        bool quantize = false, running = false;
        void prepare(double hostRate, double coreRate, bool reverb, const Values& initial,
                     const Tuning& tuning, bool vintage);
        void reset();
        std::array<float, 2> process(float input);
    };

    std::array<ResampledCore, 2> modulation, reverberation;
    double hostSampleRate = 44100;
    float mixSmoothing = 1, modMixValue = 0, revMixValue = 0, clockBlend = 0, reverbClock = 0;
    int activePitch = 0, activeStages = 0;
    bool activeInfinity = false;
    int activeModMode = 0, activeRevMode = 0, activeRevType = 0, activeRouting = 0;
    std::int64_t modDrain = -1, revDrain = -1;
    bool modSleeping = true, revSleeping = true;
};
}
