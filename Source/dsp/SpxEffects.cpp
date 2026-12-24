#include "SpxEffects.h"

#include <algorithm>
#include <cmath>

namespace spx
{
namespace
{
constexpr double pi = 3.14159265358979323846;
float coefficient(double rate, float frequency)
{
    return static_cast<float>(-std::expm1(-2 * pi * std::clamp<double>(frequency, 1, rate * 0.45) / rate));
}
float pcm16(float value)
{
    return std::round(std::clamp(value, -1.0f, 32767.0f / 32768.0f) * 32768) / 32768;
}
float decayGain(float seconds, float delaySeconds)
{
    return std::min(0.99999f, std::pow(0.001f, delaySeconds / std::max(0.01f, seconds)));
}
}

void Effects::Delay::prepare(double rate, double seconds)
{
    samples.assign(static_cast<std::size_t>(std::ceil(rate * seconds)) + 4, 0);
    position = 0;
}

void Effects::Delay::reset()
{
    std::fill(samples.begin(), samples.end(), 0.0f);
    position = 0;
}

void Effects::Delay::push(float value)
{
    samples[position] = value;
    if (++position == samples.size())
        position = 0;
}

float Effects::Delay::read(float delaySamples) const
{
    const auto distance = std::clamp(delaySamples, 1.0f, static_cast<float>(samples.size() - 2));
    auto read = static_cast<double>(position) - distance;
    if (read < 0)
        read += static_cast<double>(samples.size());
    const auto first = static_cast<std::size_t>(read);
    const auto second = (first + 1) % samples.size();
    return samples[first] + static_cast<float>(read - static_cast<double>(first))
        * (samples[second] - samples[first]);
}

void Effects::Biquad::set(double rate, float frequency, float gainDb, float q, int kind)
{
    const auto w = 2 * pi * std::clamp<double>(frequency, 10, rate * 0.45) / rate;
    const auto a = std::pow(10.0, gainDb / 40.0);
    const auto c = std::cos(w), s = std::sin(w);
    const auto alpha = s / (2 * std::max(0.1f, q));
    double b0, b1, b2, a0, a1, a2;
    if (kind == 0)
    {
        b0 = 1 + alpha * a; b1 = -2 * c; b2 = 1 - alpha * a;
        a0 = 1 + alpha / a; a1 = -2 * c; a2 = 1 - alpha / a;
    }
    else
    {
        const auto beta = std::sqrt(2 * a) * s;
        const auto sign = kind < 0 ? 1.0 : -1.0;
        b0 = a * ((a + 1) - sign * (a - 1) * c + beta);
        b1 = 2 * sign * a * ((a - 1) - sign * (a + 1) * c);
        b2 = a * ((a + 1) - sign * (a - 1) * c - beta);
        a0 = (a + 1) + sign * (a - 1) * c + beta;
        a1 = -2 * sign * ((a - 1) + sign * (a + 1) * c);
        a2 = (a + 1) + sign * (a - 1) * c - beta;
    }
    coefficients = { static_cast<float>(b0 / a0), static_cast<float>(b1 / a0),
        static_cast<float>(b2 / a0), static_cast<float>(a1 / a0), static_cast<float>(a2 / a0) };
}

float Effects::Biquad::process(float x)
{
    const auto y = coefficients[0] * x + z1;
    z1 = coefficients[1] * x - coefficients[3] * y + z2;
    z2 = coefficients[2] * x - coefficients[4] * y;
    return y;
}

void Effects::Biquad::reset() { z1 = z2 = 0; }

void Effects::Core::prepare(double rate, bool isReverb, const Values& initial, const Tuning& config)
{
    reverb = isReverb;
    sampleRate = rate;
    tuning = config;
    tuning.voices = std::clamp(tuning.voices, 2, 4);
    tuning.crossfeed = std::clamp(tuning.crossfeed, 0.0f, 0.5f);
    current = target = initial;
    smoothing = coefficient(rate, 1.0f / (2.0f * static_cast<float>(pi) * 0.02f));
    if (reverb)
    {
        preDelay.prepare(rate, 0.51);
        reflections.prepare(rate, 2.1);
        tankPreDelay.prepare(rate, 0.11);
        for (auto& line : combs) line.prepare(rate, 0.15);
        for (auto& line : allpasses) line.prepare(rate, 0.02);
    }
    else
        for (auto& line : modLines) line.prepare(rate, 1.5);
    reset();
}

void Effects::Core::reset()
{
    for (auto& line : modLines) line.reset();
    preDelay.reset(); reflections.reset(); tankPreDelay.reset();
    for (auto& line : combs) line.reset();
    for (auto& line : allpasses) line.reset();
    for (auto& channel : eq) for (auto& filter : channel) filter.reset();
    combLow = {}; combHigh = {}; highPassState = {}; lowPassState = {};
    dynamicState = {}; pitchInputState = {};
    reflectionState = {};
    cycle = 0; pitchCycles = {};
    envelope = gate = gateHoldSamples = erFeedbackState = 0;
    current = target;
    modHighPassMix = target[symHighPass] > 0 ? 1.0f : 0.0f;
    controlCounter = 0;
    updateControls();
}

void Effects::Core::updateControls()
{
    if (!reverb)
    {
        for (auto& channel : eq)
        {
            channel[0].set(sampleRate, physicalValue(lowShelfFrequency, current[lowShelfFrequency]),
                           current[lowShelfGain], 0.7f, -1);
            channel[1].set(sampleRate, physicalValue(peakFrequency, current[peakFrequency]),
                           current[peakGain], std::max(0.1f, current[peakQ] * tuning.rawQScale));
            channel[2].set(sampleRate, physicalValue(highShelfFrequency, current[highShelfFrequency]),
                           current[highShelfGain], 0.7f, 1);
        }
        const auto hpf = current[symHighPass], lpf = current[symLowPass];
        highPassCoefficient = coefficient(sampleRate, hpf);
        lowPassCoefficient = lpf < 1 ? 1 : coefficient(sampleRate, lpf);
        return;
    }

    lowCoefficient = coefficient(sampleRate, tuning.lowCrossoverHz);
    highCoefficient = coefficient(sampleRate, tuning.highCrossoverHz);
    const auto hpf = physicalValue(revHighPass, current[revHighPass]);
    const auto lpf = physicalValue(revLowPass, current[revLowPass]);
    highPassCoefficient = hpf == 0 ? 0 : coefficient(sampleRate, hpf);
    lowPassCoefficient = lpf == 0 ? 1 : coefficient(sampleRate, lpf);
    erDamping = coefficient(sampleRate, 1000 + 14000 * current[revHighRatio]);
    const auto type = static_cast<int>(target[revType]);
    const auto shape = tuning.reverbTypeScale[static_cast<std::size_t>(std::clamp(type, 0, 3))];
    const auto seconds = physicalValue(revTime, current[revTime]);
    for (std::size_t i = 0; i < combs.size(); ++i)
    {
        const auto time = tuning.combMs[i] * shape * 0.001f;
        combTimes[i] = time * static_cast<float>(sampleRate);
        lowGains[i] = decayGain(seconds * current[revLowRatio], time);
        midGains[i] = decayGain(seconds, time);
        highGains[i] = decayGain(seconds * current[revHighRatio], time);
    }
    const auto count = static_cast<int>(target[revErNumber]);
    const auto mode = static_cast<int>(target[revMode]);
    float sum = 0;
    for (std::size_t i = 0; i < reflectionTimes.size(); ++i)
    {
        const auto index = static_cast<int>(i);
        const auto position = static_cast<float>(i) / 18;
        const auto typeScale = mode == 0 ? 1.0f : mode == 1
            ? tuning.earlyTypeScale[static_cast<std::size_t>(std::clamp(type, 0, 5))]
            : type == 0 ? 1.0f : 0.8f;
        const auto time = tuning.reflectionMs[i] * current[revRoomSize] * typeScale * 0.001f;
        reflectionTimes[i] = time * static_cast<float>(sampleRate);
        const auto reverse = mode == 3 || (mode == 1 && type == 3);
        const auto envelopePosition = reverse ? 1 - position : position;
        const auto decay = (10 - current[revLiveness]) * (mode == 2 ? 0.07f : 0.35f);
        const auto density = i == 0 ? 1.0f : 0.01f * current[revDensity];
        reflectionGains[i] = index < count ? std::exp(-decay * envelopePosition) * density : 0;
        reflectionFilter[i] = coefficient(sampleRate, 16000
            * std::pow(current[revHighRatio], position * 2));
        sum += reflectionGains[i];
    }
    float squares = 0;
    for (auto& gain : reflectionGains)
    {
        gain /= std::max(1.0f, sum);
        squares += gain * gain;
    }
    // Sum normalization keeps the ER feedback loop stable; this restores constant loudness on the outputs.
    erNormalization = squares > 0 ? 1 / std::sqrt(squares) : 1;
    for (auto& channel : eq)
    {
        channel[3].set(sampleRate, current[eq1Frequency], current[eq1Gain], current[eq1Q]);
        channel[4].set(sampleRate, current[eq2Frequency], current[eq2Gain], current[eq2Q]);
    }
    envelopeCoefficient = coefficient(sampleRate, 20);
    gateThreshold = std::pow(10.0f, current[revGateLevel] / 20);
    gateHoldLength = physicalValue(revGateHold, current[revGateHold]) * static_cast<float>(sampleRate * 0.001);
    const auto decayMs = tuning.gateDecayMinimumMs * std::pow(
        tuning.gateDecayMaximumMs / tuning.gateDecayMinimumMs, current[revGateDecay] / 79);
    gateAttackCoefficient = static_cast<float>(-std::expm1(-1.0
        / (std::max(0.1f, current[revGateAttack]) * 0.001 * sampleRate)));
    gateDecayCoefficient = static_cast<float>(-std::expm1(-1.0 / (decayMs * 0.001 * sampleRate)));
    const auto dynamicCutoff = static_cast<float>(sampleRate * 0.45)
        * std::pow(0.03f + 0.97f * std::min(1.0f, envelope * 4), current[dynamicDepth] * 0.01f);
    dynamicCoefficient = coefficient(sampleRate, dynamicCutoff);
}

std::array<float, 2> Effects::Core::modulate(float input)
{
    const auto mode = static_cast<int>(target[modMode]);
    const auto depth = current[modDepth] * 0.01f;
    const auto wave = [&](double phase)
    {
        phase -= std::floor(phase);
        const auto sine = static_cast<float>(std::sin(2 * pi * phase));
        const auto triangle = 1 - 4 * std::abs(static_cast<float>(phase) - 0.25f
            - std::floor(static_cast<float>(phase) + 0.25f));
        return sine + current[modWave] * (triangle - sine);
    };
    std::array<float, 2> result {};
    if (mode == 2)
    {
        const auto left = input * (1 - 0.25f * depth * (1 + wave(cycle)));
        const auto right = input * (1 - 0.25f * depth * (1 + wave(cycle + 0.5)));
        result = { left * (1 - tuning.crossfeed) + right * tuning.crossfeed,
                   right * (1 - tuning.crossfeed) + left * tuning.crossfeed };
    }
    else if (mode == 3)
    {
        const std::array<Parameter, 2> pitches { pitch1, pitch2 }, fines { fine1, fine2 };
        const std::array<Parameter, 2> delays { pitchDelay1, pitchDelay2 };
        const std::array<Parameter, 2> feedbacks { pitchFeedback1, pitchFeedback2 };
        const std::array<Parameter, 2> levels { pitchLevel1, pitchLevel2 }, pans { pitchPan1, pitchPan2 };
        for (std::size_t voice = 0; voice < 2; ++voice)
        {
            const auto ratio = std::pow(2.0, current[pitches[voice]] / 12.0 + current[fines[voice]] / 1200.0);
            const auto window = (tuning.pitchWindowSeconds
                + current[pitchMode] * tuning.pitchModeStepSeconds) * sampleRate;
            auto& phase = pitchCycles[voice];
            const auto other = phase < 0.5 ? phase + 0.5 : phase - 0.5;
            const auto weight = static_cast<float>(0.5 - 0.5 * std::cos(2 * pi * phase));
            const auto pre = current[delays[voice]] * 0.001 * sampleRate + 2;
            const auto shifted = modLines[voice].read(static_cast<float>(pre + phase * window)) * weight
                + modLines[voice].read(static_cast<float>(pre + other * window)) * (1 - weight);
            const auto antiAlias = coefficient(sampleRate, static_cast<float>(sampleRate * 0.42 / std::max(1.0, ratio)));
            pitchInputState[voice] += antiAlias * (input - pitchInputState[voice]);
            modLines[voice].push(pitchInputState[voice] + shifted * current[feedbacks[voice]] * 0.01f);
            phase += (1 - ratio) / window;
            phase -= std::floor(phase);
            // Same unity-centre balance law as the delay taps: 100% level matches dry at any pan.
            const auto pan = current[pans[voice]] / 63;
            const auto level = shifted * current[levels[voice]] * 0.01f;
            result[0] += level * std::min(1.0f, 1.0f - pan);
            result[1] += level * std::min(1.0f, 1.0f + pan);
        }
    }
    else
    {
        const auto voices = mode == 0 ? tuning.voices : 2;
        for (int voice = 0; voice < voices; ++voice)
        {
            const auto excursion = depth * tuning.maximumDepthMs * wave(cycle + voice * tuning.phaseSpreadCycles);
            const auto base = mode == 1 ? 3.0f : current[modDelay];
            const auto time = std::max(0.1f, base + tuning.voiceBaseMs[static_cast<std::size_t>(voice)] + excursion);
            const auto sample = modLines[0].read(time * static_cast<float>(sampleRate) * 0.001f)
                * (2.0f / static_cast<float>(voices));
            const auto left = voice % 2 == 0 ? 1 - tuning.crossfeed : tuning.crossfeed;
            result[0] += sample * left;
            result[1] += sample * (1 - left);
        }
        // Loop gain = feedback% x 0.5 on the summed (2x) wet; the 50% default is the original flange.
        const auto feedback = mode == 5 || mode == 1
            ? (result[0] + result[1]) * current[modFeedback] * 0.005f : 0.0f;
        modLines[0].push(input + feedback);
    }
    cycle += current[modRate] / sampleRate;
    cycle -= std::floor(cycle);
    const auto highPassTarget = target[symHighPass] > 0 ? 1.0f : 0.0f;
    modHighPassMix += std::clamp(highPassTarget - modHighPassMix, -smoothing, smoothing);
    for (std::size_t channel = 0; channel < 2; ++channel)
    {
        for (int filter = 0; filter < 3; ++filter)
            result[channel] = eq[channel][static_cast<std::size_t>(filter)].process(result[channel]);
        highPassState[channel] += highPassCoefficient * (result[channel] - highPassState[channel]);
        const auto afterHighPass = result[channel] - modHighPassMix * highPassState[channel];
        lowPassState[channel] += lowPassCoefficient * (afterHighPass - lowPassState[channel]);
        result[channel] = lowPassState[channel];
    }
    return result;
}

std::array<float, 2> Effects::Core::reverberate(float input)
{
    const auto samplesPerMs = static_cast<float>(sampleRate * 0.001);
    const auto predelay = current[revPreDelay] * samplesPerMs;
    const auto feed = predelay < 1 ? input : preDelay.read(predelay);
    preDelay.push(input);
    float left = 0, right = 0;
    for (std::size_t i = 0; i < reflectionTimes.size(); ++i)
    {
        const auto spread = tuning.reflectionDiffusionMs * current[revDiffusion]
            * (1 + static_cast<float>(i % 4)) * 0.1f * samplesPerMs;
        const auto diffuse = current[revDiffusion] * 0.05f;
        const auto direct = reflections.read(reflectionTimes[i]);
        const auto sample = direct + diffuse * (reflections.read(reflectionTimes[i] + spread) - direct);
        reflectionState[i] += reflectionFilter[i] * (sample - reflectionState[i]);
        const auto tap = reflectionState[i] * reflectionGains[i];
        const auto leftAmount = i % 2 == 0 ? 1 - tuning.reflectionCrossfeed : tuning.reflectionCrossfeed;
        left += tap * leftAmount;
        right += tap * (1 - leftAmount);
    }
    const auto mode = static_cast<int>(target[revMode]);
    const auto erMono = left + right;
    erFeedbackState += erDamping * (erMono - erFeedbackState);
    reflections.push(feed + (mode == 0 ? 0.0f : current[revFeedback] * 0.01f * erFeedbackState));
    const auto earlyGain = erNormalization * tuning.earlyMakeup;
    std::array<float, 2> result { left * earlyGain, right * earlyGain };
    if (mode == 0)
    {
        const auto erDelay = current[revErDelay] * samplesPerMs;
        const auto tankInput = (erDelay < 1 ? erMono : tankPreDelay.read(erDelay)) * erNormalization;
        tankPreDelay.push(erMono);
        std::array<float, 2> late {};
        for (std::size_t i = 0; i < combs.size(); ++i)
        {
            const auto y = combs[i].read(combTimes[i]);
            combLow[i] += lowCoefficient * (y - combLow[i]);
            combHigh[i] += highCoefficient * (y - combHigh[i]);
            const auto feedback = lowGains[i] * combLow[i]
                + midGains[i] * (combHigh[i] - combLow[i])
                + highGains[i] * (y - combHigh[i]);
            combs[i].push(tankInput * 0.25f + feedback);
            late[i / 4] += y * 0.25f;
        }
        const auto diffusion = current[revDiffusion] * 0.07f;
        for (std::size_t i = 0; i < allpasses.size(); ++i)
        {
            auto& value = late[i / 2];
            const auto delayed = allpasses[i].read(tuning.allpassMs[i] * samplesPerMs);
            const auto output = delayed - diffusion * value;
            allpasses[i].push(value + diffusion * output);
            value = output;
        }
        // Equal-power ER/late balance: the two paths are largely decorrelated.
        const auto balance = current[revErBalance] * 0.01f;
        const auto earlyAmount = std::sqrt(1 - balance), lateAmount = std::sqrt(balance) * tuning.lateMakeup;
        for (std::size_t ch = 0; ch < 2; ++ch)
            result[ch] = result[ch] * earlyAmount + late[ch] * lateAmount;
    }
    envelope += envelopeCoefficient * (std::abs(input) - envelope);
    if (target[revGateLevel] > -61 && mode == 0)
    {
        const auto open = envelope >= gateThreshold;
        if (open)
            gateHoldSamples = gateHoldLength;
        else
            gateHoldSamples = std::max(0.0f, gateHoldSamples - 1);
        const auto active = open || gateHoldSamples > 0;
        gate += (active ? 1 - gate : -gate) * (active ? gateAttackCoefficient : gateDecayCoefficient);
    }
    else
        gate = 1;
    for (std::size_t ch = 0; ch < 2; ++ch)
    {
        auto value = result[ch] * gate;
        highPassState[ch] += highPassCoefficient * (value - highPassState[ch]);
        value -= highPassCoefficient == 0 ? 0 : highPassState[ch];
        lowPassState[ch] += lowPassCoefficient * (value - lowPassState[ch]);
        value = eq[ch][4].process(eq[ch][3].process(lowPassState[ch]));
        dynamicState[ch] += dynamicCoefficient * (value - dynamicState[ch]);
        result[ch] = current[dynamicDepth] < 0.001f ? value : dynamicState[ch];
    }
    return result;
}

std::array<float, 2> Effects::Core::process(float input)
{
    for (std::size_t i = 0; i < current.size(); ++i)
        current[i] += smoothing * (target[i] - current[i]);
    if (++controlCounter == 32)
    {
        updateControls();
        controlCounter = 0;
    }
    return reverb ? reverberate(input) : modulate(input);
}

void Effects::ResampledCore::prepare(double hostRate, double coreRate, bool reverb,
                                    const Values& initial, const Tuning& tuning, bool vintage)
{
    ratio = coreRate / hostRate;
    quantize = vintage;
    core.prepare(coreRate, reverb, initial, tuning);
    const auto bandwidth = std::min({ hostRate * 0.45, coreRate * 0.45, vintage ? 12000.0 : 20000.0 });
    makeKernel(inputKernel, bandwidth / hostRate);
    makeKernel(outputKernel, bandwidth / coreRate);
    reset();
}

void Effects::ResampledCore::reset()
{
    core.reset();
    inputHistory = {}; leftHistory = {}; rightHistory = {};
    hostIndex = coreIndex = -1;
    nextCoreTime = 0;
}

std::array<float, 2> Effects::ResampledCore::process(float input)
{
    ++hostIndex;
    inputHistory[static_cast<std::size_t>(hostIndex) % historySize] = input;
    while (nextCoreTime <= static_cast<double>(hostIndex))
    {
        auto value = interpolate(inputHistory, hostIndex, nextCoreTime - halfKernel, inputKernel);
        if (quantize) value = pcm16(value);
        auto wet = core.process(value);
        if (quantize) for (auto& sample : wet) sample = pcm16(sample);
        ++coreIndex;
        const auto index = static_cast<std::size_t>(coreIndex) % historySize;
        leftHistory[index] = wet[0];
        rightHistory[index] = wet[1];
        nextCoreTime += 1 / ratio;
    }
    const auto position = (static_cast<double>(hostIndex) - halfKernel) * ratio - halfKernel;
    return { interpolate(leftHistory, coreIndex, position, outputKernel),
             interpolate(rightHistory, coreIndex, position, outputKernel) };
}

void Effects::prepare(double rate, const Values& initial, const Tuning& tuning)
{
    hostSampleRate = std::max(1000.0, rate);
    modulation[0].prepare(hostSampleRate, 44100, false, initial, tuning, false);
    modulation[1].prepare(hostSampleRate, 31250, false, initial, tuning, true);
    reverberation[0].prepare(hostSampleRate, 44100, true, initial, tuning, false);
    reverberation[1].prepare(hostSampleRate, 31250, true, initial, tuning, true);
    mixSmoothing = static_cast<float>(-std::expm1(-1.0 / (0.01 * hostSampleRate)));
    const auto parallel = static_cast<int>(initial[routing]) == 3;
    modMixValue = initial[modEnabled] < 0.5f ? 0
        : parallel ? initial[parallelMix] * (100 - initial[parallelBalance]) * 0.0001f : initial[modMix] * 0.01f;
    revMixValue = initial[revEnabled] < 0.5f ? 0
        : parallel ? initial[parallelMix] * initial[parallelBalance] * 0.0001f : initial[revMix] * 0.01f;
    clockBlend = initial[vintageClock];
    activeModMode = static_cast<int>(initial[modMode]);
    activeRevMode = static_cast<int>(initial[revMode]);
    activeRevType = static_cast<int>(initial[revType]);
    activeRouting = static_cast<int>(initial[routing]);
    modSleeping = initial[modEnabled] < 0.5f;
    revSleeping = initial[revEnabled] < 0.5f;
}

void Effects::reset()
{
    for (auto& engine : modulation) engine.reset();
    for (auto& engine : reverberation) engine.reset();
}

void Effects::process(float* const* channels, int inputChannels, int outputChannels,
                      int numSamples, const Values& values, bool wetOnlyReverb)
{
    auto safe = values;
    for (std::size_t i = 0; i < safe.size(); ++i)
    {
        const auto& info = parameterInfo()[i];
        safe[i] = std::clamp(std::isfinite(safe[i]) ? safe[i] : info.initial, info.minimum, info.maximum);
    }
    auto routingChanging = activeRouting != static_cast<int>(safe[routing]);
    auto modChanging = activeModMode != static_cast<int>(safe[modMode]) || routingChanging;
    auto revChanging = activeRevMode != static_cast<int>(safe[revMode])
        || activeRevType != static_cast<int>(safe[revType]) || routingChanging;
    // Routing 3 (Reverb + Symphonic): levels come from the shared mix/balance pair
    // (balance = reverb share, PROVISIONAL), so per-effect mixes are ignored.
    const auto parallel = static_cast<int>(safe[routing]) == 3;
    const auto modLevel = parallel ? safe[parallelMix] * (100 - safe[parallelBalance]) * 0.0001f : safe[modMix] * 0.01f;
    const auto revLevel = parallel ? safe[parallelMix] * safe[parallelBalance] * 0.0001f : safe[revMix] * 0.01f;
    const auto modTarget = safe[modEnabled] > 0.5f && !modChanging ? modLevel : 0;
    const auto revTarget = safe[revEnabled] > 0.5f && !revChanging ? revLevel : 0;
    if (safe[modEnabled] > 0.5f) modSleeping = false;
    if (safe[revEnabled] > 0.5f) revSleeping = false;
    for (auto& engine : modulation) engine.core.target = safe;
    for (auto& engine : reverberation) engine.core.target = safe;
    for (int sample = 0; sample < numSamples; ++sample)
    {
        modMixValue += mixSmoothing * (modTarget - modMixValue);
        revMixValue += mixSmoothing * (revTarget - revMixValue);
        clockBlend += mixSmoothing * (safe[vintageClock] - clockBlend);
        if (routingChanging && modMixValue < 0.00001f && revMixValue < 0.00001f)
        {
            activeRouting = static_cast<int>(safe[routing]);
            routingChanging = false;
        }
        if (modChanging && modMixValue < 0.00001f)
        {
            activeModMode = static_cast<int>(safe[modMode]);
            modChanging = false;
        }
        if (revChanging && revMixValue < 0.00001f)
        {
            activeRevMode = static_cast<int>(safe[revMode]);
            activeRevType = static_cast<int>(safe[revType]);
            revChanging = false;
        }
        auto left = channels[0][sample];
        auto right = inputChannels > 1 ? channels[1][sample] : left;
        const auto wet = [&](std::array<ResampledCore, 2>& engines) -> std::array<float, 2>
        {
            for (auto& engine : engines)
            {
                engine.core.target[modMode] = static_cast<float>(activeModMode);
                engine.core.target[revMode] = static_cast<float>(activeRevMode);
                engine.core.target[revType] = static_cast<float>(activeRevType);
            }
            const auto input = 0.5f * (left + right);
            const auto modern = engines[0].process(input);
            const auto vintage = engines[1].process(input);
            return { modern[0] + clockBlend * (vintage[0] - modern[0]),
                     modern[1] + clockBlend * (vintage[1] - modern[1]) };
        };
        const auto apply = [&](std::array<ResampledCore, 2>& engines, float amount, bool sleeping)
        {
            if (sleeping)
            {
                if (wetOnlyReverb && &engines == &reverberation) left = right = 0;
                return;
            }
            const auto [wetLeft, wetRight] = wet(engines);
            if (wetOnlyReverb && &engines == &reverberation)
            {
                left = amount * wetLeft;
                right = amount * wetRight;
            }
            else
            {
                left += amount * (wetLeft - left);
                right += amount * (wetRight - right);
            }
        };
        if (activeRouting == 1)
        {
            const auto dryLeft = left, dryRight = right;
            apply(modulation, modMixValue, modSleeping);
            const auto modLeft = left - dryLeft, modRight = right - dryRight;
            left = dryLeft; right = dryRight;
            apply(reverberation, revMixValue, revSleeping);
            // Sum branch changes; normalize only past full wet, so a lone branch keeps its own Mix.
            const auto scale = 1 / std::max(1.0f, modMixValue + revMixValue);
            left = dryLeft + scale * (modLeft + left - dryLeft);
            right = dryRight + scale * (modRight + right - dryRight);
        }
        else if (activeRouting == 3)
        {
            // Both wets are fed from the same dry input: out = dry + sym * symWet + rev * revWet.
            const std::array<float, 2> none {};
            const auto symWet = modSleeping ? none : wet(modulation);
            const auto revWet = revSleeping ? none : wet(reverberation);
            const auto dryAmount = wetOnlyReverb ? 0.0f : 1.0f;
            left = dryAmount * left + modMixValue * symWet[0] + revMixValue * revWet[0];
            right = dryAmount * right + modMixValue * symWet[1] + revMixValue * revWet[1];
        }
        else if (activeRouting == 2)
        {
            apply(reverberation, revMixValue, revSleeping);
            apply(modulation, modMixValue, modSleeping);
        }
        else
        {
            apply(modulation, modMixValue, modSleeping);
            apply(reverberation, revMixValue, revSleeping);
        }
        channels[0][sample] = outputChannels > 1 ? left : 0.5f * (left + right);
        if (outputChannels > 1) channels[1][sample] = right;
    }
}

double Effects::tailSeconds(const Values& values)
{
    const auto maxPitchDelay = std::max(values[pitchDelay1], values[pitchDelay2]) * 0.001;
    const auto feedback = std::max(std::abs(values[pitchFeedback1]), std::abs(values[pitchFeedback2])) * 0.01;
    const auto repeats = feedback > 0 ? std::ceil(std::log(0.00001) / std::log(std::min(0.99, feedback))) : 1;
    const auto modTail = values[modMode] == 3 ? (maxPitchDelay + 0.15) * repeats : 1.5;
    const auto seconds = physicalValue(revTime, values[revTime]);
    const auto erRepeats = std::abs(values[revFeedback]) > 0
        ? std::ceil(std::log(0.00001) / std::log(std::min(0.99, std::abs(values[revFeedback]) * 0.01))) : 1;
    const auto revTail = values[revMode] == 0 ? seconds * std::max(1.0f, values[revLowRatio]) * 2 + 0.8
        : values[revRoomSize] * 0.1 * erRepeats + 0.8;
    return (values[modEnabled] > 0.5f ? modTail : 0)
        + (values[revEnabled] > 0.5f ? revTail : 0);
}
}
