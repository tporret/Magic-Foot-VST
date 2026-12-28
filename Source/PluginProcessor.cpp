#include "PluginProcessor.h"

#include "PluginEditor.h"
#include "SpxPresets.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
class SnappedBoolParameter final : public juce::AudioParameterBool
{
public:
    using juce::AudioParameterBool::AudioParameterBool;

    float getValue() const override { return get() ? 1.0f : 0.0f; }
};

struct EditTrackingSuppressor
{
    explicit EditTrackingSuppressor(std::atomic<int>& counter) : depth(counter) { ++depth; }
    ~EditTrackingSuppressor() { --depth; }
    std::atomic<int>& depth;
};

struct CombinedCalibration
{
    static float delayLevel(float mix, float balance) { return mix * balance; }
    static float reverbLevel(float mix, float balance) { return mix * (1.0f - balance); }
};
}

MagicFootAudioProcessor::MagicFootAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      parameters(*this, nullptr, "Parameters", createParameterLayout())
{
    for (std::size_t i = 0; i < spxParameters.size(); ++i)
        spxParameters[i] = parameters.getRawParameterValue(spx::parameterInfo()[i].id);
    for (std::size_t i = 0; i < ampParameters.size(); ++i)
        ampParameters[i] = parameters.getRawParameterValue(amp::parameterInfo()[i].id);
    for (std::size_t i = 0; i < compParameters.size(); ++i)
        compParameters[i] = parameters.getRawParameterValue(comp::parameterInfo()[i].id);
    modModeParameterIndex = parameters.getParameter(spx::parameterInfo()[spx::modMode].id)->getParameterIndex();
    trimDb = parameters.getRawParameterValue(trimID);
    routingParameter = parameters.getRawParameterValue(routingParameterID);
    lowCutParameter = parameters.getRawParameterValue(lowCutParameterID);
    highCutParameter = parameters.getRawParameterValue(highCutParameterID);
    ampMultiChainParameter = parameters.getRawParameterValue(ampMultiChainParameterID);
    highRatioParameter = parameters.getRawParameterValue(highRatioParameterID);

    midiMap.initialise(parameters);

    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto index = static_cast<std::size_t>(tap);
        tapEnabledParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "Enabled"));
        tapTimeParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "TimeMs"));
        tapLevelParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "Level"));
        tapPanParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "Pan"));
        tapFeedbackParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "Feedback"));
        tapLfoRateParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "LfoRateHz"));
        tapLfoDepthParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "LfoDepthMs"));
        tapLfoPhaseParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "LfoPhaseDeg"));
        tapLfoExtendedRateParameters[index] = parameters.getRawParameterValue(
            getTapParameterID(tap, "LfoExtendedRateHz"));
        tapLowCutParameters[index] = parameters.getRawParameterValue(getTapParameterID(tap, "LowCutHz"));
        tapHighCutParameters[index] = parameters.getRawParameterValue(getTapParameterID(tap, "HighCutHz"));
        tapLfoWaveParameters[index] = parameters.getRawParameterValue(getTapParameterID(tap, "LfoWave"));
        tapLfoSyncParameters[index] = parameters.getRawParameterValue(getTapParameterID(tap, "LfoSync"));
    }
    lfoExtendedRangeParameter = parameters.getRawParameterValue(lfoExtendedRangeParameterID);
    trackedParameterCount = getParameters().size();
    parameterModified = std::make_unique<std::atomic<bool>[]>(static_cast<std::size_t>(trackedParameterCount));
    for (auto* parameter : getParameters())
        parameter->addListener(this);
    startTimerHz(30);
}

MagicFootAudioProcessor::~MagicFootAudioProcessor()
{
    stopTimer();
    for (auto* parameter : getParameters())
        parameter->removeListener(this);
}

void MagicFootAudioProcessor::parameterValueChanged(int parameterIndex, float)
{
    // May run on the audio thread during automation: atomics only.
    if (suppressEditTracking.load(std::memory_order_acquire) == 0
        && parameterIndex >= 0 && parameterIndex < trackedParameterCount)
    {
        parameterModified[static_cast<std::size_t>(parameterIndex)].store(true, std::memory_order_release);
        if (parameterIndex == modModeParameterIndex)
            modModeChangedByUser.store(true, std::memory_order_release);
    }
}

int MagicFootAudioProcessor::namDelay() const noexcept
{
    // Keep compensation stable through amp, rack and host bypass.
    return ampParameters[amp::namEnabled]->load() > 0.5f ? ampEngine.capture().latencySamples() : 0;
}

void MagicFootAudioProcessor::refreshLatency()
{
    const auto delaySamples = namDelay() + (studioSelected() ? mastering::Ceiling::latency : 0);
    if (getLatencySamples() != delaySamples) setLatencySamples(delaySamples);
}

void MagicFootAudioProcessor::timerCallback()
{
    refreshLatency();
    midiMap.flush();
    if (!modModeChangedByUser.exchange(false, std::memory_order_acq_rel))
        return;
    // Manual mode switch: Stereo Phasing defaults to 0 % feedback (SPX), Flange to 50 %,
    // unless the user has already edited the feedback.
    auto* feedback = parameters.getParameter(spx::parameterInfo()[spx::modFeedback].id);
    if (parameterModified[static_cast<std::size_t>(feedback->getParameterIndex())].load(std::memory_order_acquire))
        return;
    const auto mode = juce::roundToInt(spxParameters[spx::modMode]->load());
    if (mode != 1 && mode != 5)
        return;
    const EditTrackingSuppressor suppress(suppressEditTracking);
    setImportedParameter(feedback->paramID, mode == 1 ? 0.0f : spx::parameterInfo()[spx::modFeedback].initial);
}

void MagicFootAudioProcessor::collectMidiControls(const juce::MidiBuffer& midiMessages) noexcept
{
    for (const auto metadata : midiMessages)
    {
        if (metadata.numBytes != 3 || (metadata.data[0] & 0xf0) != 0xb0
            || metadata.data[1] > 127 || metadata.data[2] > 127)
            continue;
        midiMap.receive(metadata.data[1], (metadata.data[0]&15)+1, metadata.data[2]);
    }
}

juce::String MagicFootAudioProcessor::getImportedParameterID(int tapIndex, Ub99Bank::Field field)
{
    using Field = Ub99Bank::Field;
    const auto spxID = [](spx::Parameter parameter) { return juce::String(spx::parameterInfo()[parameter].id); };
    const auto ampID = [](std::size_t parameter) { return juce::String(amp::parameterInfo()[parameter].id); };
    const auto compID = [](comp::Parameter parameter) { return juce::String(comp::parameterInfo()[parameter].id); };
    if (Ub99Bank::isBandField(field))
    {
        const auto pre = field <= Field::preEqQ;
        const auto bands = pre ? amp::preEqBands.size() : amp::postEqBands.size();
        if (tapIndex < 0 || tapIndex >= static_cast<int>(bands)) return {};
        const auto first = pre ? amp::preEqBands[static_cast<std::size_t>(tapIndex)]
                               : amp::postEqBands[static_cast<std::size_t>(tapIndex)];
        const auto part = static_cast<int>(field) - static_cast<int>(pre ? Field::preEqFreq : Field::postEqFreq);
        return ampID(first + static_cast<std::size_t>(part));
    }
    if (tapIndex >= 0)
    {
        if (tapIndex >= static_cast<int>(tapCount)) return {};
        switch (field)
        {
            case Field::speed: return getTapParameterID(tapIndex, "LfoExtendedRateHz");
            case Field::depth: return getTapParameterID(tapIndex, "LfoDepthMs");
            case Field::phase: return getTapParameterID(tapIndex, "LfoPhaseDeg");
            case Field::lowCut: return getTapParameterID(tapIndex, "LowCutHz");
            case Field::highCut: return getTapParameterID(tapIndex, "HighCutHz");
            case Field::wave: return getTapParameterID(tapIndex, "LfoWave");
            case Field::sync: return getTapParameterID(tapIndex, "LfoSync");
            default: return {};
        }
    }
    switch (field)
    {
        case Field::delayLeft: return getTapParameterID(0, "TimeMs");
        case Field::delayRight: return getTapParameterID(1, "TimeMs");
        case Field::feedbackTime: return spxID(spx::combinedFeedbackTime);
        case Field::feedback: return spxID(spx::combinedFeedback);
        case Field::highPass: return lowCutParameterID;
        case Field::lowPass: return highCutParameterID;
        case Field::balance: return spxID(spx::combinedBalance);
        case Field::mix: return spxID(spx::combinedMix);
        case Field::reverbTime: return spxID(spx::revTime);
        case Field::preDelay: return spxID(spx::revPreDelay);
        case Field::highRatio: return spxID(spx::revHighRatio);
        case Field::diffusion: return spxID(spx::revDiffusion);
        case Field::density: return spxID(spx::revDensity);
        case Field::symFreq: return spxID(spx::modRate);
        case Field::symDepth: return spxID(spx::modDepth);
        case Field::symDelay: return spxID(spx::modDelay);
        case Field::symWave: return spxID(spx::modWave);
        case Field::symMix: return spxID(spx::modMix);
        case Field::symBalance: return spxID(spx::parallelBalance);
        case Field::revSymMix: return spxID(spx::parallelMix);
        case Field::revHighPass: return spxID(spx::revHighPass);
        case Field::revLowPass: return spxID(spx::revLowPass);
        case Field::ampType: return ampID(amp::type);
        case Field::ampGain: return ampID(amp::gain);
        case Field::ampMaster: return ampID(amp::master);
        case Field::ampTone: return ampID(amp::tone);
        case Field::ampPresence: return ampID(amp::presence);
        case Field::cabType: return ampID(amp::cabinet);
        case Field::gateThreshold: return ampID(amp::gateThreshold);
        case Field::gateAttack: return ampID(amp::gateAttack);
        case Field::gateHold: return ampID(amp::gateHold);
        case Field::gateDecay: return ampID(amp::gateDecay);
        case Field::preEqLevel: return ampID(amp::preEqLevel);
        case Field::modWave: return spxID(spx::modWave);
        case Field::modSpeed: return spxID(spx::modRate);
        case Field::modDepth: return spxID(spx::modDepth);
        case Field::modLevel: return spxID(spx::modMix);
        case Field::modDelay: return spxID(spx::modDelay);
        case Field::delayLevel: return "mix";
        case Field::reverbLevel: return spxID(spx::revMix);
        case Field::modFeedback: return spxID(spx::modFeedback);
        case Field::delayHighRatio: return highRatioParameterID;
        case Field::compThreshold: return compID(comp::threshold);
        case Field::compRatio: return compID(comp::ratio);
        case Field::compAttack: return compID(comp::attack);
        case Field::compRelease: return compID(comp::release);
        case Field::compKnee: return compID(comp::knee);
        case Field::compLevel: return compID(comp::level);
        default: return {};
    }
}

