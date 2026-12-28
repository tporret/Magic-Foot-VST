#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "Ub99Bank.h"
#include "MidiLearn.h"
#include "dsp/AmpEngine.h"
#include "dsp/MultiTapDelay.h"
#include "dsp/SpxEffects.h"
#include "dsp/InputCheck.h"
#include "dsp/Ceiling.h"

#include <array>
#include <atomic>
#include <memory>
#include <vector>

class MagicFootAudioProcessor final : public juce::AudioProcessor,
                                      private juce::AudioProcessorParameter::Listener,
                                      private juce::Timer
{
public:
    static constexpr auto trimID = "patchTrimDb";
    static constexpr auto outputID = "globalOutputDb";
    std::atomic<float> inputPeak { 0 }, outputPeak { 0 };
    void setFactoryTrim(std::size_t index);

    static constexpr std::size_t tapCount = MultiTapDelay::tapCount;
    static constexpr auto delayEnabledParameterID = "delayEnabled";
    static constexpr auto rackBypassParameterID = "rackBypass";
    static constexpr auto routingParameterID = "delayRouting";
    static constexpr auto lowCutParameterID = "feedbackLowCutHz";
    static constexpr auto highCutParameterID = "feedbackHighCutHz";
    static constexpr auto lfoExtendedRangeParameterID = "tapLfoExtendedRange";
    // AMP / DIST MULTI series chain: Amp -> Modulation -> Delay -> Reverb (when combined routing is off).
    static constexpr auto ampMultiChainParameterID = "ampMultiChain";
    // MULTI "Delay High": feedback high-frequency ratio (1.0 = flat).
    static constexpr auto highRatioParameterID = "feedbackHighRatio";
    static constexpr auto importStateType = "UB99Import";
    static constexpr auto presetBrowserStateType = "PresetBrowser";
    static constexpr auto namStateType = "NAMCapture";

    MagicFootAudioProcessor();
    ~MagicFootAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer,
                              juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    double getTailLengthSeconds() const override;
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destinationData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    static juce::String getTapParameterID(int tapIndex, const juce::String& suffix);
    // provisionalFields receives the imported fields whose scaling is PROVISIONAL_APPROX.
    bool applyUb99Patch(const Ub99Bank::Patch& patch,
                        juce::StringArray* provisionalFields = nullptr);
    bool applySpxPatch(const Ub99Bank::Patch& patch, std::string& error);
    bool applyCombinedPatch(const Ub99Bank::Patch& patch, std::string& error,
                            juce::StringArray* provisionalFields = nullptr);
    // Amp / Distortion front end; MULTI patches also load modulation, delay and reverb and
    // enable the series chain, the single-effect algorithms disable the delay and SPX modules.
    bool applyAmpPatch(const Ub99Bank::Patch& patch, std::string& error,
                       juce::StringArray* provisionalFields = nullptr);
    bool applySongFactoryPreset(std::size_t index, std::string& error);

    // Raw UB99 values plus per-field isUserModified flags; invalid tree when nothing was imported.
    juce::ValueTree getImportState() const;
    // Re-derives unmodified fields from their raw values; an invalid tree clears the metadata.
    void restoreImportState(const juce::ValueTree& importState);
    // key is namespaced by submodule, e.g. "dly.tap1.depth", "dly.highPass", "rev.time".
    bool isImportedFieldUserModified(const juce::String& key) const;
    static juce::String getImportedParameterID(int tapIndex, Ub99Bank::Field field);
    // MULTI compressor gain reduction (dB, >= 0) from the last processed block.
    float getCompressorGainReductionDb() const { return compGainReductionDb.load(std::memory_order_relaxed); }
    std::atomic<float>& getCompressorGainReductionMeter() { return compGainReductionDb; }
    // Applies a pending modulation-mode default on the message thread.
    void flushPendingModeDefaults() { timerCallback(); }

    juce::ValueTree getPresetBrowserState() const;
    unsigned int setPresetBrowserState(const juce::ValueTree& state);
    unsigned int getPresetBrowserRevision() const { return presetBrowserRevision.load(); }
    juce::Result loadNamFile(const juce::File& file);
    juce::ValueTree getNamState(const juce::File& relativeTo = {}) const;
    void restoreNamState(const juce::ValueTree& state, const juce::File& relativeTo = {});
    MidiLearn midiMap;
    amp::InputCheck inputCheck;
    float gateMeter() const { return gateMeterGain.load(std::memory_order_relaxed); }
    float protectionMeter() const { return limiterMeterGain.load(std::memory_order_relaxed); }
    juce::String getNamStatus() const;
    juce::String getNamPath() const;

    juce::AudioProcessorValueTreeState parameters;

private:
    std::atomic<float> *trimDb = nullptr;
    juce::SmoothedValue<float> outputGain;
    mastering::Ceiling studioLimiter;
    bool useStudio = false;
    std::atomic<float> gateMeterGain {1}, limiterMeterGain {1};
    float blockGain = 1;
    bool studioSelected() const noexcept { return ampParameters[amp::protection]->load() > 0.5f; }
    float peakGain = 1, releaseStep = 0;
    void renderRack(juce::AudioBuffer<float>&);
    void finishRack(juce::AudioBuffer<float>&);

    mutable juce::CriticalSection presetBrowserLock;
    juce::ValueTree presetBrowserState { presetBrowserStateType };
    std::atomic<unsigned int> presetBrowserRevision { 0 };

    struct ImportedField
    {
        juce::String key, parameterID;
        int tap = -1;
        Ub99Bank::Field field = Ub99Bank::Field::speed;
        int algorithm = 0;
        Ub99Bank::RawValue raw;
        int parameterIndex = -1;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void parameterValueChanged(int parameterIndex, float newValue) override;
    void parameterGestureChanged(int, bool) override {}
    void timerCallback() override;
    void collectMidiControls(const juce::MidiBuffer& midiMessages) noexcept;
    // Replaces the import metadata; untouched fields start unmodified.
    void recordImport(const juce::String& patchName, int algorithm, const Ub99Bank::RawFields& fields,
                      const MultiTapDelay::Parameters* taps, juce::StringArray* provisionalFields);
    void setImportedParameter(const juce::String& parameterID, float value);
    void processRack(juce::AudioBuffer<float>& buffer);
    MultiTapDelay::Parameters getCurrentParameters() const;

    std::vector<ImportedField> importedFields;
    // Indexed by AudioProcessorParameter index; written from any thread on parameter change.
    std::unique_ptr<std::atomic<bool>[]> parameterModified;
    int trackedParameterCount = 0;
    std::atomic<int> suppressEditTracking { 0 };
    MultiTapDelay delay;
    spx::Effects spxEffects;
    spx::Effects combinedReverb, combinedModulation;
    juce::SmoothedValue<float> combinedDelayLevel, combinedReverbLevel;
    juce::SmoothedValue<float> rackActive;
    amp::DryAlignment dryAlignment;
    int namDelay() const noexcept;
    void refreshLatency();
    std::array<std::atomic<float>*, spx::parameterCount> spxParameters {};
    spx::Values getSpxParameters() const;
    amp::Engine ampEngine;
    std::array<std::atomic<float>*, amp::parameterCount> ampParameters {};
    amp::Values getAmpParameters() const;
    std::array<std::atomic<float>*, comp::parameterCount> compParameters {};
    comp::Values getCompParameters() const;
    std::atomic<float> compGainReductionDb { 0 };
    std::atomic<bool> pendingOfflineStateSnap { false };
    int modModeParameterIndex = -1;
    std::atomic<bool> modModeChangedByUser { false };
    std::atomic<float>* routingParameter = nullptr;
    std::atomic<float>* lowCutParameter = nullptr;
    std::atomic<float>* highCutParameter = nullptr;
    std::atomic<float>* ampMultiChainParameter = nullptr;
    std::atomic<float>* highRatioParameter = nullptr;
    std::array<std::atomic<float>*, tapCount> tapEnabledParameters {};
    std::array<std::atomic<float>*, tapCount> tapTimeParameters {};
    std::array<std::atomic<float>*, tapCount> tapLevelParameters {};
    std::array<std::atomic<float>*, tapCount> tapPanParameters {};
    std::array<std::atomic<float>*, tapCount> tapFeedbackParameters {};
    std::array<std::atomic<float>*, tapCount> tapLfoRateParameters {};
    std::array<std::atomic<float>*, tapCount> tapLfoExtendedRateParameters {};
    std::atomic<float>* lfoExtendedRangeParameter = nullptr;
    std::array<std::atomic<float>*, tapCount> tapLfoDepthParameters {};
    std::array<std::atomic<float>*, tapCount> tapLfoPhaseParameters {};
    std::array<std::atomic<float>*, tapCount> tapLowCutParameters {};
    std::array<std::atomic<float>*, tapCount> tapHighCutParameters {};
    std::array<std::atomic<float>*, tapCount> tapLfoWaveParameters {};
    std::array<std::atomic<float>*, tapCount> tapLfoSyncParameters {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MagicFootAudioProcessor)
};
