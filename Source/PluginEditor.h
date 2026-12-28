#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "AmpEditor.h"
#include "PluginProcessor.h"
#include "MidiPanel.h"
#include "PolledAttachments.h"
#include "SpxEditor.h"
#include "UserPresets.h"
#include "MagicFootLookAndFeel.h"

#include <array>
#include <memory>
#include <vector>

class MagicFootAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                            private juce::Timer
{
public:
    explicit MagicFootAudioProcessorEditor(MagicFootAudioProcessor& processor,
                                           juce::File presetDirectory = UserPresets::defaultDirectory());
    ~MagicFootAudioProcessorEditor() override;

    void paint(juce::Graphics& graphics) override;
    void resized() override;
    void loadPatchFile(const juce::File& file);

private:
    class EditingContent final : public juce::Component
    {
    public:
        explicit EditingContent(MagicFootAudioProcessorEditor& owner) : owner(owner) {}
        void paint(juce::Graphics& graphics) override;
    private:
        MagicFootAudioProcessorEditor& owner;
    };
    void paintDelayEditor(juce::Graphics& graphics);
    void resizeForEditing();
    EditingContent editingContent;
    juce::Viewport editingViewport;

    class Footswitch : public juce::ToggleButton
    {
    public:
        using juce::ToggleButton::ToggleButton;
        void paint(juce::Graphics& graphics) override;
    };

    using SliderAttachment = PolledSliderAttachment;
    using ButtonAttachment = PolledButtonAttachment;
    using ComboBoxAttachment = PolledComboBoxAttachment;

    void timerCallback() override;
    void showDelayEditor(bool show);
    void showTapShapePage(bool show);
    void showSpxEditor() { showModulePage(false); }
    void showModulePage(bool amp);
    void refreshSpxOverview();
    void rebuildPresetSelector();
    void capturePresetSelection(int selectedId);
    void refreshPresetSelection();
    void storePresetBrowserState();
    void restorePresetBrowserState();
    void savePresetAs();
    void paintModuleOverview(juce::Graphics& graphics);

