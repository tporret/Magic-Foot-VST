#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

#include <cmath>
#include <iostream>

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 128;
constexpr int tapSpacing = 6000;

bool near(float actual, float expected)
{
    return std::abs(actual - expected) < 0.0001f;
}

bool checkRouting(juce::AudioPluginInstance& plugin, int inputs, int outputs,
                  bool bypass = false, bool moduleOff = false)
{
    const auto mono = juce::AudioChannelSet::mono();
    const auto stereo = juce::AudioChannelSet::stereo();
    auto layout = plugin.getBusesLayout();
    layout.getChannelSet(true, 0) = inputs == 1 ? mono : stereo;
    layout.getChannelSet(false, 0) = outputs == 1 ? mono : stereo;

    if (!plugin.setBusesLayout(layout) || plugin.getBusesLayout() != layout)
    {
        std::cerr << "Could not negotiate " << inputs << " -> " << outputs << '\n';
        return false;
    }

    plugin.prepareToPlay(sampleRate, blockSize);
    auto* feedback = [&]() -> juce::AudioProcessorParameter*
    {
        for (auto* parameter : plugin.getParameters())
            if (parameter->getName(64) == "Feedback")
                return parameter;
        return nullptr;
    }();
    if (feedback == nullptr)
    {
        std::cerr << "Missing master feedback parameter\n";
        plugin.releaseResources();
        return false;
    }
    feedback->setValueNotifyingHost(0.0f);

    juce::AudioBuffer<float> buffer(outputs, blockSize);
    juce::MidiBuffer midi;
    const auto dryOnly = bypass || moduleOff;
    const auto renderLength = moduleOff ? tapSpacing + blockSize
                                      : bypass ? blockSize : 8 * tapSpacing + blockSize;
    float tapLeft = 0.0f, tapRight = 0.0f;
    for (int start = 0; start < renderLength; start += blockSize)
    {
        buffer.clear();
        if (start == 0)
            buffer.setSample(inputs - 1, 0, 1.0f); // Right-only on a stereo input.
        if (bypass)
            plugin.processBlockBypassed(buffer, midi);
        else
            plugin.processBlock(buffer, midi);

        for (int i = 0; i < blockSize; ++i)
        {
            const auto frame = start + i;
            auto actualLeft = buffer.getSample(0, i);
            auto actualRight = outputs == 2 ? buffer.getSample(1, i) : 0.0f;
            float left = 0.0f, right = 0.0f, folded = 0.0f;
            const auto tap = (frame + tapSpacing / 2) / tapSpacing;
            const auto offset = frame - tap * tapSpacing;
            if (frame == 0)
            {
                // Host bypass is untouched. A disabled delay still feeds the rack limiter.
                const auto dry = bypass ? 1.0f : moduleOff ? juce::Decibels::decibelsToGain(-1.0f) : 0.65f;
                left = inputs == 1 ? dry : 0.0f;
                right = dry;
                folded = (left + right) * 0.5f;
            }
            else if (!dryOnly && tap >= 1 && tap <= 8 && std::abs(offset) <= 1)
            {
                // VST3 parameter conversion can shift a tap by a fraction of a sample.
                tapLeft += actualLeft;
                tapRight += actualRight;
                if (offset < 1)
                    continue;

                actualLeft = tapLeft;
                actualRight = tapRight;
                tapLeft = tapRight = 0.0f;
                // Default pans are +/-0.65 under the unity-centre balance law.
                constexpr float nearSide = 1.0f;
                constexpr float farSide = 0.35f;
                const auto oddTap = tap % 2 == 1;
                const auto wet = 0.35f * 0.45f * (inputs == 1 ? 1.0f : 0.5f);
                left = outputs == 1 ? wet : wet * (oddTap ? nearSide : farSide);
                right = wet * (oddTap ? farSide : nearSide);
                folded = wet * (nearSide + farSide) * 0.5f;
            }

            if (!near(actualLeft, left)
                || (outputs == 2 && (!near(actualRight, right)
                                     || !near((actualLeft + actualRight) * 0.5f, folded))))
            {
                std::cerr << inputs << " -> " << outputs << (bypass ? " bypass" : "")
                          << " mismatch at frame " << frame << ": got "
                          << actualLeft << ", " << actualRight << "; expected "
                          << left << ", " << (outputs == 2 ? right : 0.0f) << '\n';
                plugin.releaseResources();
                return false;
            }
        }
    }
    plugin.releaseResources();
    return true;
}

