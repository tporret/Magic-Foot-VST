#include "Ub99Bank.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace
{
constexpr std::size_t nameOffset = 16;
constexpr std::size_t nameLength = 12;
constexpr std::size_t recordsOffset = Ub99Bank::headerSize;
constexpr std::size_t parameterDataOffset = 32;
constexpr std::size_t maximumRawParameter = 100;
constexpr int parallelEightTapDelayKind = 0x01;
constexpr int seriesEightTapDelayKind = 0x02;

bool hasValidHeader(const std::uint8_t* data)
{
    constexpr char signature[] = "UB99 V1.00";
    constexpr std::size_t headerCopySize = 64;

    for (std::size_t copy = 0; copy < 2; ++copy)
    {
        const auto start = copy * headerCopySize;
        if (!std::equal(std::begin(signature), std::end(signature) - 1, data + start))
            return false;

        for (auto offset = sizeof(signature) - 1; offset < headerCopySize; ++offset)
            if (data[start + offset] != 0)
                return false;
    }

    return true;
}

std::string readPatchName(const std::uint8_t* data)
{
    auto length = nameLength;
    while (length > 0 && (data[length - 1] == 0 || data[length - 1] == ' '))
        --length;

    return std::string(reinterpret_cast<const char*>(data), length);
}
}

bool Ub99Bank::parse(const std::uint8_t* data, std::size_t size,
                     Ub99Bank& destination, std::string& error)
{
    if (data == nullptr || size != fileSize)
    {
        error = "UB99 bank must be exactly 17,408 bytes.";
        return false;
    }

    if (!hasValidHeader(data))
    {
        error = "File does not have a supported UB99 V1.00 header.";
        return false;
    }

    Ub99Bank parsed;
    for (std::size_t index = 0; index < patchCount; ++index)
    {
        const auto offset = recordsOffset + index * patchSize;
        auto& patch = parsed.patches[index];
        std::copy_n(data + offset, patchSize, patch.data.begin());
        patch.name = readPatchName(data + offset + nameOffset);
        patch.effectKind = patch.data[1];
    }

    destination = std::move(parsed);
    error.clear();
    return true;
}

const std::array<Ub99Bank::Patch, Ub99Bank::patchCount>& Ub99Bank::getPatches() const
{
    return patches;
}

bool Ub99Bank::Patch::supportsEightTapDelay() const
{
    return effectKind == parallelEightTapDelayKind || effectKind == seriesEightTapDelayKind;
}

float Ub99Bank::yamahaFrequency(int index)
{
    // Nominal 1/12-octave mantissas, 40 per decade (Yamaha EQ/filter display series).
    static constexpr int mantissas[] { 100, 106, 112, 118, 125, 132, 140, 150, 160, 170,
                                       180, 190, 200, 212, 224, 236, 250, 265, 280, 300,
                                       315, 335, 355, 375, 400, 425, 450, 475, 500, 530,
                                       560, 600, 630, 670, 710, 750, 800, 850, 900, 950 };
    const auto position = std::max(0, index) + 12;
    return static_cast<float>(mantissas[position % 40]) * 0.01f
         * std::pow(10.0f, static_cast<float>(1 + position / 40));
}

float Ub99Bank::compressorReleaseMs(int index)
{
    // 33 steps of 256 samples at 44.1 kHz (5.805 ms), then the step doubles every 16 entries.
    auto step = 256000.0f / 44100.0f, ms = 0.0f;
    for (int i = 0; i <= std::clamp(index, 0, 127); ++i)
    {
        if (i > 32 && (i - 33) % 16 == 0) step *= 2;
        ms += step;
    }
    return ms;
}

