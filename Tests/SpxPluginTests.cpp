#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "SpxPresets.h"
#include "SpxTestFixtures.h"

#include <chrono>
#include <cmath>
#include <complex>
#include <functional>
#include <iostream>
#include <thread>

namespace
{
juce::ComboBox* findComboBox(juce::Component& parent, const juce::String& name);

void set(MagicFootAudioProcessor& processor, spx::Parameter index, float value)
{
    auto* parameter = processor.parameters.getParameter(spx::parameterInfo()[index].id);
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}

bool testDefaultMidiControls()
{
    MagicFootAudioProcessor processor;
    if (!processor.acceptsMidi() || processor.producesMidi()) return false;
    processor.prepareToPlay(48000, 64);
    juce::AudioBuffer<float> audio(2, 64);
    juce::MidiBuffer midi;
    auto* mix = processor.parameters.getParameter("mix");
    auto* enabled = processor.parameters.getParameter(MagicFootAudioProcessor::delayEnabledParameterID);
    mix->setValueNotifyingHost(0.0f);
    enabled->setValueNotifyingHost(0.0f);
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 11, 127), 0);
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 81, 127), 1);
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 81, 127), 2);
    processor.processBlock(audio, midi);
    if (mix->getValue() != 0.0f || enabled->getValue() != 0.0f) return false;
    processor.flushPendingModeDefaults();
    if (mix->getValue() != 1.0f || enabled->getValue() != 1.0f) return false;
    midi.clear();
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 81, 0), 0);
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 81, 64), 1);
    processor.processBlockBypassed(audio, midi);
    processor.flushPendingModeDefaults();
    return enabled->getValue() == 0.0f;
}

bool testStateAndLegacy(MagicFootAudioProcessor& processor)
{
    set(processor, spx::modEnabled, 1);
    set(processor, spx::revEnabled, 1);
    set(processor, spx::modRate, 3.75f);
    set(processor, spx::revTime, 57);
    set(processor, spx::fine1, -37);
    set(processor, spx::pitchEngine, 2);
    set(processor, spx::microCross, 37);
    set(processor, spx::phaseStages, 4);
    set(processor, spx::phaseOffset, 131);
    set(processor, spx::revEnabled, 1);
    set(processor, spx::revEngine, 1);
    set(processor, spx::infinityFreeze, 1);
    set(processor, spx::infinitySize, 153);
    if (!std::isinf(processor.getTailLengthSeconds())) return false;
    set(processor, spx::vintageClock, 1);
    const auto get = [&](spx::Parameter index)
    {
        return processor.parameters.getRawParameterValue(spx::parameterInfo()[index].id)->load();
    };
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    set(processor, spx::modRate, 40);
    set(processor, spx::fine1, 50);
    set(processor, spx::pitchEngine, 0);
    set(processor, spx::phaseStages, 0);
    set(processor, spx::revEngine, 0);
    set(processor, spx::infinityFreeze, 0);
    set(processor, spx::infinitySize, 25);
    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    if (get(spx::pitchEngine) != 2 || get(spx::phaseStages) != 4
        || get(spx::revEngine) != 1 || get(spx::infinityFreeze) != 1 || get(spx::infinitySize) != 153
        || get(spx::microCross) != 37 || get(spx::phaseOffset) != 131) return false;
    if (std::abs(get(spx::modRate) - 3.75f) > 0.0001f || get(spx::fine1) != -37
        || get(spx::revTime) != 57 || get(spx::vintageClock) != 1)
        return false;
    auto legacy = processor.parameters.copyState();
    for (int child = legacy.getNumChildren(); --child >= 0;)
        if (legacy.getChild(child).getProperty("id").toString().startsWith("spx"))
            legacy.removeChild(child, nullptr);
    const auto xml = legacy.createXml();
    juce::AudioProcessor::copyXmlToBinary(*xml, state);
    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    for (std::size_t index = 0; index < spx::parameterCount; ++index)
        if (std::abs(get(static_cast<spx::Parameter>(index)) - spx::parameterInfo()[index].initial) > 0.0001f)
        {
            std::cerr << "Legacy restore mismatch: " << spx::parameterInfo()[index].id << '\n';
            return false;
        }
    // Sessions saved in Stereo Phasing before Modulation Feedback existed keep zero regeneration.
    set(processor, spx::modMode, 1);
    auto phasing = processor.parameters.copyState();
    phasing.removeChild(phasing.getChildWithProperty("id", spx::parameterInfo()[spx::modFeedback].id), nullptr);
    juce::AudioProcessor::copyXmlToBinary(*phasing.createXml(), state);
    set(processor, spx::modMode, 0);
    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    return get(spx::modMode) == 1 && get(spx::modFeedback) == 0;
}

bool testRouting(MagicFootAudioProcessor& processor)
{
    auto* delay = processor.parameters.getParameter(MagicFootAudioProcessor::delayEnabledParameterID);
    delay->setValueNotifyingHost(0);
    set(processor, spx::modEnabled, 1);
    set(processor, spx::modMode, 2);
    set(processor, spx::modDepth, 0);
    set(processor, spx::modMix, 100);
    set(processor, spx::revEnabled, 0);
    auto layout = processor.getBusesLayout();
    layout.getChannelSet(true, 0) = juce::AudioChannelSet::mono();
    layout.getChannelSet(false, 0) = juce::AudioChannelSet::stereo();
    if (!processor.setBusesLayout(layout)) return false;
    processor.prepareToPlay(48000, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    double outputEnergy = 0;
    for (int block = 0; block < 128; ++block)
    {
        for (int i = 0; i < 64; ++i)
        {
            buffer.setSample(0, i, 0.1f * std::sin(static_cast<float>(block * 64 + i) * 0.1f));
            buffer.setSample(1, i, 9); // Poison output-only channel.
        }
        processor.processBlock(buffer, midi);
        for (int i = 0; i < 64; ++i)
        {
            const auto left = buffer.getSample(0, i), right = buffer.getSample(1, i);
            if (!std::isfinite(left) || std::abs(left - right) > 0.00001f || std::abs(left) > 0.2f)
                return false;
            outputEnergy += left * left;
        }
    }
    processor.releaseResources();
    return outputEnergy > 1;
}

bool testMultiTailReporting()
{
    MagicFootAudioProcessor processor;
    const auto setValue = [&](const juce::String& id, float value)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    };
    setValue("feedback", 0);
    setValue("mix", 1);
    for (int tap = 0; tap < static_cast<int>(MagicFootAudioProcessor::tapCount); ++tap)
    {
        setValue(MagicFootAudioProcessor::getTapParameterID(tap, "TimeMs"), 10);
        setValue(MagicFootAudioProcessor::getTapParameterID(tap, "Enabled"), tap == 0 ? 1.0f : 0.0f);
        setValue(MagicFootAudioProcessor::getTapParameterID(tap, "Level"), 1);
    }
    set(processor, spx::modEnabled, 0);
    set(processor, spx::revEnabled, 0);
    set(processor, spx::combinedFeedbackTime, 100);
    set(processor, spx::combinedFeedback, 99);
    const auto normalTail = processor.getTailLengthSeconds();
    setValue(MagicFootAudioProcessor::ampMultiChainParameterID, 1);
    const auto multiTail = processor.getTailLengthSeconds();
    set(processor, spx::combinedRouting, 1);
    const auto combinedTail = processor.getTailLengthSeconds();
    if (normalTail >= 1 || multiTail < 68 || std::abs(multiTail - combinedTail) > 0.001)
        return false;

    set(processor, spx::combinedRouting, 0);
    set(processor, spx::combinedFeedback, -99);
    if (std::abs(processor.getTailLengthSeconds() - multiTail) > 0.001)
        return false;
    set(processor, spx::combinedFeedback, 99);
    processor.setNonRealtime(true);
    processor.prepareToPlay(48000, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    double lateEnergy = 0;
    for (int start = 0; start < 3 * 48000; start += 256)
    {
        buffer.clear();
        if (start == 0)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample(channel, 0, 1);
        processor.processBlock(buffer, midi);
        if (start >= 2 * 48000)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                lateEnergy += std::abs(buffer.getSample(0, i));
    }
    processor.releaseResources();
    return lateEnergy > 0.1 && multiTail > 3;
}

// Default eight-tap patch at 100% wet should sit near the dry level on plucked notes.
bool testDefaultDelayWetLevel()
{
    const auto render = [](float mix)
    {
        MagicFootAudioProcessor processor;
        auto* parameter = processor.parameters.getParameter("mix");
        parameter->setValueNotifyingHost(parameter->convertTo0to1(mix));
        processor.prepareToPlay(48000, 256);
        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;
        double energy = 0;
        constexpr int blocks = 1500;
        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < 256; ++i)
            {
                const auto t = std::fmod((block * 256 + i) / 48000.0, 0.37);
                float x = 0;
                for (int h = 1; h <= 6; ++h)
                    x += static_cast<float>(0.3 / h * std::exp(-t * 6) * std::sin(2 * juce::MathConstants<double>::pi * 110 * h * t));
                buffer.setSample(0, i, x);
                buffer.setSample(1, i, x);
            }
            processor.processBlock(buffer, midi);
            if (block >= blocks / 2)
                for (int channel = 0; channel < 2; ++channel)
                    for (int i = 0; i < 256; ++i)
                        energy += buffer.getSample(channel, i) * buffer.getSample(channel, i);
        }
        return energy;
    };
    const auto db = 10 * std::log10(render(1) / render(0));
    std::cout << "Default delay 100% wet level: " << db << " dB\n";
    return db > -2.5 && db < 2.5;
}

bool testOutputStage()
{
    MagicFootAudioProcessor processor;
    auto* global = processor.parameters.getParameter(MagicFootAudioProcessor::outputID);
    global->setValueNotifyingHost(1);
    std::string error;
    if (!processor.applySongFactoryPreset(0, error) || global->getValue() != 1) return false;
    processor.parameters.getParameter(MagicFootAudioProcessor::trimID)->setValueNotifyingHost(1);
    processor.prepareToPlay(48000, 256);
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    for (int i = 0; i < 256; ++i)
        for (int c = 0; c < 2; ++c)
            buffer.setSample(c, i, 0.8f * std::sin(0.1f * i));
    processor.processBlock(buffer, midi);
    const auto peak = buffer.getMagnitude(0, 256);
    return peak > 0.891f && peak <= 0.89126f && processor.inputPeak.load() > 0.79f
        && processor.outputPeak.load() == peak;
}

bool testFactoryPatchLevels()
{
    bool ok = testOutputStage();
    const auto patches = spx::factoryPatches();
    for (const bool soft : { false, true })
    {
        for (std::size_t index = 0; index < patches.size(); ++index)
        {
            const auto& patch = patches[index];
            MagicFootAudioProcessor processor;
            std::string error;
            const auto applied = index >= spx::originalFactoryPatchCount
                ? processor.applySongFactoryPreset(index - spx::originalFactoryPatchCount, error)
                : spx::supportsCombinedPatch(patch) ? processor.applyCombinedPatch(patch, error)
                : spx::supportsAmpPatch(patch) ? processor.applyAmpPatch(patch, error)
                                               : processor.applySpxPatch(patch, error);
            if (!applied) return false;
            if (index < spx::originalFactoryPatchCount) processor.setFactoryTrim(index);
            processor.prepareToPlay(48000, 256);
            juce::AudioBuffer<float> buffer(2, 256);
            juce::MidiBuffer midi;
            double in = 0, out = 0;
            float peak = 0;
            bool finite = true;
            constexpr int blocks = 750;
            for (int block = 0; block < blocks; ++block)
            {
                for (int i = 0; i < 256; ++i)
                {
                    const auto t = std::fmod((block * 256 + i) / 48000.0, 0.37);
                    float x = 0;
                    for (int h = 1; h <= 6; ++h)
                        x += static_cast<float>(0.3 / h * std::exp(-t * 6) * std::sin(2 * juce::MathConstants<double>::pi * 110 * h * t));
                    if (soft)
                    {
                        const double time = (block * 256 + i) / 48000.0;
                        x = static_cast<float>(0.08 * (std::sin(691.15 * time) + 0.6 * std::sin(1036 * time)
                            + 0.4 * std::sin(2073 * time) + 0.2 * std::sin(4150 * time))
                            * std::exp(-4 * std::fmod(time, 0.5)));
                    }
                    buffer.setSample(0, i, x);
                    buffer.setSample(1, i, x);
                    if (block >= blocks / 2) in += 2.0 * x * x;
                }
                processor.processBlock(buffer, midi);
                if (block >= blocks / 2)
                    for (int channel = 0; channel < 2; ++channel)
                        for (int i = 0; i < 256; ++i)
                        {
                            const auto y = buffer.getSample(channel, i);
                            finite = finite && std::isfinite(y);
                            peak = std::max(peak, std::abs(y));
                            out += y * y;
                        }
            }
            const auto db = 10 * std::log10(out / in);
            std::cout << (soft ? "Soft " : "Strong ") << "Factory '" << patch.name << "' level: " << db << " dB, peak " << peak << "\n";
            ok = ok && finite && db > -8 && db < 8 && peak <= 0.89126f;
        }
    }
    return ok;
}