void MagicFootAudioProcessor::setImportedParameter(const juce::String& parameterID, float value)
{
    auto* parameter = parameters.getParameter(parameterID);
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    parameter->endChangeGesture();
}

void MagicFootAudioProcessor::recordImport([[maybe_unused]] const juce::String& patchName, int algorithm,
                                           const Ub99Bank::RawFields& fields,
                                           const MultiTapDelay::Parameters* taps,
                                           juce::StringArray* provisionalFields)
{
    importedFields.clear();
    modModeChangedByUser.store(false, std::memory_order_release);
    for (int i = 0; i < trackedParameterCount; ++i)
        parameterModified[static_cast<std::size_t>(i)].store(false, std::memory_order_release);
    for (const auto& field : fields)
    {
        const auto parameterID = getImportedParameterID(field.tap, field.field);
        auto* parameter = parameters.getParameter(parameterID);
        if (parameter == nullptr)
            continue;
        importedFields.push_back({ Ub99Bank::fieldKey(field.tap, field.field), parameterID, field.tap,
                                   field.field, algorithm, field.raw, parameter->getParameterIndex() });
        Ub99Bank::ScaledValue scaled;
        Ub99Bank::scale(algorithm, field.field, field.raw, scaled);
        if (scaled.provenance != Ub99Bank::Provenance::provisionalApprox)
            continue;
        DBG("UB99 " << patchName << ' ' << importedFields.back().key << " raw " << field.raw.raw
                    << " -> " << scaled.value << ' ' << Ub99Bank::provenanceName(scaled.provenance));
        const auto active = taps == nullptr || field.tap < 0
            || taps->taps[static_cast<std::size_t>(field.tap)].enabled;
        if (provisionalFields != nullptr && active)
            provisionalFields->addIfNotAlreadyThere(Ub99Bank::fieldName(field.field));
    }
}

juce::ValueTree MagicFootAudioProcessor::getImportState() const
{
    juce::ValueTree state(importStateType);
    for (const auto& field : importedFields)
    {
        juce::ValueTree entry("Field");
        entry.setProperty("key", field.key, nullptr);
        entry.setProperty("parameterID", field.parameterID, nullptr);
        entry.setProperty("algorithm", field.algorithm, nullptr);
        entry.setProperty("tap", field.tap, nullptr);
        entry.setProperty("field", Ub99Bank::fieldName(field.field), nullptr);
        entry.setProperty("rawUB9Value", field.raw.raw, nullptr);
        entry.setProperty("rawMin", field.raw.minimum, nullptr);
        entry.setProperty("rawMax", field.raw.maximum, nullptr);
        entry.setProperty("rawAux", field.raw.auxiliary, nullptr);
        Ub99Bank::ScaledValue scaled;
        Ub99Bank::scale(field.algorithm, field.field, field.raw, scaled);
        entry.setProperty("provenance", Ub99Bank::provenanceName(scaled.provenance), nullptr);
        entry.setProperty("isUserModified", isImportedFieldUserModified(field.key), nullptr);
        entry.setProperty("physicalValue", parameters.getRawParameterValue(field.parameterID)->load(), nullptr);
        state.appendChild(entry, nullptr);
    }
    return state.getNumChildren() > 0 ? state : juce::ValueTree();
}

void MagicFootAudioProcessor::restoreImportState(const juce::ValueTree& importState)
{
    const EditTrackingSuppressor suppress(suppressEditTracking);
    importedFields.clear();
    modModeChangedByUser.store(false, std::memory_order_release);
    for (int i = 0; i < trackedParameterCount; ++i)
        parameterModified[static_cast<std::size_t>(i)].store(false, std::memory_order_release);
    if (!importState.hasType(importStateType))
        return;

    for (const auto& entry : importState)
    {
        Ub99Bank::Field field;
        if (!Ub99Bank::fieldFromName(entry.getProperty("field").toString().toStdString(), field))
            continue;
        // Entries written before namespaced keys only carry the tap in the parameter ID ("tapN...").
        auto tap = entry.hasProperty("tap") ? static_cast<int>(entry.getProperty("tap"))
                 : entry.getProperty("parameterID").toString().fromFirstOccurrenceOf("tap", false, false)
                       .getIntValue() - 1;
        if (static_cast<int>(field) >= static_cast<int>(Ub99Bank::Field::delayLeft) && !Ub99Bank::isBandField(field))
            tap = -1;
        const auto parameterID = getImportedParameterID(tap, field);
        auto* parameter = parameters.getParameter(parameterID);
        const int algorithm = entry.getProperty("algorithm");
        const Ub99Bank::RawValue raw { entry.getProperty("rawUB9Value"), entry.getProperty("rawMin"),
                                       entry.getProperty("rawMax"), entry.getProperty("rawAux", 0) };
        Ub99Bank::ScaledValue scaled;
        if (parameter == nullptr || (tap < 0 && field <= Ub99Bank::Field::sync)
            || !Ub99Bank::scale(algorithm, field, raw, scaled))
            continue;

        const juce::String key(Ub99Bank::fieldKey(tap, field));
        if (std::any_of(importedFields.begin(), importedFields.end(),
                        [&key](const ImportedField& existing) { return existing.key == key; }))
            continue;
        importedFields.push_back({ key, parameterID, tap, field, algorithm, raw, parameter->getParameterIndex() });
        const bool modified = entry.getProperty("isUserModified");
        // Edited fields keep their saved physical value; untouched ones follow the current calibration.
        if (!modified)
            setImportedParameter(parameterID, scaled.value);
        parameterModified[static_cast<std::size_t>(parameter->getParameterIndex())]
            .store(modified, std::memory_order_release);
    }
}

bool MagicFootAudioProcessor::isImportedFieldUserModified(const juce::String& key) const
{
    for (const auto& field : importedFields)
        if (field.key == key)
            return field.parameterIndex >= 0 && field.parameterIndex < trackedParameterCount
                && parameterModified[static_cast<std::size_t>(field.parameterIndex)].load(std::memory_order_acquire);
    return false;
}

void MagicFootAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused(samplesPerBlock);
    midiMap.prepare();
    pendingOfflineStateSnap.store(false, std::memory_order_relaxed);
    auto values = getSpxParameters();
    auto delayValues = getCurrentParameters();
    if (values[spx::combinedRouting] > 0.5f || ampMultiChainParameter->load() > 0.5f)
    {
        delayValues.feedback = values[spx::combinedFeedback] * 0.01f;
        for (auto& tap : delayValues.taps)
            tap.feedbackTimeMilliseconds = values[spx::combinedFeedbackTime];
    }
    delay.prepare(sampleRate, delayValues);
    ampEngine.prepare(sampleRate, getAmpParameters());
    dryAlignment.prepare(sampleRate, mastering::Ceiling::latency);
    studioLimiter.prepare(sampleRate);
    useStudio = studioSelected();
    limiterMeterGain.store(1);
    gateMeterGain.store(1);
    inputCheck.prepare(sampleRate);
    refreshLatency();
    spxEffects.prepare(sampleRate, values);
    auto reverb = values;
    reverb[spx::modEnabled] = 0;
    reverb[spx::routing] = 0;
    if (values[spx::combinedRouting] > 0.5f || ampMultiChainParameter->load() < 0.5f)
    {
        reverb[spx::revMix] = 100;
    }
    combinedReverb.prepare(sampleRate, reverb);
    auto modulation = values;
    modulation[spx::revEnabled] = 0;
    modulation[spx::routing] = 0;
    combinedModulation.prepare(sampleRate, modulation);
    combinedDelayLevel.reset(sampleRate, 0.02);
    combinedReverbLevel.reset(sampleRate, 0.02);
    outputGain.reset(sampleRate, 0.02);
    outputGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(trimDb->load() + midiMap.read(MidiLearn::output)));
    peakGain = 1;
    releaseStep = static_cast<float>(1.0 - std::exp(-1.0 / (0.1 * sampleRate)));
    rackActive.reset(sampleRate, 0.02);
    rackActive.setCurrentAndTargetValue(midiMap.read(MidiLearn::bypass) > 0.5f ? 0.0f : 1.0f);
    const auto mix = values[spx::combinedMix] * 0.01f;
    const auto balance = values[spx::combinedBalance] * 0.01f;
    combinedDelayLevel.setCurrentAndTargetValue(midiMap.read(MidiLearn::delayOn) > 0.5f
        ? CombinedCalibration::delayLevel(mix, balance) : 0.0f);
    combinedReverbLevel.setCurrentAndTargetValue(values[spx::revEnabled] > 0.5f
        ? CombinedCalibration::reverbLevel(mix, balance) : 0.0f);
}

void MagicFootAudioProcessor::releaseResources()
{
    delay.reset();
    ampEngine.reset();
    spxEffects.reset();
    combinedReverb.reset();
    combinedModulation.reset();
}

static void recordPeak(std::atomic<float>& meter, float peak)
{
    auto previous = meter.load(std::memory_order_relaxed);
    while (previous < peak && !meter.compare_exchange_weak(previous, peak, std::memory_order_relaxed)) {}
}

void MagicFootAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                           juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    const auto restoredState = pendingOfflineStateSnap.exchange(false, std::memory_order_acq_rel);
    if (isNonRealtime())
    {
        if (restoredState) ampEngine.capture().finishPendingRestore();
        if (restoredState)
        {
            ampEngine.snapToParameters(getAmpParameters());
            rackActive.setCurrentAndTargetValue(midiMap.read(MidiLearn::bypass) > 0.5f
                                                    ? 0.0f : 1.0f);
        }
    }
    if (buffer.getNumSamples() == 0) { collectMidiControls(midiMessages); return; }
    float peak = 0;
    for (int c = 0; c < getTotalNumInputChannels(); ++c)
        peak = std::max(peak, buffer.getMagnitude(c, 0, buffer.getNumSamples()));
    recordPeak(inputPeak, peak);
    inputCheck.process(buffer.getReadPointer(0), buffer.getReadPointer(getTotalNumInputChannels()-1), buffer.getNumSamples());
    if (restoredState && isNonRealtime())
    {
        outputGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(trimDb->load() + midiMap.read(MidiLearn::output)));
        peakGain = 1;
    }
    const auto studio = studioSelected();
    if (studio != useStudio || (restoredState && isNonRealtime()))
    {
        studioLimiter.reset();
        peakGain = 1;
        useStudio = studio;
    }
    if (studio)
        studioLimiter.configure(ampParameters[amp::ceilingDb]->load(), ampParameters[amp::ceilingRelease]->load());
    blockGain = 1;
    // Bound the work of dense pedal streams to one control update per
    // 16-sample interval. A late CC cannot affect samples before its group.
    int cursor = 0;
    const auto renderTo = [&](int end)
    {
        if (end <= cursor) return;
        outputGain.setTargetValue(juce::Decibels::decibelsToGain(trimDb->load()+midiMap.read(MidiLearn::output)));
        if (cursor == 0 && end == buffer.getNumSamples()) renderRack(buffer);
        else
        {
            juce::AudioBuffer<float> part(buffer.getArrayOfWritePointers(),buffer.getNumChannels(),cursor,end-cursor);
            renderRack(part);
        }
        cursor = end;
    };
    bool firstCC = true;
    for (const auto m : midiMessages)
    {
        if (m.numBytes != 3 || (m.data[0]&0xf0)!=0xb0 || m.data[1]>127 || m.data[2]>127) continue;
        const int position = juce::jlimit(0,buffer.getNumSamples(),m.samplePosition);
        if (firstCC || position-cursor >= 16) renderTo(position);
        firstCC = false;
        midiMap.receive(m.data[1],(m.data[0]&15)+1,m.data[2]);
    }
    renderTo(buffer.getNumSamples());
    limiterMeterGain.store(blockGain, std::memory_order_relaxed);
    gateMeterGain.store(ampEngine.getGateGain(), std::memory_order_relaxed);
    recordPeak(outputPeak, buffer.getMagnitude(0, buffer.getNumSamples()));
}

void MagicFootAudioProcessor::finishRack(juce::AudioBuffer<float>& buffer)
{
    // Live keeps the original linked sample-peak protection. Studio adds a 4x detector.
    constexpr float ceiling = 0.89125094f; // -1 dBFS
    auto* const* data = buffer.getArrayOfWritePointers();
    const int channels = getTotalNumOutputChannels();
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const float gain = outputGain.getNextValue();
        float peak = 0;
        for (int c = 0; c < channels; ++c)
        {
            data[c][i] *= gain;
            peak = std::max(peak, std::abs(data[c][i]));
        }
        if (useStudio)
        {
            float mono = data[0][i];
            auto& right = channels == 2 ? data[1][i] : mono;
            blockGain = std::min(blockGain, studioLimiter.tick(data[0][i], right));
            continue;
        }
        peakGain += (1 - peakGain) * releaseStep;
        if (peak * peakGain > ceiling) peakGain = ceiling / peak;
        blockGain = std::min(blockGain, peakGain);
        for (int c = 0; c < channels; ++c) data[c][i] *= peakGain;
    }
}

void MagicFootAudioProcessor::renderRack(juce::AudioBuffer<float>& buffer)
{
    rackActive.setTargetValue(midiMap.read(MidiLearn::bypass) > 0.5f ? 0.0f : 1.0f);
    const int latency = namDelay() + (useStudio ? mastering::Ceiling::latency : 0);
    if (!latency && !rackActive.isSmoothing() && rackActive.getCurrentValue() == 1.0f)
    {
        processRack(buffer);
        finishRack(buffer);
        return;
    }

    constexpr int chunkSize = 64;
    const auto inputs = getTotalNumInputChannels();
    const auto outputs = getTotalNumOutputChannels();
    for (int offset = 0; offset < buffer.getNumSamples(); offset += chunkSize)
    {
        const auto count = juce::jmin(chunkSize, buffer.getNumSamples() - offset);
        std::array<float, chunkSize> dryLeft {}, dryRight {};
        auto* left = buffer.getWritePointer(0, offset);
        auto* right = outputs > 1 ? buffer.getWritePointer(1, offset) : nullptr;
        for (int i = 0; i < count; ++i)
        {
            dryLeft[i] = left[i];
            dryRight[i] = inputs > 1 ? right[i] : left[i];
            dryAlignment.tick(dryLeft[i], dryRight[i], latency);
        }
        float* channels[] { left, right };
        juce::AudioBuffer<float> chunk(channels, outputs, count);
        processRack(chunk);
        finishRack(chunk);
        for (int i = 0; i < count; ++i)
        {
            const auto active = rackActive.getNextValue();
            left[i] = dryLeft[i] + active * (left[i] - dryLeft[i]);
            if (right != nullptr)
                right[i] = dryRight[i] + active * (right[i] - dryRight[i]);
        }
    }
}

void MagicFootAudioProcessor::processRack(juce::AudioBuffer<float>& buffer)
{

    auto values = getSpxParameters();
    auto delayValues = getCurrentParameters();
    const auto inputs = getTotalNumInputChannels();
    const auto outputs = getTotalNumOutputChannels();
    // Amp front end runs first, ahead of the time-based effects.
    const auto compValues = getCompParameters();
    ampEngine.process(buffer.getArrayOfWritePointers(), inputs, outputs, buffer.getNumSamples(), getAmpParameters(),
                      &compValues);
    compGainReductionDb.store(ampEngine.getCompressorGainReductionDb(), std::memory_order_relaxed);
    if (values[spx::combinedRouting] < 0.5f && ampMultiChainParameter->load(std::memory_order_relaxed) > 0.5f)
    {
        // AMP / DIST MULTI: Amp -> Modulation -> Delay -> Reverb, each stage at its own mix.
        delayValues.feedback = values[spx::combinedFeedback] * 0.01f;
        for (auto& tap : delayValues.taps)
            tap.feedbackTimeMilliseconds = values[spx::combinedFeedbackTime];
        auto modulation = values;
        modulation[spx::revEnabled] = 0;
        modulation[spx::routing] = 0;
        auto reverb = values;
        reverb[spx::modEnabled] = 0;
        reverb[spx::routing] = 0;
        auto* const* channels = buffer.getArrayOfWritePointers();
        combinedModulation.process(channels, inputs, outputs, buffer.getNumSamples(), modulation);
        delay.process(channels, outputs, outputs, buffer.getNumSamples(), delayValues);
        combinedReverb.process(channels, outputs, outputs, buffer.getNumSamples(), reverb);
        return;
    }
    if (values[spx::combinedRouting] < 0.5f)
    {
        delay.process(buffer.getArrayOfWritePointers(), inputs, outputs, buffer.getNumSamples(), delayValues);
        spxEffects.process(buffer.getArrayOfWritePointers(), outputs, outputs, buffer.getNumSamples(), values);
        return;
    }

    delayValues.feedback = values[spx::combinedFeedback] * 0.01f;
    for (auto& tap : delayValues.taps)
        tap.feedbackTimeMilliseconds = values[spx::combinedFeedbackTime];
    const auto mix = values[spx::combinedMix] * 0.01f;
    const auto balance = values[spx::combinedBalance] * 0.01f;
    combinedDelayLevel.setTargetValue(midiMap.read(MidiLearn::delayOn) > 0.5f
        ? CombinedCalibration::delayLevel(mix, balance) : 0.0f);
    combinedReverbLevel.setTargetValue(values[spx::revEnabled] > 0.5f
        ? CombinedCalibration::reverbLevel(mix, balance) : 0.0f);
    auto reverb = values;
    reverb[spx::modEnabled] = 0;
    if (combinedReverbLevel.getCurrentValue() > 0) reverb[spx::revEnabled] = 1;
    reverb[spx::revMix] = 100;
    reverb[spx::routing] = 0;
    auto modulation = values;
    modulation[spx::revEnabled] = 0;
    modulation[spx::routing] = 0;
    constexpr int chunkSize = 64;
    for (int offset = 0; offset < buffer.getNumSamples(); offset += chunkSize)
    {
        const auto count = juce::jmin(chunkSize, buffer.getNumSamples() - offset);
        std::array<float, chunkSize> dryLeft {}, dryRight {}, wetLeft {}, wetRight {};
        auto* left = buffer.getWritePointer(0, offset);
        auto* right = outputs > 1 ? buffer.getWritePointer(1, offset) : nullptr;
        for (int i = 0; i < count; ++i)
        {
            dryLeft[i] = wetLeft[i] = left[i];
            dryRight[i] = wetRight[i] = inputs > 1 ? right[i] : left[i];
        }
        float* wet[] { wetLeft.data(), wetRight.data() };
        delay.process(wet, inputs, outputs, count, delayValues, true);
        for (int i = 0; i < count; ++i)
        {
            const auto level = combinedDelayLevel.getNextValue();
            left[i] = dryLeft[i] + level * wetLeft[i];
            if (right != nullptr) right[i] = dryRight[i] + level * wetRight[i];
            wetLeft[i] = values[spx::combinedRouting] > 1.5f ? left[i] : dryLeft[i];
            wetRight[i] = values[spx::combinedRouting] > 1.5f && right != nullptr ? right[i] : dryRight[i];
        }
        combinedReverb.process(wet, outputs, outputs, count, reverb, true);
        for (int i = 0; i < count; ++i)
        {
            const auto level = combinedReverbLevel.getNextValue();
            left[i] += level * wetLeft[i];
            if (right != nullptr) right[i] += level * wetRight[i];
        }
        float* output[] { left, right };
        combinedModulation.process(output, outputs, outputs, count, modulation);
    }
}

void MagicFootAudioProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    collectMidiControls(midiMessages);
    if (getTotalNumInputChannels() == 1 && getTotalNumOutputChannels() == 2)
        buffer.copyFrom(1, 0, buffer, 0, 0, buffer.getNumSamples());
    if (buffer.getNumSamples() > 0)
    {
        const auto peak = buffer.getMagnitude(0, buffer.getNumSamples());
        recordPeak(inputPeak, peak);
        const int latency = namDelay() + (studioSelected() ? mastering::Ceiling::latency : 0);
        if (useStudio) { studioLimiter.reset(); useStudio = false; }
        limiterMeterGain.store(1);
        gateMeterGain.store(1);
        if (latency)
        {
            auto* left = buffer.getWritePointer(0);
            auto* right = getTotalNumOutputChannels()>1 ? buffer.getWritePointer(1) : nullptr;
            float unused = 0;
            for (int i=0; i<buffer.getNumSamples(); ++i)
                dryAlignment.tick(left[i], right ? right[i] : unused, latency);
        }
        recordPeak(outputPeak, buffer.getMagnitude(0, buffer.getNumSamples()));
    }
}

juce::AudioProcessorEditor* MagicFootAudioProcessor::createEditor()
{
    return new MagicFootAudioProcessorEditor(*this);
}

bool MagicFootAudioProcessor::hasEditor() const
{
    return true;
}

const juce::String MagicFootAudioProcessor::getName() const
{
    return "MagicFoot";
}

bool MagicFootAudioProcessor::acceptsMidi() const
{
    return true;
}

bool MagicFootAudioProcessor::producesMidi() const
{
    return false;
}

double MagicFootAudioProcessor::getTailLengthSeconds() const
{
    auto maximumDelayMs = 0.0;
    double chainMs[2] {};
    for (std::size_t tap = 0; tap < tapCount; ++tap)
    {
        const auto longestTap = juce::jmin(MultiTapDelay::maximumDelayMilliseconds,
            tapTimeParameters[tap]->load() + tapLfoDepthParameters[tap]->load());
        maximumDelayMs = juce::jmax(maximumDelayMs, static_cast<double>(longestTap));
        chainMs[tap / (tapCount / 2)] += longestTap;
    }

    const auto routing = static_cast<MultiTapDelay::Routing>(static_cast<int>(routingParameter->load()));
    if (routing == MultiTapDelay::Routing::series)
        maximumDelayMs = chainMs[0] + chainMs[1];
    else if (routing == MultiTapDelay::Routing::dualSeries)
        maximumDelayMs = juce::jmax(chainMs[0], chainMs[1]);
    const auto values = getSpxParameters();
    const auto usesCombinedFeedback = values[spx::combinedRouting] > 0.5f
        || ampMultiChainParameter->load(std::memory_order_relaxed) > 0.5f;
    if (usesCombinedFeedback)
        maximumDelayMs = juce::jmax(maximumDelayMs, static_cast<double>(values[spx::combinedFeedbackTime]));
    const auto feedback = usesCombinedFeedback ? std::abs(static_cast<double>(values[spx::combinedFeedback]) * 0.01)
                                               : static_cast<double>(midiMap.read(MidiLearn::feedback));
    const auto repeats = feedback > 0.0
        ? std::ceil(std::log(0.001) / std::log(feedback))
        : 1.0;
    return maximumDelayMs * repeats / 1000.0 + spx::Effects::tailSeconds(values);
}

int MagicFootAudioProcessor::getNumPrograms()
{
    return 1;
}

int MagicFootAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MagicFootAudioProcessor::setCurrentProgram(int index)
{
    juce::ignoreUnused(index);
}

const juce::String MagicFootAudioProcessor::getProgramName(int index)
{
    juce::ignoreUnused(index);
    return "Default";
}

void MagicFootAudioProcessor::changeProgramName(int index, const juce::String& newName)
{
    juce::ignoreUnused(index, newName);
}

juce::ValueTree MagicFootAudioProcessor::getPresetBrowserState() const
{
    const juce::ScopedLock lock(presetBrowserLock);
    return presetBrowserState.createCopy();
}

unsigned int MagicFootAudioProcessor::setPresetBrowserState(const juce::ValueTree& state)
{
    const juce::ScopedLock lock(presetBrowserLock);
    presetBrowserState = state.isValid() ? state.createCopy() : juce::ValueTree(presetBrowserStateType);
    return ++presetBrowserRevision;
}

void MagicFootAudioProcessor::getStateInformation(juce::MemoryBlock& destinationData)
{
    auto state = parameters.copyState();
    midiMap.snapshot(state);
    state.appendChild(midiMap.save(),nullptr);
    state.removeChild(state.getChildWithName(namStateType), nullptr);
    state.appendChild(getNamState(), nullptr);
    state.appendChild(getPresetBrowserState(), nullptr);
    if (const auto importState = getImportState(); importState.isValid())
        state.appendChild(importState, nullptr);
    if (const auto xml = state.createXml())
        copyXmlToBinary(*xml, destinationData);
}

void MagicFootAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (const auto xml = getXmlFromBinary(data, sizeInBytes))
    {
        if (xml->hasTagName(parameters.state.getType()))
        {
            auto state = juce::ValueTree::fromXml(*xml);
            const auto mappings = state.getChildWithName("MidiLearn");
            midiMap.restore(mappings);
            state.removeChild(mappings,nullptr);
            const auto namState = state.getChildWithName(namStateType);
            state.removeChild(namState, nullptr);
            const auto importState = state.getChildWithName(importStateType);
            state.removeChild(importState, nullptr);
            const auto browserState = state.getChildWithName(presetBrowserStateType);
            state.removeChild(browserState, nullptr);
            // APVTS otherwise retains the current values for parameters absent in older states.
            const auto addMissingParameter = [&state](const juce::String& id,
                                                      const juce::var& value = {})
            {
                if (!state.getChildWithProperty("id", id).isValid())
                {
                    juce::ValueTree defaultParameter("PARAM");
                    defaultParameter.setProperty("id", id, nullptr);
                    if (!value.isVoid())
                        defaultParameter.setProperty("value", value, nullptr);
                    state.appendChild(defaultParameter, nullptr);
                }
            };
            addMissingParameter(delayEnabledParameterID);
            addMissingParameter(trimID, 0.0f);
            addMissingParameter(outputID, 0.0f);
            addMissingParameter(rackBypassParameterID);
            addMissingParameter(routingParameterID);
            addMissingParameter(lowCutParameterID);
            addMissingParameter(highCutParameterID);
            // Stereo Phasing had no regeneration before Modulation Feedback existed.
            if (static_cast<int>(state.getChildWithProperty("id", spx::parameterInfo()[spx::modMode].id)
                                     .getProperty("value", 0)) == 1)
                addMissingParameter(spx::parameterInfo()[spx::modFeedback].id, 0);
            for (const auto& info : spx::parameterInfo())
                addMissingParameter(info.id, info.initial);
            for (const auto& info : amp::parameterInfo())
                addMissingParameter(info.id, info.initial);
            addMissingParameter(ampMultiChainParameterID);
            addMissingParameter(highRatioParameterID);
            for (const auto& info : comp::parameterInfo())
                addMissingParameter(info.id);
            for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
                for (const auto* suffix : { "LfoRateHz", "LfoDepthMs", "LfoPhaseDeg" })
                    addMissingParameter(getTapParameterID(tap, suffix));
            // Sessions saved before the hardware range keep the legacy 10 Hz rate curve.
            addMissingParameter(lfoExtendedRangeParameterID, 0);
            for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
                addMissingParameter(getTapParameterID(tap, "LfoExtendedRateHz"),
                                    state.getChildWithProperty("id", getTapParameterID(tap, "LfoRateHz"))
                                        .getProperty("value"));
            // Per-tap filters / waveform / LFO sync predate older states: identity defaults.
            for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
            {
                for (const auto* suffix : { "LowCutHz", "HighCutHz", "LfoWave" })
                    addMissingParameter(getTapParameterID(tap, suffix));
                addMissingParameter(getTapParameterID(tap, "LfoSync"), tap);
            }
            {
                const EditTrackingSuppressor suppress(suppressEditTracking);
                parameters.replaceState(state);
            }
            restoreImportState(importState);
            setPresetBrowserState(browserState);
            restoreNamState(namState);
        }
    }
}

bool MagicFootAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto inputLayout = layouts.getMainInputChannelSet();
    const auto outputLayout = layouts.getMainOutputChannelSet();

    return (inputLayout == juce::AudioChannelSet::mono()
            && (outputLayout == juce::AudioChannelSet::mono()
                || outputLayout == juce::AudioChannelSet::stereo()))
        || (inputLayout == juce::AudioChannelSet::stereo()
            && outputLayout == juce::AudioChannelSet::stereo());
}

juce::String MagicFootAudioProcessor::getTapParameterID(
    int tapIndex, const juce::String& suffix)
{
    return "tap" + juce::String(tapIndex + 1) + suffix;
}