namespace
{
using Field = Ub99Bank::Field;

bool fieldIn(Field field, std::initializer_list<Field> fields)
{
    return std::find(fields.begin(), fields.end(), field) != fields.end();
}

bool algorithmHasField(int algorithm, Field field)
{
    const auto f = static_cast<int>(field);
    if (algorithm == 0x01 || algorithm == 0x02) return field <= Field::sync;
    if (algorithm == 0x2a || algorithm == 0x2b) return f >= static_cast<int>(Field::delayLeft) && field <= Field::density;
    if (algorithm == 0x14) return field >= Field::symFreq && field <= Field::symMix;
    if (algorithm == 0x25)
        return fieldIn(field, { Field::preDelay, Field::reverbTime, Field::highRatio, Field::diffusion,
                                Field::density, Field::symFreq, Field::symDepth, Field::symDelay,
                                Field::symWave, Field::symBalance, Field::revSymMix,
                                Field::revHighPass, Field::revLowPass });
    if (Ub99Bank::isMultiAlgorithm(algorithm)
        && ((field >= Field::delayLeft && field <= Field::density && field != Field::balance && field != Field::mix)
            || field >= Field::modWave))
        return true;
    if (Ub99Bank::isAmpAlgorithm(algorithm))
        return (field >= Field::ampType && field <= Field::cabType) || field == Field::postEqGain
            || (algorithm != 0x08 && field >= Field::gateThreshold && field <= Field::gateDecay);
    if (Ub99Bank::isDistortionAlgorithm(algorithm))
        return (field >= Field::ampType && field <= Field::ampTone)
            || (field >= Field::gateThreshold && field <= Field::postEqQ);
    return false;
}

// Noise gate decay (ms) per raw step 0-79; index 70 is reconstructed (missing from public lists).
constexpr float gateDecayMs[80] {
    6, 17, 29, 41, 52, 64, 75, 87, 99, 110, 122, 133, 145, 157, 168, 180, 192, 215, 238, 261,
    284, 308, 331, 354, 377, 424, 470, 517, 563, 609, 656, 702, 749, 842, 934, 1020, 1120, 1210, 1300, 1390,
    1490, 1670, 1860, 2040, 2230, 2420, 2600, 2790, 2970, 3340, 3720, 4090, 4460, 4830, 5200, 5570, 5940, 6690, 7430, 8170,
    8920, 9660, 10400, 11100, 11800, 13300, 14800, 16300, 17800, 19300, 20800, 22200, 23700, 26700, 29700, 32600, 35600, 38600, 41600, 44500 };
// Distortion type raw value -> amp::typeNames() index (kept here so Ub99Bank stays DSP-independent).
constexpr int distortionTypeIndex[15] { 2, 3, 4, 5, 6, 7, 11, 12, 13, 14, 15, 16, 17, 18, 19 };
constexpr float preEqRange[3][2] { { 50, 500 }, { 200, 2000 }, { 1000, 10000 } };
constexpr float postEqRange[4][2] { { 50, 400 }, { 200, 1600 }, { 600, 4800 }, { 2000, 16000 } };
}