bool testSongFactoryPresets(const juce::File& directory)
{
    const auto patches = spx::factoryPatches();
    if (patches.size() != spx::originalFactoryPatchCount + spx::songFactoryPatchCount)
        return false;
    constexpr std::array<const char*, 10> newNames {
        "Zone of Danger", "Tokyo Nights", "Eruption Taps", "Spirit of Radio",
        "Come As You Are", "Sultans Clean", "Welcome Jungle", "Lonely Boy", "Big Empty", "Creep Crush"
    };
    for (std::size_t i = 0; i < newNames.size(); ++i)
        if (patches[spx::originalFactoryPatchCount + 10 + i].name != newNames[i]) return false;
    MagicFootAudioProcessor processor;
    MagicFootAudioProcessorEditor editor(processor, directory);
    auto* selector = findComboBox(editor, "Preset");
    if (selector == nullptr) return false;
    for (std::size_t index = 0; index < spx::songFactoryPatchCount; ++index)
    {
        std::string error;
        if (!processor.applySongFactoryPreset((index + 1) % spx::songFactoryPatchCount, error))
            return false;
        const auto id = static_cast<int>(spx::originalFactoryPatchCount + index + 1);
        selector->setSelectedId(id, juce::sendNotificationSync);
        if (selector->getText() != juce::String(patches[spx::originalFactoryPatchCount + index].name))
            return false;
        const auto value = [&](const char* name) { return processor.parameters.getRawParameterValue(name)->load(); };
        if (value("ampEnabled") != 1 || (index < 10 && value("compEnabled") != 1)
            || (index == 0 && (std::abs(value("tap1TimeMs") - 357) > 0.1f
                               || std::abs(value("tap2TimeMs") - 476) > 0.1f))
            || (index == 6 && (value("spxModMode") != 2 || std::abs(value("spxModRate") - 5.15f) > 0.01f))
            || (index == 8 && (value("spxModMode") != 3 || value("spxPitch1") != 12))
            || (index == 9 && (value("spxRevMode") != 3 || value("tap1LfoDepthMs") < 2)))
            return false;
        if ((index == 10 && (value("spxModMode") != 0 || value("spxRevType") != 3))
            || (index == 11 && (value("tap8Enabled") != 1 || value("delayRouting") != 0
                                || value("tap8LfoExtendedRateHz") <= value("tap1LfoExtendedRateHz")
                                || value("tap8LowCutHz") <= value("tap2LowCutHz")))
            || (index == 12 && (value("mix") != 1 || value("ampPreEq2Gain") < 2
                                || std::abs(value("tap1TimeMs") - 375) > 0.1f))
            || (index == 13 && (value("spxModMode") != 5 || value("compEnabled") != 1))
            || (index == 14 && (value("spxModMode") != 4 || value("spxModDepth") < 80))
            || (index == 15 && (value("compAttack") != 3 || value("ampPostEq4Gain") < 2))
            || (index == 16 && (value("ampPostEq3Gain") < 2 || value("feedbackHighCutHz") > 4000))
            || (index == 17 && (value("spxModMode") != 3 || value("spxPitch1") != -12
                                || value("spxPitchLevel2") != 0 || value("spxRevMode") != 1))
            || (index == 18 && value("spxModMode") != 0)
            || (index == 19 && (value("spxModMode") != 2 || value("ampType") != 8)))
        {
            std::cerr << "Unexpected song preset settings: " << index << '\n';
            return false;
        }
        if (index == 11)
        {
            float previousRate = 0;
            for (int tap = 0; tap < 8; ++tap)
            {
                const auto tapId = [tap](const char* suffix) { return MagicFootAudioProcessor::getTapParameterID(tap, suffix); };
                const auto raw = [&](const char* suffix)
                { return processor.parameters.getRawParameterValue(tapId(suffix))->load(); };
                const auto rate = raw("LfoExtendedRateHz");
                if (raw("Enabled") != 1 || raw("LfoSync") != static_cast<float>(tap)
                    || rate <= previousRate || raw("LfoDepthMs") < 0.04f || raw("LfoDepthMs") > 0.06f)
                    return false;
                previousRate = rate;
            }
        }
        std::vector<float> selected;
        for (auto* parameter : processor.getParameters()) selected.push_back(parameter->getValue());
        juce::MemoryBlock state;
        processor.getStateInformation(state);
        if (!processor.applySongFactoryPreset(index, error)) return false;
        const auto& parameters = processor.getParameters();
        for (int i = 0; i < parameters.size(); ++i)
            if (std::abs(parameters[i]->getValue() - selected[static_cast<std::size_t>(i)]) > 0.00001f)
                return false;
        processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        for (int i = 0; i < parameters.size(); ++i)
            if (std::abs(parameters[i]->getValue() - selected[static_cast<std::size_t>(i)]) > 0.00001f)
                return false;
    }
    std::string error;
    return !processor.applySongFactoryPreset(spx::songFactoryPatchCount, error) && !error.empty();
}

bool testRackBypass()
{
    for (const auto combined : { false, true })
    {
        MagicFootAudioProcessor processor;
        auto* bypass = processor.parameters.getParameter(MagicFootAudioProcessor::rackBypassParameterID);
        auto layout = processor.getBusesLayout();
        layout.getChannelSet(true, 0) = juce::AudioChannelSet::mono();
        layout.getChannelSet(false, 0) = juce::AudioChannelSet::stereo();
        if (!processor.setBusesLayout(layout)) return false;
        set(processor, spx::combinedRouting, combined ? 1.0f : 0.0f);
        bypass->setValueNotifyingHost(1.0f);
        processor.prepareToPlay(48000, 127);
        juce::AudioBuffer<float> buffer(2, 127);
        juce::MidiBuffer midi;
        for (int block = 0; block < 16; ++block)
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                buffer.setSample(0, i, 0.1f * std::sin(static_cast<float>(block * 127 + i) * 0.1f));
                buffer.setSample(1, i, 9.0f);
            }
            processor.processBlock(buffer, midi);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (std::abs(buffer.getSample(0, i) - buffer.getSample(1, i)) > 0.000001f
                    || std::abs(buffer.getSample(0, i) - 0.1f * std::sin(static_cast<float>(block * 127 + i) * 0.1f)) > 0.000001f)
                    return false;
        }
        juce::MemoryBlock state;
        processor.getStateInformation(state);
        bypass->setValueNotifyingHost(0);
        processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        if (bypass->getValue() != 1.0f) return false;
        auto legacy = processor.parameters.copyState();
        legacy.removeChild(legacy.getChildWithProperty("id", MagicFootAudioProcessor::rackBypassParameterID), nullptr);
        const auto xml = legacy.createXml();
        juce::AudioProcessor::copyXmlToBinary(*xml, state);
        processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        if (bypass->getValue() != 0.0f) return false;
        if (!combined)
        {
            float first = 0.0f, last = 0.0f;
            for (int block = 0; block < 16; ++block)
            {
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                {
                    buffer.setSample(0, i, 0.1f);
                    buffer.setSample(1, i, 9.0f);
                }
                processor.processBlock(buffer, midi);
                if (block == 0) first = buffer.getSample(0, 0);
                last = buffer.getSample(0, buffer.getNumSamples() - 1);
            }
            if (first < 0.099f || last > 0.08f) return false;
        }
        processor.releaseResources();
    }
    return true;
}

bool testPatchAndText(MagicFootAudioProcessor& processor)
{
    Ub99Bank::Patch patch;
    patch.effectKind = patch.data[1] = 0x14;
    patch.data[32 + 0x1f] = patch.data[32 + 0x21] = patch.data[32 + 0x25] = 24;
    patch.data[32 + 0x28] = 50;
    std::string error;
    if (!processor.applySpxPatch(patch, error)) return false;
    if (processor.parameters.getRawParameterValue("delayEnabled")->load() != 0
        || processor.parameters.getRawParameterValue("spxModEnabled")->load() != 1)
        return false;
    auto* time = processor.parameters.getParameter("spxRevTime");
    const auto twentySeconds = time->getValueForText("20 s");
    if (std::abs(time->convertFrom0to1(twentySeconds) - 67) > 0.0001f) return false;
    const auto before = processor.parameters.getRawParameterValue("spxModRate")->load();
    patch.data[32 + 0x28] = 127;
    if (processor.applySpxPatch(patch, error) || error.empty()) return false;
    return processor.parameters.getRawParameterValue("spxModRate")->load() == before;
}

bool testCombinedPatch()
{
    const auto render = [](bool serial, float balance)
    {
        MagicFootAudioProcessor processor;
        std::string error;
        auto patch = spxTest::combinedPatch(serial);
        if (!processor.applyCombinedPatch(patch, error)) return std::vector<float> {};
        set(processor, spx::combinedBalance, balance);
        auto layout = processor.getBusesLayout();
        layout.getChannelSet(true, 0) = juce::AudioChannelSet::mono();
        layout.getChannelSet(false, 0) = juce::AudioChannelSet::stereo();
        if (!processor.setBusesLayout(layout)) return std::vector<float> {};
        processor.prepareToPlay(48000, 64);
        juce::AudioBuffer<float> buffer(2, 64);
        juce::MidiBuffer midi;
        std::vector<float> result;
        for (int block = 0; block < 375; ++block)
        {
            buffer.clear();
            // Keep the routing impulse below the output limiter.
            if (block == 0) buffer.setSample(0, 0, 0.5f);
            for (int i = 0; i < 64; ++i) buffer.setSample(1, i, 9);
            processor.processBlock(buffer, midi);
            for (int i = 0; i < 64; ++i)
                for (int channel = 0; channel < 2; ++channel)
                    result.push_back(buffer.getSample(channel, i));
        }
        processor.releaseResources();
        return result;
    };
    const auto parallel = render(false, 50);
    const auto serial = render(true, 50);
    const auto delay = render(false, 100);
    const auto reverb = render(false, 0);
    if (parallel.empty() || parallel.size() != serial.size() || parallel.size() != delay.size()
        || parallel.size() != reverb.size()) return false;
    double difference = 0;
    for (std::size_t i = 0; i < parallel.size(); ++i)
    {
        if (!std::isfinite(parallel[i]) || !std::isfinite(serial[i])
            || std::abs(parallel[i] - 0.5f * (delay[i] + reverb[i])) > 0.00002f)
            return false;
        difference += std::abs(serial[i] - parallel[i]);
    }
    if (difference < 0.01 || std::abs(parallel[0] - 0.5f) > 0.0001f
        || std::abs(parallel[1] - 0.5f) > 0.0001f) return false;

    MagicFootAudioProcessor processor;
    std::string error;
    auto patch = spxTest::combinedPatch(true);
    if (!processor.applyCombinedPatch(patch, error)) return false;
    juce::MemoryBlock state;
    processor.getStateInformation(state);
    set(processor, spx::combinedRouting, 0);
    processor.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    if (processor.parameters.getRawParameterValue("spxCombinedRouting")->load() != 2
        || processor.parameters.getRawParameterValue("spxCombinedFeedback")->load() != -50
        || processor.parameters.getRawParameterValue("spxCombinedFeedbackTime")->load() != 200)
        return false;
    spxTest::raw(patch, 0x28, 101);
    if (processor.applyCombinedPatch(patch, error) || error.empty()
        || processor.parameters.getRawParameterValue("spxCombinedRouting")->load() != 2)
        return false;
    return true;
}

bool testCombinedAutomationAndBenchmark()
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
        for (const bool silence : { false, true })
        {
            MagicFootAudioProcessor processor;
            std::string error;
            if (!processor.applyCombinedPatch(spxTest::combinedPatch(true), error)) return false;
            processor.prepareToPlay(rate, 64);
            juce::AudioBuffer<float> buffer(2, 64);
            juce::MidiBuffer midi;
            const auto blocks = static_cast<int>(rate * 0.5 / 64);
            const auto start = std::chrono::steady_clock::now();
            for (int block = 0; block < blocks; ++block)
            {
                if (block % 80 == 0)
                {
                    set(processor, spx::combinedFeedback, block % 160 == 0 ? -99.0f : 99.0f);
                    set(processor, spx::combinedFeedbackTime, block % 160 == 0 ? 1.0f : 1000.0f);
                    set(processor, spx::combinedBalance, block % 160 == 0 ? 0.0f : 100.0f);
                    set(processor, spx::revType, block % 160 == 0 ? 0.0f : 1.0f);
                }
                for (int i = 0; i < 64; ++i)
                {
                    const auto input = silence ? 0.0f : 0.01f * std::sin(static_cast<float>(block * 64 + i) * 0.1f);
                    buffer.setSample(0, i, input);
                    buffer.setSample(1, i, input);
                }
                processor.processBlock(buffer, midi);
                for (int channel = 0; channel < 2; ++channel)
                    for (int i = 0; i < 64; ++i)
                        if (!std::isfinite(buffer.getSample(channel, i))) return false;
            }
            const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::cout << "Combined " << rate << " Hz / 64 samples / "
                      << (silence ? "silence" : "identical stereo") << ": "
                      << seconds / (blocks * 64 / rate) * 100 << "% realtime\n";
            processor.releaseResources();
        }
    return true;
}