bool MagicFootAudioProcessor::applyUb99Patch(const Ub99Bank::Patch& patch,
                                             juce::StringArray* provisionalFields)
{
    MultiTapDelay::Parameters imported;
    Ub99Bank::RawFields rawFields;
    if (!patch.toMultiTapParameters(imported, &rawFields))
        return false;

    midiMap.flush();
    const EditTrackingSuppressor suppress(suppressEditTracking);
    const auto setParameter = [this](const juce::String& parameterID, float value)
    {
        auto* parameter = parameters.getParameter(parameterID);
        if (parameter == nullptr)
            return false;

        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        parameter->endChangeGesture();
        return true;
    };

    if (!setParameter("mix", imported.mix)
        || !setParameter("feedback", imported.feedback)
        || !setParameter(routingParameterID, static_cast<float>(imported.routing))
        || !setParameter(lowCutParameterID, imported.feedbackLowCutHz)
        || !setParameter(highCutParameterID, imported.feedbackHighCutHz)
        || !setParameter(highRatioParameterID, 1))
        return false;

    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto index = static_cast<std::size_t>(tap);
        const auto& importedTap = imported.taps[index];
        if (!setParameter(getTapParameterID(tap, "Enabled"),
                          importedTap.enabled ? 1.0f : 0.0f)
            || !setParameter(getTapParameterID(tap, "TimeMs"),
                             importedTap.delayMilliseconds)
            || !setParameter(getTapParameterID(tap, "Level"), importedTap.level)
            || !setParameter(getTapParameterID(tap, "Pan"), importedTap.pan)
            || !setParameter(getTapParameterID(tap, "Feedback"),
                             importedTap.feedback)
            || !setParameter(getTapParameterID(tap, "LfoRateHz"), importedTap.lfoRateHz)
            || !setParameter(getTapParameterID(tap, "LfoExtendedRateHz"), importedTap.lfoRateHz)
            || !setParameter(getTapParameterID(tap, "LfoDepthMs"), importedTap.lfoDepthMilliseconds)
            || !setParameter(getTapParameterID(tap, "LfoPhaseDeg"), importedTap.lfoPhaseDegrees)
            || !setParameter(getTapParameterID(tap, "LowCutHz"), importedTap.lowCutHz)
            || !setParameter(getTapParameterID(tap, "HighCutHz"), importedTap.highCutHz)
            || !setParameter(getTapParameterID(tap, "LfoWave"), static_cast<float>(importedTap.lfoWaveform))
            || !setParameter(getTapParameterID(tap, "LfoSync"),
                             static_cast<float>(importedTap.lfoSyncTap < 0 ? tap : importedTap.lfoSyncTap)))
            return false;
    }
    recordImport(juce::String(patch.name), patch.effectKind, rawFields, &imported, provisionalFields);

    if (!setParameter(lfoExtendedRangeParameterID, 1))
        return false;
    for (auto index : { spx::modEnabled, spx::revEnabled })
        if (!setParameter(spx::parameterInfo()[index].id, 0))
            return false;
    if (!setParameter(spx::parameterInfo()[spx::combinedRouting].id, 0)
        || !setParameter(amp::parameterInfo()[amp::enabled].id, 0)
        || !setParameter(comp::parameterInfo()[comp::enabled].id, 0)
        || !setParameter(ampMultiChainParameterID, 0)
        || !setParameter(delayEnabledParameterID, 1))
        return false;
    return true;
}

spx::Values MagicFootAudioProcessor::getSpxParameters() const
{
    spx::Values values {};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = spxParameters[i]->load(std::memory_order_relaxed);
    values[spx::revMix] = midiMap.read(MidiLearn::reverb);
    values[spx::modEnabled] = midiMap.read(MidiLearn::modOn);
    values[spx::revEnabled] = midiMap.read(MidiLearn::revOn);
    values[spx::infinityFreeze] = midiMap.read(MidiLearn::freeze);
    values[spx::modMix] = midiMap.read(MidiLearn::modMix);
    values[spx::modRate] = midiMap.read(MidiLearn::rate);
    values[spx::modDepth] = midiMap.read(MidiLearn::depth);
    values[spx::pitch1] = midiMap.read(MidiLearn::pitchA);
    values[spx::pitch2] = midiMap.read(MidiLearn::pitchB);
    values[spx::microWidth] = midiMap.read(MidiLearn::width);
    values[spx::revTime] = midiMap.read(MidiLearn::decay);
    values[spx::infinitySize] = midiMap.read(MidiLearn::size);
    values[spx::combinedMix] = midiMap.read(MidiLearn::combined);
    values[spx::combinedBalance] = midiMap.read(MidiLearn::balance);
    values[spx::parallelMix] = midiMap.read(MidiLearn::parallel);
    return values;
}

bool MagicFootAudioProcessor::applySpxPatch(const Ub99Bank::Patch& patch, std::string& error)
{
    auto imported = spx::defaultValues();
    Ub99Bank::RawFields rawFields;
    if (!spx::mapPatch(patch, imported, error, &rawFields))
        return false;
    midiMap.flush();
    const EditTrackingSuppressor suppress(suppressEditTracking);
    for (std::size_t i = 0; i < imported.size(); ++i)
        setImportedParameter(spx::parameterInfo()[i].id, imported[i]);
    setImportedParameter(delayEnabledParameterID, 0);
    setImportedParameter(amp::parameterInfo()[amp::enabled].id, 0);
    setImportedParameter(comp::parameterInfo()[comp::enabled].id, 0);
    setImportedParameter(ampMultiChainParameterID, 0);
    recordImport(juce::String(patch.name), patch.effectKind, rawFields, nullptr, nullptr);
    return true;
}

bool MagicFootAudioProcessor::applyAmpPatch(const Ub99Bank::Patch& patch, std::string& error,
                                            juce::StringArray* provisionalFields)
{
    spx::AmpPatch imported;
    if (!spx::mapAmpPatch(patch, imported, error))
        return false;
    midiMap.flush();
    const EditTrackingSuppressor suppress(suppressEditTracking);
    for (std::size_t i = 0; i < amp::protection; ++i)
        setImportedParameter(amp::parameterInfo()[i].id, imported.values[i]);
    for (std::size_t i = 0; i < imported.compressor.size(); ++i)
    {
        const auto& info = comp::parameterInfo()[i];
        setImportedParameter(info.id, std::clamp(imported.compressor[i], info.minimum, info.maximum));
    }
    setImportedParameter(ampMultiChainParameterID, imported.multi ? 1.0f : 0.0f);
    if (!imported.multi)
    {
        setImportedParameter(delayEnabledParameterID, 0);
        for (auto index : { spx::modEnabled, spx::revEnabled, spx::combinedRouting })
            setImportedParameter(spx::parameterInfo()[index].id, 0);
    }
    else
    {
        auto values = imported.effects;
        values[spx::combinedFeedbackTime] = imported.delayTimeMs;
        values[spx::combinedFeedback] = imported.delayFeedback;
        for (std::size_t i = 0; i < values.size(); ++i)
            setImportedParameter(spx::parameterInfo()[i].id, values[i]);
        setImportedParameter("mix", imported.delayMix);
        setImportedParameter(routingParameterID, 0);
        setImportedParameter(lowCutParameterID, imported.delayLowCutHz);
        setImportedParameter(highCutParameterID, imported.delayHighCutHz);
        setImportedParameter(highRatioParameterID, imported.delayHighRatio);
        setImportedParameter(delayEnabledParameterID, 1);
        // Taps 1 / 2 are the hard-panned MULTI Tap L / Tap R; feedback recirculates at the delay time.
        for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
        {
            const auto active = tap < 2;
            const auto prefix = [tap](const char* suffix) { return getTapParameterID(tap, suffix); };
            setImportedParameter(prefix("Enabled"), active ? 1.0f : 0.0f);
            setImportedParameter(prefix("TimeMs"), active ? (tap == 0 ? imported.delayLeftMs : imported.delayRightMs)
                                                          : 250.0f);
            setImportedParameter(prefix("Level"), active ? 1.0f : 0.0f);
            setImportedParameter(prefix("Pan"), tap == 0 ? -1.0f : tap == 1 ? 1.0f : 0.0f);
            setImportedParameter(prefix("Feedback"), 1.0f);
            for (const auto* suffix : { "LfoDepthMs", "LfoPhaseDeg", "LowCutHz", "HighCutHz", "LfoWave" })
                setImportedParameter(prefix(suffix), 0.0f);
            setImportedParameter(prefix("LfoSync"), static_cast<float>(tap));
        }
    }
    recordImport(juce::String(patch.name), patch.effectKind, imported.rawFields, nullptr, provisionalFields);
    return true;
}

void MagicFootAudioProcessor::setFactoryTrim(std::size_t index)
{
    // Negated mean RMS gain (dB) of soft and strong plucks in factoryPatches order.
    // Imported patches start at unity.
    static constexpr float trims[] {
        5.8f, -0.6f, -3.2f, -3.6f, -3.7f, -7.3f, -7.2f, -2.8f, -2.6f, -6.9f, -2.2f,
        -1.4f, 3.0f, 1.7f, -1.0f, 2.6f, 0.8f, 2.1f, 2.1f, 2.0f, -6.5f, -9.8f,
        1.9f, -6.1f, 3.0f, -2.1f, 4.2f, 0.7f, 0.1f, -7.8f, -4.8f, -0.5f, 1.1f
    };
    static_assert(std::size(trims) == spx::originalFactoryPatchCount + spx::songFactoryPatchCount);
    setImportedParameter(trimID, index < std::size(trims) ? trims[index] : 0.0f);
}