    MagicFootAudioProcessor& processor;
    ParameterLinkPoller attachmentPoller;
    std::array<juce::Slider, 2> levelSliders;
    std::array<std::unique_ptr<SliderAttachment>, 2> levelLinks;
    std::array<float, 2> meterDb { -60, -60 };
    UserPresets userPresets;
    MagicFootLookAndFeel knobLookAndFeel;
    bool editingDelay = false;
    bool editingSpx = false;
    SpxEditor spxEditor;
    bool editingAmp = false;
    AmpEditor ampEditor;
    juce::TextButton editAmpButton { "EDIT AMP / DIST" };
    juce::ToggleButton ampEnabledToggle { "Amp / Dist On" }, ampChainToggle { "Mod > Dly > Rev" };
    std::unique_ptr<ButtonAttachment> ampEnabledAttachment, ampChainAttachment;
    std::atomic<float>* ampEnabledValue = nullptr;
    std::atomic<float>* ampMultiChainValue = nullptr;
    bool delayCardActive = false, spxCardActive = false, ampCardActive = false;
    bool overviewUsesCombinedFeedback = false;
    // DUAL-EFFECT PARALLEL / SERIES select spxCombinedRouting 1 / 2; clicking the active one returns to 0.
    std::array<juce::TextButton, 2> routingModeButtons;
    juce::RangedAudioParameter* combinedRoutingParameter = nullptr;
    std::atomic<float>* combinedRoutingValue = nullptr;
    juce::TextButton editSpxButton { "EDIT SPX" };
    juce::Component delayControls;
    juce::TextButton editDelayButton { "EDIT DELAY" };
    juce::TextButton backButton { "< MODULES" };
    Footswitch delayEnabledButton { "Delay" };
    Footswitch ampEnabledButton { "Amp / Dist" };
    std::unique_ptr<ButtonAttachment> delayEnabledAttachment;
    std::unique_ptr<ButtonAttachment> ampEnabledFootswitchAttachment;
    std::atomic<float>* delayEnabledValue = nullptr;
    std::array<Footswitch, 2> spxEnabledButtons;
    Footswitch rackBypassButton { "Rack Bypass" };
    juce::RangedAudioParameter* rackBypassParameter = nullptr;
    std::atomic<float>* rackBypassValue = nullptr;
    juce::ToggleButton moduleEnabledToggle;
    juce::Label miniPatchLabel;
    juce::TextButton midiButton {"MIDI LEARN"};
    MidiPanel midiPanel { processor.midiMap };
    unsigned lastMidiActivity = 0;
    int midiFlash = 0;
    juce::TextButton tapMainPageButton { "TAPS 1-8" };
    std::array<juce::Slider, 3> overviewKnobs;
    std::array<juce::RangedAudioParameter*, 3> overviewKnobParameters {};
    std::array<std::atomic<float>*, 3> overviewKnobValues {};
    std::array<bool, 3> overviewKnobDragging {};
    std::array<juce::RangedAudioParameter*, 2> spxEnabledParameters {};
    std::array<std::atomic<float>*, 2> spxEnabledValues {};
    juce::Component routingPreviews;
    juce::Label routingPreviewHeading;
    std::array<juce::Label, 3> routingPreviewTitles;
    std::array<juce::Label, 3> routingPreviewDescriptions;
    juce::Slider mixSlider;
    juce::Slider feedbackSlider;
    juce::ComboBox routingSelector;
    juce::Slider feedbackLowCutSlider, feedbackHighCutSlider;
    std::unique_ptr<ComboBoxAttachment> routingAttachment;
    std::unique_ptr<SliderAttachment> lowCutAttachment, highCutAttachment;
    juce::Label titleLabel;
    juce::Label subtitleLabel;
    std::array<juce::ToggleButton, MagicFootAudioProcessor::tapCount> tapEnabledButtons;
    std::array<juce::Slider, MagicFootAudioProcessor::tapCount> tapTimeSliders;
    std::array<juce::Slider, MagicFootAudioProcessor::tapCount> tapLevelSliders;
    std::array<juce::Slider, MagicFootAudioProcessor::tapCount> tapPanSliders;
    std::array<juce::Slider, MagicFootAudioProcessor::tapCount> tapFeedbackSliders;
    std::array<std::array<juce::Slider, 3>, MagicFootAudioProcessor::tapCount> tapLfoSliders;
    std::array<juce::Slider, MagicFootAudioProcessor::tapCount> tapLowCutSliders;
    std::array<juce::Slider, MagicFootAudioProcessor::tapCount> tapHighCutSliders;
    std::array<juce::ComboBox, MagicFootAudioProcessor::tapCount> tapLfoWaveSelectors;
    std::array<juce::ComboBox, MagicFootAudioProcessor::tapCount> tapLfoSyncSelectors;
    std::unique_ptr<SliderAttachment> mixAttachment;
    std::unique_ptr<SliderAttachment> feedbackAttachment;
    std::array<std::unique_ptr<SliderAttachment>, MagicFootAudioProcessor::tapCount>
        tapLowCutAttachments;
    std::array<std::unique_ptr<SliderAttachment>, MagicFootAudioProcessor::tapCount>
        tapHighCutAttachments;
    std::array<std::unique_ptr<ComboBoxAttachment>, MagicFootAudioProcessor::tapCount>
        tapLfoWaveAttachments;
    std::array<std::unique_ptr<ComboBoxAttachment>, MagicFootAudioProcessor::tapCount>
        tapLfoSyncAttachments;
    juce::TextButton tapShapePageButton { "TAP FILTERS / LFO" };
    bool showingTapShapePage = false;
    juce::TextButton loadBankButton { "LOAD PATCHES" };
    juce::TextButton savePresetButton { "SAVE AS" };
    juce::ComboBox patchSelector;
    juce::Label patchStatusLabel;
    std::unique_ptr<juce::FileChooser> fileChooser;
    std::vector<Ub99Bank::Patch> patchBank;
    std::vector<std::size_t> supportedPatchIndices;
    // patchBank holds the imported patches followed by the built-in factory patches.
    std::size_t importedPatchCount = 0;
    void setPatchBank(std::vector<Ub99Bank::Patch> imported);
    juce::Array<juce::File> userPresetFiles;
    std::vector<float> selectedPresetValues;
    juce::String selectedPresetName;
    int lastSelectedPresetId = 0;
    bool presetModified = false;
    unsigned int presetBrowserRevision = 0;
    std::array<std::unique_ptr<ButtonAttachment>, MagicFootAudioProcessor::tapCount>
        tapEnabledAttachments;
    std::array<std::unique_ptr<SliderAttachment>, MagicFootAudioProcessor::tapCount>
        tapTimeAttachments;
    std::array<std::unique_ptr<SliderAttachment>, MagicFootAudioProcessor::tapCount>
        tapLevelAttachments;
    std::array<std::unique_ptr<SliderAttachment>, MagicFootAudioProcessor::tapCount>
        tapPanAttachments;
    std::array<std::unique_ptr<SliderAttachment>, MagicFootAudioProcessor::tapCount>
        tapFeedbackAttachments;
    std::array<std::array<std::unique_ptr<SliderAttachment>, 3>, MagicFootAudioProcessor::tapCount>
        tapLfoAttachments;
    juce::ToggleButton lfoRangeButton { "LFO hardware range (40 Hz)" };
    std::unique_ptr<ButtonAttachment> lfoRangeAttachment;
    std::atomic<float>* lfoRangeValue = nullptr;
    bool showingExtendedLfoRate = false;
    void updateLfoRateAttachments();
    std::array<std::atomic<float>*, MagicFootAudioProcessor::tapCount> tapTimeValues {};
    std::array<std::atomic<float>*, MagicFootAudioProcessor::tapCount> tapLevelValues {};
    std::array<std::atomic<float>*, MagicFootAudioProcessor::tapCount> tapPanValues {};

    void chooseUb99Bank();
    void loadSelectedPatch();
};