bool testUserPresets(MagicFootAudioProcessor& processor, const juce::File& directory)
{
    UserPresets presets(processor, directory);
    for (int i = 0; i < processor.getParameters().size(); ++i)
        processor.getParameters()[i]->setValueNotifyingHost(static_cast<float>((i % 7) + 1) / 8.0f);
    auto* delay = processor.parameters.getParameter("delayEnabled");
    delay->setValueNotifyingHost(1);
    set(processor, spx::modEnabled, 1);
    set(processor, spx::revEnabled, 1);
    set(processor, spx::routing, 2);
    set(processor, spx::modRate, 3.75f);
    set(processor, spx::revTime, 57);
    std::vector<float> expected;
    for (auto* parameter : processor.getParameters()) expected.push_back(parameter->getValue());
    juce::File saved;
    if (presets.save("Full rig", saved).failed() || !saved.existsAsFile()) return false;
    const auto original = saved.loadFileAsString();
    juce::File unused;
    if (presets.save("full RIG", unused).wasOk() || saved.loadFileAsString() != original
        || presets.save("../invalid", unused).wasOk() || presets.save("CON", unused).wasOk()) return false;

    delay->setValueNotifyingHost(0);
    for (auto* parameter : processor.getParameters()) parameter->setValueNotifyingHost(0.0f);
    // Loading a patch must preserve the current global output.
    expected[static_cast<std::size_t>(processor.parameters.getParameter(MagicFootAudioProcessor::outputID)->getParameterIndex())] = 0;
    if (const auto result = presets.load(saved); result.failed())
    {
        std::cerr << "Preset load failed: " << result.getErrorMessage() << '\n';
        return false;
    }
    for (int i = 0; i < processor.getParameters().size(); ++i)
        if (std::abs(processor.getParameters()[i]->getValue() - expected[static_cast<std::size_t>(i)]) > 0.000001f)
            return false;

    const auto broken = directory.getChildFile("broken.mfpreset");
    auto legacy = juce::XmlDocument::parse(original);
    for (auto* entry = legacy->getFirstChildElement(); entry != nullptr;)
    {
        auto* next = entry->getNextElement();
        if (entry->getStringAttribute("id").startsWith("spxCombined")
            || entry->getStringAttribute("id") == MagicFootAudioProcessor::rackBypassParameterID)
            legacy->removeChildElement(entry, true);
        entry = next;
    }
    if (!broken.replaceWithText(legacy->toString()) || presets.load(broken).failed()
        || processor.parameters.getRawParameterValue("spxCombinedRouting")->load() != 0
        || processor.parameters.getRawParameterValue(MagicFootAudioProcessor::rackBypassParameterID)->load() != 0
        || presets.load(saved).failed()) return false;
    auto xml = juce::XmlDocument::parse(original);
    if (xml == nullptr || xml->getFirstChildElement() == nullptr) return false;
    xml->getFirstChildElement()->setAttribute("value", "nan");
    if (!broken.replaceWithText(xml->toString()) || presets.load(broken).wasOk()) return false;
    for (int i = 0; i < processor.getParameters().size(); ++i)
        if (std::abs(processor.getParameters()[i]->getValue() - expected[static_cast<std::size_t>(i)]) > 0.000001f)
            return false;
    if (!broken.replaceWithText("<MagicFootPreset version=\"1\"/>") || presets.load(broken).wasOk()) return false;
    xml = juce::XmlDocument::parse(original);
    xml->addChildElement(new juce::XmlElement(*xml->getFirstChildElement()));
    if (!broken.replaceWithText(xml->toString()) || presets.load(broken).wasOk()) return false;
    if (!broken.replaceWithText("<MagicFootPreset version=\"2\"/>") || presets.load(broken).wasOk()) return false;
    if (!broken.replaceWithText("<!DOCTYPE x [<!ENTITY x \"1\">]><MagicFootPreset version=\"1\"/>")
        || presets.load(broken).wasOk()) return false;
    for (int i = 0; i < processor.getParameters().size(); ++i)
        if (std::abs(processor.getParameters()[i]->getValue() - expected[static_cast<std::size_t>(i)]) > 0.000001f)
            return false;
    return broken.deleteFile();
}

bool testUb99ImportTracking(const juce::File& directory)
{
    MagicFootAudioProcessor processor;
    const auto value = [&](const juce::String& id) { return processor.parameters.getRawParameterValue(id)->load(); };
    const auto setValue = [&](const juce::String& id, float physical)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
    };
    if (value(MagicFootAudioProcessor::lfoExtendedRangeParameterID) != 1.0f) return false;
    const auto* legacyRate = processor.parameters.getParameter("tap1LfoRateHz");
    if (legacyRate->getNormalisableRange().end != 10.0f || legacyRate->getNormalisableRange().skew != 0.5f)
        return false;

    Ub99Bank::Patch patch;
    patch.name = "TremoloCho";
    patch.effectKind = patch.data[1] = 0x01;
    patch.data[32 + 2 * 0x08 + 1] = 100;
    patch.data[32 + 2 * 0x09 + 1] = 100;
    for (const auto& [code, raw] : { std::pair { 0x13 + 5, 100 }, { 0x13 + 6, 60 }, { 0x13 + 7, 100 },
                                     { 0x13 + 8, 50 }, { 0x13 + 9, 100 } })
        patch.data[static_cast<std::size_t>(43 + code)] = static_cast<std::uint8_t>(raw);
    juce::StringArray provisional;
    setValue(MagicFootAudioProcessor::lfoExtendedRangeParameterID, 0);
    if (!processor.applyUb99Patch(patch, &provisional) || provisional.size() != 7
        || value(MagicFootAudioProcessor::lfoExtendedRangeParameterID) != 1.0f
        || std::abs(value("tap1LfoExtendedRateHz") - 1.84f) > 0.01f || std::abs(value("tap1LfoDepthMs") - 5.0f) > 0.01f
        || processor.isImportedFieldUserModified("dly.tap1.speed")
        || processor.isImportedFieldUserModified("dly.tap1.depth")) return false;

    setValue("tap1LfoDepthMs", 3.0f); // user / DAW edit
    if (!processor.isImportedFieldUserModified("dly.tap1.depth")
        || processor.isImportedFieldUserModified("dly.tap1.speed")) return false;

    // Simulate a saved state from an older calibration: unedited fields must be re-derived from raw.
    juce::MemoryBlock block;
    processor.getStateInformation(block);
    auto state = juce::ValueTree::fromXml(*juce::AudioProcessor::getXmlFromBinary(block.getData(),
                                                                                   static_cast<int>(block.getSize())));
    state.getChildWithProperty("id", "tap1LfoExtendedRateHz").setProperty("value", 7.0f, nullptr);
    state.getChildWithProperty("id", "tap1LfoDepthMs").setProperty("value", 3.0f, nullptr);
    juce::AudioProcessor::copyXmlToBinary(*state.createXml(), block);
    setValue("tap1LfoDepthMs", 9.0f);
    processor.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    if (std::abs(value("tap1LfoExtendedRateHz") - 1.84f) > 0.01f || std::abs(value("tap1LfoDepthMs") - 3.0f) > 0.01f
        || !processor.isImportedFieldUserModified("dly.tap1.depth")
        || processor.isImportedFieldUserModified("dly.tap1.speed")) return false;

    UserPresets presets(processor, directory);
    juce::File saved;
    if (presets.save("Import rig", saved).failed()) return false;
    setValue("tap1LfoExtendedRateHz", 12.0f);
    setValue("tap1LfoDepthMs", 0.0f);
    if (presets.load(saved).failed() || std::abs(value("tap1LfoExtendedRateHz") - 1.84f) > 0.01f
        || std::abs(value("tap1LfoDepthMs") - 3.0f) > 0.01f || !processor.isImportedFieldUserModified("dly.tap1.depth"))
        return false;

    // Version-1 preset and pre-hardware-range host state: legacy 10 Hz curve, no import metadata.
    auto legacyPreset = juce::XmlDocument::parse(saved);
    legacyPreset->setAttribute("version", 1);
    legacyPreset->deleteAllChildElementsWithTagName(MagicFootAudioProcessor::importStateType);
    legacyPreset->deleteAllChildElementsWithTagName(MagicFootAudioProcessor::namStateType);
    for (auto* entry = legacyPreset->getFirstChildElement(); entry != nullptr;)
    {
        auto* next = entry->getNextElement();
        const auto id = entry->getStringAttribute("id");
        if (id.contains("LfoExtended") || id == "namInputCalDbu" || id == "namCaptureEnabled")
            legacyPreset->removeChildElement(entry, true);
        entry = next;
    }
    const auto legacyFile = directory.getChildFile("broken.mfpreset");
    if (!legacyFile.replaceWithText(legacyPreset->toString()) || presets.load(legacyFile).failed()
        || value(MagicFootAudioProcessor::lfoExtendedRangeParameterID) != 0.0f
        || std::abs(value("tap1LfoExtendedRateHz") - value("tap1LfoRateHz")) > 0.01f
        || processor.getImportState().isValid() || !legacyFile.deleteFile() || !saved.deleteFile())
        return false;

    processor.applyUb99Patch(patch);
    state = processor.parameters.copyState();
    for (int child = state.getNumChildren(); --child >= 0;)
        if (state.getChild(child).getProperty("id").toString().contains("LfoExtended"))
            state.removeChild(child, nullptr);
    state.getChildWithProperty("id", "tap1LfoRateHz").setProperty("value", 2.5f, nullptr);
    juce::AudioProcessor::copyXmlToBinary(*state.createXml(), block);
    processor.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    return value(MagicFootAudioProcessor::lfoExtendedRangeParameterID) == 0.0f
        && std::abs(value("tap1LfoExtendedRateHz") - 2.5f) < 0.01f && !processor.getImportState().isValid();
}

bool testCombinedImportTracking(const juce::File& directory)
{
    MagicFootAudioProcessor processor;
    const auto value = [&](const juce::String& id) { return processor.parameters.getRawParameterValue(id)->load(); };
    const auto setValue = [&](const juce::String& id, float physical)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
    };
    Ub99Bank::Patch delayPatch;
    delayPatch.effectKind = delayPatch.data[1] = 0x01;
    std::string error;
    juce::StringArray provisional;
    if (!processor.applyUb99Patch(delayPatch)
        || !processor.applyCombinedPatch(spxTest::combinedPatch(true), error, &provisional))
        return false;
    // Combined import replaces (not clears) the metadata; Thru filter values are VERIFIED_MANUAL.
    const auto state = processor.getImportState();
    if (state.getNumChildren() != 13 || !state.getChildWithProperty("key", "dly.highPass").isValid()
        || state.getChildWithProperty("key", "dly.highPass").getProperty("provenance") != "VERIFIED_MANUAL"
        || !state.getChildWithProperty("key", "rev.time").isValid()
        || state.getChildWithProperty("key", "dly.tap1.speed").isValid()
        || !provisional.contains("time") || provisional.contains("highPass")
        || processor.isImportedFieldUserModified("rev.density"))
        return false;

    setValue("spxRevDensity", 40); // user / DAW edit
    if (!processor.isImportedFieldUserModified("rev.density")
        || processor.isImportedFieldUserModified("dly.feedbackTime")) return false;

    juce::MemoryBlock block;
    processor.getStateInformation(block);
    auto saved = juce::ValueTree::fromXml(*juce::AudioProcessor::getXmlFromBinary(block.getData(),
                                                                                   static_cast<int>(block.getSize())));
    saved.getChildWithProperty("id", "spxCombinedFeedbackTime").setProperty("value", 999.0f, nullptr);
    juce::AudioProcessor::copyXmlToBinary(*saved.createXml(), block);
    MagicFootAudioProcessor restored;
    restored.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    const auto restoredValue = [&](const juce::String& id) { return restored.parameters.getRawParameterValue(id)->load(); };
    if (std::abs(restoredValue("spxCombinedFeedbackTime") - 200.0f) > 0.01f || restoredValue("spxRevDensity") != 40.0f
        || restoredValue("spxCombinedRouting") != 2.0f || !restored.isImportedFieldUserModified("rev.density")
        || restored.isImportedFieldUserModified("dly.feedbackTime")
        || restored.getImportState().getNumChildren() != 13) return false;

    UserPresets presets(processor, directory);
    juce::File file;
    if (presets.save("Import rig", file).failed()) return false;
    setValue("spxCombinedFeedbackTime", 700);
    setValue("spxRevDensity", 10);
    const auto loaded = presets.load(file);
    return loaded.wasOk() && file.deleteFile() && std::abs(value("spxCombinedFeedbackTime") - 200.0f) < 0.01f
        && value("spxRevDensity") == 40.0f && processor.isImportedFieldUserModified("rev.density")
        && !processor.isImportedFieldUserModified("dly.balance");
}