bool MagicFootAudioProcessor::applySongFactoryPreset(std::size_t index, std::string& error)
{
    struct Rig
    {
        int ampType, cab, modMode;
        float gain, tone, master, modRate, modDepth, modMix;
        float leftMs, rightMs, delayMix, feedback, reverbType, reverbTime, reverbMix;
    };
    static constexpr std::array<Rig, spx::songFactoryPatchCount> rigs {{
        { 6, 7, 4, 4.0f, 6.0f, 6.0f, 0.5f, 20, 0, 357, 476, 0.37f, 26, 0, 14, 10 },
        { 4, 2, 1, 6.5f, 5.5f, 6.0f, 0.25f, 65, 45, 430, 430, 0.25f, 28, 3, 25, 22 },
        { 9, 6, 5, 3.0f, 6.5f, 7.0f, 0.18f, 32, 35, 115, 145, 0.15f, 10, 0, 12, 8 },
        { 4, 6, 4, 5.5f, 5.5f, 5.5f, 0.5f, 35, 32, 330, 440, 0.22f, 24, 0, 32, 30 },
        { 6, 2, 5, 4.5f, 6.0f, 6.5f, 0.22f, 45, 35, 425, 565, 0.35f, 30, 0, 14, 10 },
        { 8, 6, 4, 2.5f, 5.0f, 6.5f, 1.7f, 75, 65, 180, 230, 0.08f, 5, 0, 22, 16 },
        { 8, 6, 2, 2.5f, 6.5f, 6.0f, 5.15f, 95, 100, 100, 100, 0, 0, 3, 20, 22 },
        { 11, 2, 1, 7.5f, 6.5f, 5.0f, 1.0f, 80, 55, 180, 180, 0, 0, 0, 12, 8 },
        { 0, 2, 3, 7.0f, 5.5f, 4.5f, 0.5f, 0, 100, 280, 280, 0.12f, 12, 0, 10, 6 },
        { 6, 7, 4, 3.5f, 5.0f, 7.0f, 0.32f, 55, 35, 300, 450, 0.38f, 30, 0, 32, 30 },
        { 3, 1, 0, 6.5f, 5.5f, 5.0f, 0.50f, 35, 32, 320, 400, 0.24f, 25, 3, 23, 18 },
        { 8, 6, 0, 2.5f, 5.5f, 6.0f, 0.50f, 0, 0, 18, 30, 0.40f, 0, 0, 27, 24 },
        { 8, 6, 0, 3.5f, 5.5f, 6.0f, 0.50f, 0, 0, 375, 375, 1.0f, 45, 3, 20, 20 },
        { 6, 2, 5, 3.5f, 6.0f, 6.0f, 0.20f, 40, 35, 95, 125, 0.15f, 12, 1, 12, 12 },
        { 8, 6, 4, 2.8f, 5.0f, 6.0f, 1.00f, 85, 55, 100, 100, 0, 0, 1, 10, 14 },
        { 8, 6, 0, 2.2f, 6.5f, 6.0f, 0.50f, 0, 0, 100, 100, 0, 0, 3, 9, 14 },
        { 4, 2, 0, 6.0f, 6.0f, 6.0f, 0.50f, 0, 0, 360, 480, 0.26f, 32, 0, 20, 16 },
        { 11, 6, 3, 6.5f, 5.5f, 5.0f, 0.50f, 0, 45, 95, 120, 0.16f, 10, 0, 10, 14 },
        { 7, 2, 0, 4.5f, 5.0f, 6.0f, 0.38f, 42, 34, 160, 205, 0.18f, 12, 0, 23, 20 },
        { 8, 6, 2, 2.5f, 5.5f, 6.0f, 4.00f, 50, 70, 100, 100, 0, 0, 1, 12, 16 }
    }};
    if (index >= rigs.size())
    {
        error = "Unknown factory song preset.";
        return false;
    }

    midiMap.flush();
    const EditTrackingSuppressor suppress(suppressEditTracking);
    restoreImportState({});
    for (auto* parameter : getParameters())
    {
        auto* ranged = static_cast<juce::RangedAudioParameter*>(parameter);
        if (ranged->getParameterID() == rackBypassParameterID || ranged->getParameterID() == outputID
            || ranged->getParameterID() == "outputProtection" || ranged->getParameterID() == "outputCeiling"
            || ranged->getParameterID() == "outputRelease")
            continue;
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->getDefaultValue());
        parameter->endChangeGesture();
    }

    const auto set = [this](const char* id, float value) { setImportedParameter(id, value); };
    const auto& rig = rigs[index];
    set("ampGateMode", 0);
    set("ampEnabled", 1); set("ampType", static_cast<float>(rig.ampType));
    set("ampCabinet", static_cast<float>(rig.cab)); set("ampGain", rig.gain);
    set("ampTone", rig.tone); set("ampMaster", rig.master);
    set("compEnabled", 1); set("compThreshold", -24); set("compRatio", 7);
    set("compAttack", 10); set("compRelease", 180); set("compLevel", 2);
    set(ampMultiChainParameterID, index == 0 ? 0.0f : 1.0f);
    set("spxModEnabled", rig.modMix > 0 ? 1.0f : 0.0f);
    set("spxRevEngine", 0); set("spxInfinityFreeze", 0);
    set("spxPitchEngine", 0); set("spxPhaseStages", 0);
    set("spxModMode", static_cast<float>(rig.modMode)); set("spxModRate", rig.modRate);
    set("spxModDepth", rig.modDepth); set("spxModMix", rig.modMix);
    set("spxModFeedback", rig.modMode == 5 ? -20.0f : 0.0f);
    set("spxModDelay", rig.modMode == 5 ? 2.0f : 8.0f);
    set("spxRevEnabled", rig.reverbMix > 0 ? 1.0f : 0.0f);
    set("spxRevType", rig.reverbType); set("spxRevTime", rig.reverbTime);
    set("spxRevMix", rig.reverbMix);
    set(delayEnabledParameterID, rig.delayMix > 0 ? 1.0f : 0.0f);
    set("mix", rig.delayMix); set("feedback", rig.feedback * 0.01f);
    set("spxCombinedFeedback", rig.feedback);
    set("spxCombinedFeedbackTime", rig.rightMs);
    set(highCutParameterID, 6000);
    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto id = [tap](const char* suffix) { return getTapParameterID(tap, suffix); };
        setImportedParameter(id("Enabled"), tap < 2 ? 1.0f : 0.0f);
        setImportedParameter(id("TimeMs"), tap == 0 ? rig.leftMs : rig.rightMs);
        setImportedParameter(id("Level"), tap < 2 ? 0.8f : 0.0f);
        setImportedParameter(id("Pan"), tap == 0 ? -0.75f : 0.75f);
    }
    if (index == 0)
    {
        for (int tap = 0; tap < 2; ++tap)
        {
            setImportedParameter(getTapParameterID(tap, "LfoDepthMs"), 0.7f);
            setImportedParameter(getTapParameterID(tap, "LfoExtendedRateHz"), tap == 0 ? 0.23f : 0.31f);
        }
    }
    if (index == 8)
    {
        set("spxPitch1", 12); set("spxFine1", 0); set("spxPitchPan1", 0);
        set("spxPitchLevel1", 100); set("spxPitchLevel2", 0);
    }
    if (index == 9)
    {
        set("spxRevMode", 3);
        set("spxRevRoomSize", 2.5f);
        for (int tap = 0; tap < 2; ++tap)
        {
            setImportedParameter(getTapParameterID(tap, "LfoDepthMs"), 3.0f);
            setImportedParameter(getTapParameterID(tap, "LfoExtendedRateHz"), tap == 0 ? 0.17f : 0.23f);
        }
    }
    if (index >= 10)
    {
        set("compEnabled", index == 10 || index == 13 || index == 15 ? 1.0f : 0.0f);
        if (index == 11)
        {
            constexpr std::array<float, 8> times { 13, 17, 21, 25, 29, 33, 37, 41 };
            constexpr std::array<float, 8> lows { 0, 120, 250, 500, 1000, 2000, 4000, 8000 };
            constexpr std::array<float, 8> highs { 180, 350, 700, 1400, 2800, 5600, 11000, 0 };
            for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
            {
                const auto n = static_cast<std::size_t>(tap);
                const auto id = [tap](const char* suffix) { return getTapParameterID(tap, suffix); };
                setImportedParameter(id("Enabled"), 1);
                setImportedParameter(id("TimeMs"), times[n]);
                setImportedParameter(id("Level"), 0.55f);
                setImportedParameter(id("Pan"), tap % 2 == 0 ? -0.85f : 0.85f);
                setImportedParameter(id("LfoExtendedRateHz"), 0.05f + 0.02f * static_cast<float>(tap));
                setImportedParameter(id("LfoDepthMs"), 0.05f);
                setImportedParameter(id("LfoPhaseDeg"), static_cast<float>(tap * 45));
                setImportedParameter(id("LowCutHz"), lows[n]);
                setImportedParameter(id("HighCutHz"), highs[n]);
            }
        }
        if (index == 12)
        {
            set("ampPreEq2Freq", 800); set("ampPreEq2Gain", 3);
        }
        if (index == 15)
        {
            set("compAttack", 3); set("compRatio", 7);
            set("ampPostEq4Freq", 3600); set("ampPostEq4Gain", 3);
        }
        if (index == 16)
        {
            set("ampPostEq3Freq", 1300); set("ampPostEq3Gain", 3);
            set(highCutParameterID, 3800); set(highRatioParameterID, 0.6f);
        }
        if (index == 17)
        {
            set("spxPitch1", -12); set("spxFine1", 0); set("spxPitchPan1", 0);
            set("spxPitchLevel1", 100); set("spxPitchLevel2", 0);
            set("spxRevMode", 1); set("spxRevType", 5);
        }
    }
    error.clear();
    setFactoryTrim(spx::originalFactoryPatchCount + index);
    return true;
}

amp::Values MagicFootAudioProcessor::getAmpParameters() const
{
    amp::Values values {};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = ampParameters[i]->load(std::memory_order_relaxed);
    values[amp::enabled] = midiMap.read(MidiLearn::ampOn);
    values[amp::gain] = midiMap.read(MidiLearn::gain);
    values[amp::master] = midiMap.read(MidiLearn::master);
    values[amp::tone] = midiMap.read(MidiLearn::tone);
    values[amp::gateThreshold] = midiMap.read(MidiLearn::threshold);
    return values;
}

comp::Values MagicFootAudioProcessor::getCompParameters() const
{
    comp::Values values {};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = compParameters[i]->load(std::memory_order_relaxed);
    return values;
}

