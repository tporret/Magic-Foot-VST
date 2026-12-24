#include "CompEngine.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace comp
{
const std::array<ParameterInfo, parameterCount>& parameterInfo()
{
    static const std::array<ParameterInfo, parameterCount> info { {
        { "compEnabled", "Compressor Enabled", 0, 1, 1, 0 },
        { "compThreshold", "Comp Threshold", -54, 0, 0.1f, -20, "dB" },
        { "compRatio", "Comp Ratio", 0, ratioCount - 1, 1, 9 },
        { "compAttack", "Comp Attack", 0, 120, 1, 10, "ms" },
        { "compRelease", "Comp Release", 5.8f, 12000, 0, 250, "ms", 0.3f },
        { "compKnee", "Comp Knee", 0, kneeCount - 1, 1, 2 },
        { "compLevel", "Comp Level", 0, 18, 0.5f, 0, "dB" },
    } };
    return info;
}

Values defaultValues()
{
    Values values {};
    for (std::size_t i = 0; i < values.size(); ++i) values[i] = parameterInfo()[i].initial;
    return values;
}

const std::array<float, ratioCount>& ratios()
{
    static const std::array<float, ratioCount> values { 1, 1.1f, 1.3f, 1.5f, 1.7f, 2, 2.5f, 3, 3.5f, 4, 5, 6, 8, 10, 20,
                                                        std::numeric_limits<float>::infinity() };
    return values;
}

const std::array<const char*, ratioCount>& ratioNames()
{
    static const std::array<const char*, ratioCount> names { "1:1", "1.1:1", "1.3:1", "1.5:1", "1.7:1", "2:1", "2.5:1",
                                                             "3:1", "3.5:1", "4:1", "5:1", "6:1", "8:1", "10:1", "20:1",
                                                             "\xe2\x88\x9e:1" };
    return names;
}

const std::array<const char*, kneeCount>& kneeNames()
{
    static const std::array<const char*, kneeCount> names { "Hard", "Soft 1", "Soft 2", "Soft 3", "Soft 4", "Soft 5" };
    return names;
}

namespace
{
float coefficient(float milliseconds, double sampleRate)
{
    return milliseconds <= 0 ? 1.0f
                             : static_cast<float>(-std::expm1(-1 / (static_cast<double>(milliseconds) * 0.001 * sampleRate)));
}
}

void Engine::prepare(double rate, const Values& initial, const Calibration& config)
{
    sampleRate = std::max(1000.0, rate);
    calibration = config;
    makeupCoefficient = coefficient(10, sampleRate);
    setParameters(initial);
    reset();
}

void Engine::reset()
{
    gainReductionDb = 0;
    makeupDb = targetMakeupDb;
}

void Engine::setParameters(const Values& values)
{
    const auto value = [&values](Parameter p)
    {
        const auto& info = parameterInfo()[p];
        return std::clamp(std::isfinite(values[p]) ? values[p] : info.initial, info.minimum, info.maximum);
    };
    const auto active = value(enabled) > 0.5f;
    const auto r = ratios()[static_cast<std::size_t>(std::lround(value(ratio)))];
    // 1:1 (or disabled) never computes gain reduction; 0 dB level then makes the stage an exact identity.
    slope = active ? 1 - 1 / r : 0;
    thresholdDb = value(threshold);
    kneeDb = std::round(value(knee)) * calibration.kneeDbPerStep;
    attackCoefficient = coefficient(value(attack), sampleRate);
    releaseCoefficient = coefficient(value(release), sampleRate);
    targetMakeupDb = active ? value(level) : 0;
}

float Engine::process(float x)
{
    auto target = 0.0f;
    if (slope > 0)
    {
        const auto over = 20 * std::log10(std::max(std::abs(x), 1.0e-6f)) - thresholdDb;
        if (kneeDb > 0 && std::abs(over) * 2 <= kneeDb)
            target = slope * (over + kneeDb * 0.5f) * (over + kneeDb * 0.5f) / (2 * kneeDb);
        else if (over > 0)
            target = slope * over;
    }
    gainReductionDb += (target > gainReductionDb ? attackCoefficient : releaseCoefficient) * (target - gainReductionDb);
    if (target == 0 && gainReductionDb < 1.0e-4f) gainReductionDb = 0;
    makeupDb += makeupCoefficient * (targetMakeupDb - makeupDb);
    if (std::abs(targetMakeupDb - makeupDb) < 1.0e-4f) makeupDb = targetMakeupDb;
    const auto gainDb = makeupDb - gainReductionDb;
    return gainDb == 0 ? x : x * std::pow(10.0f, gainDb * 0.05f);
}
}
