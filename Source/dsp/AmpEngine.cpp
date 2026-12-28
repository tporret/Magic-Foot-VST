#include "AmpEngine.h"

#include <algorithm>
#include <cmath>

namespace amp
{
namespace
{
constexpr double pi = 3.14159265358979323846;
float decibels(float db) { return std::pow(10.0f, db / 20.0f); }

float transfer(Curve curve, float x)
{
    switch (curve)
    {
        case Curve::soft: return std::tanh(x);
        case Curve::hard: return x / std::pow(1 + x * x * x * x, 0.25f);
        // Asymmetric: soft positive half, early-clipping negative half (germanium-style).
        case Curve::fuzz: return x > 0 ? std::tanh(x) : 0.45f * std::tanh(x / 0.45f);
        case Curve::solidState: return static_cast<float>(2 / pi) * std::atan(x * static_cast<float>(pi / 2));
        case Curve::identity: return x;
    }
    return x;
}
}

const std::array<ParameterInfo, parameterCount>& parameterInfo()
{
    static const std::array<ParameterInfo, parameterCount> info {{
        { "ampEnabled", "Amp Enabled", 0, 1, 1, 0 },
        { "ampInputTrim", "Amp Input Trim", 0, 1, 1, 0 },
        { "ampType", "Amp / Dist Type", 0, namType - 1, 1, 6 },
        { "ampGain", "Amp Gain", 0, 10, 0, 5 },
        { "ampMaster", "Amp Master", 0, 10, 0, 5 },
        { "ampTone", "Amp Tone", 0, 10, 0, 5 },
        { "ampPresence", "Amp Presence", 0, 10, 0, 5 },
        { "ampGateThreshold", "Gate Threshold", 0, 10, 0, 0 },
        { "ampGateAttack", "Gate Attack", 0, 120, 1, 0, "ms" },
        { "ampGateHold", "Gate Hold", 0.2f, 2040, 0, 20, "ms", 0.25f },
        { "ampGateDecay", "Gate Decay", 6, 44500, 0, 300, "ms", 0.2f },
        { "ampPreEqLevel", "Pre EQ Level", 0, 10, 0, 5 },
        { "ampPreEq1Freq", "Pre EQ 1 Freq (Low Shelf)", 50, 500, 0, 120, "Hz", 0.5f },
        { "ampPreEq1Gain", "Pre EQ 1 Gain", -12, 12, 0, 0, "dB" },
        { "ampPreEq1Q", "Pre EQ 1 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampPreEq2Freq", "Pre EQ 2 Freq (Peak)", 200, 2000, 0, 800, "Hz", 0.5f },
        { "ampPreEq2Gain", "Pre EQ 2 Gain", -12, 12, 0, 0, "dB" },
        { "ampPreEq2Q", "Pre EQ 2 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampPreEq3Freq", "Pre EQ 3 Freq (High Shelf)", 1000, 10000, 0, 3200, "Hz", 0.5f },
        { "ampPreEq3Gain", "Pre EQ 3 Gain", -12, 12, 0, 0, "dB" },
        { "ampPreEq3Q", "Pre EQ 3 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampPostEq1Freq", "Post EQ 1 Freq", 50, 400, 0, 100, "Hz", 0.5f },
        { "ampPostEq1Gain", "Post EQ 1 Gain", -12, 12, 0, 0, "dB" },
        { "ampPostEq1Q", "Post EQ 1 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampPostEq2Freq", "Post EQ 2 Freq", 200, 1600, 0, 500, "Hz", 0.5f },
        { "ampPostEq2Gain", "Post EQ 2 Gain", -12, 12, 0, 0, "dB" },
        { "ampPostEq2Q", "Post EQ 2 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampPostEq3Freq", "Post EQ 3 Freq", 600, 4800, 0, 1600, "Hz", 0.5f },
        { "ampPostEq3Gain", "Post EQ 3 Gain", -12, 12, 0, 0, "dB" },
        { "ampPostEq3Q", "Post EQ 3 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampPostEq4Freq", "Post EQ 4 Freq", 2000, 16000, 0, 4000, "Hz", 0.5f },
        { "ampPostEq4Gain", "Post EQ 4 Gain", -12, 12, 0, 0, "dB" },
        { "ampPostEq4Q", "Post EQ 4 Q", 0.1f, 20, 0, 0.7f, "", 0.3f },
        { "ampCabinet", "Speaker Sim", 0, cabinetCount - 1, 1, 2 },
        { "namCaptureEnabled", "NAM Capture", 0, 1, 1, 0 },
        { "namInputCalDbu", "NAM Input Calibration", 0, 24, 0, 12, "dBu" },
        { "ampGateMode", "Gate Mode", 0, 1, 1, 0 },
        { "ampGateHysteresis", "Hysteresis", 0, 24, 0.5f, 6, "dB" },
        { "ampGateRange", "Attenuation", 0, 90, 1, 60, "dB" },
        { "ampGateFilter", "Detector HPF", 0, 500, 1, 80, "Hz" },
        { "outputProtection", "Output Protection", 0, 1, 1, 0 },
        { "outputCeiling", "Ceiling", -12, 0, 0.1f, -1, "dBTP" },
        { "outputRelease", "Release", 10, 1500, 1, 100, "ms", 0.4f }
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

const std::array<const char*, typeCount>& typeNames()
{
    static const std::array<const char*, typeCount> names {
        "Heavy 1", "Heavy 2", "Lead 1", "Lead 2", "Drive 1", "Drive 2", "Crunch 1", "Crunch 2",
        "Clean 1", "Clean 2", "Solid", "Fuzz 1", "Fuzz 2", "Distortion 1", "Distortion 2",
        "Overdrive 1", "Overdrive 2", "Tube", "Solidstate", "Bypass", "NAM Capture" };
    return names;
}

const std::array<const char*, cabinetCount>& cabinetNames()
{
    static const std::array<const char*, cabinetCount> names {
        "Off", "American 4x12", "British 4x12", "Modern 4x12", "YAMAHA 4x12", "Hybrid 4x12",
        "American 2x12", "British 2x12", "Modern 2x12", "YAMAHA 2x12", "Hybrid 2x12",
        "American 1x12", "Modern 1x12", "YAMAHA 1x12", "Hybrid 1x12", "4x10", "2x10" };
    return names;
}

Calibration defaultCalibration()
{
    Calibration c;
    // preHz, preDb, deHz, deDb, minDriveDb, maxDriveDb, bias, lowPassHz (0 = none), curve
    c.voicings = {{
        { 700, 6, 2500, -4, 6, 48, 0.0f, 7000, Curve::hard },        // Heavy 1
        { 500, 8, 3000, -5, 8, 52, 0.05f, 6500, Curve::hard },       // Heavy 2
        { 900, 5, 3000, -3, 6, 42, 0.1f, 7000, Curve::soft },        // Lead 1
        { 1200, 6, 3500, -4, 6, 46, 0.15f, 6500, Curve::soft },      // Lead 2
        { 800, 4, 3000, -2, 3, 34, 0.15f, 8000, Curve::soft },       // Drive 1
        { 1000, 5, 3000, -3, 3, 38, 0.2f, 7500, Curve::soft },       // Drive 2
        { 700, 3, 3500, -2, 0, 26, 0.2f, 9000, Curve::soft },        // Crunch 1
        { 900, 4, 3500, -2, 0, 30, 0.25f, 8500, Curve::soft },       // Crunch 2
        { 1000, 2, 4000, -1, -6, 14, 0.1f, 11000, Curve::soft },     // Clean 1
        { 1500, 3, 5000, -1, -6, 18, 0.1f, 12000, Curve::soft },     // Clean 2
        { 600, 2, 3000, -2, 0, 30, 0.0f, 8000, Curve::solidState },  // Solid
        { 300, 2, 2000, -6, 12, 50, 0.35f, 5000, Curve::fuzz },      // Fuzz 1
        { 200, 0, 1500, -8, 14, 56, 0.5f, 4500, Curve::fuzz },       // Fuzz 2
        { 720, 6, 2500, -4, 6, 44, 0.0f, 6500, Curve::hard },        // Distortion 1
        { 900, 8, 2800, -5, 8, 50, 0.0f, 6000, Curve::hard },        // Distortion 2
        { 720, 6, 2000, -3, 0, 30, 0.2f, 7000, Curve::soft },        // Overdrive 1
        { 900, 7, 2400, -3, 3, 34, 0.25f, 6500, Curve::soft },       // Overdrive 2
        { 800, 3, 3000, -2, 0, 32, 0.3f, 8000, Curve::soft },        // Tube
        { 800, 4, 3000, -3, 3, 40, 0.0f, 7000, Curve::solidState },  // Solidstate
        { 1000, 0, 1000, 0, 0, 0, 0.0f, 0, Curve::identity },        // Bypass
        { 1000, 0, 1000, 0, 0, 0, 0.0f, 0, Curve::identity }         // NAM (unused voicing)
    }};
    // highPassHz, resonanceHz, resonanceDb, midHz, midDb, lowPassHz; index 0 (Off) is unused.
    c.cabinets = {{
        { 20, 100, 0, 1000, 0, 20000 },
        { 70, 110, 4, 500, -3, 5200 }, { 75, 100, 4, 2000, 3, 4800 }, { 85, 90, 5, 700, -4, 5500 },
        { 70, 105, 3, 1000, 0, 5800 }, { 75, 100, 4, 1200, 1.5f, 5300 },
        { 85, 130, 3, 500, -3, 5700 }, { 90, 120, 3, 2000, 3, 5300 }, { 100, 110, 4, 700, -4, 6000 },
        { 85, 125, 2, 1000, 0, 6300 }, { 90, 120, 3, 1200, 1.5f, 5800 },
        { 100, 150, 2, 500, -3, 6100 }, { 115, 130, 3, 700, -4, 6400 }, { 100, 145, 1, 1000, 0, 6700 },
        { 105, 140, 2, 1200, 1.5f, 6200 },
        { 65, 120, 3, 1500, 2, 6500 }, { 85, 140, 2, 1500, 2, 7000 }
    }};
    return c;
}

void Engine::Biquad::set(double rate, Kind kind, float frequency, float gainDb, float q)
{
    const auto w = 2 * pi * std::clamp<double>(frequency, 10, rate * 0.45) / rate;
    const auto a = std::pow(10.0, gainDb / 40.0);
    const auto c = std::cos(w), s = std::sin(w);
    const auto alpha = s / (2 * std::max(0.05f, q));
    const auto root = 2 * std::sqrt(a) * alpha;
    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
    switch (kind)
    {
        case Kind::peak:
            b0 = 1 + alpha * a; b1 = -2 * c; b2 = 1 - alpha * a;
            a0 = 1 + alpha / a; a1 = -2 * c; a2 = 1 - alpha / a;
            break;
        case Kind::lowShelf:
            b0 = a * ((a + 1) - (a - 1) * c + root); b1 = 2 * a * ((a - 1) - (a + 1) * c);
            b2 = a * ((a + 1) - (a - 1) * c - root);
            a0 = (a + 1) + (a - 1) * c + root; a1 = -2 * ((a - 1) + (a + 1) * c);
            a2 = (a + 1) + (a - 1) * c - root;
            break;
        case Kind::highShelf:
            b0 = a * ((a + 1) + (a - 1) * c + root); b1 = -2 * a * ((a - 1) + (a + 1) * c);
            b2 = a * ((a + 1) + (a - 1) * c - root);
            a0 = (a + 1) - (a - 1) * c + root; a1 = 2 * ((a - 1) - (a + 1) * c);
            a2 = (a + 1) - (a - 1) * c - root;
            break;
        case Kind::lowPass:
            b0 = b2 = (1 - c) / 2; b1 = 1 - c;
            a0 = 1 + alpha; a1 = -2 * c; a2 = 1 - alpha;
            break;
        case Kind::highPass:
            b0 = b2 = (1 + c) / 2; b1 = -(1 + c);
            a0 = 1 + alpha; a1 = -2 * c; a2 = 1 - alpha;
            break;
    }
    coefficients = { static_cast<float>(b0 / a0), static_cast<float>(b1 / a0),
        static_cast<float>(b2 / a0), static_cast<float>(a1 / a0), static_cast<float>(a2 / a0) };
}

float Engine::Biquad::process(float x)
{
    const auto y = coefficients[0] * x + z1;
    z1 = coefficients[1] * x - coefficients[3] * y + z2;
    z2 = coefficients[2] * x - coefficients[4] * y;
    return y;
}

void Engine::prepare(double rate, const Values& initial, const Calibration& config)
{
    sampleRate = std::max(1000.0, rate);
    namCapture.prepare(sampleRate);
    dryAlignment.prepare(sampleRate);
    calibration = config;
    target = initial;
    smoothing = static_cast<float>(-std::expm1(-controlInterval / (0.02 * sampleRate)));
    activeSmoothing = static_cast<float>(-std::expm1(-1 / (0.01 * sampleRate)));
    dcCoefficient = static_cast<float>(-std::expm1(-2 * pi * 10 / sampleRate));
    envelopeRelease = static_cast<float>(std::exp(-1 / (0.01 * sampleRate)));
    // 8th-order Butterworth anti-imaging / anti-aliasing filters around the 4x shaper.
    constexpr float butterworthQ[] { 0.5098f, 0.6013f, 0.9000f, 2.5629f };
    for (std::size_t i = 0; i < upsample.size(); ++i)
    {
        upsample[i].set(sampleRate * oversampling, Biquad::Kind::lowPass,
                        static_cast<float>(sampleRate * 0.45), 0, butterworthQ[i]);
        downsample[i] = upsample[i];
    }
    active = initial[enabled] > 0.5f ? 1.0f : 0.0f;
    compressor.prepare(sampleRate, comp::defaultValues());
    reset();
}

void Engine::reset()
{
    for (auto* bank : { &upsample, &downsample, &postEq })
        for (auto& filter : *bank) filter.reset();
    for (auto& filter : preEq) filter.reset();
    for (auto& filter : cab) filter.reset();
    for (auto* filter : { &preEmphasis, &deEmphasis, &voicingLowPass, &toneShelf, &presenceShelf })
        filter->reset();
    dcState = envelope = holdCounter = detectorLow = 0;
    gateOpen = false;
    gateGain = 1;
    compressor.reset();
    current = target;
    controlCounter = 0;
    updateControls();
}

void Engine::updateControls()
{
    using Kind = Biquad::Kind;
    const auto& v = calibration.voicings[static_cast<std::size_t>(
        std::clamp(static_cast<int>(std::lround(target[type])), 0, typeCount - 1))];
    trimGain = target[inputTrim] > 0.5f ? decibels(calibration.lowInputTrimDb) : 1.0f;
    gateActive = current[gateThreshold] > 0.05f;
    gateThresholdLinear = decibels(calibration.gateFloorDb + current[gateThreshold] * calibration.gateDbPerStep);
    gateClose = gateThresholdLinear * decibels(-current[gateHysteresis]);
    gateFloor = decibels(-current[gateRange]);
    detectorCoefficient = target[gateFilter] <= 0 ? 0.f
        : static_cast<float>(-std::expm1(-6.283185307179586*current[gateFilter]/sampleRate));
    if (detectorCoefficient == 0) detectorLow = 0;
    gateAttackCoefficient = static_cast<float>(-std::expm1(-1 / (std::max(0.05f, current[gateAttack]) * 0.001 * sampleRate)));
    gateDecayCoefficient = static_cast<float>(-std::expm1(-1 / (current[gateDecay] * 0.001 * sampleRate)));
    holdSamples = current[gateHold] * 0.001f * static_cast<float>(sampleRate);

    preLevelGain = decibels((current[preEqLevel] - 5) * calibration.preEqLevelDbPerStep);
    constexpr Kind preKinds[] { Kind::lowShelf, Kind::peak, Kind::highShelf };
    for (std::size_t band = 0; band < preEq.size(); ++band)
    {
        const auto first = preEqBands[band];
        const auto q = preKinds[band] == Kind::peak ? current[first + 2] : std::clamp(current[first + 2], 0.3f, 2.0f);
        preEq[band].set(sampleRate, preKinds[band], current[first], current[first + 1], q);
    }
    for (std::size_t band = 0; band < postEq.size(); ++band)
    {
        const auto first = postEqBands[band];
        postEq[band].set(sampleRate, Kind::peak, current[first], current[first + 1], current[first + 2]);
    }

    preEmphasis.set(sampleRate, Kind::highShelf, v.preEmphasisHz, v.preEmphasisDb, 0.707f);
    deEmphasis.set(sampleRate, Kind::highShelf, v.deEmphasisHz, v.deEmphasisDb, 0.707f);
    voicingLowPass.set(sampleRate, Kind::lowPass, v.lowPassHz > 0 ? v.lowPassHz : 1.0e6f, 0, 0.707f);
    if (v.lowPassHz <= 0) voicingLowPass.coefficients = { 1, 0, 0, 0, 0 };
    toneShelf.set(sampleRate, Kind::highShelf, calibration.toneHz, (current[tone] - 5) * calibration.toneDbPerStep, 0.707f);
    presenceShelf.set(sampleRate, Kind::highShelf, calibration.presenceHz,
                      (current[presence] - 5) * calibration.presenceDbPerStep, 0.707f);
    masterGain = (current[master] / 5) * (current[master] / 5);

    curve = v.curve;
    bias = v.bias;
    biasOffset = transfer(curve, bias);
    drive = decibels(v.minimumDriveDb + current[gain] * 0.1f * (v.maximumDriveDb - v.minimumDriveDb));
    const auto probe = calibration.probeLevel;
    const auto slope = (transfer(curve, drive * probe + bias) - transfer(curve, -drive * probe + bias)) / (2 * probe);
    normalisation = slope > 1.0e-6f ? 1 / slope : 1;

    const auto cabIndex = static_cast<std::size_t>(std::clamp(static_cast<int>(std::lround(target[cabinet])), 0, cabinetCount - 1));
    cabActive = cabIndex > 0;
    const auto& cabinetModel = calibration.cabinets[cabIndex];
    cab[0].set(sampleRate, Kind::highPass, cabinetModel.highPassHz, 0, 0.707f);
    cab[1].set(sampleRate, Kind::peak, cabinetModel.resonanceHz, cabinetModel.resonanceDb, 1.4f);
    cab[2].set(sampleRate, Kind::peak, cabinetModel.midHz, cabinetModel.midDb, 0.8f);
    cab[3].set(sampleRate, Kind::lowPass, cabinetModel.lowPassHz, 0, 0.707f);
    cab[4].set(sampleRate, Kind::lowPass, cabinetModel.lowPassHz * 1.25f, 0, 0.6f);
}

float Engine::shape(float x) const
{
    return transfer(curve, x + bias) - biasOffset;
}

void Engine::setTarget(const Values& values)
{
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        const auto& info = parameterInfo()[i];
        target[i] = std::clamp(std::isfinite(values[i]) ? values[i] : info.initial, info.minimum, info.maximum);
    }
}

void Engine::snapToParameters(const Values& values)
{
    setTarget(values);
    active = target[enabled] > 0.5f ? 1.0f : 0.0f;
    reset();
}

void Engine::process(float* const* channels, int inputChannels, int outputChannels, int numSamples,
                     const Values& values, const comp::Values* compressorValues)
{
    setTarget(values);
    const auto wanted = target[enabled] > 0.5f ? 1.0f : 0.0f;
    const auto useNam = target[namEnabled] > 0.5f;
    const int latency = useNam ? namCapture.latencySamples() : 0;
    if (active < 1.0e-5f)
    {
        if (wanted == 0)
        {
            active = 0;
            if (latency)
                for (int i = 0; i < numSamples; ++i)
                {
                    float right = inputChannels > 1 ? channels[1][i] : channels[0][i];
                    dryAlignment.tick(channels[0][i], right, latency);
                    if (outputChannels > 1) channels[1][i] = right;
                }
            return;
        }
        reset();
    }
    compressor.setParameters(compressorValues != nullptr ? *compressorValues : comp::defaultValues());
    if (useNam) namCapture.beginBlock();
    // Work only up to a control boundary, so both EQ banks see the same coefficients.
    for (int offset = 0; offset < numSamples;)
    {
        if (controlCounter == controlInterval)
        {
            const auto previous = current;
            for (std::size_t i = 0; i < current.size(); ++i)
                current[i] += smoothing * (target[i] - current[i]);
            if (previous != current) updateControls();
            controlCounter = 0;
        }
        const int n = std::min(controlInterval - controlCounter, numSamples - offset);
        float signal[controlInterval];
        for (int i = 0; i < n; ++i)
        {
            const auto sample = offset + i;
            const auto dryLeft = channels[0][sample];
            const auto dryRight = inputChannels > 1 ? channels[1][sample] : dryLeft;
            auto x = compressor.process((inputChannels > 1 ? 0.5f * (dryLeft + dryRight) : dryLeft) * trimGain);

            const bool advanced = target[gateMode] > 0.5f;
            // The high-pass is only in the detector. Low notes remain intact.
            detectorLow += detectorCoefficient*(x-detectorLow);
            const float key = advanced && detectorCoefficient > 0 ? x-detectorLow : x;
            envelope = std::max(std::abs(key), envelope * envelopeRelease);
            if (gateActive)
            {
                const float threshold = advanced && gateOpen ? gateClose : gateThresholdLinear;
                if (envelope >= threshold) { holdCounter = holdSamples; gateOpen = true; }
                else if (holdCounter > 0) { holdCounter -= 1; gateOpen = true; }
                else gateOpen = false;
                const float desired = gateOpen ? 1.f : advanced ? gateFloor : 0.f;
                gateGain += (desired > gateGain ? gateAttackCoefficient : gateDecayCoefficient) * (desired - gateGain);
            }
            else
            {
                gateGain = 1;
                gateOpen = false;
            }
            x *= gateGain;

            for (auto& filter : preEq) x = filter.process(x);
            if (useNam) { signal[i] = x * preLevelGain; continue; }
            float y;
            x = preEmphasis.process(x * preLevelGain) * drive;
            float shaped = 0;
            for (int phase = 0; phase < oversampling; ++phase)
            {
                auto up = phase == 0 ? x * oversampling : 0.0f;
                for (auto& filter : upsample) up = filter.process(up);
                auto down = shape(up);
                for (auto& filter : downsample) down = filter.process(down);
                shaped = down;
            }
            y = shaped * normalisation;
            dcState += dcCoefficient * (y - dcState);
            y = voicingLowPass.process(deEmphasis.process(y - dcState));
            y = presenceShelf.process(toneShelf.process(y)) * masterGain;
            signal[i] = y;
        }
        if (useNam)
            namCapture.processBlock(signal, signal, n, (current[gain] - 5) * 4.8f, current[namInputCalDbu]);
        for (int i = 0; i < n; ++i)
        {
            const int sample = offset + i;
            float dryLeft = channels[0][sample];
            float dryRight = inputChannels > 1 ? channels[1][sample] : dryLeft;
            dryAlignment.tick(dryLeft, dryRight, latency);
            active += activeSmoothing * (wanted - active);
            float y = useNam ? signal[i] * masterGain : signal[i];
            for (auto& filter : postEq) y = filter.process(y);
            if (cabActive)
                for (auto& filter : cab) y = filter.process(y);

            channels[0][sample] = dryLeft + active * (y - dryLeft);
            if (outputChannels > 1)
                channels[1][sample] = dryRight + active * (y - dryRight);
        }
        controlCounter += n;
        offset += n;
    }
    namCapture.endBlock();
    if (wanted == 0 && active < 1.0e-5f) active = 0;
}
}
