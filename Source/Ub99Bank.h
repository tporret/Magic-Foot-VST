#pragma once

#include "dsp/MultiTapDelay.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class Ub99Bank
{
public:
    static constexpr std::size_t patchCount = 99;
    static constexpr std::size_t fileSize = 0x4400;
    static constexpr std::size_t headerSize = 0x0600;
    static constexpr std::size_t patchSize = 0x009f;

    enum class Provenance { verifiedManual, verifiedMeasured, provisionalApprox };
    // Per-tap fields of the 8-band delays (0x01/0x02), then Delay+Rev / Delay->Rev (0x2a/0x2b) fields,
    // Symphonic (0x14) / Reverb+Symphonic (0x25) fields, then Amp / Distortion (+ MULTI) fields.
    // EQ band fields (preEqFreq..postEqQ) use RawField::tap as the band index.
    enum class Field { speed, depth, phase, lowCut, highCut, wave, sync,
                       delayLeft, delayRight, feedbackTime, feedback, highPass, lowPass,
                       balance, mix, reverbTime, preDelay, highRatio, diffusion, density,
                       symFreq, symDepth, symDelay, symWave, symMix, symBalance, revSymMix,
                       revHighPass, revLowPass,
                       ampType, ampGain, ampMaster, ampTone, ampPresence, cabType,
                       gateThreshold, gateAttack, gateHold, gateDecay,
                       preEqLevel, preEqFreq, preEqGain, preEqQ, postEqFreq, postEqGain, postEqQ,
                       // AMP / DIST MULTI modulation, delay and reverb sections (the MULTI delay and
                       // reverb also reuse delayLeft..density).
                       modWave, modSpeed, modDepth, modLevel, modDelay, delayLevel, reverbLevel,
                       modFeedback, delayHighRatio,
                       // AMP / DIST MULTI compressor (ahead of the noise gate).
                       compThreshold, compRatio, compAttack, compRelease, compKnee, compLevel };
    static constexpr int fieldCount = 61;
    static bool isBandField(Field field)
    {
        return field >= Field::preEqFreq && field <= Field::postEqQ;
    }
    static bool isAmpAlgorithm(int algorithm) { return algorithm == 0x08 || (algorithm >= 0x37 && algorithm <= 0x3a); }
    static bool isDistortionAlgorithm(int algorithm) { return algorithm == 0x2f || (algorithm >= 0x3b && algorithm <= 0x3e); }
    // AMP MULTI (0x37-0x3a) / DIST MULTI (0x3b-0x3e): Chorus, Flange, Tremolo, Phaser subtypes.
    static bool isMultiAlgorithm(int algorithm) { return algorithm >= 0x37 && algorithm <= 0x3e; }

    struct RawValue
    {
        // auxiliary carries a second raw byte a field depends on (the global W.F. for WAV,
        // the EQ band index for band fields, the MULTI delay time raw for MULTI tap L/R).
        int raw = 0, minimum = 0, maximum = 0, auxiliary = 0;
    };

    struct ScaledValue
    {
        float value = 0.0f;
        Provenance provenance = Provenance::provisionalApprox;
    };

    struct RawField
    {
        int tap = -1; // -1 for patch-wide fields
        Field field = Field::speed;
        RawValue raw;
    };
    using RawFields = std::vector<RawField>;

    // Per-algorithm scaling registry; parsing stays raw so calibration can change later.
    // Values are in plugin parameter units (Hz with 0 = Thru, ms, %, degrees, choice index).
    static bool scale(int algorithm, Field field, RawValue raw, ScaledValue& scaled);
    static const char* provenanceName(Provenance provenance);
    static const char* fieldName(Field field);
    static bool fieldFromName(const std::string& name, Field& field);
    // Namespaced metadata key, e.g. "dly.tap1.speed", "dly.highPass", "rev.time".
    static std::string fieldKey(int tap, Field field);
    // Yamaha 1/12-octave nominal frequency series; index 0 = 20 Hz, 104 = 8 kHz, 116 = 16 kHz.
    static float yamahaFrequency(int index);
    // Yamaha dynamics release series (raw 0-127 -> 6 ms ... 11.5 s); endpoints are published.
    static float compressorReleaseMs(int index);

    struct Patch
    {
        std::string name;
        std::uint8_t effectKind = 0;
        std::array<std::uint8_t, patchSize> data {};

        bool supportsEightTapDelay() const;
        bool toMultiTapParameters(MultiTapDelay::Parameters& parameters,
                                  RawFields* rawFields = nullptr) const;

    private:
        bool readRawParameter(int code, std::uint16_t& value) const;
    };

    static bool parse(const std::uint8_t* data, std::size_t size,
                      Ub99Bank& destination, std::string& error);

    const std::array<Patch, patchCount>& getPatches() const;

private:
    std::array<Patch, patchCount> patches {};
};