// DIST MULTI patch renders Amp -> Modulation -> Delay -> Reverb in series.
bool testDistMultiSeriesChain()
{
    using Tweak = std::function<void(MagicFootAudioProcessor&)>;
    const auto setID = [](MagicFootAudioProcessor& processor, const juce::String& id, float physical)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
    };
    constexpr int blockSize = 64, blocks = 750, burst = 960;
    const auto render = [&](const Tweak& tweak)
    {
        MagicFootAudioProcessor processor;
        std::string error;
        if (!processor.applyAmpPatch(spx::factoryPatches()[4], error)) return std::vector<float> {};
        tweak(processor);
        auto layout = processor.getBusesLayout();
        layout.getChannelSet(true, 0) = juce::AudioChannelSet::mono();
        layout.getChannelSet(false, 0) = juce::AudioChannelSet::stereo();
        if (!processor.setBusesLayout(layout)) return std::vector<float> {};
        processor.prepareToPlay(48000, blockSize);
        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        std::vector<float> left;
        for (int block = 0; block < blocks; ++block)
        {
            buffer.clear();
            for (int i = 0; i < blockSize; ++i)
            {
                const auto n = block * blockSize + i;
                if (n < burst) buffer.setSample(0, i, 0.5f * std::sin(2 * juce::MathConstants<float>::pi * 220 * n / 48000));
            }
            processor.processBlock(buffer, midi);
            for (int i = 0; i < blockSize; ++i) left.push_back(buffer.getSample(0, i));
        }
        return left;
    };
    const auto energy = [](const std::vector<float>& x, int from, int to)
    {
        double sum = 0;
        for (int i = from; i < to; ++i) sum += static_cast<double>(x[static_cast<std::size_t>(i)]) * x[static_cast<std::size_t>(i)];
        return sum;
    };
    const auto magnitude = [](const std::vector<float>& x, int from, int to, double hz)
    {
        std::complex<double> sum;
        for (int i = from; i < to; ++i)
            sum += static_cast<double>(x[static_cast<std::size_t>(i)])
                 * std::polar(1.0, -2 * juce::MathConstants<double>::pi * hz * i / 48000);
        return std::abs(sum);
    };
    const auto full = render([](auto&) {});
    const auto noDelay = render([&](auto& p) { setID(p, "delayEnabled", 0); });
    const auto noReverb = render([&](auto& p) { setID(p, "spxRevEnabled", 0); });
    const auto noModulation = render([&](auto& p) { setID(p, "spxModEnabled", 0); });
    const auto delayOnly = render([&](auto& p) { setID(p, "spxRevEnabled", 0); setID(p, "spxModEnabled", 0); });
    const auto cleanDelay = render([&](auto& p)
    { setID(p, "spxRevEnabled", 0); setID(p, "spxModEnabled", 0); setID(p, "ampEnabled", 0); });
    for (const auto* x : { &full, &noDelay, &noReverb, &noModulation, &delayOnly, &cleanDelay })
        if (x->size() != static_cast<std::size_t>(blocks * blockSize)
            || !std::all_of(x->begin(), x->end(), [](float v) { return std::isfinite(v); })) return false;
    // Tap 1 (hard left) repeats the burst at 350 ms; only the series reverb rings on after the delay ring dies.
    constexpr int echoFrom = 16900, echoTo = 17700, tailFrom = 25000, tailTo = 31200;
    const auto harmonics = [&](const std::vector<float>& x)
    { return magnitude(x, echoFrom, echoTo, 660) / std::max(1.0e-9, magnitude(x, echoFrom, echoTo, 220)); };
    double modulationDifference = 0;
    for (int i = echoFrom; i < echoTo; ++i)
        modulationDifference += std::abs(full[static_cast<std::size_t>(i)] - noModulation[static_cast<std::size_t>(i)]);
    return energy(full, echoFrom, echoTo) > 10 * energy(noDelay, echoFrom, echoTo)
        && energy(full, tailFrom, tailTo) > 1000 * energy(noReverb, tailFrom, tailTo)
        && energy(delayOnly, echoFrom, echoTo) > 0.001
        && harmonics(delayOnly) > 5 * harmonics(cleanDelay) && harmonics(delayOnly) > 0.05
        && modulationDifference > 0.01;
}

bool testAmpAndSymphonicImportTracking(const juce::File& directory)
{
    const auto factory = spx::factoryPatches();
    std::vector<std::uint8_t> bytes(Ub99Bank::fileSize);
    const std::string signature = "UB99 V1.00";
    std::copy(signature.begin(), signature.end(), bytes.begin());
    std::copy(signature.begin(), signature.end(), bytes.begin() + 64);
    std::copy(factory[1].data.begin(), factory[1].data.end(), bytes.begin() + Ub99Bank::headerSize);
    std::copy(factory[4].data.begin(), factory[4].data.end(),
              bytes.begin() + Ub99Bank::headerSize + Ub99Bank::patchSize);
    Ub99Bank bank;
    std::string error;
    if (!Ub99Bank::parse(bytes.data(), bytes.size(), bank, error) || bank.getPatches().size() < 2) return false;
    const auto& symPatch = bank.getPatches()[0];
    const auto& distPatch = bank.getPatches()[1];

    MagicFootAudioProcessor processor;
    const auto value = [&](const juce::String& id) { return processor.parameters.getRawParameterValue(id)->load(); };
    const auto setValue = [&](const juce::String& id, float physical)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
    };
    const auto provenance = [&](const char* key)
    {
        return processor.getImportState().getChildWithProperty("key", key).getProperty("provenance").toString();
    };

    if (!processor.applySpxPatch(symPatch, error) || value("spxRouting") != 3 || value("ampEnabled") != 0
        || processor.getImportState().getNumChildren() != 13 || provenance("sym.freq") != "VERIFIED_MANUAL"
        || provenance("sym.delay") != "VERIFIED_MANUAL" || provenance("fx.revSymMix").isEmpty()
        || processor.isImportedFieldUserModified("sym.depth"))
        return false;
    setValue("spxModDepth", 20);
    if (!processor.isImportedFieldUserModified("sym.depth") || processor.isImportedFieldUserModified("sym.freq"))
        return false;

    juce::StringArray provisional;
    if (!processor.applyAmpPatch(distPatch, error, &provisional) || value("ampEnabled") != 1
        || value("spxModEnabled") != 1 || value("spxRevEnabled") != 1 || value("ampMultiChain") != 1
        || value("spxModMode") != 4 || value("delayEnabled") != 1
        || processor.getImportState().getNumChildren() != 55
        || provenance("dly.highRatio") != "PROVISIONAL_APPROX" || value("feedbackHighRatio") != 1
        || provenance("preEq.band2.gain") != "VERIFIED_MANUAL" || provenance("preEq.band2.freq") != "PROVISIONAL_APPROX"
        || provenance("postEq.band4.q").isEmpty() || provenance("amp.type").isEmpty()
        || provenance("preEq.level") != "VERIFIED_MANUAL" || provenance("sym.freq").isNotEmpty()
        || provenance("mod.delay") != "VERIFIED_MANUAL" || provenance("mod.speed") != "PROVISIONAL_APPROX"
        || provenance("dly.level") != "VERIFIED_MANUAL" || provenance("dly.timeR") != "PROVISIONAL_APPROX"
        || provenance("dly.feedbackTime") != "VERIFIED_MANUAL" || provenance("rev.level") != "VERIFIED_MANUAL"
        || provenance("rev.preDelay") != "VERIFIED_MANUAL"
        || provisional.isEmpty() || std::abs(value("ampPreEq2Gain") - 4.8f) > 0.001f
        || std::abs(value("spxModDelay") - 8) > 0.001f || std::abs(value("tap2TimeMs") - 262.5f) > 0.01f
        || std::abs(value("spxCombinedFeedbackTime") - 350) > 0.01f || std::abs(value("spxCombinedFeedback") - 31) > 0.001f
        || std::abs(value("mix") - 0.25f) > 0.001f || std::abs(value("spxRevMix") - 20) > 0.001f)
        return false;
    setValue("ampPostEq3Gain", 6);
    setValue("spxRevMix", 40);
    if (!processor.isImportedFieldUserModified("postEq.band3.gain") || !processor.isImportedFieldUserModified("rev.level")
        || processor.isImportedFieldUserModified("preEq.band2.gain")
        || processor.isImportedFieldUserModified("dly.level")) return false;

    // Unedited fields re-derive from the raw UB99 values; user-edited fields keep their edit.
    juce::MemoryBlock block;
    processor.getStateInformation(block);
    auto saved = juce::ValueTree::fromXml(*juce::AudioProcessor::getXmlFromBinary(block.getData(),
                                                                                   static_cast<int>(block.getSize())));
    saved.getChildWithProperty("id", "ampPreEq2Gain").setProperty("value", -9.0f, nullptr);
    saved.getChildWithProperty("id", "mix").setProperty("value", 0.9f, nullptr);
    juce::AudioProcessor::copyXmlToBinary(*saved.createXml(), block);
    MagicFootAudioProcessor restored;
    restored.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    const auto restoredValue = [&](const juce::String& id) { return restored.parameters.getRawParameterValue(id)->load(); };
    if (std::abs(restoredValue("ampPreEq2Gain") - 4.8f) > 0.001f || std::abs(restoredValue("ampPostEq3Gain") - 6) > 0.001f
        || std::abs(restoredValue("mix") - 0.25f) > 0.001f || std::abs(restoredValue("spxRevMix") - 40) > 0.001f
        || restoredValue("ampMultiChain") != 1
        || !restored.isImportedFieldUserModified("postEq.band3.gain") || !restored.isImportedFieldUserModified("rev.level")
        || restored.isImportedFieldUserModified("preEq.band2.gain")
        || restored.getImportState().getNumChildren() != 55) return false;

    UserPresets presets(processor, directory);
    juce::File file;
    if (presets.save("Amp rig", file).failed()) return false;
    setValue("ampPostEq3Gain", -6);
    setValue("ampPreEq2Gain", 0);
    const auto loaded = presets.load(file);
    if (!loaded.wasOk() || !file.deleteFile() || std::abs(value("ampPostEq3Gain") - 6) > 0.001f
        || std::abs(value("ampPreEq2Gain") - 4.8f) > 0.001f || !processor.isImportedFieldUserModified("postEq.band3.gain"))
        return false;

    // MULTI Flange: FB (0x41) and Delay High (0x4d) import into tracked mod.* / dly.* parameters.
    auto flange = distPatch;
    flange.effectKind = flange.data[1] = 0x3c;
    flange.data[32 + 0x41] = 32;
    flange.data[32 + 0x4d] = 7;
    if (!processor.applyAmpPatch(flange, error) || value("spxModMode") != 5 || value("spxModFeedback") != -35
        || std::abs(value("feedbackHighRatio") - 0.8f) > 0.001f || provenance("mod.feedback") != "PROVISIONAL_APPROX"
        || processor.isImportedFieldUserModified("mod.feedback") || processor.isImportedFieldUserModified("dly.highRatio"))
        return false;
    setValue("spxModFeedback", 10);
    setValue("feedbackHighRatio", 0.3f);
    return processor.isImportedFieldUserModified("mod.feedback") && processor.isImportedFieldUserModified("dly.highRatio")
        && !processor.isImportedFieldUserModified("mod.speed");
}

bool testCompressorAndLegacyDefaults(const juce::File& directory)
{
    MagicFootAudioProcessor processor;
    const auto value = [&](const juce::String& id) { return processor.parameters.getRawParameterValue(id)->load(); };
    const auto setValue = [&](const juce::String& id, float physical)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
    };
    const auto provenance = [&](const char* key)
    {
        return processor.getImportState().getChildWithProperty("key", key).getProperty("provenance").toString();
    };

    // Manual mode switch with untouched feedback: Stereo Phasing 0 %, Flange 50 %; user edits win.
    setValue("spxModFeedback", 70);
    processor.restoreImportState({}); // fresh session: nothing user-modified
    setValue("spxModMode", 1);
    processor.flushPendingModeDefaults();
    if (value("spxModFeedback") != 0) return false;
    setValue("spxModMode", 5);
    processor.flushPendingModeDefaults();
    if (value("spxModFeedback") != 50) return false;
    setValue("spxModFeedback", 30);
    setValue("spxModMode", 1);
    processor.flushPendingModeDefaults();
    if (value("spxModFeedback") != 30) return false;

    // DIST MULTI compressor import: values, provenance and isUserModified.
    std::string error;
    if (!processor.applyAmpPatch(spx::factoryPatches()[4], error) || value("compEnabled") != 1
        || std::abs(value("compThreshold") + 20) > 0.001f || value("compRatio") != 9 || value("compAttack") != 10
        || std::abs(value("compRelease") - 284.4f) > 0.5f || value("compKnee") != 2 || value("compLevel") != 4
        || provenance("comp.threshold") != "VERIFIED_MANUAL" || provenance("comp.ratio") != "VERIFIED_MANUAL"
        || provenance("comp.release") != "PROVISIONAL_APPROX" || provenance("comp.level") != "VERIFIED_MANUAL"
        || processor.isImportedFieldUserModified("comp.ratio"))
        return false;
    setValue("compRatio", 13);
    if (!processor.isImportedFieldUserModified("comp.ratio") || processor.isImportedFieldUserModified("comp.threshold"))
        return false;

    // Gain reduction is published while hot input runs through the MULTI chain.
    processor.prepareToPlay(48000, 64);
    juce::AudioBuffer<float> buffer(2, 64);
    juce::MidiBuffer midi;
    for (int block = 0; block < 150; ++block)
    {
        for (int i = 0; i < 64; ++i)
            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample(channel, i, 0.5f * std::sin(2 * juce::MathConstants<float>::pi * 220 * (block * 64 + i) / 48000));
        processor.processBlock(buffer, midi);
    }
    processor.releaseResources();
    if (processor.getCompressorGainReductionDb() < 3) return false;

    // Host state: unedited comp fields re-derive from raw, the edited ratio persists.
    juce::MemoryBlock block;
    processor.getStateInformation(block);
    auto saved = juce::ValueTree::fromXml(*juce::AudioProcessor::getXmlFromBinary(block.getData(),
                                                                                   static_cast<int>(block.getSize())));
    saved.getChildWithProperty("id", "compThreshold").setProperty("value", -50.0f, nullptr);
    juce::AudioProcessor::copyXmlToBinary(*saved.createXml(), block);
    MagicFootAudioProcessor restored;
    restored.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    const auto restoredValue = [&](const juce::String& id) { return restored.parameters.getRawParameterValue(id)->load(); };
    if (std::abs(restoredValue("compThreshold") + 20) > 0.001f || restoredValue("compRatio") != 13
        || !restored.isImportedFieldUserModified("comp.ratio") || restored.isImportedFieldUserModified("comp.threshold"))
        return false;

    // .mfpreset round trip.
    UserPresets presets(processor, directory.getChildFile("Compressor"));
    juce::File file;
    if (presets.save("Import rig", file).failed()) return false;
    setValue("compRatio", 0);
    setValue("compLevel", 18);
    if (presets.load(file).failed() || value("compRatio") != 13 || value("compLevel") != 4
        || !processor.isImportedFieldUserModified("comp.ratio") || processor.isImportedFieldUserModified("comp.level"))
        return false;

    // Legacy .mfpreset (no mod feedback, Delay High or compressor) in Stereo Phasing.
    setValue("spxModMode", 1);
    processor.flushPendingModeDefaults();
    if (presets.save("Legacy rig", file).failed()) return false;
    auto legacy = juce::XmlDocument::parse(file);
    legacy->deleteAllChildElementsWithTagName(MagicFootAudioProcessor::importStateType);
    for (auto* entry = legacy->getFirstChildElement(); entry != nullptr;)
    {
        auto* next = entry->getNextElement();
        const auto id = entry->getStringAttribute("id");
        if (id == "spxModFeedback" || id == MagicFootAudioProcessor::highRatioParameterID || id.startsWith("comp"))
            legacy->removeChildElement(entry, true);
        entry = next;
    }
    setValue("spxModFeedback", 77);
    setValue("feedbackHighRatio", 0.3f);
    setValue("compEnabled", 1);
    const auto legacyFile = directory.getChildFile("broken.mfpreset");
    if (!legacyFile.replaceWithText(legacy->toString()) || presets.load(legacyFile).failed()
        || value("spxModMode") != 1 || value("spxModFeedback") != 0 || value("feedbackHighRatio") != 1
        || value("compEnabled") != 0 || value("compRatio") != 9 || processor.getImportState().isValid())
        return false;
    return legacyFile.deleteFile() && file.deleteFile();
}