bool MagicFootAudioProcessor::applyCombinedPatch(const Ub99Bank::Patch& patch, std::string& error,
                                                 juce::StringArray* provisionalFields)
{
    spx::CombinedPatch imported;
    if (!spx::mapCombinedPatch(patch, imported, error))
        return false;
    midiMap.flush();
    const EditTrackingSuppressor suppress(suppressEditTracking);
    const auto set = [this](const juce::String& id, float value)
    {
        auto* parameter = parameters.getParameter(id);
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        parameter->endChangeGesture();
    };
    auto values = imported.reverb;
    values[spx::combinedRouting] = imported.serial ? 2.0f : 1.0f;
    values[spx::combinedMix] = imported.mix * 100.0f;
    values[spx::combinedBalance] = imported.balance * 100.0f;
    values[spx::combinedFeedbackTime] = imported.feedbackTimeMs;
    values[spx::combinedFeedback] = imported.feedback * 100.0f;
    set(spx::parameterInfo()[spx::combinedRouting].id, 0);
    set(routingParameterID, 0);
    set(lowCutParameterID, imported.feedbackHighPassHz);
    set(highCutParameterID, imported.feedbackLowPassHz);
    set(highRatioParameterID, 1);
    set(comp::parameterInfo()[comp::enabled].id, 0);
    set(delayEnabledParameterID, 1);
    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto active = tap < 2;
        const auto prefix = [tap](const char* suffix) { return getTapParameterID(tap, suffix); };
        set(prefix("Enabled"), active ? 1.0f : 0.0f);
        set(prefix("TimeMs"), active ? (tap == 0 ? imported.delayLeftMs : imported.delayRightMs) : 250.0f);
        set(prefix("Level"), active ? 1.0f : 0.0f);
        set(prefix("Pan"), tap == 0 ? -1.0f : tap == 1 ? 1.0f : 0.0f);
        set(prefix("Feedback"), 1.0f);
        set(prefix("LfoRateHz"), 0.5f);
        set(prefix("LfoExtendedRateHz"), 0.5f);
        set(prefix("LfoDepthMs"), 0.0f);
        set(prefix("LfoPhaseDeg"), 0.0f);
        set(prefix("LowCutHz"), 0.0f);
        set(prefix("HighCutHz"), 0.0f);
        set(prefix("LfoWave"), 0.0f);
        set(prefix("LfoSync"), static_cast<float>(tap));
    }
    for (std::size_t i = 0; i < values.size(); ++i)
        if (i != spx::combinedRouting)
            set(spx::parameterInfo()[i].id, values[i]);
    set(spx::parameterInfo()[spx::combinedRouting].id, values[spx::combinedRouting]);
    set(amp::parameterInfo()[amp::enabled].id, 0);
    set(ampMultiChainParameterID, 0);
    recordImport(juce::String(patch.name), patch.effectKind, imported.rawFields, nullptr, provisionalFields);
    return true;
}

juce::AudioProcessorValueTreeState::ParameterLayout
MagicFootAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { "mix", 1 }, "Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { "feedback", 1 }, "Feedback",
        juce::NormalisableRange<float>(0.0f, 0.9f, 0.001f), 0.3f));

    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto tapNumber = tap + 1;
        const auto defaultDelayMilliseconds = 125.0f * static_cast<float>(tapNumber);
        const auto defaultPan = tap % 2 == 0 ? -0.65f : 0.65f;
        const auto tapLabel = juce::String(tapNumber);

        layout.add(std::make_unique<SnappedBoolParameter>(
            juce::ParameterID { getTapParameterID(tap, "Enabled"), 1 },
            "Tap " + tapLabel + " Enabled", true));
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "TimeMs"), 1 },
            "Tap " + tapLabel + " Time",
            juce::NormalisableRange<float>(1.0f, MultiTapDelay::maximumDelayMilliseconds,
                                           0.1f, 0.5f),
            defaultDelayMilliseconds));
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "Level"), 1 },
            "Tap " + tapLabel + " Level",
            // 0.45 per tap puts the default eight-tap patch near the dry level at 100% wet.
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.45f));
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "Pan"), 1 },
            "Tap " + tapLabel + " Pan",
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), defaultPan));
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "Feedback"), 1 },
            "Tap " + tapLabel + " Feedback",
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 1.0f));
    }

    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto label = "Tap " + juce::String(tap + 1) + " LFO ";
        const MultiTapDelay::TapParameters defaults;
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "LfoRateHz"), 1 }, label + "Rate",
            juce::NormalisableRange<float>(MultiTapDelay::minimumLfoRateHz,
                                           MultiTapDelay::maximumLfoRateHz, 0.01f, 0.5f),
            defaults.lfoRateHz, juce::AudioParameterFloatAttributes().withLabel("Hz")));
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "LfoDepthMs"), 1 }, label + "Depth",
            juce::NormalisableRange<float>(0.0f, MultiTapDelay::maximumLfoDepthMilliseconds, 0.01f),
            defaults.lfoDepthMilliseconds, juce::AudioParameterFloatAttributes().withLabel("ms")));
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "LfoPhaseDeg"), 1 }, label + "Phase",
            juce::NormalisableRange<float>(0.0f, 360.0f, 1.0f), defaults.lfoPhaseDegrees,
            juce::AudioParameterFloatAttributes().withLabel("deg")));
    }

    layout.add(std::make_unique<SnappedBoolParameter>(
        juce::ParameterID { delayEnabledParameterID, 1 }, "8-Tap Delay Enabled", true));
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID { routingParameterID, 1 }, "Delay Routing",
        juce::StringArray { "Parallel", "Series", "Dual Series" }, 0));
    const auto addCut = [&layout](const char* id, const char* name)
    {
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { id, 1 }, name,
            juce::NormalisableRange<float>(0.0f, MultiTapDelay::maximumFeedbackCutHz, 20.0f, 0.35f),
            0.0f, juce::AudioParameterFloatAttributes().withLabel("Hz")));
    };
    addCut(lowCutParameterID, "Feedback Low Cut");
    addCut(highCutParameterID, "Feedback High Cut");
    const auto addSpx = [&layout](spx::Parameter index)
    {
        const auto& info = spx::parameterInfo()[index];
        juce::StringArray choices;
        if (index == spx::modMode)
            choices = { "Symphonic", "Stereo Phasing", "Tremolo", "Dual Pitch", "Chorus", "Flange" };
        else if (index == spx::revEngine)
            choices = { "Classic", "SPX Infinity" };
        else if (index == spx::pitchEngine)
            choices = { "Classic", "HQ Pitch", "MicroPitch" };
        else if (index == spx::phaseStages)
            choices = { "Classic", "4 stages", "6 stages", "8 stages", "12 stages" };
        else if (index == spx::phaseVoice)
            choices = { "Vintage", "Modern" };
        else if (index == spx::modWave)
            choices = { "Sine", "Triangle" };
        else if (index == spx::revMode)
            choices = { "Reverb", "Early Reflections", "Gate Reverb", "Reverse Gate" };
        else if (index == spx::revType)
            choices = { "Hall / Small Hall / A", "Room / Large Hall / B", "Stage / Random",
                        "Plate / Reverse", "Plate ER", "Spring ER" };
        else if (index == spx::routing)
            choices = { "Modulation -> Reverb", "Parallel (half-level branches)", "Reverb -> Modulation",
                        "Reverb + Symphonic (parallel sum)" };
        else if (index == spx::combinedRouting)
            choices = { "Normal modules", "Delay + Reverb", "Delay -> Reverb" };
        if (!choices.isEmpty())
            layout.add(std::make_unique<juce::AudioParameterChoice>(
                juce::ParameterID { info.id, 1 }, info.name, choices, static_cast<int>(info.initial)));
        else if (index == spx::modEnabled || index == spx::revEnabled || index == spx::vintageClock || index == spx::infinityFreeze)
            layout.add(std::make_unique<SnappedBoolParameter>(
                juce::ParameterID { info.id, 1 }, info.name, info.initial > 0));
        else
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID { info.id, 1 }, info.name,
                juce::NormalisableRange<float>(info.minimum, info.maximum, info.step), info.initial,
                juce::AudioParameterFloatAttributes().withStringFromValueFunction(
                    [index](float value, int) { return juce::String(spx::valueText(index, value)); })
                    .withValueFromStringFunction([index](const juce::String& text)
                    {
                        const auto& spec = spx::parameterInfo()[index];
                        if (text.equalsIgnoreCase("Thru"))
                            return index == spx::revLowPass ? 101.0f : 0.0f;
                        if (text.equalsIgnoreCase("Off")) return spec.minimum;
                        auto wanted = text.getFloatValue();
                        if (text.containsIgnoreCase("kHz")) wanted *= 1000;
                        if (spec.display == spx::Display::number) return wanted;
                        auto best = spec.minimum;
                        auto distance = std::numeric_limits<float>::max();
                        for (auto raw = spec.minimum; raw <= spec.maximum; raw += spec.step)
                        {
                            const auto delta = std::abs(spx::physicalValue(index, raw) - wanted);
                            if (delta < distance) { distance = delta; best = raw; }
                        }
                        return best;
                    })));
    };
    for (std::size_t i = 0; i < spx::symHighPass; ++i)
        addSpx(static_cast<spx::Parameter>(i));
    layout.add(std::make_unique<SnappedBoolParameter>(
        juce::ParameterID { rackBypassParameterID, 1 }, "Rack Bypass", false));

    // Appended after existing parameters to keep host parameter order stable.
    layout.add(std::make_unique<SnappedBoolParameter>(
        juce::ParameterID { lfoExtendedRangeParameterID, 1 }, "Tap LFO Hardware Range", true));
    // Logarithmic 0.05-40 Hz keeps about 60% of the travel below 3 Hz.
    const auto logRatio = std::log(MultiTapDelay::maximumExtendedLfoRateHz
                                   / MultiTapDelay::minimumLfoRateHz);
    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        juce::NormalisableRange<float> extendedRange(
            MultiTapDelay::minimumLfoRateHz, MultiTapDelay::maximumExtendedLfoRateHz,
            [logRatio](float start, float, float proportion) { return start * std::exp(logRatio * proportion); },
            [logRatio](float start, float, float value) { return std::log(value / start) / logRatio; },
            [](float start, float end, float value)
            { return juce::jlimit(start, end, std::round(value * 100.0f) / 100.0f); });
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { getTapParameterID(tap, "LfoExtendedRateHz"), 1 },
            "Tap " + juce::String(tap + 1) + " LFO Hardware Rate", extendedRange,
            MultiTapDelay::TapParameters {}.lfoRateHz,
            juce::AudioParameterFloatAttributes().withLabel("Hz")));
    }
    for (int tap = 0; tap < static_cast<int>(tapCount); ++tap)
    {
        const auto label = "Tap " + juce::String(tap + 1) + " ";
        for (const auto& [suffix, name] : { std::pair { "LowCutHz", "Low Cut" }, { "HighCutHz", "High Cut" } })
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID { getTapParameterID(tap, suffix), 1 }, label + name,
                juce::NormalisableRange<float>(0.0f, MultiTapDelay::maximumFeedbackCutHz, 0.0f, 0.35f), 0.0f,
                juce::AudioParameterFloatAttributes().withLabel("Hz")
                    .withStringFromValueFunction([](float value, int)
                    { return value <= 0.0f ? juce::String("Thru") : juce::String(value, 1) + " Hz"; })));
        layout.add(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID { getTapParameterID(tap, "LfoWave"), 1 }, label + "LFO Wave",
            juce::StringArray { "Sine", "Triangle", "Saw Up", "Saw Down" }, 0));
        juce::StringArray sources;
        for (int source = 0; source < static_cast<int>(tapCount); ++source)
            sources.add("Tap " + juce::String(source + 1));
        layout.add(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID { getTapParameterID(tap, "LfoSync"), 1 }, label + "LFO Sync", sources, tap));
    }
    for (std::size_t i = spx::symHighPass; i < spx::modFeedback; ++i)
        addSpx(static_cast<spx::Parameter>(i));
    for (const auto& info : amp::parameterInfo())
    {
        const auto index = static_cast<std::size_t>(&info - amp::parameterInfo().data());
        if (index >= amp::namEnabled) continue;
        const juce::ParameterID id { info.id, 1 };
        if (index == amp::enabled)
            layout.add(std::make_unique<SnappedBoolParameter>(id, info.name, false));
        else if (index == amp::inputTrim)
            layout.add(std::make_unique<juce::AudioParameterChoice>(
                id, info.name, juce::StringArray { "-15 dBm", "-25 dBm (+10 dB)" }, 0));
        else if (index == amp::type || index == amp::cabinet)
        {
            juce::StringArray names;
            if (index == amp::type)
                for (int i = 0; i < amp::namType; ++i) names.add(amp::typeNames()[static_cast<std::size_t>(i)]);
            else for (const auto* name : amp::cabinetNames()) names.add(name);
            layout.add(std::make_unique<juce::AudioParameterChoice>(id, info.name, names,
                                                                    static_cast<int>(info.initial)));
        }
        else
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                id, info.name, juce::NormalisableRange<float>(info.minimum, info.maximum, info.step, info.skew),
                info.initial, juce::AudioParameterFloatAttributes().withLabel(info.unit)));
    }
    layout.add(std::make_unique<SnappedBoolParameter>(
        juce::ParameterID { ampMultiChainParameterID, 1 }, "Amp Multi Series Chain", false));
    addSpx(spx::modFeedback);
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { highRatioParameterID, 1 }, "Feedback High Ratio",
        juce::NormalisableRange<float>(0.1f, 1.0f, 0.1f), 1.0f));
    for (const auto& info : comp::parameterInfo())
    {
        const auto index = static_cast<std::size_t>(&info - comp::parameterInfo().data());
        const juce::ParameterID id { info.id, 1 };
        juce::StringArray names;
        if (index == comp::ratio) for (const auto* name : comp::ratioNames()) names.add(juce::CharPointer_UTF8(name));
        if (index == comp::knee) for (const auto* name : comp::kneeNames()) names.add(name);
        if (index == comp::enabled)
            layout.add(std::make_unique<SnappedBoolParameter>(id, info.name, info.initial > 0.5f));
        else if (!names.isEmpty())
            layout.add(std::make_unique<juce::AudioParameterChoice>(id, info.name, names,
                                                                    static_cast<int>(info.initial)));
        else
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                id, info.name, juce::NormalisableRange<float>(info.minimum, info.maximum, info.step, info.skew),
                info.initial, juce::AudioParameterFloatAttributes().withLabel(info.unit)));
    }
    layout.add(std::make_unique<SnappedBoolParameter>(
        juce::ParameterID { amp::parameterInfo()[amp::namEnabled].id, 1 }, "NAM Capture", false));
    const auto& calibration = amp::parameterInfo()[amp::namInputCalDbu];
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { calibration.id, 1 }, calibration.name,
        juce::NormalisableRange<float>(calibration.minimum, calibration.maximum),
        calibration.initial, juce::AudioParameterFloatAttributes().withLabel(calibration.unit)));
    for (auto id : { trimID, outputID })
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID { id, 1 }, id == trimID ? "Patch Trim" : "Global Output",
            juce::NormalisableRange<float>(id == trimID ? -24.0f : -60.0f, 12.0f, 0.1f),
            0.0f, juce::AudioParameterFloatAttributes().withLabel("dB")));
    // Append after Global Output to preserve all existing host indices.
    for (std::size_t i = spx::pitchEngine; i < spx::parameterCount; ++i)
        addSpx(static_cast<spx::Parameter>(i));
    for (std::size_t i = amp::gateMode; i < amp::parameterCount; ++i)
    {
        const auto& info = amp::parameterInfo()[i];
        const juce::ParameterID id { info.id, 1 };
        if (i == amp::gateMode || i == amp::protection)
            layout.add(std::make_unique<juce::AudioParameterChoice>(id, info.name,
                i == amp::gateMode ? juce::StringArray{"Classic","Advanced"}
                                   : juce::StringArray{"Live","Ceiling 4x"}, 0));
        else
            layout.add(std::make_unique<juce::AudioParameterFloat>(id, info.name,
                juce::NormalisableRange<float>(info.minimum, info.maximum, info.step, info.skew),
                info.initial, juce::AudioParameterFloatAttributes().withLabel(info.unit)));
    }
    return layout;
}

