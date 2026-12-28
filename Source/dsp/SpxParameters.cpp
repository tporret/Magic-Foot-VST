#include "SpxParameters.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace spx
{
const std::array<ParameterInfo, parameterCount>& parameterInfo()
{
    static const std::array<ParameterInfo, parameterCount> info {{
        { "spxModEnabled", "Modulation Enabled", 0, 1, 1, 0 },
        { "spxModMode", "Modulation Mode", 0, 5, 1, 0 },
        { "spxVintage", "Vintage Clock", 0, 1, 1, 0 },
        { "spxModMix", "Modulation Mix", 0, 100, 1, 50, "%" },
        { "spxModRate", "Modulation Frequency", 0.05f, 40, 0.05f, 0.8f, "Hz" },
        { "spxModDepth", "Modulation Depth", 0, 100, 1, 50, "%" },
        { "spxModDelay", "Modulation Delay", 0, 500, 0.1f, 3, "ms" },
        { "spxModWave", "Modulation Wave", 0, 1, 1, 0 },
        { "spxLowShelfFreq", "Low Shelf Frequency", 0, 103, 1, 40, "Hz", Display::lowShelf },
        { "spxLowShelfGain", "Low Shelf Gain", -12, 12, 0.5f, 0, "dB" },
        { "spxPeakFreq", "Modulation EQ Frequency", 0, 76, 1, 40, "Hz", Display::peak },
        { "spxPeakGain", "Modulation EQ Gain", -12, 12, 0.5f, 0, "dB" },
        { "spxPeakQ", "Modulation EQ Q (raw)", 0, 40, 1, 7 },
        { "spxHighShelfFreq", "High Shelf Frequency", 0, 100, 1, 75, "Hz", Display::highShelf },
        { "spxHighShelfGain", "High Shelf Gain", -12, 12, 0.5f, 0, "dB" },
        { "spxPitchMode", "Pitch Mode", 1, 10, 1, 5 },
        { "spxPitch1", "Pitch 1", -12, 12, 1, 0, "st" },
        { "spxFine1", "Fine 1", -50, 50, 1, -8, "ct" },
        { "spxPitchDelay1", "Pitch Delay 1", 0, 1000, 0.1f, 0, "ms" },
        { "spxPitchFeedback1", "Pitch Feedback 1", -99, 99, 1, 0, "%" },
        { "spxPitchLevel1", "Pitch Level 1", -100, 100, 2, 100, "%" },
        { "spxPitchPan1", "Pitch Pan 1", -63, 63, 1, -63 },
        { "spxPitch2", "Pitch 2", -12, 12, 1, 0, "st" },
        { "spxFine2", "Fine 2", -50, 50, 1, 8, "ct" },
        { "spxPitchDelay2", "Pitch Delay 2", 0, 1000, 0.1f, 0, "ms" },
        { "spxPitchFeedback2", "Pitch Feedback 2", -99, 99, 1, 0, "%" },
        { "spxPitchLevel2", "Pitch Level 2", -100, 100, 2, 100, "%" },
        { "spxPitchPan2", "Pitch Pan 2", -63, 63, 1, 63 },
        { "spxRevEnabled", "Reverb Enabled", 0, 1, 1, 0 },
        { "spxRevMode", "Reverb Algorithm", 0, 3, 1, 0 },
        { "spxRevType", "Reverb Type", 0, 5, 1, 0 },
        { "spxRevMix", "Reverb Mix", 0, 100, 1, 25, "%" },
        { "spxRevTime", "Reverb Time", 0, 83, 1, 17, "s", Display::reverbTime },
        { "spxRevPreDelay", "Initial Delay", 0, 500, 0.1f, 20, "ms" },
        { "spxRevHighRatio", "High Ratio", 0.1f, 1, 0.1f, 0.6f },
        { "spxRevLowRatio", "Low Ratio", 0.1f, 2.4f, 0.1f, 1 },
        { "spxRevDiffusion", "Diffusion", 0, 10, 1, 7 },
        { "spxRevDensity", "Density", 0, 100, 1, 85, "%" },
        { "spxRevErDelay", "ER / Reverb Delay", 0, 100, 0.1f, 2, "ms" },
        { "spxRevErBalance", "ER / Reverb Balance", 0, 100, 1, 50, "%" },
        { "spxRevHighPass", "Reverb High Pass", 0, 104, 1, 0, "Hz", Display::highPass },
        { "spxRevLowPass", "Reverb Low Pass", 0, 101, 1, 101, "Hz", Display::lowPass },
        { "spxRevRoomSize", "Room Size", 0.1f, 20, 0.1f, 1 },
        { "spxRevLiveness", "Liveness", 0, 10, 1, 5 },
        { "spxRevErNumber", "ER Number", 1, 19, 1, 19 },
        { "spxRevFeedback", "ER Feedback", -99, 99, 1, 0, "%" },
        { "spxRevGateLevel", "Reverb Gate Level", -61, 0, 1, -61, "dB" },
        { "spxRevGateAttack", "Reverb Gate Attack", 0, 120, 1, 0, "ms" },
        { "spxRevGateHold", "Reverb Gate Hold", 0, 107, 1, 70, "ms", Display::hold },
        { "spxRevGateDecay", "Reverb Gate Decay (raw)", 0, 79, 1, 30 },
        { "spxEq1Freq", "Wet EQ 1 Frequency", 20, 20000, 1, 400, "Hz" },
        { "spxEq1Gain", "Wet EQ 1 Gain", -12, 12, 0.5f, 0, "dB" },
        { "spxEq1Q", "Wet EQ 1 Q", 0.1f, 10, 0.1f, 0.7f },
        { "spxEq2Freq", "Wet EQ 2 Frequency", 20, 20000, 1, 4000, "Hz" },
        { "spxEq2Gain", "Wet EQ 2 Gain", -12, 12, 0.5f, 0, "dB" },
        { "spxEq2Q", "Wet EQ 2 Q", 0.1f, 10, 0.1f, 0.7f },
        { "spxDynamicDepth", "Wet Dynamic Filter", 0, 100, 1, 0, "%" },
        { "spxRouting", "SPX Routing", 0, 3, 1, 0 },
        { "spxCombinedRouting", "Delay / Reverb Routing", 0, 2, 1, 0 },
        { "spxCombinedMix", "Combined Wet Level", 0, 100, 1, 50, "%" },
        { "spxCombinedBalance", "Delay / Reverb Balance", 0, 100, 1, 50, "%" },
        { "spxCombinedFeedbackTime", "Combined Feedback Time", 0, 1000, 0.1f, 250, "ms" },
        { "spxCombinedFeedback", "Combined Feedback", -99, 99, 1, 0, "%" },
        { "spxSymHighPass", "Modulation Wet High Pass", 0, 8000, 1, 0, "Hz" },
        { "spxSymLowPass", "Modulation Wet Low Pass", 0, 16000, 1, 0, "Hz" },
        { "spxParallelMix", "Reverb + Symphonic Level", 0, 100, 1, 50, "%" },
        { "spxParallelBalance", "Reverb / Symphonic Balance", 0, 100, 1, 50, "%" },
        { "spxModFeedback", "Modulation Feedback", -99, 99, 1, 50, "%" },
        { "spxPitchEngine", "Dual Pitch Engine", 0, 2, 1, 0 },
        { "spxMicroCross", "MicroPitch Crossfeed", 0, 100, 1, 0, "%" },
        { "spxMicroWidth", "MicroPitch Width", 0, 100, 1, 100, "%" },
        { "spxPhaseStages", "Stereo Phasing Stages", 0, 4, 1, 0 },
        { "spxPhaseOffset", "Phaser Stereo Offset", 0, 180, 1, 90, "deg" },
        { "spxPhaseVoice", "Phaser Voicing", 0, 1, 1, 0 },
        { "spxRevEngine", "Reverb Engine", 0, 1, 1, 0 },
        { "spxInfinityFreeze", "Infinity Freeze", 0, 1, 1, 0 },
        { "spxInfinitySize", "Infinity Size", 25, 200, 1, 100, "%" },
        { "spxInfinityRate", "Infinity Mod Rate", 0.05f, 5, 0.01f, 0.3f, "Hz" },
        { "spxInfinityDepth", "Infinity Mod Depth", 0, 100, 1, 25, "%" }
    }};
    return info;
}

Values defaultValues()
{
    Values values {};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = parameterInfo()[i].initial;
    return values;
}

float physicalValue(Parameter parameter, float value)
{
    const auto& info = parameterInfo()[parameter];
    value = std::clamp(value, info.minimum, info.maximum);
    const auto exponential = [value](float low, float high, float first, float last)
    {
        return low * std::pow(high / low, (value - first) / (last - first));
    };
    switch (info.display)
    {
        case Display::reverbTime:
            if (value < 47) return 0.3f + value * 0.1f;
            if (value < 57) return 5 + (value - 47) * 0.5f;
            if (value < 67) return 10 + value - 57;
            return 20 + (value - 67) * 5;
        case Display::lowShelf: return exponential(21.2f, 8000, 0, 103);
        case Display::highShelf: return exponential(50, 16000, 0, 100);
        case Display::peak: return exponential(100, 8000, 0, 76);
        case Display::highPass:
            if (value == 0) return 0;
            return value < 29 ? exponential(20, 100, 0, 28)
                              : exponential(106, 8000, 29, 104);
        case Display::lowPass:
            if (value == 101) return 0;
            return value < 13 ? exponential(50, 100, 0, 12)
                              : exponential(106, 16000, 13, 100);
        case Display::hold: return exponential(0.2f, 2040, 0, 107);
        case Display::number: return value;
    }
    return value;
}

std::string valueText(Parameter parameter, float value)
{
    const auto actual = physicalValue(parameter, value);
    if ((parameter == revHighPass || parameter == revLowPass || parameter == symHighPass
         || parameter == symLowPass) && actual == 0)
        return "Thru";
    if (parameter == revGateLevel && value <= -61)
        return "Off";
    std::ostringstream text;
    const auto precision = parameterInfo()[parameter].display == Display::number
        ? (parameterInfo()[parameter].step < 0.1f ? 2 : parameterInfo()[parameter].step < 1 ? 1 : 0)
        : (actual < 100 ? 1 : 0);
    text << std::fixed << std::setprecision(precision) << actual;
    if (parameterInfo()[parameter].unit[0] != 0)
        text << " " << parameterInfo()[parameter].unit;
    return text.str();
}
}
