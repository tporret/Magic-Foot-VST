#pragma once

#include <array>
#include <cstddef>
#include <string>

namespace spx
{
enum Parameter : std::size_t
{
    modEnabled, modMode, vintageClock, modMix, modRate, modDepth, modDelay, modWave,
    lowShelfFrequency, lowShelfGain, peakFrequency, peakGain, peakQ,
    highShelfFrequency, highShelfGain,
    pitchMode, pitch1, fine1, pitchDelay1, pitchFeedback1, pitchLevel1, pitchPan1,
    pitch2, fine2, pitchDelay2, pitchFeedback2, pitchLevel2, pitchPan2,
    revEnabled, revMode, revType, revMix, revTime, revPreDelay, revHighRatio,
    revLowRatio, revDiffusion, revDensity, revErDelay, revErBalance,
    revHighPass, revLowPass, revRoomSize, revLiveness, revErNumber, revFeedback,
    revGateLevel, revGateAttack, revGateHold, revGateDecay,
    eq1Frequency, eq1Gain, eq1Q, eq2Frequency, eq2Gain, eq2Q, dynamicDepth, routing,
    combinedRouting, combinedMix, combinedBalance, combinedFeedbackTime, combinedFeedback,
    // Appended to keep host parameter order: modulation wet damping (0 Hz = Thru) and the
    // Reverb + Symphonic (routing 3) level / balance.
    symHighPass, symLowPass, parallelMix, parallelBalance,
    // Flange / Stereo Phasing regeneration (Magicstomp MULTI Flange / Phaser FB).
    modFeedback,
    pitchEngine, microCross, microWidth, phaseStages, phaseOffset, phaseVoice,
    revEngine, infinityFreeze, infinitySize, infinityRate, infinityDepth,
    parameterCount
};

enum class Display { number, reverbTime, lowShelf, highShelf, peak, highPass, lowPass, hold };

struct ParameterInfo
{
    const char* id;
    const char* name;
    float minimum, maximum, step, initial;
    const char* unit = "";
    Display display = Display::number;
};

const std::array<ParameterInfo, parameterCount>& parameterInfo();
using Values = std::array<float, parameterCount>;
Values defaultValues();
float physicalValue(Parameter parameter, float value);
std::string valueText(Parameter parameter, float value);
}