struct PresetTestDirectory
{
    juce::TemporaryFile temporary { ".magicfoot-presets-test" };
    ~PresetTestDirectory()
    {
        const auto directory = temporary.getFile();
        for (const auto* name : { "Full rig.mfpreset", "Dialog rig.mfpreset", "broken.mfpreset", "Import rig.mfpreset" })
            directory.getChildFile(name).deleteFile();
    }
};

juce::TextButton* findButton(juce::Component& parent, const juce::String& text)
{
    if (auto* button = dynamic_cast<juce::TextButton*>(&parent))
        if (button->getButtonText() == text) return button;
    for (auto* child : parent.getChildren())
        if (auto* button = findButton(*child, text)) return button;
    return nullptr;
}

juce::ToggleButton* findToggle(juce::Component& parent, const juce::String& text)
{
    if (auto* button = dynamic_cast<juce::ToggleButton*>(&parent))
        if (button->getButtonText() == text) return button;
    for (auto* child : parent.getChildren())
        if (auto* button = findToggle(*child, text)) return button;
    return nullptr;
}

juce::Label* findLabel(juce::Component& parent, const juce::String& text)
{
    if (auto* label = dynamic_cast<juce::Label*>(&parent))
        if (label->getText() == text) return label;
    for (auto* child : parent.getChildren())
        if (auto* label = findLabel(*child, text)) return label;
    return nullptr;
}

juce::Slider* findSlider(juce::Component& parent, const juce::String& name)
{
    if (auto* slider = dynamic_cast<juce::Slider*>(&parent))
        if (slider->getName() == name) return slider;
    for (auto* child : parent.getChildren())
        if (auto* slider = findSlider(*child, name)) return slider;
    return nullptr;
}

juce::ComboBox* findComboBox(juce::Component& parent, const juce::String& name)
{
    if (auto* combo = dynamic_cast<juce::ComboBox*>(&parent))
        if (combo->getName() == name) return combo;
    for (auto* child : parent.getChildren())
        if (auto* combo = findComboBox(*child, name)) return combo;
    return nullptr;
}

