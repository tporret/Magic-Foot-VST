#pragma once

#include "CompEngine.h"
#include "NamCapture.h"

#include <array>
#include <vector>
#include <cstddef>

// Magicstomp AMP MULTI / DIST MULTI front end: input trim -> compressor -> noise gate ->
// 3-band pre-EQ -> amp/dist nonlinearity -> 4-band post-EQ -> cab sim.
namespace amp
{
enum Parameter : std::size_t
{
    enabled, inputTrim, type, gain, master, tone, presence,
    gateThreshold, gateAttack, gateHold, gateDecay,
    preEqLevel, preEq1Freq, preEq1Gain, preEq1Q, preEq2Freq, preEq2Gain, preEq2Q,
    preEq3Freq, preEq3Gain, preEq3Q,
    postEq1Freq, postEq1Gain, postEq1Q, postEq2Freq, postEq2Gain, postEq2Q,
    postEq3Freq, postEq3Gain, postEq3Q, postEq4Freq, postEq4Gain, postEq4Q,
    cabinet, namEnabled, namInputCalDbu,
    gateMode, gateHysteresis, gateRange, gateFilter,
    protection, ceilingDb, ceilingRelease, parameterCount
};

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

constexpr int namType = 20, typeCount = 21, cabinetCount = 17;
// Union of the UB99 Amp (0-10) and Distortion type lists; distTypeIndex maps Distortion raw values.
const std::array<const char*, typeCount>& typeNames();
const std::array<const char*, cabinetCount>& cabinetNames();
constexpr std::array<int, 15> distTypeIndex { 2, 3, 4, 5, 6, 7, 11, 12, 13, 14, 15, 16, 17, 18, 19 };
// First index of each EQ band parameter triple (freq, gain, Q).
constexpr std::array<Parameter, 3> preEqBands { preEq1Freq, preEq2Freq, preEq3Freq };
constexpr std::array<Parameter, 4> postEqBands { postEq1Freq, postEq2Freq, postEq3Freq, postEq4Freq };

enum class Curve { soft, hard, fuzz, solidState, identity };

// Behavioural hypotheses (PROVISIONAL_APPROX), not Yamaha ROM constants.
struct Voicing
{
    float preEmphasisHz, preEmphasisDb, deEmphasisHz, deEmphasisDb;
    float minimumDriveDb, maximumDriveDb, bias, lowPassHz;
    Curve curve;
};

struct Cabinet
{
    float highPassHz, resonanceHz, resonanceDb, midHz, midDb, lowPassHz;
};

struct Calibration
{
    std::array<Voicing, typeCount> voicings;
    std::array<Cabinet, cabinetCount> cabinets;
    float lowInputTrimDb = 10;          // -25 dBm input setting relative to -15 dBm
    float gateFloorDb = -78, gateDbPerStep = 6;
    float toneDbPerStep = 1.6f, presenceDbPerStep = 1.2f, preEqLevelDbPerStep = 2;
    float toneHz = 2000, presenceHz = 4500;
    float probeLevel = 0.25f;           // the shaper is gain-normalised at this input level
};
Calibration defaultCalibration();

// Covers the worst supported conversion (8 kHz model), including rounding.
class DryAlignment
{
public:
    void prepare(double rate, std::size_t extra = 0) {
        history.assign(34 + extra + static_cast<std::size_t>(rate / 250), {});
        cursor = 0;
    }
    void tick(float& l, float& r, int delay) noexcept {
        if (history.empty()) return;
        history[cursor] = { l, r };
        const auto& frame = history[(cursor + history.size() - static_cast<std::size_t>(delay)) % history.size()];
        l = frame[0];
        r = frame[1];
        if (++cursor == history.size()) cursor = 0;
    }
private:
    std::vector<std::array<float,2>> history;
    std::size_t cursor = 0;
};

class Engine
{
public:
    void prepare(double sampleRate, const Values& initial, const Calibration& calibration = defaultCalibration());
    void reset();
    void snapToParameters(const Values& values);
    // Mono core: inputs are averaged, the result is written to every output channel.
    // A null compressor leaves the MULTI compressor stage disabled.
    void process(float* const* channels, int inputChannels, int outputChannels, int numSamples,
                 const Values& values, const comp::Values* compressorValues = nullptr);
    // Current compressor gain reduction (dB, >= 0); 0 while the amp stage is off.
    float getGateGain() const { return active > 0 && gateActive ? gateGain : 1.f; }
    float getCompressorGainReductionDb() const { return active > 0 ? compressor.getGainReductionDb() : 0.0f; }
    NamCapture& capture() { return namCapture; }
    const NamCapture& capture() const { return namCapture; }

    struct Biquad
    {
        enum class Kind { peak, lowShelf, highShelf, lowPass, highPass };
        std::array<float, 5> coefficients { 1, 0, 0, 0, 0 };
        float z1 = 0, z2 = 0;
        void set(double sampleRate, Kind kind, float frequency, float gainDb, float q);
        float process(float input);
        void reset() { z1 = z2 = 0; }
    };

private:
    static constexpr int oversampling = 4, controlInterval = 32;
    void setTarget(const Values& values);
    void updateControls();
    float shape(float input) const;

    double sampleRate = 44100;
    Calibration calibration = defaultCalibration();
    Values current {}, target {};
    float smoothing = 1, activeSmoothing = 1, active = 0;
    int controlCounter = 0;
    std::array<Biquad, 3> preEq;
    std::array<Biquad, 4> postEq, upsample, downsample;
    std::array<Biquad, 5> cab;
    Biquad preEmphasis, deEmphasis, voicingLowPass, toneShelf, presenceShelf;
    float trimGain = 1, preLevelGain = 1, drive = 1, normalisation = 1, masterGain = 1;
    float bias = 0, biasOffset = 0, dcState = 0, dcCoefficient = 0;
    Curve curve = Curve::soft;
    bool cabActive = false, gateActive = false;
    bool gateOpen = false;
    float gateClose = 0, gateFloor = 0, detectorLow = 0, detectorCoefficient = 0;
    float gateThresholdLinear = 0, gateGain = 1, envelope = 0, envelopeRelease = 0;
    float gateAttackCoefficient = 1, gateDecayCoefficient = 1, holdSamples = 0, holdCounter = 0;
    comp::Engine compressor;
    DryAlignment dryAlignment;
    NamCapture namCapture;
};
}