bool checkModuleSwitch(juce::AudioPluginInstance& plugin)
{
    for (auto* enabled : plugin.getParameters())
    {
        if (enabled->getName(64) != "8-Tap Delay Enabled")
            continue;

        enabled->setValueNotifyingHost(0.0f);
        juce::MemoryBlock state;
        plugin.getStateInformation(state);
        enabled->setValueNotifyingHost(1.0f);
        plugin.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        if (!near(enabled->getValue(), 0.0f) || !checkRouting(plugin, 1, 2, false, true))
            return false;

        enabled->setValueNotifyingHost(1.0f);
        return checkRouting(plugin, 1, 2);
    }

    return false;
}

bool checkModulation(juce::AudioPluginInstance& plugin)
{
    const auto find = [&](const char* name) -> juce::AudioProcessorParameter*
    {
        for (auto* parameter : plugin.getParameters())
            if (parameter->getName(64) == name)
                return parameter;
        return nullptr;
    };
    auto* rate = find("Tap 1 LFO Rate");
    auto* depth = find("Tap 1 LFO Depth");
    auto* phase = find("Tap 1 LFO Phase");
    auto* hardwareRange = find("Tap LFO Hardware Range");
    if (rate == nullptr || depth == nullptr || phase == nullptr || hardwareRange == nullptr
        || !near(hardwareRange->getValue(), 1.0f))
        return false;

    hardwareRange->setValueNotifyingHost(0.0f); // legacy 0.05-10 Hz rate automation
    rate->setValueNotifyingHost(0.0f);  // 0.05 Hz
    depth->setValueNotifyingHost(1.0f); // 20 ms
    phase->setValueNotifyingHost(0.25f); // 90 degrees
    juce::MemoryBlock state;
    plugin.getStateInformation(state);
    rate->setValueNotifyingHost(1.0f);
    depth->setValueNotifyingHost(0.0f);
    phase->setValueNotifyingHost(0.0f);
    hardwareRange->setValueNotifyingHost(1.0f);
    plugin.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    if (!near(rate->getValue(), 0.0f) || !near(depth->getValue(), 1.0f)
        || !near(phase->getValue(), 0.25f) || !near(hardwareRange->getValue(), 0.0f))
        return false;

    plugin.prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    float shiftedEcho = 0.0f;
    bool ok = true;
    for (int start = 0; start < 7100; start += blockSize)
    {
        buffer.clear();
        if (start == 0)
            buffer.setSample(0, 0, 1.0f);
        plugin.processBlock(buffer, midi);

        for (int i = 0; i < blockSize; ++i)
        {
            const auto frame = start + i;
            const auto left = buffer.getSample(0, i);
            // 125 ms + almost 20 ms at the slow rate and quarter-cycle phase.
            if (frame >= 6958 && frame <= 6960)
                shiftedEcho += left;
            else if (frame > 0 && !near(left, 0.0f))
                ok = false;
        }
    }
    plugin.releaseResources();
    // Default mix 0.35 x tap level 0.45 on the near (unity) side.
    return ok && std::abs(shiftedEcho - 0.1575f) < 0.001f;
}

