#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "UserPresets.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
#include <thread>

namespace
{
thread_local bool trackAllocations = false;
thread_local int allocationCount = 0, deallocationCount = 0;
}

void* operator new(std::size_t size)
{
    if (trackAllocations) ++allocationCount;
    if (auto* pointer = std::malloc(size == 0 ? 1 : size)) return pointer;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* pointer) noexcept
{
    if (trackAllocations && pointer != nullptr) ++deallocationCount;
    std::free(pointer);
}
void operator delete[](void* pointer) noexcept { ::operator delete(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { ::operator delete(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { ::operator delete(pointer); }

namespace
{
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

const std::string identity = R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000})";

void set(MagicFootAudioProcessor& p, amp::Parameter index, float value)
{
    auto* parameter = p.parameters.getParameter(amp::parameterInfo()[index].id);
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}

void testDriveAndRouting()
{
    amp::Engine engine;
    auto values = amp::defaultValues();
    values[amp::enabled] = 1;
    values[amp::namEnabled] = 1;
    values[amp::cabinet] = 0;
    require(engine.capture().load({ {}, {}, identity }).empty(), "Identity NAM load failed");
    for (const auto gain : { 0.0f, 5.0f, 10.0f })
    {
        values[amp::gain] = gain;
        engine.prepare(48000, values);
        float left[64], right[64];
        std::fill_n(left, 64, 0.02f);
        std::fill_n(right, 64, 0.06f);
        float* channels[] { left, right };
        engine.process(channels, 2, 2, 64, values);
        const auto expected = 0.04f * std::pow(10.0f, (gain - 5) * 4.8f / 20);
        require(std::abs(left[63] - expected) < 1e-5f && left[63] == right[63],
                "NAM drive range/unity/mono fold mismatch");
    }
    auto calibrated = identity;
    calibrated.insert(calibrated.size() - 1, R"(,"metadata":{"input_level_dbu":18.0})");
    require(engine.capture().load({ {}, {}, calibrated }).empty(), "Calibrated load failed");
    values[amp::gain] = 5;
    values[amp::namInputCalDbu] = 18;
    values[amp::master] = 2.5f;
    engine.prepare(48000, values);
    float mono[64];
    std::fill_n(mono, 64, 0.04f);
    float* channels[] { mono };
    engine.process(channels, 1, 1, 64, values);
    require(std::abs(mono[63] - 0.01f) < 1e-6f, "Input metadata/master mapping mismatch");
    values[amp::enabled] = 0;
    engine.prepare(48000, values);
    std::fill_n(mono, 64, 0.04f);
    engine.process(channels, 1, 1, 64, values);
    require(mono[63] == 0.04f, "Disabled NAM must bypass");
}

void testRatesAndBlockSizes()
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        amp::NamCapture capture;
        require(capture.load({ {}, {}, identity }).empty(), "Rate fixture load failed");
        capture.prepare(rate);
        const auto render = [&](int blockSize)
        {
            std::vector<float> output(12000);
            capture.prepare(rate);
            for (int start = 0; start < static_cast<int>(output.size()); start += blockSize)
            {
                capture.beginBlock();
                for (int i = start; i < std::min(start + blockSize, static_cast<int>(output.size())); ++i)
                    output[static_cast<std::size_t>(i)] = capture.process(
                        0.1f * std::sin(static_cast<float>(2 * 3.141592653589793 * 1000 * i / rate)), 0, 12);
                capture.endBlock();
            }
            return output;
        };
        const auto small = render(1), large = render(127);
        double energy = 0;
        for (std::size_t i = 2000; i < small.size(); ++i)
        {
            require(std::isfinite(small[i]) && small[i] == large[i], "Rate converter block dependence/non-finite");
            energy += small[i] * small[i];
        }
        require(std::abs(std::sqrt(energy / 10000) - 0.07071) < 0.001, "Rate converter gain mismatch");
        // Round-trip sinc delay: 32 host samples + 32 model samples.
        const auto delay = rate == 48000 ? 0.0 : 32.0 + 32.0 * rate / 48000;
        double squaredError = 0;
        for (std::size_t i = 2000; i < small.size(); ++i)
        {
            const auto expected = 0.1 * std::sin(2 * 3.141592653589793 * 1000 * (i - delay) / rate);
            squaredError += std::pow(small[i] - expected, 2);
        }
        require(std::sqrt(squaredError / 10000) < 0.0001, "Rate converter timing/parity mismatch");
    }
}

void testNamPage(MagicFootAudioProcessor& p)
{
    AmpEditor page(p.parameters, &p.getCompressorGainReductionMeter(), &p);
    page.setSize(952, 740);
    set(p, amp::namEnabled, 0);
    page.refreshParameters();
    juce::Component* button = nullptr;
    juce::Label* filename = nullptr;
    juce::ComboBox* type = nullptr;
    for (auto* child : page.getChildren())
    {
        if (child->getName() == "Load NAM Capture") button = child;
        if (child->getName() == "NAM Capture Filename") filename = dynamic_cast<juce::Label*>(child);
        if (child->getName() == "Amp / Dist Type") type = dynamic_cast<juce::ComboBox*>(child);
    }
    require(button != nullptr && filename != nullptr && type != nullptr, "NAM controls missing");
    const auto previousType = p.parameters.getRawParameterValue("ampType")->load();
    type->setSelectedItemIndex(amp::namType, juce::sendNotificationSync);
    page.refreshParameters();
    require(p.parameters.getRawParameterValue("namCaptureEnabled")->load() == 1
            && p.parameters.getRawParameterValue("ampType")->load() == previousType,
            "NAM selection must preserve legacy Amp Type");
    require(button->isVisible() && filename->isVisible()
            && button->getY() >= type->getBottom() && filename->getY() == button->getY(),
            "NAM controls must be below type selector");
    type->setSelectedItemIndex(6, juce::sendNotificationSync);
    page.refreshParameters();
    require(!button->isVisible() && !filename->isVisible(), "NAM controls visible for builtin amp");
    const auto* hostType = dynamic_cast<juce::AudioParameterChoice*>(p.parameters.getParameter("ampType"));
    require(hostType != nullptr && hostType->choices.size() == 20, "Existing host Amp Type choices changed");
    for (int index = 0; index < 20; ++index)
        require(std::abs(hostType->convertTo0to1(static_cast<float>(index)) - index / 19.0f) < 1e-6f,
                "Existing Amp Type automation curve changed");
}

void testStateAndPresets(const juce::File& folder)
{
    const auto file = folder.getChildFile("capture.nam");
    require(file.replaceWithText(juce::String(identity)), "Fixture write failed");
    MagicFootAudioProcessor p;
    set(p, amp::namEnabled, 1);
    set(p, amp::enabled, 1);
    require(p.loadNamFile(file).wasOk(), "File load failed");
    require(p.parameters.getRawParameterValue("ampCabinet")->load() == 0, "Load must disable speaker");
    set(p, amp::cabinet, 3);
    juce::MemoryBlock host;
    p.getStateInformation(host);
    UserPresets presets(p, folder);
    juce::File preset;
    require(presets.save("NAM roundtrip", preset).wasOk(), "Preset save failed");
    require(file.deleteFile(), "Fixture removal failed");
    p.setStateInformation(host.getData(), static_cast<int>(host.getSize()));
    p.prepareToPlay(44100, 64);
    require(p.getNamStatus().startsWith("READY"), "Embedded host restore failed");
    require(p.parameters.getRawParameterValue("ampCabinet")->load() == 3, "Speaker override lost on host restore");
    require(presets.load(preset).wasOk(), "Embedded preset load failed");
    p.prepareToPlay(96000, 128);
    require(p.getNamStatus().startsWith("READY"), "Embedded preset restore failed");
    require(p.parameters.getRawParameterValue("ampCabinet")->load() == 3, "Speaker override lost on preset restore");
    auto state = p.getNamState();
    require(state.getProperty("relativePath").toString().isNotEmpty(), "Relative path not persisted");
    state.setProperty("json", "", nullptr);
    p.restoreNamState(state);
    p.prepareToPlay(48000, 64);
    require(p.getNamStatus().startsWith("NAM ERROR"), "Missing capture not reported");
    auto* last = dynamic_cast<juce::RangedAudioParameter*>(p.getParameters().getLast());
    require(last != nullptr && last->getParameterID() == "namInputCalDbu", "Calibration must be last");

    // Legacy normalized Amp Type values must remain unchanged.
    auto old = juce::XmlDocument::parse(preset);
    old->setAttribute("version", 2);
    old->removeChildElement(old->getChildByName(MagicFootAudioProcessor::namStateType), true);
    for (auto* entry = old->getFirstChildElement(); entry != nullptr;)
    {
        auto* next = entry->getNextElement();
        if (entry->getStringAttribute("id") == "ampType") entry->setAttribute("value", 1.0);
        if (entry->getStringAttribute("id") == "namInputCalDbu"
            || entry->getStringAttribute("id") == "namCaptureEnabled")
            old->removeChildElement(entry, true);
        entry = next;
    }
    const auto legacy = folder.getChildFile("legacy.mfpreset");
    require(legacy.replaceWithText(old->toString()) && presets.load(legacy).wasOk(), "Legacy NAM migration failed");
    require(p.parameters.getRawParameterValue("ampType")->load() == 19, "Legacy bypass became NAM");
    require(p.parameters.getRawParameterValue("namInputCalDbu")->load() == 12, "Legacy calibration mismatch");

    testNamPage(p);

    require(file.replaceWithText(juce::String(identity)), "Relative fixture write failed");
    amp::NamCapture relative;
    require(relative.load({ folder.getChildFile("missing.nam").getFullPathName().toStdString(),
                            file.getFullPathName().toStdString(), {} }).empty(), "Relative path fallback failed");
    require(file.deleteFile(), "Relative fixture removal failed");
}

void testImmediateOfflineRestore()
{
    const auto configure = [](MagicFootAudioProcessor& p)
    {
        set(p, amp::enabled, 1);
        set(p, amp::namEnabled, 1);
        set(p, amp::cabinet, 0);
        p.parameters.getParameter("delayEnabled")->setValueNotifyingHost(0);
    };
    MagicFootAudioProcessor source;
    configure(source);
    auto capture = source.getNamState();
    const juce::String largeMetadata = juce::String::repeatedString("x", 1024 * 1024);
    capture.setProperty("json", juce::String(R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[2.0],"sample_rate":48000,"padding":")")
                                   + largeMetadata + "\"}", nullptr);
    source.restoreNamState(capture);
    source.prepareToPlay(48000, 64);
    require(source.getNamStatus().startsWith("READY"), "Offline fixture failed to load");
    juce::MemoryBlock state;
    source.getStateInformation(state);

    for (const auto initiallyEnabled : { false, true })
    {
        MagicFootAudioProcessor restored;
        if (initiallyEnabled)
            configure(restored);
        else
        {
            restored.parameters.getParameter("delayEnabled")->setValueNotifyingHost(0);
            restored.parameters.getParameter("rackBypass")->setValueNotifyingHost(1);
        }
        restored.prepareToPlay(48000, 64);
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        restored.setNonRealtime(true);
        juce::AudioBuffer<float> buffer(2, 64);
        buffer.clear();
        buffer.setSample(0, 0, 0.1f);
        buffer.setSample(1, 0, 0.1f);
        juce::MidiBuffer midi;
        restored.processBlock(buffer, midi);
        require(restored.getNamStatus().startsWith("READY"), "Offline restore did not finish");
        require(std::abs(buffer.getSample(0, 0) - 0.2f) < 1e-5f
                && std::abs(buffer.getSample(1, 0) - 0.2f) < 1e-5f,
                "First offline sample did not use restored NAM");
    }
}

void testModelFamiliesAndSwapping()
{
    amp::NamCapture capture;
    for (const auto* filename : { "lstm.nam", "wavenet.nam", "wavenet_a1_standard.nam" })
    {
        const auto file = juce::File(NAM_FIXTURE_DIRECTORY).getChildFile(filename);
        require(capture.load({ file.getFullPathName().toStdString(), {}, {} }).empty(), "NAM architecture load failed");
        for (const auto rate : { 44100.0, 48000.0, 96000.0 })
            for (const auto amplitude : { 0.0f, 0.05f })
            {
                capture.prepare(rate);
                const auto start = std::chrono::steady_clock::now();
                allocationCount = deallocationCount = 0;
                trackAllocations = true;
                for (int block = 0; block < 150; ++block)
                {
                    capture.beginBlock();
                    for (int i = 0; i < 32; ++i)
                        require(std::isfinite(capture.process(amplitude * std::sin((block * 32 + i) * 0.1f), 0, 12)),
                                "Neural output non-finite");
                    capture.endBlock();
                }
                trackAllocations = false;
                require(allocationCount == 0 && deallocationCount == 0, "NAM C++ allocation/destruction on audio thread");
                const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                std::cout << filename << " " << rate << "Hz/32, " << (amplitude == 0 ? "silence" : "signal")
                          << ": realtime factor " << elapsed / (4800 / rate) << '\n';
            }
    }
    require(capture.load({ {}, {}, identity }).empty(), "Swap identity load failed");
    std::thread audio([&]
    {
        for (int block = 0; block < 4000; ++block)
        {
            capture.beginBlock();
            for (int i = 0; i < 32; ++i) capture.process(0.01f, 0, 12);
            capture.endBlock();
        }

    });
    for (int i = 0; i < 50; ++i)
    {
        capture.restore({ {}, {}, identity });
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    audio.join();
    require(!capture.load({ {}, {}, "{}" }).empty(), "Malformed model not rejected");
    capture.beginBlock();
    require(capture.process(1, 0, 12) == 0, "Missing NAM must mute, not use stale model");
    capture.endBlock();
}

void testProcessorAutomationAndChain()
{
    MagicFootAudioProcessor p;
    auto state = p.getNamState();
    state.setProperty("json", juce::String(identity), nullptr);
    p.restoreNamState(state);
    set(p, amp::namEnabled, 1);
    set(p, amp::enabled, 1);
    set(p, amp::cabinet, 0);
    p.parameters.getParameter("delayEnabled")->setValueNotifyingHost(0);
    AmpEditor page(p.parameters, &p.getCompressorGainReductionMeter(), &p);
    page.refreshParameters();
    juce::AudioBuffer<float> buffer(2, 32);
    juce::MidiBuffer midi;
    for (const auto rate : { 44100.0, 48000.0, 96000.0 })
    {
        p.prepareToPlay(rate, 32);
        allocationCount = deallocationCount = 0;
        trackAllocations = true;
        for (int block = 0; block < 256; ++block)
        {
            set(p, amp::gain, static_cast<float>(block % 11));
            set(p, amp::namInputCalDbu, static_cast<float>(block % 25));
            for (int i = 0; i < 32; ++i)
            {
                buffer.setSample(0, i, block < 128 ? 0.01f : 0);
                buffer.setSample(1, i, block < 128 ? 0.01f : 0);
            }
            p.processBlock(buffer, midi);
        }
        trackAllocations = false;
        require(allocationCount == 0 && deallocationCount == 0, "Processor/editor automation C++ allocation");
        for (int i = 0; i < 32; ++i)
            require(std::isfinite(buffer.getSample(0, i)), "Processor automation output non-finite");
    }
    amp::Engine engine;
    require(engine.capture().load({ {}, {}, identity }).empty(), "Chain fixture load failed");
    auto values = amp::defaultValues();
    values[amp::namEnabled] = 1;
    values[amp::enabled] = 1;
    values[amp::cabinet] = 0;
    const auto render = [&](const amp::Values& settings)
    {
        engine.prepare(48000, settings);
        float data[32];
        float* channels[] { data };
        double energy = 0;
        for (int block = 0; block < 128; ++block)
        {
            for (int i = 0; i < 32; ++i)
                data[i] = 0.05f * std::sin(static_cast<float>(2 * 3.141592653589793 * 800 * (block * 32 + i) / 48000));
            engine.process(channels, 1, 1, 32, settings);
            if (block > 63) for (const auto sample : data) energy += sample * sample;
        }
        return energy;
    };
    const auto flat = render(values);
    values[amp::preEq2Gain] = 6;
    require(std::abs(render(values) / flat - std::pow(10.0, 6.0 / 10)) < 0.05, "NAM pre-EQ not routed");
    values[amp::postEq2Freq] = 800;
    values[amp::postEq2Gain] = -6;
    require(std::abs(render(values) / flat - 1) < 0.01, "NAM post-EQ not routed");
    values[amp::inputTrim] = 1;
    require(std::abs(render(values) / flat - 10) < 0.1, "NAM Input Trim not routed");
    values[amp::inputTrim] = 0;
    values[amp::cabinet] = 3;
    require(std::abs(render(values) / flat - 1) > 0.1, "NAM manual speaker override not routed");
    values[amp::cabinet] = 0;
    values[amp::gateThreshold] = 10;
    values[amp::gateHold] = 0.2f;
    values[amp::gateDecay] = 6;
    require(render(values) < flat * 0.01, "NAM gate not routed");
}

void testMidiTrafficAllocations()
{
    MagicFootAudioProcessor processor;
    processor.prepareToPlay(48000, 64);
    juce::AudioBuffer<float> audio(2, 64);
    juce::MidiBuffer midi;
    for (int i = 0; i < 1024; ++i)
        midi.addEvent(juce::MidiMessage::controllerEvent(1, i % 2 == 0 ? 11 : 81, i % 128), i % 64);
    allocationCount = deallocationCount = 0;
    trackAllocations = true;
    for (int i = 0; i < 100; ++i)
        processor.processBlock(audio, midi);
    trackAllocations = false;
    require(allocationCount == 0 && deallocationCount == 0,
            "MIDI traffic caused a C++ allocation or deallocation on the audio thread");
}

void testMainEditorAutomation(const juce::File& folder)
{
    MagicFootAudioProcessor processor;
    processor.prepareToPlay(48000, 32);
    juce::AudioBuffer<float> buffer(2, 32);
    juce::MidiBuffer midi;
    std::vector<juce::AudioProcessorParameter*> parameters;
    for (auto* parameter : processor.getParameters())
        parameters.push_back(parameter);
    const auto exercise = [&]
    {
        int allocations = 0, deallocations = 0;
        std::thread audio([&]
        {
            allocationCount = deallocationCount = 0;
            trackAllocations = true;
            for (int block = 0; block < 8; ++block)
            {
                for (auto* parameter : parameters)
                    parameter->setValueNotifyingHost(block % 2 == 0 ? 0.2f : 0.8f);
                buffer.clear();
                processor.processBlock(buffer, midi);
            }
            trackAllocations = false;
            allocations = allocationCount;
            deallocations = deallocationCount;
        });
        audio.join();
        require(allocations == 0 && deallocations == 0, "Main editor automation C++ allocation");
    };
    exercise();
    {
        MagicFootAudioProcessorEditor editor(processor, folder);
        exercise();
    }
    exercise();
    auto* tapTime = processor.parameters.getParameter("tap1TimeMs");
    std::atomic<bool> stop { false }, finite { true };
    std::thread audio([&]
    {
        int block = 0;
        while (!stop.load(std::memory_order_relaxed))
        {
            tapTime->setValueNotifyingHost(block++ % 2 == 0 ? 0.2f : 0.8f);
            buffer.clear();
            processor.processBlock(buffer, midi);
            if (!std::isfinite(buffer.getSample(0, 0))) finite.store(false, std::memory_order_relaxed);
        }
    });
    for (int i = 0; i < 3; ++i)
    {
        MagicFootAudioProcessorEditor editor(processor, folder);
    }
    stop.store(true, std::memory_order_relaxed);
    audio.join();
    require(finite.load(std::memory_order_relaxed), "Editor lifecycle automation output non-finite");
    processor.releaseResources();
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getNonexistentChildFile("MagicFootNamTests", "", false);
    try
    {
        require(folder.createDirectory().wasOk(), "Test directory failed");
        testDriveAndRouting();
        testRatesAndBlockSizes();
        testStateAndPresets(folder);
        testImmediateOfflineRestore();
        testModelFamiliesAndSwapping();
        testProcessorAutomationAndChain();
        testMidiTrafficAllocations();
        testMainEditorAutomation(folder);
        require(folder.deleteRecursively(), "Test cleanup failed");
        std::cout << "NAM tests passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        folder.deleteRecursively();
        return 1;
    }
}
