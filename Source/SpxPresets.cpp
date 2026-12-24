#include "SpxPresets.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>

namespace spx
{
bool supportsCombinedPatch(const Ub99Bank::Patch& patch)
{
    return patch.effectKind == 0x2a || patch.effectKind == 0x2b;
}

bool mapCombinedPatch(const Ub99Bank::Patch& patch, CombinedPatch& result, std::string& error)
{
    if (!supportsCombinedPatch(patch) || patch.data[0] != 0 || patch.data[1] != patch.effectKind)
    {
        error = "Unsupported or inconsistent delay/reverb algorithm.";
        return false;
    }

    bool valid = true;
    const auto read = [&](std::size_t offset, int width, unsigned maximum)
    {
        unsigned value = 0;
        for (int i = 0; i < width; ++i)
        {
            const auto byte = patch.data[32 + offset + static_cast<std::size_t>(i)];
            if (byte > 127) valid = false;
            value = (value << 7) | byte;
        }
        if (value > maximum) valid = false;
        return value;
    };
    CombinedPatch converted;
    converted.serial = patch.effectKind == 0x2b;
    converted.reverb = defaultValues();
    converted.reverb[revEnabled] = 1;
    using Field = Ub99Bank::Field;
    const auto field = [&](Field name, std::size_t offset, int width, unsigned maximum)
    {
        const Ub99Bank::RawValue raw { static_cast<int>(read(offset, width, maximum)), 0,
                                       static_cast<int>(maximum) };
        Ub99Bank::ScaledValue scaled;
        if (!valid || !Ub99Bank::scale(patch.effectKind, name, raw, scaled))
        {
            valid = false;
            return 0.0f;
        }
        converted.rawFields.push_back({ -1, name, raw });
        return scaled.value;
    };
    converted.feedback = field(Field::feedback, 0, 2, 198) * 0.01f;
    converted.reverb[revPreDelay] = field(Field::preDelay, 2, 2, 5000);
    converted.delayLeftMs = field(Field::delayLeft, 0x10, 2, 10000);
    converted.delayRightMs = field(Field::delayRight, 0x12, 2, 10000);
    converted.feedbackTimeMs = field(Field::feedbackTime, 0x14, 2, 10000);
    read(0x1e, 1, 9); // Delay high-ratio has no equivalent in the existing delay.
    converted.feedbackHighPassHz = field(Field::highPass, 0x1f, 1, 104);
    converted.feedbackLowPassHz = field(Field::lowPass, 0x20, 1, 101);
    converted.balance = field(Field::balance, 0x21, 1, 100) * 0.01f;
    converted.mix = field(Field::mix, 0x28, 1, 100) * 0.01f;
    converted.reverb[revTime] = field(Field::reverbTime, 0x29, 1, 83);
    converted.reverb[revHighRatio] = field(Field::highRatio, 0x2a, 1, 9);
    converted.reverb[revDiffusion] = field(Field::diffusion, 0x2b, 1, 10);
    converted.reverb[revDensity] = field(Field::density, 0x2c, 1, 100);
    if (!valid)
    {
        error = "Invalid or out-of-range delay/reverb patch parameter.";
        return false;
    }
    result = converted;
    error.clear();
    return true;
}

bool supportsPatch(const Ub99Bank::Patch& patch)
{
    return (patch.effectKind >= 0x09 && patch.effectKind <= 0x0c)
        || patch.effectKind == 0x14 || patch.effectKind == 0x19 || patch.effectKind == 0x25;
}

bool mapPatch(const Ub99Bank::Patch& patch, Values& values, std::string& error, Ub99Bank::RawFields* rawFields)
{
    error.clear();
    if (!supportsPatch(patch))
    {
        error = "Unsupported algorithm: only Reverb, Early Reflections, Gate, Reverse Gate, Symphonic, Reverb + Symphonic and Dual Pitch are mapped.";
        return false;
    }
    if (patch.data[0] != 0 || patch.data[1] != patch.effectKind)
    {
        error = "Inconsistent patch algorithm identifier.";
        return false;
    }
    auto mapped = defaultValues();
    Ub99Bank::RawFields fields;
    bool valid = true;
    const auto readRaw = [&](std::size_t offset, int width)
    {
        unsigned raw = 0;
        for (int i = 0; i < width; ++i)
        {
            const auto byte = patch.data[32 + offset + static_cast<std::size_t>(i)];
            if (byte > 127) valid = false;
            raw = (raw << 7) | byte;
        }
        return raw;
    };
    const auto read = [&](Parameter parameter, std::size_t offset, int width = 1,
                          float scale = 1, float bias = 0)
    {
        const auto value = static_cast<float>(readRaw(offset, width)) * scale + bias;
        const auto& info = parameterInfo()[parameter];
        if (value < info.minimum - 0.0001f || value > info.maximum + 0.0001f)
        {
            error = std::string("Out-of-range patch parameter: ") + info.name;
            valid = false;
        }
        mapped[parameter] = value;
    };
    // Tracked field: scaled through the Ub99Bank registry and recorded for metadata.
    const auto field = [&](Ub99Bank::Field name, Parameter parameter, std::size_t offset, int width, int maximum)
    {
        const Ub99Bank::RawValue raw { static_cast<int>(readRaw(offset, width)), 0, maximum };
        Ub99Bank::ScaledValue scaled;
        if (!valid || !Ub99Bank::scale(patch.effectKind, name, raw, scaled))
        {
            error = std::string("Out-of-range patch parameter: ") + parameterInfo()[parameter].name;
            valid = false;
            return;
        }
        fields.push_back({ -1, name, raw });
        mapped[parameter] = scaled.value;
    };
    using Field = Ub99Bank::Field;
    if (patch.effectKind == 0x14)
    {
        mapped[modEnabled] = 1;
        field(Field::symFreq, modRate, 0x10, 2, 799);
        field(Field::symDepth, modDepth, 0x12, 2, 100);
        field(Field::symDelay, modDelay, 0x14, 2, 5000);
        field(Field::symWave, modWave, 0x16, 1, 1);
        read(lowShelfFrequency, 0x1e);
        read(lowShelfGain, 0x1f, 1, 0.5f, -12);
        read(peakFrequency, 0x20);
        read(peakGain, 0x21, 1, 0.5f, -12);
        read(peakQ, 0x22);
        read(highShelfFrequency, 0x24);
        read(highShelfGain, 0x25, 1, 0.5f, -12);
        field(Field::symMix, modMix, 0x28, 1, 100);
    }
    else if (patch.effectKind == 0x25)
    {
        // Reverb + Symphonic: both effects run in parallel from the dry input (routing 3).
        mapped[modEnabled] = 1;
        mapped[revEnabled] = 1;
        mapped[routing] = 3;
        mapped[modMix] = 100;
        mapped[revMix] = 100;
        field(Field::preDelay, revPreDelay, 0x10, 2, 5000);
        field(Field::symFreq, modRate, 0x12, 2, 799);
        field(Field::symDelay, modDelay, 0x14, 2, 5000);
        field(Field::symWave, modWave, 0x16, 1, 1);
        field(Field::reverbTime, revTime, 0x1e, 1, 83);
        field(Field::highRatio, revHighRatio, 0x1f, 1, 9);
        field(Field::diffusion, revDiffusion, 0x20, 1, 10);
        field(Field::density, revDensity, 0x21, 1, 100);
        field(Field::revHighPass, revHighPass, 0x22, 1, 104);
        field(Field::revLowPass, revLowPass, 0x24, 1, 101);
        field(Field::symBalance, parallelBalance, 0x25, 1, 100);
        field(Field::symDepth, modDepth, 0x26, 1, 100);
        field(Field::revSymMix, parallelMix, 0x28, 1, 100);
    }
    else if (patch.effectKind == 0x19)
    {
        mapped[modEnabled] = 1;
        mapped[modMode] = 3;
        read(pitchFeedback2, 0, 2, 1, -99);
        read(pitchDelay1, 0x10, 2, 0.1f);
        read(pitchFeedback1, 0x12, 2, 1, -99);
        read(pitchDelay2, 0x14, 2, 0.1f);
        read(pitchMode, 0x16, 1, 1, 1);
        read(pitch1, 0x1e, 1, 1, -12);
        read(fine1, 0x1f, 1, 1, -50);
        read(pitchLevel1, 0x20, 1, 2, -100);
        read(pitchPan1, 0x21, 1, 1, -63);
        read(pitch2, 0x22, 1, 1, -12);
        read(fine2, 0x23, 1, 1, -50);
        read(pitchLevel2, 0x24, 1, 2, -100);
        read(pitchPan2, 0x25, 1, 1, -63);
        read(modMix, 0x28);
    }
    else
    {
        mapped[revEnabled] = 1;
        mapped[revMode] = static_cast<float>(patch.effectKind - 0x09);
        read(revPreDelay, 0x10, 2, 0.1f);
        read(revType, 0x16);
        read(revMix, 0x28);
        if (patch.effectKind == 0x09)
        {
            read(revHighRatio, 0, 2, 0.1f, 0.1f);
            read(revErDelay, 0x12, 2, 0.1f);
            read(revTime, 0x14, 2);
            read(revLowRatio, 0x1e, 1, 0.1f, 0.1f);
            read(revDiffusion, 0x1f);
            read(revDensity, 0x20);
            read(revErBalance, 0x21);
            read(revHighPass, 0x22);
            read(revLowPass, 0x23);
            read(revGateLevel, 0x24, 1, 1, -61);
            read(revGateAttack, 0x25);
            read(revGateHold, 0x26);
            read(revGateDecay, 0x27);
            if (mapped[revType] > 3) valid = false;
        }
        else
        {
            read(revFeedback, 0x12, 2, 1, -99);
            read(revRoomSize, 0x14, 2, 0.1f, 0.1f);
            read(revLiveness, 0x1f);
            read(revDiffusion, 0x20);
            read(revDensity, 0x21);
            read(revErNumber, 0x22, 1, 1, 1);
            read(revHighRatio, 0x25, 1, 0.1f, 0.1f);
            read(revHighPass, 0x26);
            read(revLowPass, 0x27);
            if (patch.effectKind != 0x0a && mapped[revType] > 1) valid = false;
        }
    }
    if (!valid)
    {
        if (error.empty()) error = "Invalid patch data or algorithm subtype.";
        return false;
    }
    values = mapped;
    if (rawFields != nullptr) *rawFields = std::move(fields);
    error.clear();
    return true;
}

bool supportsAmpPatch(const Ub99Bank::Patch& patch)
{
    return Ub99Bank::isAmpAlgorithm(patch.effectKind) || Ub99Bank::isDistortionAlgorithm(patch.effectKind);
}

bool mapAmpPatch(const Ub99Bank::Patch& patch, AmpPatch& result, std::string& error)
{
    if (!supportsAmpPatch(patch) || patch.data[0] != 0 || patch.data[1] != patch.effectKind)
    {
        error = "Unsupported or inconsistent amp/distortion algorithm.";
        return false;
    }
    const auto kind = patch.effectKind;
    const auto distortion = Ub99Bank::isDistortionAlgorithm(kind);
    AmpPatch converted;
    converted.values = amp::defaultValues();
    converted.values[amp::enabled] = 1;
    converted.values[amp::cabinet] = 0; // Distortion algorithms have no speaker simulator.
    bool valid = true;
    using Field = Ub99Bank::Field;
    const auto readRaw = [&](std::size_t offset, int width)
    {
        int value = 0;
        for (int i = 0; i < width; ++i)
        {
            const auto byte = patch.data[32 + offset + static_cast<std::size_t>(i)];
            if (byte > 127) valid = false;
            value = (value << 7) | byte;
        }
        return value;
    };
    const auto scaledField = [&](Field name, std::size_t offset, int width, int maximum, int auxiliary = 0,
                                 int band = -1)
    {
        const Ub99Bank::RawValue raw { readRaw(offset, width), 0, maximum, auxiliary };
        Ub99Bank::ScaledValue scaled;
        if (!valid || !Ub99Bank::scale(kind, name, raw, scaled))
        {
            valid = false;
            return 0.0f;
        }
        converted.rawFields.push_back({ band, name, raw });
        return scaled.value;
    };
    const auto field = [&](Field name, amp::Parameter parameter, std::size_t offset, int width, int maximum,
                           int band = -1)
    {
        const auto value = scaledField(name, offset, width, maximum, band < 0 ? 0 : band, band);
        const auto& info = amp::parameterInfo()[parameter];
        converted.values[parameter] = std::clamp(value, info.minimum, info.maximum);
    };
    const auto gate = [&](std::size_t offset)
    {
        field(Field::gateThreshold, amp::gateThreshold, offset, 1, 100);
        field(Field::gateAttack, amp::gateAttack, offset + 1, 1, 120);
        field(Field::gateHold, amp::gateHold, offset + 2, 1, 107);
        field(Field::gateDecay, amp::gateDecay, offset + 3, 1, 79);
    };
    if (!distortion)
    {
        field(Field::ampType, amp::type, 0x16, 1, 10);
        field(Field::cabType, amp::cabinet, 0x17, 1, amp::cabinetCount - 1);
        field(Field::ampGain, amp::gain, 0x1e, 1, 100);
        field(Field::ampMaster, amp::master, 0x1f, 1, 100);
        field(Field::ampTone, amp::tone, 0x22, 1, 100);
        // Treble, High Mid, Low Mid, Bass knobs drive post-EQ bands 4..1.
        for (int band = 0; band < 4; ++band)
            field(Field::postEqGain, static_cast<amp::Parameter>(amp::postEqBands[static_cast<std::size_t>(band)] + 1),
                  static_cast<std::size_t>(0x27 - band), 1, 100, band);
        field(Field::ampPresence, amp::presence, 0x28, 1, 100);
        if (kind != 0x08) gate(0x2a);
    }
    else
    {
        field(Field::preEqLevel, amp::preEqLevel, 0x02, 2, 100);
        field(Field::ampGain, amp::gain, 0x10, 2, 100);
        field(Field::ampMaster, amp::master, 0x12, 2, 100);
        field(Field::ampTone, amp::tone, 0x14, 2, 100);
        field(Field::ampType, amp::type, 0x16, 1, 14);
        constexpr std::size_t postOffsets[4][3] { { 0x00, 0x1e, 0x1f }, { 0x20, 0x21, 0x22 },
                                                  { 0x23, 0x24, 0x25 }, { 0x26, 0x27, 0x28 } };
        for (int band = 0; band < 4; ++band)
        {
            const auto first = amp::postEqBands[static_cast<std::size_t>(band)];
            const auto* offsets = postOffsets[band];
            field(Field::postEqFreq, first, offsets[0], band == 0 ? 2 : 1, 127, band);
            field(Field::postEqGain, static_cast<amp::Parameter>(first + 1), offsets[1], 1, 120, band);
            field(Field::postEqQ, static_cast<amp::Parameter>(first + 2), offsets[2], 1, 99, band);
        }
        for (int band = 0; band < 3; ++band)
        {
            const auto first = amp::preEqBands[static_cast<std::size_t>(band)];
            const auto offset = static_cast<std::size_t>(0x2b + 3 * band);
            field(Field::preEqFreq, first, offset, 1, 127, band);
            field(Field::preEqGain, static_cast<amp::Parameter>(first + 1), offset + 1, 1, 120, band);
            field(Field::preEqQ, static_cast<amp::Parameter>(first + 2), offset + 2, 1, 99, band);
        }
        gate(kind == 0x2f ? 0x35 : 0x3b);
    }
    if (Ub99Bank::isMultiAlgorithm(kind))
    {
        // Subtype order per family: Chorus, Flange, Tremolo, Phaser -> SPX Chorus / Flange / Tremolo / Stereo Phasing.
        const auto subtype = (kind - 0x37) % 4;
        constexpr float modes[4] { 4, 5, 2, 1 };
        auto& fx = converted.effects;
        fx = defaultValues();
        converted.multi = true;
        fx[modEnabled] = 1;
        fx[modMode] = modes[subtype];
        fx[modWave] = scaledField(Field::modWave, 0x19, 1, subtype == 2 ? 2 : 1);
        fx[modRate] = scaledField(Field::modSpeed, 0x3f, 1, 100);
        fx[modDepth] = scaledField(Field::modDepth, 0x40, 1, 100);
        if (subtype == 0 || subtype == 1)
            fx[modDelay] = scaledField(Field::modDelay, 0x06, 2, subtype == 0 ? 300 : 100);
        // Tremolo has no level (fully wet); Flange / Phaser keep feedback at 0x41 and level at 0x42.
        fx[modMix] = subtype == 2 ? 100.0f : scaledField(Field::modLevel, subtype == 0 ? 0x41 : 0x42, 1, 100);
        if (subtype == 1 || subtype == 3)
            fx[modFeedback] = scaledField(Field::modFeedback, 0x41, 1, 99);

        auto& c = converted.compressor;
        c[comp::enabled] = 1;
        c[comp::threshold] = scaledField(Field::compThreshold, 0x04, 2, 540);
        c[comp::ratio] = scaledField(Field::compRatio, 0x34, 1, comp::ratioCount - 1);
        c[comp::attack] = scaledField(Field::compAttack, 0x35, 1, 120);
        c[comp::release] = scaledField(Field::compRelease, 0x36, 1, 127);
        c[comp::knee] = scaledField(Field::compKnee, 0x37, 1, comp::kneeCount - 1);
        c[comp::level] = scaledField(Field::compLevel, 0x38, 1, 36);

        const auto time = readRaw(0x08, 2);
        if (time > 10000) valid = false;
        converted.delayTimeMs = scaledField(Field::feedbackTime, 0x08, 2, 10000);
        converted.delayLeftMs = scaledField(Field::delayLeft, 0x4a, 1, 100, time);
        converted.delayRightMs = scaledField(Field::delayRight, 0x4b, 1, 100, time);
        converted.delayFeedback = scaledField(Field::feedback, 0x4c, 1, 99);
        converted.delayHighRatio = scaledField(Field::delayHighRatio, 0x4d, 1, 9);
        converted.delayMix = scaledField(Field::delayLevel, 0x4e, 1, 100);
        converted.delayLowCutHz = scaledField(Field::highPass, 0x52, 1, 104);
        converted.delayHighCutHz = scaledField(Field::lowPass, 0x53, 1, 101);

        fx[revEnabled] = 1;
        fx[revPreDelay] = scaledField(Field::preDelay, 0x0a, 2, 5000);
        fx[revTime] = scaledField(Field::reverbTime, 0x55, 1, 83);
        fx[revHighRatio] = scaledField(Field::highRatio, 0x56, 1, 9);
        fx[revDiffusion] = scaledField(Field::diffusion, 0x57, 1, 10);
        fx[revDensity] = scaledField(Field::density, 0x58, 1, 100);
        fx[revMix] = scaledField(Field::reverbLevel, 0x59, 1, 100);
    }
    if (!valid)
    {
        error = "Invalid or out-of-range amp/distortion patch parameter.";
        return false;
    }
    result = std::move(converted);
    error.clear();
    return true;
}

std::vector<Ub99Bank::Patch> factoryPatches()
{
    struct Value { std::size_t offset; int value, width = 1; };
    const auto make = [](const char* name, std::uint8_t kind, const std::vector<Value>& values)
    {
        Ub99Bank::Patch patch;
        patch.name = name;
        patch.effectKind = kind;
        patch.data[1] = kind;
        std::copy_n(name, std::min<std::size_t>(12, std::char_traits<char>::length(name)), patch.data.begin() + 16);
        for (const auto& v : values)
            for (int i = 0; i < v.width; ++i)
                patch.data[32 + v.offset + static_cast<std::size_t>(i)]
                    = static_cast<std::uint8_t>((v.value >> (7 * (v.width - 1 - i))) & 0x7f);
        return patch;
    };
    // Dist values over a flat EQ (gain raw 60 = 0 dB, Q raw 37 ~ 0.72, freq raw 64 = mid-range);
    // later entries override earlier ones.
    const auto dist = [](std::vector<Value> values)
    {
        std::vector<Value> all { { 0x00, 64, 2 }, { 0x1e, 60 }, { 0x1f, 37 } };
        for (const std::size_t offset : { 0x20, 0x23, 0x26, 0x2b, 0x2e, 0x31 })
            all.insert(all.end(), { { offset, 64 }, { offset + 1, 60 }, { offset + 2, 37 } });
        all.insert(all.end(), values.begin(), values.end());
        return all;
    };
    std::vector<Ub99Bank::Patch> patches {
        make("Init Symph", 0x14, { { 0x10, 15, 2 }, { 0x12, 50, 2 }, { 0x14, 30, 2 }, { 0x1e, 40 }, { 0x1f, 24 },
                                   { 0x20, 40 }, { 0x21, 24 }, { 0x22, 7 }, { 0x24, 75 }, { 0x25, 24 }, { 0x28, 50 } }),
        make("Sym + Hall", 0x25, { { 0x10, 200, 2 }, { 0x12, 12, 2 }, { 0x14, 40, 2 }, { 0x1e, 20 }, { 0x1f, 5 },
                                   { 0x20, 7 }, { 0x21, 85 }, { 0x24, 101 }, { 0x25, 50 }, { 0x26, 60 }, { 0x28, 50 } }),
        make("Clean Amp", 0x37, { { 0x16, 8 }, { 0x17, 1 }, { 0x1e, 30 }, { 0x1f, 50 }, { 0x22, 50 }, { 0x24, 55 },
                                  { 0x25, 50 }, { 0x26, 50 }, { 0x27, 55 }, { 0x28, 50 }, { 0x2c, 70 }, { 0x2d, 30 } }),
        make("Crunch Amp", 0x37, { { 0x16, 6 }, { 0x17, 2 }, { 0x1e, 55 }, { 0x1f, 50 }, { 0x22, 50 }, { 0x24, 50 },
                                   { 0x25, 55 }, { 0x26, 50 }, { 0x27, 50 }, { 0x28, 55 }, { 0x2a, 15 }, { 0x2c, 70 },
                                   { 0x2d, 30 },
                                   // AMP MULTI shares the compressor offsets: -30 dB, 2:1, 5 ms / 5.8 ms, Hard, +2 dB.
                                   { 0x04, 240, 2 }, { 0x34, 5 }, { 0x35, 5 }, { 0x37, 0 }, { 0x38, 4 } }),
        // Pre-EQ tightens the lows (-3 dB shelf) and pushes the mids (+4.8 dB) before clipping.
        make("Lead Dist", 0x3b, dist({ { 0x02, 60, 2 }, { 0x10, 75, 2 }, { 0x12, 45, 2 }, { 0x14, 55, 2 },
                                       { 0x16, 8 }, { 0x2c, 45 }, { 0x2f, 84 }, { 0x3b, 20 }, { 0x3d, 60 },
                                       { 0x3e, 30 },
                                       // MULTI chorus 8 ms, 350 ms delay (tap R 75%, +31% feedback), hall.
                                       { 0x06, 80, 2 }, { 0x3f, 30 }, { 0x40, 40 }, { 0x41, 20 },
                                       { 0x08, 3500, 2 }, { 0x4a, 100 }, { 0x4b, 75 }, { 0x4c, 65 }, { 0x4d, 9 },
                                       { 0x4e, 25 }, { 0x53, 101 }, { 0x0a, 200, 2 }, { 0x55, 17 },
                                       { 0x56, 5 }, { 0x57, 7 }, { 0x58, 85 }, { 0x59, 20 },
                                       // Compressor -20 dB, 4:1, 10 ms / ~285 ms, Soft 2, +4 dB makeup.
                                       { 0x04, 340, 2 }, { 0x34, 9 }, { 0x35, 10 }, { 0x36, 40 }, { 0x37, 2 },
                                       { 0x38, 8 } })),
        make("Fuzz Dist", 0x3b, dist({ { 0x02, 50, 2 }, { 0x10, 80, 2 }, { 0x12, 40, 2 }, { 0x14, 45, 2 },
                                       { 0x16, 6 } })),
        // Full AMP MULTI showcase: squeezed Lead 2 into a British 4x12, chorus, dotted 430 ms delay, hall.
        make("Liquid Lead", 0x37, { { 0x16, 3 }, { 0x17, 2 }, { 0x1e, 85 }, { 0x1f, 50 }, { 0x22, 70 },
                                    { 0x24, 55 }, { 0x25, 48 }, { 0x26, 60 }, { 0x27, 55 }, { 0x28, 55 },
                                    { 0x2a, 10 }, { 0x2b, 4 }, { 0x2c, 77 }, { 0x2d, 3 },
                                    { 0x04, 400, 2 }, { 0x34, 9 }, { 0x35, 7 }, { 0x36, 38 }, { 0x37, 4 },
                                    { 0x38, 6 },
                                    { 0x19, 0 }, { 0x3f, 30 }, { 0x40, 25 }, { 0x06, 80, 2 }, { 0x41, 30 },
                                    { 0x08, 4300, 2 }, { 0x4a, 75 }, { 0x4b, 100 }, { 0x4c, 67 }, { 0x4d, 6 },
                                    { 0x4e, 35 }, { 0x53, 80 }, { 0x0a, 300, 2 }, { 0x55, 25 }, { 0x56, 4 },
                                    { 0x57, 7 }, { 0x58, 90 }, { 0x59, 22 } }),
        // AMP MULTI Tremolo: bright Clean 1, 110 ms slapback and a short, splashy spring-style room.
        make("Surf Trem", 0x39, { { 0x16, 8 }, { 0x17, 6 }, { 0x1e, 40 }, { 0x1f, 60 }, { 0x22, 75 },
                                  { 0x24, 45 }, { 0x25, 45 }, { 0x26, 55 }, { 0x27, 65 }, { 0x28, 70 },
                                  { 0x2a, 5 }, { 0x2b, 4 }, { 0x2c, 77 }, { 0x2d, 3 },
                                  { 0x04, 460, 2 }, { 0x34, 5 }, { 0x35, 7 }, { 0x36, 38 }, { 0x37, 4 },
                                  { 0x38, 2 },
                                  { 0x19, 1 }, { 0x3f, 45 }, { 0x40, 60 },
                                  { 0x08, 1100, 2 }, { 0x4a, 100 }, { 0x4b, 100 }, { 0x4c, 54 }, { 0x4d, 7 },
                                  { 0x4e, 30 }, { 0x53, 70 }, { 0x0a, 50, 2 }, { 0x55, 22 }, { 0x56, 3 },
                                  { 0x57, 3 }, { 0x58, 90 }, { 0x59, 40 } }),
        // AMP MULTI Phaser: Crunch 2 through a 1x12, slow resonant phase, 375 ms ping and a plate.
        make("Phase Crunch", 0x3a, { { 0x16, 7 }, { 0x17, 11 }, { 0x1e, 60 }, { 0x1f, 75 }, { 0x22, 65 },
                                     { 0x24, 55 }, { 0x25, 50 }, { 0x26, 55 }, { 0x27, 60 }, { 0x28, 60 },
                                     { 0x2a, 12 }, { 0x2b, 4 }, { 0x2c, 77 }, { 0x2d, 3 },
                                     { 0x04, 430, 2 }, { 0x34, 7 }, { 0x35, 7 }, { 0x36, 38 }, { 0x37, 4 },
                                     { 0x38, 4 },
                                     { 0x19, 0 }, { 0x3f, 15 }, { 0x40, 70 }, { 0x41, 69 }, { 0x42, 80 },
                                     { 0x08, 3750, 2 }, { 0x4a, 66 }, { 0x4b, 100 }, { 0x4c, 64 }, { 0x4d, 6 },
                                     { 0x4e, 25 }, { 0x53, 75 }, { 0x0a, 100, 2 }, { 0x55, 20 }, { 0x56, 5 },
                                     { 0x57, 8 }, { 0x58, 80 }, { 0x59, 18 } }),
        // DIST MULTI Flange: Fuzz 1 with a jet-sweep flanger and a dark, regenerating 500 ms echo.
        make("Jet Echo", 0x3c, dist({ { 0x02, 70, 2 }, { 0x10, 80, 2 }, { 0x12, 70, 2 }, { 0x14, 60, 2 },
                                      { 0x16, 6 }, { 0x3b, 8 }, { 0x3c, 4 }, { 0x3d, 77 }, { 0x3e, 3 },
                                      { 0x04, 420, 2 }, { 0x34, 9 }, { 0x35, 10 }, { 0x36, 40 }, { 0x37, 2 },
                                      { 0x38, 4 },
                                      { 0x19, 0 }, { 0x3f, 10 }, { 0x40, 60 }, { 0x06, 30, 2 }, { 0x41, 79 },
                                      { 0x42, 70 },
                                      { 0x08, 5000, 2 }, { 0x4a, 100 }, { 0x4b, 75 }, { 0x4c, 77 }, { 0x4d, 5 },
                                      { 0x4e, 30 }, { 0x52, 30 }, { 0x53, 70 }, { 0x0a, 100, 2 }, { 0x55, 30 },
                                      { 0x56, 5 }, { 0x57, 6 }, { 0x58, 90 }, { 0x59, 12 } })),
        // DIST MULTI Phaser: Overdrive 2 into a deep, slow vibe-style phaser, long echoes and a big hall.
        make("Vibe Wash", 0x3e, dist({ { 0x02, 60, 2 }, { 0x10, 60, 2 }, { 0x12, 72, 2 }, { 0x14, 55, 2 },
                                       { 0x16, 11 }, { 0x2c, 66 }, { 0x3b, 5 }, { 0x3c, 4 }, { 0x3d, 77 },
                                       { 0x3e, 3 },
                                       { 0x04, 440, 2 }, { 0x34, 7 }, { 0x35, 10 }, { 0x36, 40 }, { 0x37, 2 },
                                       { 0x38, 4 },
                                       { 0x19, 0 }, { 0x3f, 8 }, { 0x40, 85 }, { 0x41, 64 }, { 0x42, 75 },
                                       { 0x08, 6500, 2 }, { 0x4a, 100 }, { 0x4b, 100 }, { 0x4c, 79 }, { 0x4d, 7 },
                                       { 0x4e, 28 }, { 0x53, 60 }, { 0x0a, 400, 2 }, { 0x55, 45 }, { 0x56, 4 },
                                       { 0x57, 10 }, { 0x58, 100 }, { 0x59, 40 } })),
        // Delay -> Reverb: 450/600 ms stereo echoes melting into an ~8 s high-passed ambient tail.
        make("Ambient Swl", 0x2b, { { 0x00, 139, 2 }, { 0x02, 300, 2 }, { 0x10, 4500, 2 }, { 0x12, 6000, 2 },
                                    { 0x14, 6000, 2 }, { 0x1e, 5 }, { 0x1f, 20 }, { 0x20, 70 }, { 0x21, 60 },
                                    { 0x28, 45 }, { 0x29, 53 }, { 0x2a, 5 }, { 0x2b, 10 }, { 0x2c, 100 } }),
        // Dual Pitch: octave-up voice with light regeneration (left) plus a detuned unison (right).
        make("Shimmer 12", 0x19, { { 0x00, 99, 2 }, { 0x10, 0, 2 }, { 0x12, 129, 2 }, { 0x14, 120, 2 },
                                   { 0x16, 4 }, { 0x1e, 24 }, { 0x1f, 50 }, { 0x20, 85 }, { 0x21, 40 },
                                   { 0x22, 12 }, { 0x23, 59 }, { 0x24, 100 }, { 0x25, 86 }, { 0x28, 45 } })
    };
    // Song rigs use the clean MULTI record as a supported browser entry; their
    // complete parameter settings are applied by the processor, not UB99 import.
    for (const auto* name : { "No Name Streets", "Crazy Diamond Shine", "Bottled Message",
                              "Raining Purple", "Hell Run", "Holy Black Sun", "Too Soon Now",
                              "Witchcraft Kid", "Killer Name", "Happening Space Station",
                              "Zone of Danger", "Tokyo Nights", "Eruption Taps", "Spirit of Radio",
                              "Come As You Are", "Sultans Clean", "Welcome Jungle", "Lonely Boy",
                              "Big Empty", "Creep Crush" })
    {
        auto patch = patches[2];
        patch.name = name;
        patches.push_back(std::move(patch));
    }
    return patches;
}

bool parseSysEx(const std::uint8_t* bytes, std::size_t size,
                std::vector<Ub99Bank::Patch>& patches, std::string& error)
{
    const auto fail = [&](const char* message) { error = message; return false; };
    constexpr std::array<std::uint8_t, 8> header { 0xf0, 0x43, 0x7d, 0x30, 0x55, 0x42, 0x39, 0x39 };
    if (bytes == nullptr || size == 0)
        return fail("Empty SysEx file.");
    std::vector<Ub99Bank::Patch> parsed;
    Ub99Bank::Patch patch;
    int activeIndex = -1, activeTarget = 0, stage = 0;
    bool bankOpen = false;
    std::size_t position = 0;
    while (position < size)
    {
        const auto start = position;
        if (size - position < 15 || !std::equal(header.begin(), header.end(), bytes + position))
            return fail("Expected a Magicstomp UB99 bulk-dump message (SPX rack dumps are not supported).");
        position += header.size();
        unsigned checksum = 0;
        while (position < size && bytes[position] != 0xf7)
        {
            if (bytes[position] > 127) return fail("Invalid high-bit SysEx data.");
            checksum += bytes[position++];
        }
        if (position == size || (checksum & 127) != 0)
            return fail("Truncated SysEx message or invalid checksum.");
        const auto length = static_cast<std::size_t>((bytes[start + 8] << 7) | bytes[start + 9]);
        if (position - start != length + 14)
            return fail("SysEx payload length mismatch.");
        const auto command = bytes[start + 10], block = bytes[start + 11], index = bytes[start + 12];
        const auto* payload = bytes + start + 13;
        ++position;
        if (length == 0 && command == 0x30)
        {
            if (block == 0 || block == 0x10)
            {
                if (activeIndex >= 0 || index != 0) return fail("Incomplete patch or invalid bank marker.");
                if ((block == 0 && bankOpen) || (block == 0x10 && !bankOpen))
                    return fail("Mismatched bank markers.");
                bankOpen = block == 0;
            }
            else if (block == 1 || block == 3)
            {
                if (activeIndex >= 0 || index >= 99) return fail("Invalid or nested patch start.");
                activeIndex = index;
                activeTarget = block;
                stage = 0;
                patch = {};
            }
            else if (block == 0x11 || block == 0x13)
            {
                if (activeIndex != index || stage != 2 || block != activeTarget + 0x10)
                    return fail("Missing, mismatched or incomplete patch dump.");
                patch.effectKind = patch.data[1];
                patch.name.assign(reinterpret_cast<const char*>(patch.data.data() + 16), 12);
                while (!patch.name.empty() && (patch.name.back() == ' ' || patch.name.back() == 0))
                    patch.name.pop_back();
                parsed.push_back(patch);
                activeIndex = -1;
            }
            else return fail("Unsupported Magicstomp bulk command.");
        }
        else if (activeIndex >= 0 && command == 0x20 && index == 0)
        {
            if (block == 0 && length == 32 && stage == 0)
            {
                std::copy_n(payload, 32, patch.data.begin());
                stage = 1;
            }
            else if (block == 1 && length == 127 && stage == 1)
            {
                std::copy_n(payload, 127, patch.data.begin() + 32);
                stage = 2;
            }
            else return fail("Unexpected patch block order or size.");
        }
        else return fail("Unsupported or unframed SysEx payload.");
    }
    if (activeIndex >= 0 || bankOpen || parsed.empty()) return fail("Incomplete bank or no complete patch dumps found.");
    patches = std::move(parsed);
    error.clear();
    return true;
}
}
