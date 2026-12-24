#pragma once

#include <array>
#include <cstddef>

// AMP MULTI / DIST MULTI compressor: feed-forward peak detector, soft knee, attack/release
// ballistics on the gain reduction and makeup gain. Runs after the input trim, before the gate.
namespace comp
{
enum Parameter : std::size_t { enabled, threshold, ratio, attack, release, knee, level, parameterCount };

struct ParameterInfo
{
    const char* id;
    const char* name;
    float minimum, maximum, step, initial;
    const char* unit = "";
    float skew = 1;
};

const std::array<ParameterInfo, parameterCount>& parameterInfo();
using Values = std::array<float, parameterCount>;
Values defaultValues();

constexpr int ratioCount = 16, kneeCount = 6;
// UB99 / Yamaha ratio list (raw index 0-15); the last entry is infinity (limiting).
const std::array<float, ratioCount>& ratios();
// UTF-8 display names.
const std::array<const char*, ratioCount>& ratioNames();
const std::array<const char*, kneeCount>& kneeNames();

// PROVISIONAL_APPROX: Yamaha publishes the knee steps (Hard, 1-5) but not their widths.
struct Calibration
{
    float kneeDbPerStep = 5;
};

class Engine
{
public:
    void prepare(double sampleRate, const Values& initial, const Calibration& calibration = {});
    void reset();
    // Control-rate update, typically once per block.
    void setParameters(const Values& values);
    float process(float input);
    float getGainReductionDb() const { return gainReductionDb; }

private:
    double sampleRate = 44100;
    Calibration calibration;
    float slope = 0, thresholdDb = 0, kneeDb = 0, targetMakeupDb = 0, makeupDb = 0;
    float attackCoefficient = 1, releaseCoefficient = 1, makeupCoefficient = 1, gainReductionDb = 0;
};
}