bool checkSpxModules(juce::AudioPluginInstance& plugin)
{
    const auto find = [&](const char* name) -> juce::AudioProcessorParameter*
    {
        for (auto* parameter : plugin.getParameters())
            if (parameter->getName(64) == name) return parameter;
        return nullptr;
    };
    auto* delay = find("8-Tap Delay Enabled");
    auto* enabled = find("Modulation Enabled");
    auto* mode = find("Modulation Mode");
    auto* depth = find("Modulation Depth");
    auto* mix = find("Modulation Mix");
    auto* reverb = find("Reverb Enabled");
    auto* time = find("Reverb Time");
    if (delay == nullptr || enabled == nullptr || mode == nullptr || depth == nullptr
        || mix == nullptr || reverb == nullptr || time == nullptr) return false;
    delay->setValueNotifyingHost(0);
    enabled->setValueNotifyingHost(1);
    mode->setValueNotifyingHost(0.4f); // Tremolo: index 2 of 6.
    depth->setValueNotifyingHost(0);
    mix->setValueNotifyingHost(1);
    time->setValueNotifyingHost(1);
    juce::MemoryBlock state;
    plugin.getStateInformation(state);
    enabled->setValueNotifyingHost(0);
    time->setValueNotifyingHost(0);
    plugin.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    if (!near(enabled->getValue(), 1) || !near(time->getValue(), 1)) return false;
    plugin.prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    double energy = 0;
    for (int block = 0; block < 16; ++block)
    {
        buffer.clear();
        if (block == 0) buffer.setSample(0, 0, 0.5f);
        plugin.processBlock(buffer, midi);
        for (int i = 0; i < blockSize; ++i)
        {
            const auto left = buffer.getSample(0, i), right = buffer.getSample(1, i);
            if (!std::isfinite(left) || !near(left, right)) return false;
            energy += static_cast<double>(left) * left;
        }
    }
    plugin.releaseResources();
    if (energy < 0.01) return false;
    reverb->setValueNotifyingHost(1);
    plugin.prepareToPlay(sampleRate, blockSize);
    double tailEnergy = 0;
    for (int block = 0; block < 128; ++block)
    {
        buffer.clear();
        if (block == 0) buffer.setSample(0, 0, 0.5f);
        plugin.processBlock(buffer, midi);
        if (block > 30)
            for (int i = 0; i < blockSize; ++i)
            {
                const auto left = buffer.getSample(0, i);
                if (!std::isfinite(left)) return false;
                tailEnergy += static_cast<double>(left) * left;
            }
    }
    plugin.releaseResources();
    return tailEnergy > 1.0e-10;
}

bool checkOfflineMultiTail(juce::AudioPluginInstance& plugin)
{
    const auto set = [&](const juce::String& name, float normalized)
    {
        for (auto* parameter : plugin.getParameters())
            if (parameter->getName(64) == name)
            {
                parameter->setValueNotifyingHost(normalized);
                return true;
            }
        std::cerr << "Missing parameter: " << name << '\n';
        return false;
    };
    if (!set("Feedback", 0) || !set("Mix", 1) || !set("Amp Multi Series Chain", 1)
        || !set("Delay / Reverb Routing", 0) || !set("Combined Feedback", 1)
        || !set("Combined Feedback Time", 0.1f) || !set("Modulation Enabled", 0)
        || !set("Reverb Enabled", 0))
        return false;
    for (int tap = 2; tap <= 8; ++tap)
        if (!set("Tap " + juce::String(tap) + " Enabled", 0)) return false;

    plugin.setNonRealtime(true);
    plugin.prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    buffer.clear();
    plugin.processBlock(buffer, midi);
    const auto tail = plugin.getTailLengthSeconds();
    double lateEnergy = 0;
    for (int start = 0; start < static_cast<int>(3 * sampleRate); start += blockSize)
    {
        buffer.clear();
        if (start == 0) buffer.setSample(0, 0, 1.0f);
        plugin.processBlock(buffer, midi);
        if (start >= 2 * sampleRate)
            for (int i = 0; i < blockSize; ++i)
                lateEnergy += std::abs(buffer.getSample(0, i));
    }
    plugin.releaseResources();
    return tail > 68 && lateEnergy > 0.01;
}