bool Ub99Bank::scale(int algorithm, Field field, RawValue raw, ScaledValue& scaled)
{
    if (!algorithmHasField(algorithm, field)
        || raw.maximum <= raw.minimum || raw.raw < raw.minimum || raw.raw > raw.maximum)
        return false;

    const auto position = static_cast<float>(raw.raw - raw.minimum)
                        / static_cast<float>(raw.maximum - raw.minimum);
    const auto value = static_cast<float>(raw.raw);
    const auto endpoint = raw.raw == raw.minimum || raw.raw == raw.maximum;
    const auto verified = [&](float result) { scaled.value = result; scaled.provenance = Provenance::verifiedManual; return true; };
    // No Yamaha tables are published for the 8-band delays (0x01/0x02): every curve there is
    // provisional. Delay+Rev ranges are published in the 02R96 Owner's Manual (pp. 241-242);
    // linear fields whose raw step count matches the published range/resolution are exact.
    scaled.provenance = Provenance::provisionalApprox;
    const auto multi = isMultiAlgorithm(algorithm);
    // MULTI taps L/R are a 0-100% share of the delay time (raw x 0.1 ms, carried in auxiliary).
    if (multi && (field == Field::delayLeft || field == Field::delayRight))
    {
        if (raw.auxiliary < 0 || raw.auxiliary > 10000) return false;
        scaled.value = static_cast<float>(raw.auxiliary) * 0.1f * value * 0.01f;
        return true;
    }
    // MULTI feedback gains (delay and Flange / Phaser FB) are stored as (gain + 99) / 2; the
    // rounding is unconfirmed.
    if (multi && (field == Field::feedback || field == Field::modFeedback))
    {
        scaled.value = value * 2 - 99;
        return true;
    }
    if (multi && (field == Field::highRatio || field == Field::delayHighRatio))
    {
        scaled.value = 0.1f + value * 0.1f;
        return true;
    }
    switch (field)
    {
        case Field::speed:
            // Exponential 0.1-3 Hz over the first 70%, then 3-18 Hz.
            scaled.value = position <= 0.7f ? 0.1f * std::pow(30.0f, position / 0.7f)
                                            : 3.0f * std::pow(6.0f, (position - 0.7f) / 0.3f);
            return true;
        case Field::depth: scaled.value = position * 5.0f; return true;
        case Field::phase: scaled.value = position >= 0.5f ? 180.0f : 0.0f; return true;
        // 0 = Thru; higher raw values cut harder (20-800 Hz / 20 kHz-800 Hz, exponential).
        case Field::lowCut: scaled.value = raw.raw == 0 ? 0.0f : 20.0f * std::pow(40.0f, position); return true;
        case Field::highCut: scaled.value = raw.raw == 0 ? 0.0f : 20000.0f * std::pow(0.04f, position); return true;
        // WAV: 0 = Sine, 1 = the global W.F. shape (0 Triangle, 1 Saw Up, 2 Saw Down).
        case Field::wave:
            if (raw.auxiliary < 0 || raw.auxiliary > 2) return false;
            scaled.value = raw.raw == 0 ? 0.0f : static_cast<float>(1 + raw.auxiliary);
            return true;
        // SYN: index of the tap whose LFO this tap follows (LFO sharing, not tempo sync).
        case Field::sync: scaled.value = value; return true;
        case Field::delayLeft:
        case Field::delayRight:
        case Field::feedbackTime:
        case Field::preDelay:
            scaled.value = value * 0.1f;
            scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::feedback:
            scaled.value = value - 99.0f;
            scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::balance:
        case Field::density:
            scaled.value = value;
            scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::highRatio:
            scaled.value = 0.1f + value * 0.1f;
            scaled.provenance = Provenance::verifiedManual;
            return true;
        // Thru and the published endpoints are exact; interior steps use the nominal series.
        case Field::highPass:
            scaled.value = raw.raw == 0 ? 0.0f : yamahaFrequency(raw.raw);
            if (raw.raw == raw.minimum || raw.raw == 1 || raw.raw == raw.maximum)
                scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::lowPass:
            scaled.value = raw.raw == raw.maximum ? 0.0f : yamahaFrequency(raw.raw + 16);
            if (raw.raw == raw.minimum || raw.raw == raw.maximum - 1 || raw.raw == raw.maximum)
                scaled.provenance = Provenance::verifiedManual;
            return true;
        // Stored as the existing parameter's raw index; the step tables are not published.
        case Field::mix:
        case Field::reverbTime:
        case Field::diffusion:
            scaled.value = value;
            return true;
        // Symphonic: Hz / % / ms resolutions match the UB99 tables exactly.
        case Field::symFreq: return verified(0.05f + value * 0.05f);
        case Field::symDelay: return verified(value * 0.1f);
        case Field::symDepth:
        case Field::symWave:
        case Field::symMix:
        case Field::symBalance:
        case Field::revSymMix:
        case Field::gateAttack:
            return verified(value);
        // Stored as the SPX filter's raw index; Thru and the published endpoints are exact.
        case Field::revHighPass:
            scaled.value = value;
            if (endpoint || raw.raw == 1) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::revLowPass:
            scaled.value = value;
            if (endpoint || raw.raw == raw.maximum - 1) scaled.provenance = Provenance::verifiedManual;
            return true;
        // Amp types 0-10 index the union list directly; Distortion types are remapped.
        case Field::ampType:
            if (isDistortionAlgorithm(algorithm))
            {
                if (raw.raw > 14) return false;
                scaled.value = static_cast<float>(distortionTypeIndex[raw.raw]);
            }
            else
            {
                if (raw.raw > 10) return false;
                scaled.value = value;
            }
            return true;
        case Field::ampGain:
        case Field::ampMaster:
        case Field::ampTone:
        case Field::ampPresence:
        case Field::gateThreshold:
        case Field::preEqLevel:
            return verified(value * 0.1f);
        case Field::cabType:
            scaled.value = value;
            if (raw.raw == 0) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::gateHold:
            scaled.value = 0.2f * std::pow(2040.0f / 0.2f, position);
            if (endpoint) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::gateDecay:
            if (raw.raw > 79) return false;
            scaled.value = gateDecayMs[raw.raw];
            if (raw.raw != 70) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::preEqFreq:
        case Field::postEqFreq:
        {
            const auto bands = field == Field::preEqFreq ? 3 : 4;
            if (raw.auxiliary < 0 || raw.auxiliary >= bands) return false;
            const auto* range = field == Field::preEqFreq ? preEqRange[raw.auxiliary] : postEqRange[raw.auxiliary];
            scaled.value = range[0] * std::pow(range[1] / range[0], position);
            if (endpoint) scaled.provenance = Provenance::verifiedManual;
            return true;
        }
        case Field::preEqQ:
        case Field::postEqQ:
            scaled.value = 0.1f * std::pow(200.0f, position);
            if (endpoint) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::preEqGain:
        case Field::postEqGain:
            // AMP tone-stack knobs (0-10) are approximated as post-EQ band gains.
            if (isAmpAlgorithm(algorithm))
            {
                scaled.value = (value * 0.1f - 5) * 2.4f;
                return true;
            }
            return verified(value * 0.2f - 12);
        // MULTI modulation: 0-10 knobs (raw x 0.1) map 1:1 onto percent; delay is raw x 0.1 ms.
        case Field::modWave:
            // Tremolo's Square (raw 2) falls back to Triangle in the SPX engine.
            scaled.value = std::min(value, 1.0f);
            if (raw.raw < 2) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::modSpeed:
            // Speed knob 0-10 -> 0.1-10 Hz exponential; Yamaha publishes no Hz table for it.
            scaled.value = 0.1f * std::pow(100.0f, position);
            return true;
        case Field::modDepth:
        case Field::modLevel:
        case Field::reverbLevel:
            return verified(value);
        case Field::delayLevel: return verified(value * 0.01f);
        case Field::modDelay: return verified(value * 0.1f);
        case Field::modFeedback:
        case Field::delayHighRatio: return false; // MULTI only, scaled above.
        // MULTI compressor (MagicstompFrenzy offsets; Yamaha dynamics tables).
        case Field::compThreshold: return verified(value * 0.1f - 54);
        case Field::compRatio:
        case Field::compKnee:
        case Field::compAttack:
            return verified(value);
        case Field::compRelease:
            scaled.value = compressorReleaseMs(raw.raw);
            if (endpoint) scaled.provenance = Provenance::verifiedManual;
            return true;
        case Field::compLevel: return verified(value * 0.5f);
    }
    return false;
}