juce::Result MagicFootAudioProcessor::loadNamFile(const juce::File& file)
{
    if (!file.hasFileExtension("nam"))
        return juce::Result::fail("Please select a .nam capture.");
    const auto error = ampEngine.capture().load({ file.getFullPathName().toStdString(), {}, {} });
    refreshLatency();
    if (!error.empty()) return juce::Result::fail(juce::String::fromUTF8(error.c_str()));
    auto* cabinet = parameters.getParameter(amp::parameterInfo()[amp::cabinet].id);
    cabinet->beginChangeGesture();
    cabinet->setValueNotifyingHost(cabinet->convertTo0to1(0));
    cabinet->endChangeGesture();
    updateHostDisplay(juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
    return juce::Result::ok();
}

juce::ValueTree MagicFootAudioProcessor::getNamState(const juce::File& relativeTo) const
{
    const auto capture = ampEngine.capture().state();
    juce::ValueTree state(namStateType);
    const auto path = juce::String::fromUTF8(capture.path.c_str());
    state.setProperty("path", path, nullptr);
    auto relativePath = juce::String::fromUTF8(capture.relativePath.c_str());
    if (path.isNotEmpty())
        relativePath = juce::File(path).getRelativePathFrom(
            relativeTo == juce::File() ? juce::File::getCurrentWorkingDirectory() : relativeTo);
    state.setProperty("relativePath", relativePath, nullptr);
    state.setProperty("json", juce::String::fromUTF8(capture.json.c_str()), nullptr);
    return state;
}

void MagicFootAudioProcessor::restoreNamState(const juce::ValueTree& state, const juce::File& relativeTo)
{
    auto relativePath = state.getProperty("relativePath").toString();
    if (relativePath.isNotEmpty())
        relativePath = (relativeTo == juce::File() ? juce::File::getCurrentWorkingDirectory() : relativeTo)
                           .getChildFile(relativePath).getFullPathName();
    ampEngine.capture().restore({ state.getProperty("path").toString().toStdString(),
                                 relativePath.toStdString(), state.getProperty("json").toString().toStdString() });
    pendingOfflineStateSnap.store(true, std::memory_order_release);
}

juce::String MagicFootAudioProcessor::getNamStatus() const
{
    return juce::String::fromUTF8(ampEngine.capture().status().c_str());
}

juce::String MagicFootAudioProcessor::getNamPath() const
{
    return juce::String::fromUTF8(ampEngine.capture().path().c_str());
}

MultiTapDelay::Parameters MagicFootAudioProcessor::getCurrentParameters() const
{
    MultiTapDelay::Parameters current;
    current.mix = midiMap.read(MidiLearn::delayOn) >= 0.5f
        ? midiMap.read(MidiLearn::mix) : 0.0f;
    current.feedback = midiMap.read(MidiLearn::feedback);
    current.routing = static_cast<MultiTapDelay::Routing>(
        static_cast<int>(routingParameter->load(std::memory_order_relaxed)));
    current.feedbackLowCutHz = lowCutParameter->load(std::memory_order_relaxed);
    current.feedbackHighCutHz = highCutParameter->load(std::memory_order_relaxed);
    current.feedbackHighRatio = highRatioParameter->load(std::memory_order_relaxed);

    for (std::size_t tap = 0; tap < tapCount; ++tap)
    {
        current.taps[tap].enabled = tapEnabledParameters[tap]->load(
            std::memory_order_relaxed) >= 0.5f;
        current.taps[tap].delayMilliseconds = tapTimeParameters[tap]->load(
            std::memory_order_relaxed);
        current.taps[tap].level = tapLevelParameters[tap]->load(
            std::memory_order_relaxed);
        current.taps[tap].pan = tapPanParameters[tap]->load(
            std::memory_order_relaxed);
        current.taps[tap].feedback = tapFeedbackParameters[tap]->load(
            std::memory_order_relaxed);
        current.taps[tap].lfoRateHz = lfoExtendedRangeParameter->load(std::memory_order_relaxed) >= 0.5f
            ? tapLfoExtendedRateParameters[tap]->load(std::memory_order_relaxed)
            : tapLfoRateParameters[tap]->load(std::memory_order_relaxed);
        current.taps[tap].lfoDepthMilliseconds = tapLfoDepthParameters[tap]->load(
            std::memory_order_relaxed);
        current.taps[tap].lfoPhaseDegrees = tapLfoPhaseParameters[tap]->load(
            std::memory_order_relaxed);
        current.taps[tap].lowCutHz = tapLowCutParameters[tap]->load(std::memory_order_relaxed);
        current.taps[tap].highCutHz = tapHighCutParameters[tap]->load(std::memory_order_relaxed);
        current.taps[tap].lfoWaveform = static_cast<MultiTapDelay::Waveform>(
            static_cast<int>(tapLfoWaveParameters[tap]->load(std::memory_order_relaxed)));
        current.taps[tap].lfoSyncTap = static_cast<int>(tapLfoSyncParameters[tap]->load(std::memory_order_relaxed));
    }

    return current;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MagicFootAudioProcessor();
}