bool testPolledAutomation()
{
    struct GestureListener : juce::AudioProcessorParameter::Listener
    {
        int changes = 0, starts = 0, ends = 0;
        void parameterValueChanged(int, float) override { ++changes; }
        void parameterGestureChanged(int, bool starting) override { starting ? ++starts : ++ends; }
    };
    MagicFootAudioProcessor processor;
    ParameterLinkPoller poller;
    juce::Slider slider, stockSlider;
    juce::ToggleButton button;
    juce::ComboBox choice;
    choice.addItemList({ "Parallel", "Series", "Dual Series" }, 1);
    PolledSliderAttachment sliderLink(poller, processor.parameters, "mix", slider);
    PolledButtonAttachment buttonLink(poller, processor.parameters, "delayEnabled", button);
    PolledComboBoxAttachment choiceLink(poller, processor.parameters, "delayRouting", choice);
    juce::AudioProcessorValueTreeState::SliderAttachment stock(processor.parameters, "mix", stockSlider);
    const auto initialSlider = slider.getValue();
    const auto initialChoice = choice.getSelectedItemIndex();
    std::thread audio([&]
    {
        processor.parameters.getParameter("mix")->setValueNotifyingHost(0.75f);
        processor.parameters.getParameter("delayEnabled")->setValueNotifyingHost(0.0f);
        processor.parameters.getParameter("delayRouting")->setValueNotifyingHost(1.0f);
        set(processor, spx::modMode, 1);
    });
    audio.join();
    if (slider.getValue() != initialSlider || !button.getToggleState()
        || choice.getSelectedItemIndex() != initialChoice)
        return false;
    poller.poll();
    if (std::abs(slider.getValue() - 0.75) > 0.001 || button.getToggleState()
        || choice.getSelectedItemIndex() != 2 || stockSlider.getValue() != initialSlider)
        return false;

    // The processor timer must apply the mode default even without an editor.
    for (int attempt = 0; attempt < 20
         && processor.parameters.getRawParameterValue("spxModFeedback")->load() != 0; ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    if (processor.parameters.getRawParameterValue("spxModFeedback")->load() != 0)
        return false;

    GestureListener choiceEvents, buttonEvents;
    auto* choiceParameter = processor.parameters.getParameter("delayRouting");
    auto* buttonParameter = processor.parameters.getParameter("delayEnabled");
    choiceParameter->addListener(&choiceEvents);
    buttonParameter->addListener(&buttonEvents);
    slider.setValue(0.4, juce::sendNotificationSync);
    choice.setSelectedItemIndex(1, juce::sendNotificationSync);
    button.setToggleState(true, juce::sendNotificationSync);
    choiceParameter->removeListener(&choiceEvents);
    buttonParameter->removeListener(&buttonEvents);
    if (std::abs(processor.parameters.getRawParameterValue("mix")->load() - 0.4f) > 0.001f
        || processor.parameters.getRawParameterValue("delayRouting")->load() != 1
        || processor.parameters.getRawParameterValue("delayEnabled")->load() != 1
        || choiceEvents.changes != 1 || choiceEvents.starts != 1 || choiceEvents.ends != 1
        || buttonEvents.changes != 1 || buttonEvents.starts != 1 || buttonEvents.ends != 1)
        return false;
    processor.parameters.getParameter("mix")->setValueNotifyingHost(0.6f);
    return std::abs(slider.getValue() - 0.6) < 0.001;
}

bool testEditorAutomation(const juce::File& directory)
{
    MagicFootAudioProcessor processor;
    MagicFootAudioProcessorEditor editor(processor, directory);
    auto* slider = findSlider(editor, "Tap 1 Time");
    auto* parameter = processor.parameters.getParameter("tap1TimeMs");
    if (slider == nullptr || parameter == nullptr) return false;
    const auto initial = slider->getValue();
    std::thread audio([&] { parameter->setValueNotifyingHost(parameter->convertTo0to1(450.0f)); });
    audio.join();
    if (slider->getValue() != initial) return false;
    for (int attempt = 0; attempt < 20 && std::abs(slider->getValue() - 450) > 0.1; ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    return std::abs(slider->getValue() - 450) <= 0.1;
}

bool numericTextFits(juce::Slider& slider)
{
    const auto textBounds = slider.getLookAndFeel().getSliderLayout(slider).textBoxBounds;
    if (textBounds.getHeight() < 18)
    {
        std::cerr << "Numeric readout too short: " << slider.getName() << '\n';
        return false;
    }
    for (const auto value : { slider.getMinimum(), slider.getMaximum(), slider.getValue() })
    {
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText(MagicFootTheme::mono(), slider.getTextFromValue(value), 0, 0);
        if (glyphs.getBoundingBox(0, -1, true).getWidth() > static_cast<float>(textBounds.getWidth() - 6))
        {
            std::cerr << "Numeric readout too narrow: " << slider.getName() << ": "
                      << slider.getTextFromValue(value) << '\n';
            return false;
        }
    }
    return true;
}

template <typename Component>
Component* findComponent(juce::Component& parent)
{
    if (auto* component = dynamic_cast<Component*>(&parent)) return component;
    for (auto* child : parent.getChildren())
        if (auto* component = findComponent<Component>(*child)) return component;
    return nullptr;
}

bool testEditingScroll(MagicFootAudioProcessor& processor, const juce::File& directory)
{
    MagicFootAudioProcessorEditor editor(processor, directory);
    auto* viewport = findComponent<juce::Viewport>(editor);
    auto* back = findButton(editor, "< MODULES");
    if (viewport == nullptr || back == nullptr) return false;
    std::vector<float> values;
    for (auto* parameter : processor.getParameters()) values.push_back(parameter->getValue());
    for (const auto* page : { "EDIT AMP / DIST", "EDIT DELAY", "EDIT SPX" })
    {
        auto* edit = findButton(editor, page);
        if (edit == nullptr) return false;
        edit->onClick();
        editor.setSize(1000, 400);
        const auto headerBounds = back->getBounds();
        if (!viewport->isVisible() || !viewport->getVerticalScrollBar().isVisible()
            || viewport->getY() <= back->getBottom()) return false;
        juce::Slider* bottom = nullptr;
        const bool ampPage = juce::String(page) == "EDIT AMP / DIST";
        if (ampPage) bottom = findSlider(editor, "Ceiling");
        else if (juce::String(page) == "EDIT DELAY") bottom = findSlider(editor, "Feedback High Cut");
        else bottom = findSlider(editor, spx::parameterInfo()[spx::highShelfGain].name);
        if (bottom == nullptr) return false;
        auto* content = viewport->getViewedComponent();
        const auto bounds = content->getLocalArea(bottom, bottom->getLocalBounds());
        if (viewport->getViewArea().contains(bounds)) return false;
        viewport->setViewPosition(0, content->getHeight());
        if (!viewport->getViewArea().contains(bounds) || back->getBounds() != headerBounds
            || back->getParentComponent() != &editor) return false;
        editor.setSize(1000, 824);
        if (ampPage)
        {
            if (!viewport->getVerticalScrollBar().isVisible()) return false;
            viewport->setViewPosition(0, content->getHeight());
            auto* compressor = findSlider(editor, "Comp Level");
            if (!compressor || !viewport->getViewArea().contains(bounds)
                || !viewport->getViewArea().contains(content->getLocalArea(compressor, compressor->getLocalBounds())))
                return false;
            editor.setSize(1000, 924);
            if (!viewport->getViewArea().contains(bounds)) return false;
        }
        if (viewport->getVerticalScrollBar().isVisible() || viewport->getHorizontalScrollBar().isVisible())
            return false;
        back->onClick();
        if (viewport->isVisible()) return false;
    }
    for (int i = 0; i < processor.getParameters().size(); ++i)
        if (processor.getParameters()[i]->getValue() != values[static_cast<std::size_t>(i)]) return false;
    return true;
}

bool testSpxSections(SpxEditor& editor, const char* sectionsPath)
{
    constexpr const char* tabs[] { "MODULATION & PITCH", "REVERB & EARLY REFLECTIONS", "SPX ROUTING & WET EQ" };
    std::array<int, spx::parameterCount> appearances {};
    for (auto* child : editor.getChildren())
        if (dynamic_cast<juce::Viewport*>(child) != nullptr) return false;
    for (int page = 0; page < 3; ++page)
    {
        auto* tab = findButton(editor, tabs[page]);
        if (tab == nullptr) return false;
        tab->onClick();
        if (editor.getPage() != page || !tab->getToggleState()) return false;
        std::vector<juce::Rectangle<int>> bounds;
        for (std::size_t i = 0; i < spx::parameterCount; ++i)
        {
            const auto* label = findLabel(editor, spx::parameterInfo()[i].name);
            if (label == nullptr) return false;
            if (!label->isVisible()) continue;
            ++appearances[i];
            const juce::Component* widget = nullptr;
            for (auto* child : editor.getChildren())
                if (child->getName() == spx::parameterInfo()[i].name && child->isVisible())
                {
                    if (widget != nullptr) return false;
                    widget = child;
                }
            if (widget == nullptr || !editor.getLocalBounds().contains(widget->getBounds())
                || widget->getY() < label->getBottom() || widget->getBottom() > editor.getHeight() - 28)
                return false;
            if (auto* slider = findSlider(editor, spx::parameterInfo()[i].name))
                if (slider->isVisible() && !numericTextFits(*slider)) return false;
            const auto cell = label->getBounds().getUnion(widget->getBounds());
            for (const auto& other : bounds)
                if (other.intersects(cell)) return false;
            bounds.push_back(cell);
        }
        auto* wave = findComboBox(editor, "Modulation Wave");
        if (wave == nullptr || wave->getItemText(0) != "Sine") return false;
        if (sectionsPath != nullptr)
        {
            const auto image = editor.createComponentSnapshot(editor.getLocalBounds());
            const auto path = juce::String::fromUTF8(sectionsPath) + "-" + juce::String(page) + ".png";
            juce::FileOutputStream stream { juce::File(path) };
            juce::PNGImageFormat png;
            if (!stream.openedOk() || !png.writeImageToStream(image, stream)) return false;
        }
    }
    for (const auto count : appearances) if (count != 1) return false;
    editor.setPage(0);
    return true;
}

bool testAmpPage(MagicFootAudioProcessor& processor, MagicFootAudioProcessorEditor& editor, const char* ampPath)
{
    const auto raw = [&](const juce::String& id) { return processor.parameters.getRawParameterValue(id)->load(); };
    const auto setRaw = [&](const juce::String& id, float physical)
    {
        auto* parameter = processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
    };
    std::function<juce::TextButton*(juce::Component&, const juce::String&)> named
        = [&](juce::Component& parent, const juce::String& name) -> juce::TextButton*
    {
        if (auto* button = dynamic_cast<juce::TextButton*>(&parent))
            if (button->getName() == name) return button;
        for (auto* child : parent.getChildren())
            if (auto* button = named(*child, name)) return button;
        return nullptr;
    };
    auto* editAmp = findButton(editor, "EDIT AMP / DIST");
    auto* parallel = named(editor, "Dual-Effect Parallel Routing");
    auto* series = named(editor, "Dual-Effect Series Routing");
    auto* routingHeading = findLabel(editor, "ROUTING MODE / STANDARD");
    auto* ampOn = findToggle(editor, "Amp / Dist On");
    auto* chain = findToggle(editor, "Mod > Dly > Rev");
    auto* feedbackKnob = findSlider(editor, "Delay Feedback");
    if (editAmp == nullptr || !editAmp->isVisible() || parallel == nullptr || series == nullptr
        || routingHeading == nullptr || ampOn == nullptr || chain == nullptr || feedbackKnob == nullptr
        || findLabel(editor, "DIST MULTI / AMP MULTI") == nullptr
        || series->getBottom() > editor.getHeight()) return false;

    setRaw("spxCombinedRouting", 0);
    juce::Slider* reverbMixKnob = nullptr;
    for (auto* child : editor.getChildren())
        if (auto* slider = dynamic_cast<juce::Slider*>(child); slider != nullptr && slider->getName() == "Reverb Mix")
            reverbMixKnob = slider;
    if (reverbMixKnob == nullptr || !reverbMixKnob->isEnabled()) return false;
    parallel->onClick();
    // Dual-effect routing sets the reverb level from Combined Wet Level, so the per-effect knob is dimmed.
    if (reverbMixKnob->isEnabled()) return false;
    if (auto* spxPage = findComponent<SpxEditor>(editor))
    {
        spxPage->refreshParameters();
        auto* pageMix = findSlider(*spxPage, "Reverb Mix");
        auto* combinedLevel = findSlider(*spxPage, "Combined Wet Level");
        if (pageMix == nullptr || pageMix->isEnabled() || combinedLevel == nullptr || !combinedLevel->isEnabled())
            return false;
    }
    else return false;
    if (raw("spxCombinedRouting") != 1 || !parallel->getToggleState() || series->getToggleState()
        || routingHeading->getText() != "ROUTING MODE / DUAL-EFFECT PARALLEL") return false;
    series->onClick();
    if (raw("spxCombinedRouting") != 2 || parallel->getToggleState() || !series->getToggleState()
        || routingHeading->getText() != "ROUTING MODE / DUAL-EFFECT SERIES") return false;
    series->onClick();
    if (raw("spxCombinedRouting") != 0 || series->getToggleState() || !reverbMixKnob->isEnabled()
        || routingHeading->getText() != "ROUTING MODE / STANDARD") return false;
    const auto ampBefore = raw("ampEnabled");
    ampOn->setToggleState(ampBefore < 0.5f, juce::sendNotificationSync);
    setRaw("spxCombinedFeedback", 42);
    chain->setToggleState(true, juce::sendNotificationSync);
    chain->onClick();
    if (raw("ampEnabled") == ampBefore || raw("ampMultiChain") != 1
        || routingHeading->getText() != "ROUTING MODE / AMP MULTI SERIES"
        || feedbackKnob->getName() != "Chain Feedback" || std::abs(feedbackKnob->getValue() - 42) > 0.01)
        return false;
    feedbackKnob->setValue(-23, juce::sendNotificationSync);
    if (std::abs(raw("spxCombinedFeedback") + 23) > 0.01f) return false;
    ampOn->setToggleState(ampBefore > 0.5f, juce::sendNotificationSync);
    chain->setToggleState(false, juce::sendNotificationSync);
    chain->onClick();
    if (feedbackKnob->getName() != "Delay Feedback"
        || routingHeading->getText() != "ROUTING MODE / STANDARD") return false;

    editAmp->onClick();
    auto* page = findComponent<AmpEditor>(editor);
    auto* type = findComboBox(editor, "Amp / Dist Type");
    auto* speaker = findToggle(editor, "Speaker Sim");
    auto* postGain = findSlider(editor, "Post EQ 3 Gain");
    std::vector<AmpEditor::EqCurve*> curves;
    if (page != nullptr)
        for (auto* child : page->getChildren())
            if (auto* curve = dynamic_cast<AmpEditor::EqCurve*>(child)) curves.push_back(curve);
    if (page == nullptr || editor.getWidth() != 1000
        || !page->getParentComponent()->getLocalBounds().contains(page->getBounds()) || editAmp->getParentComponent()->isVisible()
        || type == nullptr || type->getNumItems() != amp::typeCount || speaker == nullptr || postGain == nullptr
        || curves.size() != 2 || findLabel(*page, "3-BAND PRE-EQ  |  PRE-CLIPPING") == nullptr
        || findLabel(*page, "4-BAND PARAMETRIC POST-EQ  |  POST-CLIPPING") == nullptr) return false;

    setRaw("ampCabinet", 3);
    page->refreshParameters();
    speaker->setToggleState(false, juce::sendNotificationSync);
    if (raw("ampCabinet") != 0) return false;
    speaker->setToggleState(true, juce::sendNotificationSync);
    if (raw("ampCabinet") != 3) return false;
    postGain->setValue(6.0, juce::sendNotificationSync);
    if (std::abs(raw("ampPostEq3Gain") - 6) > 0.01f) return false;

    // The display follows the parameters: a +6 dB pre-EQ mid peak shows +6 dB at its centre frequency.
    for (const auto* id : { "ampPreEq1Gain", "ampPreEq3Gain" }) setRaw(id, 0);
    setRaw("ampPreEq2Freq", 800);
    setRaw("ampPreEq2Gain", 6);
    setRaw("ampPreEq2Q", 0.7f);
    if (std::abs(curves[0]->responseDb(800) - 6) > 0.2f || std::abs(curves[0]->responseDb(40)) > 0.5f) return false;

    // Dragging band 2 upward raises its gain and keeps its frequency.
    auto& curve = *curves[0];
    const auto start = curve.handlePosition(1);
    const auto event = [&](juce::Point<float> position, bool dragged)
    {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), position, {}, 0, 0, 0, 0, 0,
                                &curve, &curve, juce::Time::getCurrentTime(), start, juce::Time::getCurrentTime(), 1, dragged);
    };
    curve.mouseDown(event(start, false));
    curve.mouseDrag(event(start.translated(0, -20), true));
    curve.mouseUp(event(start.translated(0, -20), true));
    if (raw("ampPreEq2Gain") <= 7 || std::abs(raw("ampPreEq2Freq") - 800) > 15) return false;
    const auto q = raw("ampPreEq2Q");
    curve.mouseWheelMove(event(curve.handlePosition(1), false), juce::MouseWheelDetails { 0, 0.5f, false, false, false });
    if (raw("ampPreEq2Q") <= q) return false;

    for (auto* child : page->getChildren())
        if (auto* slider = dynamic_cast<juce::Slider*>(child))
            if (slider->isVisible() && !numericTextFits(*slider)) return false;
    if (ampPath != nullptr)
    {
        // Include both MF-5 strips even on small test displays.
        auto fullPage = page->createComponentSnapshot(page->getLocalBounds());
        juce::FileOutputStream fullStream(juce::File(juce::String::fromUTF8(ampPath) + "-full.png"));
        if (!fullStream.openedOk() || !juce::PNGImageFormat().writeImageToStream(fullPage, fullStream)) return false;
        const auto image = editor.createComponentSnapshot(editor.getLocalBounds());
        juce::FileOutputStream stream(juce::File(juce::String::fromUTF8(ampPath)));
        juce::PNGImageFormat png;
        if (!stream.openedOk() || !png.writeImageToStream(image, stream)) return false;
    }
    auto* back = findButton(editor, "< MODULES");
    if (back == nullptr || !back->isVisible()) return false;
    back->onClick();
    return editAmp->getParentComponent()->isVisible() && !page->isVisible();
}