const char* Ub99Bank::fieldName(Field field)
{
    static constexpr const char* names[fieldCount] {
        "speed", "depth", "phase", "lowCut", "highCut", "wave", "sync",
        "timeL", "timeR", "feedbackTime", "feedback", "highPass", "lowPass",
        "balance", "mix", "time", "preDelay", "highRatio", "diffusion", "density",
        "symFreq", "symDepth", "symDelay", "symWave", "symMix", "symBalance", "revSymMix",
        "revHighPass", "revLowPass",
        "ampType", "ampGain", "ampMaster", "ampTone", "ampPresence", "cabType",
        "gateThreshold", "gateAttack", "gateHold", "gateDecay",
        "preEqLevel", "preEqFreq", "preEqGain", "preEqQ", "postEqFreq", "postEqGain", "postEqQ",
        "modWave", "modSpeed", "modDepth", "modLevel", "modDelay", "delayLevel", "reverbLevel",
        "modFeedback", "delayHighRatio",
        "compThreshold", "compRatio", "compAttack", "compRelease", "compKnee", "compLevel" };
    return names[static_cast<int>(field)];
}

bool Ub99Bank::fieldFromName(const std::string& name, Field& field)
{
    for (int i = 0; i < fieldCount; ++i)
        if (name == fieldName(static_cast<Field>(i)))
        {
            field = static_cast<Field>(i);
            return true;
        }
    return false;
}