bool checkBooleanStateRestore(juce::AudioPluginInstance& plugin)
{
    for (auto* parameter : plugin.getParameters())
    {
        if (parameter->getName(64) != "8-Tap Delay Enabled") continue;
        for (const auto original : { 0.0f, 1.0f })
        {
            parameter->setValue(original);
            juce::MemoryBlock state;
            plugin.getStateInformation(state);
            parameter->setValue(original > 0.5f ? 0.74f : 0.3f);
            plugin.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            if (!near(parameter->getValue(), original)) return false;
        }
        return true;
    }
    return false;
}

bool checkMidiControl(juce::AudioPluginInstance& plugin)
{
    if (!plugin.acceptsMidi()) { std::cerr << "Hosted plugin has no MIDI input\n"; return false; }
    juce::AudioProcessorParameter* mix = nullptr;
    for (auto* parameter : plugin.getParameters())
        if (parameter->getName(64) == "Mix") { mix = parameter; break; }
    if (mix == nullptr) { std::cerr << "Hosted Mix parameter missing\n"; return false; }
    mix->setValueNotifyingHost(0.0f);
    plugin.prepareToPlay(sampleRate, blockSize);
    juce::AudioBuffer<float> buffer(2, blockSize);
    buffer.clear();
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 11, 127), 0);
    plugin.processBlock(buffer, midi);
    juce::Timer::callAfterDelay(150, [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
    juce::MessageManager::getInstance()->runDispatchLoop();
    plugin.releaseResources();
    if (mix->getValue() < 0.99f) std::cerr << "Hosted Mix value: " << mix->getValue() << '\n';
    return mix->getValue() >= 0.99f;
}
}

int main(int argc, char* argv[])
{
    if (argc != 2)
    {
        std::cerr << "Usage: Vst3RoutingTests <MagicFoot.vst3 bundle>\n";
        return 1;
    }

    juce::ScopedJuceInitialiser_GUI juce;
    juce::VST3PluginFormatHeadless format;
    juce::OwnedArray<juce::PluginDescription> types;
    format.findAllTypesForFile(types, argv[1]);
    if (types.size() != 1)
    {
        std::cerr << "Expected one VST3 effect in " << argv[1] << '\n';
        return 1;
    }

    juce::String error;
    auto plugin = format.createInstanceFromDescription(*types[0], sampleRate, blockSize, error);
    if (plugin == nullptr)
    {
        std::cerr << "VST3 load failed: " << error << '\n';
        return 1;
    }

    if (!checkRouting(*plugin, 1, 2) || !checkRouting(*plugin, 2, 2)
        || !checkRouting(*plugin, 1, 1) || !checkRouting(*plugin, 1, 2, true))
        return 1;

    if (!checkModuleSwitch(*plugin))
    {
        std::cerr << "Hosted delay module switch or state restore failed\n";
        return 1;
    }

    if (!checkModulation(*plugin))
    {
        std::cerr << "Hosted tap modulation or state restore failed\n";
        return 1;
    }

    if (!checkSpxModules(*plugin))
    {
        std::cerr << "Hosted SPX modulation/reverb or state restore failed\n";
        return 1;
    }

    auto offlinePlugin = format.createInstanceFromDescription(*types[0], sampleRate, blockSize, error);
    if (offlinePlugin == nullptr || !checkOfflineMultiTail(*offlinePlugin))
    {
        std::cerr << "Hosted offline MULTI tail failed: " << error << '\n';
        return 1;
    }
    if (!checkBooleanStateRestore(*offlinePlugin))
    {
        std::cerr << "Hosted boolean state restoration failed\n";
        return 1;
    }
    if (!checkMidiControl(*plugin))
    {
        std::cerr << "Hosted MIDI CC routing failed\n";
        return 1;
    }

    std::cout << "Hosted VST3 routing, module switch, mono fold-down, tap and SPX modules passed\n";
    return 0;
}