bool testEditor(MagicFootAudioProcessor& processor, const juce::File& presetDirectory,
                const char* snapshotPath, const char* overviewPath, const char* sectionsPath,
                const char* ampPath = nullptr, const char* delayPath = nullptr)
{
    set(processor, spx::modEnabled, 1);
    set(processor, spx::revEnabled, 0);
    set(processor, spx::combinedRouting, 0);
    processor.parameters.getParameter(MagicFootAudioProcessor::ampMultiChainParameterID)
        ->setValueNotifyingHost(0.0f);
    auto editor = std::make_unique<MagicFootAudioProcessorEditor>(processor, presetDirectory);
    auto* edit = findButton(*editor, "EDIT SPX");
    const auto factoryCount = static_cast<int>(spx::factoryPatches().size());
    auto* editDelay = findButton(*editor, "EDIT DELAY");
    auto* delay = findToggle(*editor, "Delay");
    auto* ampStomp = findToggle(*editor, "Amp / Dist");
    auto* mod = findToggle(*editor, "Modulation / Pitch");
    auto* reverb = findToggle(*editor, "Reverb");
    auto* rackBypass = findToggle(*editor, "Rack Bypass");
    auto* load = findButton(*editor, "LOAD PATCHES");
    auto* save = findButton(*editor, "SAVE AS");
    juce::ComboBox* selector = nullptr;
    for (auto* child : editor->getChildren())
        if (auto* combo = dynamic_cast<juce::ComboBox*>(child))
            if (combo->getTooltip().startsWith("Select a full MagicFoot")) selector = combo;
    if (edit == nullptr || !edit->isVisible() || editDelay == nullptr || delay == nullptr
        || ampStomp == nullptr || !ampStomp->isVisible()
        || !delay->isVisible() || mod == nullptr || reverb == nullptr || rackBypass == nullptr || !rackBypass->isVisible()
        || load == nullptr || !load->isVisible() || save == nullptr || !save->isVisible()
        || selector == nullptr || !selector->isVisible() || selector->getNumItems() != 1 + factoryCount
        || !mod->isVisible() || !reverb->isVisible()
        || !mod->getToggleState() || reverb->getToggleState()) { std::cerr << "Initial overview state\n"; return false; }
    const auto* routingHeading = findLabel(*editor, "ROUTING MODE / STANDARD");
    const auto* lastPreview = findLabel(*editor, "DUAL-EFFECT SERIES");
    if (findLabel(*editor, "MODULES") != nullptr
        || findLabel(*editor, "SAVE AS stores all modules. Imported patches load one effect.") != nullptr
        || !save->getTooltip().isEmpty() || editDelay->getX() <= rackBypass->getRight()
        || routingHeading == nullptr || lastPreview == nullptr
        || routingHeading->getX() <= rackBypass->getRight()
        || lastPreview->getBottom() > editor->getHeight())
    { std::cerr << "Overview column layout\n"; return false; }
    if (!testAmpPage(processor, *editor, ampPath)) { std::cerr << "Amp / Dist card or page\n"; return false; }
    const auto bypassBefore = rackBypass->getToggleState();
    rackBypass->setToggleState(!bypassBefore, juce::sendNotificationSync);
    if (processor.parameters.getRawParameterValue(MagicFootAudioProcessor::rackBypassParameterID)->load()
        != (bypassBefore ? 0.0f : 1.0f)) return false;
    rackBypass->setToggleState(bypassBefore, juce::sendNotificationSync);
    auto* rackParameter = processor.parameters.getParameter(MagicFootAudioProcessor::rackBypassParameterID);
    rackParameter->setValueNotifyingHost(bypassBefore ? 0.0f : 1.0f);
    for (int attempt = 0; attempt < 30 && rackBypass->getToggleState() == bypassBefore; ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    if (rackBypass->getToggleState() == bypassBefore) { std::cerr << "Bypass polling\n"; return false; }
    rackParameter->setValueNotifyingHost(bypassBefore ? 1.0f : 0.0f);
    juce::Slider* overviewMix = nullptr;
    for (auto* child : editor->getChildren())
        if (auto* slider = dynamic_cast<juce::Slider*>(child))
            if (slider->getName() == "Delay Mix") overviewMix = slider;
    if (overviewMix == nullptr || !overviewMix->isVisible()) { std::cerr << "Overview knob missing\n"; return false; }
    auto* mix = processor.parameters.getParameter("mix");
    const auto oldMix = mix->getValue();
    overviewMix->setValue(0.7, juce::sendNotificationSync);
    if (std::abs(processor.parameters.getRawParameterValue("mix")->load() - 0.7f) > 0.001f)
    { std::cerr << "Overview knob write\n"; return false; }
    mix->setValueNotifyingHost(0.2f);
    for (int attempt = 0; attempt < 30 && std::abs(overviewMix->getValue() - 0.2) > 0.001; ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    if (std::abs(overviewMix->getValue() - 0.2) > 0.001)
    { std::cerr << "Overview knob polling\n"; return false; }
    mix->setValueNotifyingHost(oldMix);
    selector->setSelectedId(1, juce::sendNotificationSync);
    if (processor.parameters.getRawParameterValue("delayEnabled")->load() != 1
        || processor.parameters.getRawParameterValue("spxModEnabled")->load() != 1
        || processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 1) return false;
    set(processor, spx::revEnabled, 0);
    for (int attempt = 0; attempt < 30 && !selector->getText().endsWith(" *"); ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    if (!selector->getText().endsWith(" *")) return false;
    selector->setSelectedId(1, juce::sendNotificationSync);
    if (processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 1) return false;
    set(processor, spx::revEnabled, 0);
    editDelay->onClick();
    if (delay->getButtonText() != "Delay" || load->isVisible() || save->isVisible() || selector->isVisible()) return false;
    const auto editorSize = editor->getLocalBounds();
    juce::Component* activePatch = nullptr;
    for (auto* child : editor->getChildren())
        if (child->getName() == "Active Patch") activePatch = child;
    if (activePatch == nullptr || !activePatch->isVisible()) { std::cerr << "Active patch readout\n"; return false; }
    auto* rate = findSlider(*editor, "Tap 1 LFO Rate");
    auto* highCut = findSlider(*editor, "Tap 1 High Cut");
    if (rate == nullptr || highCut == nullptr || rate->getTextFromValue(0.16) != "0.16 Hz"
        || highCut->getTextFromValue(5518.9) != "5.52 kHz"
        || std::abs(highCut->getValueFromText("5.52 kHz") - 5520) > 0.1)
        { std::cerr << "Delay value formatting\n"; return false; }
    for (int tap = 1; tap <= 8; ++tap)
        for (const auto* control : { "Time", "Level", "Feedback", "Pan", "LFO Rate", "LFO Depth", "LFO Phase", "Low Cut", "High Cut" })
        {
            auto* slider = findSlider(*editor, "Tap " + juce::String(tap) + " " + control);
            if (slider == nullptr || !numericTextFits(*slider)) return false;
        }
    if (rate->findColour(juce::Slider::textBoxBackgroundColourId) != MagicFootTheme::lime) return false;
    for (auto* toggle : { ampStomp, delay, mod, reverb, rackBypass })
        if (toggle->isVisible())
            { std::cerr << "Footswitch strip in delay editor\n"; return false; }
    if (delayPath != nullptr)
    {
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        juce::FileOutputStream stream { juce::File(juce::String::fromUTF8(delayPath)) };
        juce::PNGImageFormat png;
        if (!stream.openedOk() || !png.writeImageToStream(image, stream)) return false;
    }
    auto* tapShapePage = findButton(*editor, "FILTERS & LFO");
    auto* tapOneLowCut = findSlider(*editor, "Tap 1 Low Cut");
    auto* tapOneWave = findComboBox(*editor, "Tap 1 LFO Waveform");
    auto* tapOneLfoSource = findComboBox(*editor, "Tap 1 LFO Source");
    if (tapShapePage == nullptr || !tapShapePage->isVisible()
        || tapOneLowCut == nullptr || tapOneWave == nullptr || tapOneLfoSource == nullptr)
        return false;
    const auto lowCutID = MagicFootAudioProcessor::getTapParameterID(0, "LowCutHz");
    const auto waveID = MagicFootAudioProcessor::getTapParameterID(0, "LfoWave");
    const auto sourceID = MagicFootAudioProcessor::getTapParameterID(0, "LfoSync");
    auto* lowCutParameter = processor.parameters.getParameter(lowCutID);
    auto* waveParameter = processor.parameters.getParameter(waveID);
    auto* sourceParameter = processor.parameters.getParameter(sourceID);
    const auto previousLowCut = processor.parameters.getRawParameterValue(lowCutID)->load();
    const auto previousWave = processor.parameters.getRawParameterValue(waveID)->load();
    const auto previousSource = processor.parameters.getRawParameterValue(sourceID)->load();
    tapShapePage->onClick();
    if (!tapOneLowCut->isVisible() || !tapOneWave->isVisible() || !tapOneLfoSource->isVisible())
        return false;
    tapOneLowCut->setValue(120.0, juce::sendNotificationSync);
    tapOneWave->setSelectedId(3, juce::sendNotificationSync);
    tapOneLfoSource->setSelectedId(2, juce::sendNotificationSync);
    if (std::abs(processor.parameters.getRawParameterValue(lowCutID)->load() - 120.0f) > 0.1f
        || processor.parameters.getRawParameterValue(waveID)->load() != 2.0f
        || processor.parameters.getRawParameterValue(sourceID)->load() != 1.0f)
        return false;
    lowCutParameter->setValueNotifyingHost(lowCutParameter->convertTo0to1(previousLowCut));
    waveParameter->setValueNotifyingHost(waveParameter->convertTo0to1(previousWave));
    sourceParameter->setValueNotifyingHost(sourceParameter->convertTo0to1(previousSource));
    tapShapePage->onClick();
    auto* tapMainPage = findButton(*editor, "TAPS 1-8");
    if (tapMainPage == nullptr) return false;
    tapMainPage->onClick();
    if (tapOneLowCut->isVisible() || tapOneWave->isVisible() || tapOneLfoSource->isVisible())
        return false;
    auto* back = findButton(*editor, "< MODULES");
    if (back == nullptr || !back->isVisible()) return false;
    back->onClick();
    if (delay->getButtonText() != "Delay") return false;
    reverb->setToggleState(true, juce::dontSendNotification);
    reverb->onClick();
    if (processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 1
        || processor.parameters.getRawParameterValue("spxModEnabled")->load() != 1) { std::cerr << "Reverb toggle\n"; return false; }
    mod->setToggleState(false, juce::dontSendNotification);
    mod->onClick();
    if (processor.parameters.getRawParameterValue("spxModEnabled")->load() != 0
        || processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 1) { std::cerr << "Modulation toggle\n"; return false; }
    set(processor, spx::modEnabled, 1);
    set(processor, spx::revEnabled, 0);
    {
        const auto combined = spxTest::combinedPatch(false);
        const auto data = spxTest::dump(combined);
        juce::TemporaryFile file(".syx");
        if (!file.getFile().replaceWithData(data.data(), data.size())) return false;
        editor->loadPatchFile(file.getFile());
        if (selector->getNumItems() != 2 + factoryCount
            || processor.parameters.getRawParameterValue("spxCombinedRouting")->load() != 1
            || processor.parameters.getRawParameterValue("delayEnabled")->load() != 1
            || processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 1
            || processor.parameters.getRawParameterValue("spxModEnabled")->load() != 0)
            return false;
    }
    set(processor, spx::modEnabled, 1);
    set(processor, spx::revEnabled, 0);
    for (int attempt = 0; attempt < 30 && (!mod->getToggleState() || reverb->getToggleState()); ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    if (!mod->getToggleState() || reverb->getToggleState()) { std::cerr << "Overview timer sync\n"; return false; }
    const auto patch = spxTest::symphonicPatch();
    const auto bytes = spxTest::dump(patch);
    {
        juce::TemporaryFile file(".syx");
        if (!file.getFile().replaceWithData(bytes.data(), bytes.size())) return false;
        editor->loadPatchFile(file.getFile());
        if (!edit->isVisible() || !selector->isVisible()
            || processor.parameters.getRawParameterValue("spxModMix")->load() != 73
            || processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 0
            || selector->getNumItems() != 2 + factoryCount) return false;
        selector->setSelectedId(1, juce::sendNotificationSync);
        if (processor.parameters.getRawParameterValue("spxRevEnabled")->load() != 1) return false;
    }
    edit->onClick();
    if (mod->isVisible() || reverb->isVisible() || delay->isVisible() || ampStomp->isVisible() || rackBypass->isVisible()
        || load->isVisible() || save->isVisible() || selector->isVisible())
        { std::cerr << "Overview visibility in SPX editor\n"; return false; }
    for (auto* name : { "AMP / DIST", "DELAY", "MODULATION / PITCH", "REVERB" })
        if (auto* strip = findButton(*editor, name); strip != nullptr && strip->isVisible())
            { std::cerr << "Footswitch strip in SPX editor\n"; return false; }
    auto* spxEditor = findComponent<SpxEditor>(*editor);
    if (spxEditor == nullptr || spxEditor->getWidth() <= 900 || spxEditor->getHeight() <= 500
        || editor->getWidth() != editorSize.getWidth() || editor->getHeight() > editorSize.getHeight()
        || !testSpxSections(*spxEditor, sectionsPath)) return false;
    const auto modBeforeNavigation = processor.parameters.getRawParameterValue("spxModEnabled")->load();
    std::vector<float> beforeNavigation;
    for (auto* parameter : processor.getParameters()) beforeNavigation.push_back(parameter->getValue());
    spxEditor->setPage(1);
    if (!spxEditor->isVisible() || spxEditor->getPage() != 1
        || findToggle(*editor, "SPX / Reverb Enabled") == nullptr) return false;
    auto* reverbHeader = findToggle(*editor, "SPX / Reverb Enabled");
    const auto reverbBefore = processor.parameters.getRawParameterValue("spxRevEnabled")->load();
    const auto delayBefore = processor.parameters.getRawParameterValue("delayEnabled")->load();
    reverbHeader->setToggleState(reverbBefore < 0.5f, juce::sendNotificationSync);
    if (processor.parameters.getRawParameterValue("spxRevEnabled")->load() == reverbBefore
        || processor.parameters.getRawParameterValue("delayEnabled")->load() != delayBefore
        || processor.parameters.getRawParameterValue("spxModEnabled")->load() != modBeforeNavigation) return false;
    reverbHeader->setToggleState(reverbBefore > 0.5f, juce::sendNotificationSync);
    spxEditor->setPage(0);
    if (!spxEditor->isVisible() || spxEditor->getPage() != 0
        || findToggle(*editor, "SPX / Mod Enabled") == nullptr
        || processor.parameters.getRawParameterValue("spxModEnabled")->load() != modBeforeNavigation) return false;
    for (int i = 0; i < processor.getParameters().size(); ++i)
        if (processor.getParameters()[i]->getValue() != beforeNavigation[static_cast<std::size_t>(i)]) return false;
    const auto imported = [&]
    {
        return processor.parameters.getRawParameterValue("spxModMix")->load() == 73
            && std::abs(processor.parameters.getRawParameterValue("spxModRate")->load() - 40) < 0.0001f;
    };
    {
        juce::TemporaryFile file(".syx");
        if (!file.getFile().replaceWithData(bytes.data(), bytes.size())) return false;
        editor->loadPatchFile(file.getFile());
        if (!imported()) return false;
    }
    set(processor, spx::modMix, 0);
    {
        juce::MidiMessageSequence track;
        std::size_t position = 0;
        while (position < bytes.size())
        {
            const auto end = std::find(bytes.begin() + static_cast<std::ptrdiff_t>(position), bytes.end(), 0xf7);
            const auto length = static_cast<std::size_t>(end - bytes.begin()) - position + 1;
            track.addEvent(juce::MidiMessage(bytes.data() + position, static_cast<int>(length), 0.0));
            position += length;
        }
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote(480);
        midi.addTrack(track);
        juce::MemoryOutputStream stream;
        if (!midi.writeTo(stream)) return false;
        juce::TemporaryFile file(".mid");
        if (!file.getFile().replaceWithData(stream.getData(), stream.getDataSize())) return false;
        editor->loadPatchFile(file.getFile());
        if (!imported()) return false;
    }
    set(processor, spx::modMix, 0);
    {
        std::vector<std::uint8_t> bank(Ub99Bank::fileSize);
        const std::string signature = "UB99 V1.00";
        std::copy(signature.begin(), signature.end(), bank.begin());
        std::copy(signature.begin(), signature.end(), bank.begin() + 64);
        std::copy(patch.data.begin(), patch.data.end(), bank.begin() + Ub99Bank::headerSize);
        juce::TemporaryFile file(".ub9");
        if (!file.getFile().replaceWithData(bank.data(), bank.size())) return false;
        editor->loadPatchFile(file.getFile());
        if (!imported()) return false;
    }
    if (snapshotPath != nullptr)
    {
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        juce::FileOutputStream stream(juce::File(juce::String::fromUTF8(snapshotPath)));
        juce::PNGImageFormat png;
        if (!stream.openedOk() || !png.writeImageToStream(image, stream)) return false;
    }
    if (back == nullptr || !back->isVisible()) return false;
    set(processor, spx::modEnabled, 0);
    set(processor, spx::revEnabled, 1);
    back->onClick();
    if (editDelay->getX() <= rackBypass->getRight() || !edit->isVisible() || !mod->isVisible() || !reverb->isVisible()
        || delay->getButtonText() != "Delay" || mod->getToggleState() || !reverb->getToggleState()) { std::cerr << "Restored overview state\n"; return false; }
    auto* midiButton = findButton(*editor, "MIDI LEARN");
    auto* panel = findComponent<MidiPanel>(*editor);
    if (!midiButton || !panel || !midiButton->isVisible()) return false;
    midiButton->onClick();
    auto* learn = findButton(*panel,"LEARN");
    auto* done = findButton(*panel,"DONE");
    if (!learn || !done || !panel->isVisible()) return false;
    learn->onClick();
    if (!processor.midiMap.learning()) return false;
    if (overviewPath != nullptr)
    {
        juce::FileOutputStream stream(juce::File(juce::String::fromUTF8(overviewPath) + "-midi.png"));
        if (!stream.openedOk() || !juce::PNGImageFormat().writeImageToStream(
            editor->createComponentSnapshot(editor->getLocalBounds()),stream)) return false;
    }
    done->onClick();
    if (processor.midiMap.learning() || panel->isVisible()) return false;
    if (overviewPath != nullptr)
    {
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        juce::FileOutputStream stream(juce::File(juce::String::fromUTF8(overviewPath)));
        juce::PNGImageFormat png;
        if (!stream.openedOk() || !png.writeImageToStream(image, stream)) return false;
    }
    return true;
}

bool testPresetBrowserPersistence(const juce::File& presetDirectory)
{
    const auto importBank = [](MagicFootAudioProcessorEditor& editor, const std::string& prefix)
    {
        std::vector<std::uint8_t> bank(Ub99Bank::fileSize);
        const std::string signature = "UB99 V1.00";
        std::copy(signature.begin(), signature.end(), bank.begin());
        std::copy(signature.begin(), signature.end(), bank.begin() + 64);
        for (int i = 0; i < 2; ++i)
        {
            auto patch = spxTest::symphonicPatch();
            const auto name = prefix + std::to_string(i + 1);
            std::copy(name.begin(), name.end(), patch.data.begin() + 16);
            spxTest::raw(patch, 0x28, static_cast<unsigned>(60 + i * 10));
            std::copy(patch.data.begin(), patch.data.end(),
                      bank.begin() + static_cast<std::ptrdiff_t>(Ub99Bank::headerSize + i * Ub99Bank::patchSize));
        }
        juce::TemporaryFile file(".ub9");
        if (!file.getFile().replaceWithData(bank.data(), bank.size())) return false;
        editor.loadPatchFile(file.getFile());
        auto* selector = findComboBox(editor, "Preset");
        if (selector == nullptr) return false;
        const auto second = selector->indexOfItemId(selector->getSelectedId()) + 1;
        selector->setSelectedItemIndex(second, juce::sendNotificationSync);
        return selector->getText() == juce::String(prefix + "2");
    };
    const auto values = [](MagicFootAudioProcessor& processor)
    {
        std::vector<float> result;
        for (auto* parameter : processor.getParameters()) result.push_back(parameter->getValue());
        return result;
    };
    MagicFootAudioProcessor first, second, restoredFirst, restoredSecond;
    auto firstEditor = std::make_unique<MagicFootAudioProcessorEditor>(first, presetDirectory);
    auto secondEditor = std::make_unique<MagicFootAudioProcessorEditor>(second, presetDirectory);
    if (!importBank(*firstEditor, "Channel A") || !importBank(*secondEditor, "Channel B"))
    {
        std::cerr << "Persistence: importing two banks\n";
        return false;
    }
    const auto itemCount = findComboBox(*firstEditor, "Preset")->getNumItems();
    set(first, spx::modMix, 23);
    set(second, spx::modMix, 41);
    const auto firstValues = values(first), secondValues = values(second);
    firstEditor.reset();
    secondEditor.reset();
    juce::MemoryBlock firstState, secondState;
    first.getStateInformation(firstState);
    second.getStateInformation(secondState);
    const auto check = [&](MagicFootAudioProcessorEditor& editor, const juce::String& name)
    {
        const auto* selector = findComboBox(editor, "Preset");
        return selector != nullptr && selector->getNumItems() == itemCount
            && selector->getText() == name + " *";
    };
    firstEditor = std::make_unique<MagicFootAudioProcessorEditor>(first, presetDirectory);
    secondEditor = std::make_unique<MagicFootAudioProcessorEditor>(second, presetDirectory);
    if (!check(*firstEditor, "Channel A2") || !check(*secondEditor, "Channel B2")
        || values(first) != firstValues || values(second) != secondValues)
    {
        std::cerr << "Persistence: editor reopen: "
                  << findComboBox(*firstEditor, "Preset")->getText() << " / "
                  << findComboBox(*secondEditor, "Preset")->getText() << '\n';
        return false;
    }
    firstEditor.reset();
    secondEditor.reset();

    restoredFirst.setStateInformation(firstState.getData(), static_cast<int>(firstState.getSize()));
    restoredSecond.setStateInformation(secondState.getData(), static_cast<int>(secondState.getSize()));
    firstEditor = std::make_unique<MagicFootAudioProcessorEditor>(restoredFirst, presetDirectory);
    secondEditor = std::make_unique<MagicFootAudioProcessorEditor>(restoredSecond, presetDirectory);
    if (!check(*firstEditor, "Channel A2") || !check(*secondEditor, "Channel B2")
        || values(restoredFirst) != firstValues || values(restoredSecond) != secondValues)
    {
        std::cerr << "Persistence: session restore: "
                  << findComboBox(*firstEditor, "Preset")->getText() << " / "
                  << findComboBox(*secondEditor, "Preset")->getText() << '\n';
        return false;
    }
    auto* selector = findComboBox(*firstEditor, "Preset");
    for (int i = 0; i < selector->getNumItems(); ++i)
        if (selector->getItemText(i) == "Channel A1")
        {
            selector->setSelectedItemIndex(i, juce::sendNotificationSync);
            break;
        }
    if (selector->getText() != "Channel A1"
        || restoredFirst.parameters.getRawParameterValue("spxModMix")->load() != 60
        || values(restoredSecond) != secondValues)
    {
        std::cerr << "Persistence: selecting retained bank patch\n";
        return false;
    }

    // Restoring while the editor is open refreshes the browser without reapplying a patch.
    restoredFirst.setStateInformation(firstState.getData(), static_cast<int>(firstState.getSize()));
    for (int attempt = 0; attempt < 30 && !check(*firstEditor, "Channel A2"); ++attempt)
    {
        juce::Thread::sleep(10);
        juce::Timer::callPendingTimersSynchronously();
    }
    if (!check(*firstEditor, "Channel A2") || values(restoredFirst) != firstValues)
    {
        std::cerr << "Persistence: session restore with editor open\n";
        return false;
    }
    auto legacy = restoredFirst.parameters.copyState();
    juce::MemoryBlock legacyState;
    juce::AudioProcessor::copyXmlToBinary(*legacy.createXml(), legacyState);
    restoredFirst.setStateInformation(legacyState.getData(), static_cast<int>(legacyState.getSize()));
    firstEditor.reset();
    firstEditor = std::make_unique<MagicFootAudioProcessorEditor>(restoredFirst, presetDirectory);
    selector = findComboBox(*firstEditor, "Preset");
    if (selector == nullptr || selector->getText().isNotEmpty()
        || selector->getNumItems() != itemCount - 2 || values(restoredFirst) != firstValues)
    {
        std::cerr << "Persistence: legacy state reset\n";
        return false;
    }
    const juce::StringArray names { "Full rig", selector->getItemText(selector->getNumItems() - 1) };
    for (const auto& name : names)
    {
        for (int i = 0; i < selector->getNumItems(); ++i)
            if (selector->getItemText(i) == name)
            {
                selector->setSelectedItemIndex(i, juce::sendNotificationSync);
                break;
            }
        if (selector->getText() != name) return false;
        const auto selectedValues = values(restoredFirst);
        firstEditor.reset();
        firstEditor = std::make_unique<MagicFootAudioProcessorEditor>(restoredFirst, presetDirectory);
        selector = findComboBox(*firstEditor, "Preset");
        if (selector == nullptr || selector->getText() != name || values(restoredFirst) != selectedValues)
        {
            std::cerr << "Persistence: saved/factory preset reopen\n";
            return false;
        }
    }
    return true;
}

bool testSaveDialog(MagicFootAudioProcessor& processor, const juce::File& presetDirectory)
{
    auto editor = std::make_unique<MagicFootAudioProcessorEditor>(processor, presetDirectory);
    auto* button = findButton(*editor, "SAVE AS");
    if (button == nullptr) return false;
    button->onClick();
    auto* dialog = dynamic_cast<juce::AlertWindow*>(juce::ModalComponentManager::getInstance()->getModalComponent(0));
    if (dialog == nullptr || dialog->getTextEditor("name") == nullptr) return false;
    dialog->getTextEditor("name")->setText("Dialog rig");
    dialog->exitModalState(1);
    juce::Timer::callAfterDelay(100, [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
    juce::MessageManager::getInstance()->runDispatchLoop();
    const auto saved = presetDirectory.getChildFile("Dialog rig.mfpreset");
    if (!saved.existsAsFile()) return false;
    return saved.deleteFile();
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    MagicFootAudioProcessor processor;
    PresetTestDirectory presetDirectory;
    const auto directory = presetDirectory.temporary.getFile();
    if (directory.createDirectory().failed()) return 1;
    if (!testDefaultMidiControls()) { std::cerr << "Default MIDI controls failed\n"; return 1; }
    if (!testStateAndLegacy(processor)) { std::cerr << "SPX state/legacy restore failed\n"; return 1; }
    if (!testRouting(processor)) { std::cerr << "SPX processor routing failed\n"; return 1; }
    if (!testMultiTailReporting()) { std::cerr << "MULTI tail reporting failed\n"; return 1; }
    if (!testPolledAutomation()) { std::cerr << "Polled automation failed\n"; return 1; }
    if (!testEditorAutomation(directory)) { std::cerr << "Editor automation refresh failed\n"; return 1; }
    if (!testDefaultDelayWetLevel()) { std::cerr << "Default delay wet level failed\n"; return 1; }
    if (!testFactoryPatchLevels()) { std::cerr << "Factory patch levels failed\n"; return 1; }
    if (!testSongFactoryPresets(directory)) { std::cerr << "Song factory preset selection/restore failed\n"; return 1; }
    if (!testRackBypass()) { std::cerr << "Rack bypass failed\n"; return 1; }
    if (!testPatchAndText(processor)) { std::cerr << "SPX patch/text integration failed\n"; return 1; }
    if (!testCombinedPatch()) { std::cerr << "Combined patch routing failed\n"; return 1; }
    if (!testCombinedAutomationAndBenchmark()) { std::cerr << "Combined automation failed\n"; return 1; }
    if (!testUserPresets(processor, directory)) { std::cerr << "User preset tests failed\n"; return 1; }
    if (!testUb99ImportTracking(directory)) { std::cerr << "UB99 import tracking/legacy rate failed\n"; return 1; }
    if (!testCombinedImportTracking(directory)) { std::cerr << "Combined import metadata failed\n"; return 1; }
    if (!testAmpAndSymphonicImportTracking(directory)) { std::cerr << "Amp / Symphonic import metadata failed\n"; return 1; }
    if (!testDistMultiSeriesChain()) { std::cerr << "DIST MULTI series chain failed\n"; return 1; }
    if (!testCompressorAndLegacyDefaults(directory)) { std::cerr << "MULTI compressor / legacy defaults failed\n"; return 1; }
    if (!testEditor(processor, directory, argc > 1 ? argv[1] : nullptr, argc > 2 ? argv[2] : nullptr,
                    argc > 3 ? argv[3] : nullptr, argc > 4 ? argv[4] : nullptr,
                    argc > 5 ? argv[5] : nullptr)) { std::cerr << "SPX editor navigation failed\n"; return 1; }
    if (!testEditingScroll(processor, directory)) { std::cerr << "Editing scrollbar / clipped controls failed\n"; return 1; }
    if (!testPresetBrowserPersistence(directory)) { std::cerr << "Preset browser persistence failed\n"; return 1; }
    if (!testSaveDialog(processor, directory)) { std::cerr << "Preset save dialog failed\n"; return 1; }
    std::cout << "SPX processor state, legacy restore, patch import, routing and editor tests passed\n";
}