std::string Ub99Bank::fieldKey(int tap, Field field)
{
    if (isBandField(field))
    {
        const auto pre = field <= Field::preEqQ;
        const auto part = static_cast<int>(field) - static_cast<int>(pre ? Field::preEqFreq : Field::postEqFreq);
        static constexpr const char* parts[] { "freq", "gain", "q" };
        return std::string(pre ? "preEq.band" : "postEq.band") + std::to_string(tap + 1) + "." + parts[part];
    }
    if (tap >= 0)
        return "dly.tap" + std::to_string(tap + 1) + "." + fieldName(field);
    if (field >= Field::modWave)
    {
        static constexpr const char* keys[] {
            "mod.wave", "mod.speed", "mod.depth", "mod.level", "mod.delay", "dly.level", "rev.level",
            "mod.feedback", "dly.highRatio",
            "comp.threshold", "comp.ratio", "comp.attack", "comp.release", "comp.knee", "comp.level" };
        return keys[static_cast<int>(field) - static_cast<int>(Field::modWave)];
    }
    if (field >= Field::symFreq)
    {
        static constexpr const char* keys[] {
            "sym.freq", "sym.depth", "sym.delay", "sym.wave", "sym.mix", "sym.balance", "fx.revSymMix",
            "rev.highPass", "rev.lowPass",
            "amp.type", "amp.gain", "amp.master", "amp.tone", "amp.presence", "cab.type",
            "amp.gateThreshold", "amp.gateAttack", "amp.gateHold", "amp.gateDecay", "preEq.level" };
        return keys[static_cast<int>(field) - static_cast<int>(Field::symFreq)];
    }
    const auto reverb = static_cast<int>(field) >= static_cast<int>(Field::reverbTime);
    return std::string(field == Field::mix ? "fx." : reverb ? "rev." : "dly.") + fieldName(field);
}

const char* Ub99Bank::provenanceName(Provenance provenance)
{
    switch (provenance)
    {
        case Provenance::verifiedManual: return "VERIFIED_MANUAL";
        case Provenance::verifiedMeasured: return "VERIFIED_MEASURED";
        case Provenance::provisionalApprox: return "PROVISIONAL_APPROX";
    }
    return "UNKNOWN";
}

bool Ub99Bank::Patch::readRawParameter(int code, std::uint16_t& value) const
{
    if (code < 0)
        return false;

    if (code <= 0x0a)
    {
        const auto offset = parameterDataOffset + 2 * static_cast<std::size_t>(code);
        if (offset + 1 >= data.size() || data[offset] > 0x7f || data[offset + 1] > 0x7f)
            return false;

        value = static_cast<std::uint16_t>((data[offset] << 7) | data[offset + 1]);
        return true;
    }

    const auto offset = 43 + static_cast<std::size_t>(code);
    if (offset >= data.size() || data[offset] > 0x7f)
        return false;

    value = data[offset];
    return true;
}

bool Ub99Bank::Patch::toMultiTapParameters(MultiTapDelay::Parameters& parameters,
                                           RawFields* rawFields) const
{
    if (!supportsEightTapDelay())
        return false;

    MultiTapDelay::Parameters converted;
    RawFields fields;
    if (effectKind == seriesEightTapDelayKind)
        converted.routing = MultiTapDelay::Routing::series;
    std::uint16_t effectLevel = 0;
    std::uint16_t directLevel = 0;
    std::uint16_t waveForm = 0;
    if (!readRawParameter(0x08, effectLevel) || !readRawParameter(0x09, directLevel)
        || !readRawParameter(0x0b, waveForm))
        return false;

    const auto wet = static_cast<float>(effectLevel) * 0.1f;
    const auto dry = static_cast<float>(directLevel) * 0.1f;
    converted.mix = wet + dry > 0.0f ? wet / (wet + dry) : 0.5f;

    converted.feedback = 0.9f;
    for (std::size_t tap = 0; tap < MultiTapDelay::tapCount; ++tap)
    {
        const auto baseCode = 0x13 + static_cast<int>(tap) * 0x0b;
        std::uint16_t rawDelay = 0;
        std::uint16_t rawFeedback = 0;
        std::uint16_t rawTap = 0;
        std::uint16_t rawPan = 0;
        std::uint16_t rawLevel = 0;
        if (!readRawParameter(static_cast<int>(tap), rawDelay)
            || !readRawParameter(baseCode + 2, rawFeedback)
            || !readRawParameter(baseCode + 5, rawTap)
            || !readRawParameter(baseCode + 8, rawPan)
            || !readRawParameter(baseCode + 9, rawLevel))
            return false;

        auto& convertedTap = converted.taps[tap];
        convertedTap.delayMilliseconds = static_cast<float>(rawDelay) * 0.1f;
        convertedTap.level = std::clamp(static_cast<float>(rawLevel)
                                             / static_cast<float>(maximumRawParameter),
                                         0.0f, 1.0f);
        convertedTap.pan = std::clamp(static_cast<float>(rawPan) / 50.0f - 1.0f,
                                      -1.0f, 1.0f);
        convertedTap.enabled = rawTap > 0 && rawLevel > 0;
        convertedTap.feedback = std::clamp(
            static_cast<float>(rawFeedback) / static_cast<float>(maximumRawParameter),
            0.0f, 1.0f);

        // Code offset from the tap base and raw maximum for each per-tap field.
        constexpr std::array<std::pair<Field, std::pair<int, int>>, 7> fieldCodes { {
            { Field::speed, { 6, 100 } }, { Field::depth, { 7, 100 } }, { Field::phase, { 4, 1 } },
            { Field::lowCut, { 0, 100 } }, { Field::highCut, { 1, 100 } }, { Field::wave, { 3, 1 } },
            { Field::sync, { 10, 7 } } } };
        for (const auto& [field, code] : fieldCodes)
        {
            std::uint16_t value = 0;
            if (!readRawParameter(baseCode + code.first, value))
                return false;
            const RawValue raw { value, 0, code.second, field == Field::wave ? waveForm : 0 };
            ScaledValue scaled;
            if (!scale(effectKind, field, raw, scaled))
                return false;
            fields.push_back({ static_cast<int>(tap), field, raw });
            switch (field)
            {
                case Field::speed: convertedTap.lfoRateHz = scaled.value; break;
                case Field::depth: convertedTap.lfoDepthMilliseconds = scaled.value; break;
                case Field::phase: convertedTap.lfoPhaseDegrees = scaled.value; break;
                case Field::lowCut: convertedTap.lowCutHz = scaled.value; break;
                case Field::highCut: convertedTap.highCutHz = scaled.value; break;
                case Field::wave:
                    convertedTap.lfoWaveform = static_cast<MultiTapDelay::Waveform>(scaled.value);
                    break;
                case Field::sync: convertedTap.lfoSyncTap = static_cast<int>(scaled.value); break;
                default: break;
            }
        }
    }

    parameters = converted;
    if (rawFields != nullptr)
        *rawFields = std::move(fields);
    return true;
}
