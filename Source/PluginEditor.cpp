#include "PluginEditor.h"

#include "PluginProcessor.h"
#include "SpxPresets.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr int moduleColumnOffsetX = 616;
constexpr int moduleColumnOffsetY = -392;
}

void MagicFootAudioProcessorEditor::Footswitch::paint(juce::Graphics& g)
{
    if (getHeight() < 55)
    {
        const auto cy = static_cast<float>(getHeight()) * 0.5f;
        g.setColour(MagicFootTheme::charcoal);
        g.fillEllipse(3, cy - 6, 12, 12);
        g.setColour(getToggleState() ? juce::Colour(0xffff584c) : juce::Colour(0xff57242c));
        g.fillEllipse(5, cy - 4, 8, 8);
        g.setColour(MagicFootTheme::charcoal);
        g.setFont(MagicFootTheme::mono());
        g.drawFittedText(getButtonText().toUpperCase(), 21, 0, getWidth() - 21, getHeight(),
                         juce::Justification::centredLeft, 2);
        return;
    }

    const auto centre = static_cast<float>(getWidth()) * 0.5f;
    const auto active = getToggleState();
    const auto led = juce::Rectangle<float>(centre - 4.0f, 4.0f, 8.0f, 8.0f);
    g.setColour(active ? juce::Colour(0xffff3028) : juce::Colour(0xff5d181b));
    if (active)
        g.fillEllipse(led.expanded(3.0f).withCentre(led.getCentre()));
    g.setColour(active ? juce::Colour(0xffff7466) : juce::Colour(0xff521519));
    g.fillEllipse(led);
    g.setColour(juce::Colour(0xff351015));
    g.drawEllipse(led, 1.0f);

    const auto diameter = juce::jmin(48.0f, static_cast<float>(getHeight()) - 42.0f);
    const auto ring = juce::Rectangle<float>(centre - diameter * 0.5f, 17.0f, diameter, diameter);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xfff8f6e8), ring.getX(), ring.getY(),
                                           juce::Colour(0xff615b53), ring.getRight(), ring.getBottom(), false));
    g.fillEllipse(ring);
    g.setColour(juce::Colour(0xff383532));
    g.drawEllipse(ring, 1.5f);
    auto inner = ring.reduced(5.0f);
    g.setGradientFill(juce::ColourGradient(getState() == buttonDown ? juce::Colour(0xff656761) : juce::Colour(0xffbbbdb3),
                                           inner.getX(), inner.getY(),
                                           juce::Colour(0xff303333), inner.getRight(), inner.getBottom(), false));
    g.fillEllipse(inner);
    g.setColour(juce::Colour(0xfff9f5e8));
    g.drawEllipse(inner.reduced(2.0f), 1.0f);
    g.setColour(juce::Colour(0xff241d2a));
    g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    g.drawFittedText(getButtonText().toUpperCase(), 0, static_cast<int>(ring.getBottom()) + 3,
                     getWidth(), getHeight() - static_cast<int>(ring.getBottom()) - 3,
                     juce::Justification::centredTop, 2);
}

MagicFootAudioProcessorEditor::MagicFootAudioProcessorEditor(MagicFootAudioProcessor& processor,
                                                             juce::File presetDirectory)
    : AudioProcessorEditor(processor),
      editingContent(*this),
      processor(processor),
      userPresets(processor, std::move(presetDirectory)),
      spxEditor(processor.parameters),
      ampEditor(processor.parameters, &processor.getCompressorGainReductionMeter(), &processor)
{
    setLookAndFeel(&knobLookAndFeel);
    miniPatchLabel.setName("Active Patch");
    miniPatchLabel.setFont(MagicFootTheme::mono(12.0f));
    miniPatchLabel.setColour(juce::Label::backgroundColourId, MagicFootTheme::lime);
    miniPatchLabel.setColour(juce::Label::textColourId, MagicFootTheme::lcdInk);
    addChildComponent(miniPatchLabel);
    addChildComponent(moduleEnabledToggle);
    moduleEnabledToggle.onClick = [this]
    {
        auto* parameter = editingAmp ? this->processor.parameters.getParameter(amp::parameterInfo()[amp::enabled].id)
            : editingDelay ? this->processor.parameters.getParameter(MagicFootAudioProcessor::delayEnabledParameterID)
            : spxEnabledParameters[spxEditor.getPage() == 1 ? 1 : 0];
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(moduleEnabledToggle.getToggleState() ? 1.0f : 0.0f);
        parameter->endChangeGesture();
    };
    titleLabel.setText("MAGICFOOT", juce::dontSendNotification);
    titleLabel.setFont(juce::Font(juce::FontOptions(28.0f, juce::Font::bold)));
    titleLabel.setColour(juce::Label::textColourId, juce::Colour(0xfff1f3f5));
    addAndMakeVisible(titleLabel);

    subtitleLabel.setFont(juce::Font(juce::FontOptions(13.0f)));
    subtitleLabel.setColour(juce::Label::textColourId, juce::Colour(0xff8f9ba6));
    addAndMakeVisible(subtitleLabel);

    delayControls.setInterceptsMouseClicks(false, true);
    editingContent.addChildComponent(delayControls);
    for (auto* button : { &editDelayButton, &editSpxButton, &backButton })
    {
        button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff26363b));
        button->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd5dde3));
        addChildComponent(*button);
    }
    editDelayButton.onClick = [this] { showDelayEditor(true); };
    backButton.onClick = [this] { showDelayEditor(false); };
    editSpxButton.onClick = [this] { showSpxEditor(); };
    editingContent.addChildComponent(spxEditor);
    editingContent.addChildComponent(ampEditor);
    delayEnabledButton.setTitle("8-Tap Modulated Delay Enabled");
    delayEnabledButton.setTooltip("Switch between the delay and dry signal without changing tap settings");
    delayEnabledButton.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffd5dde3));
    delayEnabledButton.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff62e0bd));
    addAndMakeVisible(delayEnabledButton);
    delayEnabledValue = processor.parameters.getRawParameterValue(
        MagicFootAudioProcessor::delayEnabledParameterID);
    delayEnabledAttachment = std::make_unique<ButtonAttachment>(
        attachmentPoller, processor.parameters, MagicFootAudioProcessor::delayEnabledParameterID, delayEnabledButton);
    ampEnabledButton.setTitle("Amp / Distortion Enabled");
    ampEnabledButton.setTooltip("Enable or bypass the amp / distortion stage and its pre/post EQ.");
    ampEnabledButton.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffd5dde3));
    ampEnabledButton.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff62e0bd));
    addChildComponent(ampEnabledButton);
    ampEnabledFootswitchAttachment = std::make_unique<ButtonAttachment>(
        attachmentPoller, processor.parameters, amp::parameterInfo()[amp::enabled].id, ampEnabledButton);

    for (std::size_t i = 0; i < levelSliders.size(); ++i)
    {
        auto& slider = levelSliders[i];
        slider.setName(i == 0 ? "Patch Trim" : "Global Output");
        slider.setTooltip(i == 0 ? "Saved with this patch. Double-click for 0 dB."
                                 : "Stays fixed across patches. Double-click for 0 dB.");
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 78, 24);
        slider.setTextValueSuffix(" dB");
        levelLinks[i] = std::make_unique<SliderAttachment>(attachmentPoller, processor.parameters,
            i == 0 ? MagicFootAudioProcessor::trimID : MagicFootAudioProcessor::outputID, slider);
        addChildComponent(slider);
    }
    rackBypassButton.setTitle("Rack Bypass");
    rackBypassButton.setTooltip("Bypass the entire rack; red means bypassed");
    rackBypassParameter = processor.parameters.getParameter(MagicFootAudioProcessor::rackBypassParameterID);
    rackBypassValue = processor.parameters.getRawParameterValue(MagicFootAudioProcessor::rackBypassParameterID);
    rackBypassButton.onClick = [this]
    {
        rackBypassParameter->beginChangeGesture();
        rackBypassParameter->setValueNotifyingHost(rackBypassButton.getToggleState() ? 1.0f : 0.0f);
        rackBypassParameter->endChangeGesture();
    };
    addChildComponent(rackBypassButton);

    constexpr spx::Parameter spxEnableIds[] { spx::modEnabled, spx::revEnabled };
    constexpr const char* spxEnableLabels[] { "Modulation / Pitch", "Reverb" };
    for (std::size_t i = 0; i < spxEnabledButtons.size(); ++i)
    {
        auto& button = spxEnabledButtons[i];
        button.setButtonText(spxEnableLabels[i]);
        button.setTitle(juce::String("SPX ") + spxEnableLabels[i] + " Enabled");
        button.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffd5dde3));
        button.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff62e0bd));
        const auto* id = spx::parameterInfo()[spxEnableIds[i]].id;
        spxEnabledParameters[i] = processor.parameters.getParameter(id);
        spxEnabledValues[i] = processor.parameters.getRawParameterValue(id);
        button.onClick = [this, i]
        {
            auto* parameter = spxEnabledParameters[i];
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(spxEnabledButtons[i].getToggleState() ? 1.0f : 0.0f);
            parameter->endChangeGesture();
        };
        addChildComponent(button);
    }

    const char* knobIds[] { "mix", "feedback", spx::parameterInfo()[spx::revMix].id };
    const char* knobNames[] { "Delay Mix", "Delay Feedback", "Reverb Mix" };
    for (std::size_t i = 0; i < overviewKnobs.size(); ++i)
    {
        auto& knob = overviewKnobs[i];
        knob.setName(knobNames[i]);
        knob.setTitle(knobNames[i]);
        knob.setTooltip(knobNames[i]);
        knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        knob.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
        knob.setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xfff3f1e5));
        knob.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff36383a));
        knob.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        knob.setLookAndFeel(&knobLookAndFeel);
        overviewKnobParameters[i] = processor.parameters.getParameter(knobIds[i]);
        overviewKnobValues[i] = processor.parameters.getRawParameterValue(knobIds[i]);
        const auto range = overviewKnobParameters[i]->getNormalisableRange();
        knob.setNormalisableRange(juce::NormalisableRange<double>(
            range.start, range.end, range.interval, range.skew, range.symmetricSkew));
        knob.setNumDecimalPlacesToDisplay(i == 2 ? 0 : 3);
        if (i == 2) knob.setTextValueSuffix(" %");
        knob.onDragStart = [this, i]
        {
            overviewKnobDragging[i] = true;
            overviewKnobParameters[i]->beginChangeGesture();
        };
        knob.onValueChange = [this, i]
        {
            auto* parameter = overviewKnobParameters[i];
            if (!overviewKnobDragging[i]) parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(overviewKnobs[i].getValue())));
            if (!overviewKnobDragging[i]) parameter->endChangeGesture();
        };
        knob.onDragEnd = [this, i]
        {
            overviewKnobParameters[i]->endChangeGesture();
            overviewKnobDragging[i] = false;
        };
        addChildComponent(knob);
    }

    routingPreviews.setInterceptsMouseClicks(false, true);
    addChildComponent(routingPreviews);
    routingPreviewHeading.setText("ROUTING MODES / CLICK TO SELECT", juce::dontSendNotification);
    routingPreviewHeading.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    routingPreviewHeading.setColour(juce::Label::textColourId, juce::Colour(0xff8f9ba6));
    routingPreviews.addAndMakeVisible(routingPreviewHeading);

    editAmpButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff26363b));
    editAmpButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd5dde3));
    editAmpButton.onClick = [this] { showModulePage(true); };
    routingPreviews.addAndMakeVisible(editAmpButton);
    ampEnabledToggle.setTooltip("Amp / distortion front end on or off");
    ampChainToggle.setTooltip("AMP / DIST MULTI series chain: amp -> modulation -> delay -> reverb");
    for (auto* toggle : { &ampEnabledToggle, &ampChainToggle })
    {
        toggle->setColour(juce::ToggleButton::textColourId, juce::Colour(0xffd5dde3));
        toggle->setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff62e0bd));
        routingPreviews.addAndMakeVisible(*toggle);
    }
    ampEnabledAttachment = std::make_unique<ButtonAttachment>(
        attachmentPoller, processor.parameters, amp::parameterInfo()[amp::enabled].id, ampEnabledToggle);
    ampChainAttachment = std::make_unique<ButtonAttachment>(
        attachmentPoller, processor.parameters, MagicFootAudioProcessor::ampMultiChainParameterID, ampChainToggle);
    ampEnabledValue = processor.parameters.getRawParameterValue(amp::parameterInfo()[amp::enabled].id);
    ampMultiChainValue = processor.parameters.getRawParameterValue(
        MagicFootAudioProcessor::ampMultiChainParameterID);
    ampChainToggle.onClick = [this]
    {
        if (ampChainToggle.getToggleState())
        {
            auto* parameter = this->processor.parameters.getParameter(
                spx::parameterInfo()[spx::combinedRouting].id);
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(0.0f));
            parameter->endChangeGesture();
        }
        refreshSpxOverview();
    };

    const auto* combinedID = spx::parameterInfo()[spx::combinedRouting].id;
    combinedRoutingParameter = processor.parameters.getParameter(combinedID);
    combinedRoutingValue = processor.parameters.getRawParameterValue(combinedID);
    constexpr const char* routingModeNames[] { "Dual-Effect Parallel Routing", "Dual-Effect Series Routing" };
    for (std::size_t i = 0; i < routingModeButtons.size(); ++i)
    {
        auto& button = routingModeButtons[i];
        button.setName(routingModeNames[i]);
        button.setTitle(routingModeNames[i]);
        button.setTooltip("Select this routing mode; click again to return to normal routing");
        button.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff292135));
        button.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff3f6b60));
        button.onClick = [this, i]
        {
            const auto mode = static_cast<float>(i + 1);
            const auto next = std::abs(combinedRoutingValue->load() - mode) < 0.5f ? 0.0f : mode;
            if (next > 0.5f)
            {
                auto* chainParameter = this->processor.parameters.getParameter(
                    MagicFootAudioProcessor::ampMultiChainParameterID);
                chainParameter->beginChangeGesture();
                chainParameter->setValueNotifyingHost(chainParameter->convertTo0to1(0.0f));
                chainParameter->endChangeGesture();
            }
            combinedRoutingParameter->beginChangeGesture();
            combinedRoutingParameter->setValueNotifyingHost(combinedRoutingParameter->convertTo0to1(next));
            combinedRoutingParameter->endChangeGesture();
            refreshSpxOverview();
        };
        button.setClickingTogglesState(false);
        routingPreviews.addAndMakeVisible(button);
    }

    constexpr const char* previewTitles[] {
        "DIST MULTI / AMP MULTI", "DUAL-EFFECT PARALLEL", "DUAL-EFFECT SERIES"
    };
    constexpr const char* previewDescriptions[] {
        "Gate -> Pre-EQ -> Amp / Dist -> Post-EQ -> Cab",
        "Delay + Reverb mixed in parallel",
        "Delay feeds Reverb in series"
    };
    for (std::size_t i = 0; i < routingPreviewTitles.size(); ++i)
    {
        auto& title = routingPreviewTitles[i];
        title.setText(previewTitles[i], juce::dontSendNotification);
        title.setFont(juce::Font(juce::FontOptions(i == 0 ? 22.0f : 13.0f, juce::Font::bold)));
        title.setColour(juce::Label::textColourId, juce::Colour(i == 0 ? 0xfff1f3f5 : 0xffd5dde3));
        title.setInterceptsMouseClicks(false, false);
        routingPreviews.addAndMakeVisible(title);

        auto& description = routingPreviewDescriptions[i];
        description.setText(previewDescriptions[i], juce::dontSendNotification);
        description.setFont(juce::Font(juce::FontOptions(13.0f)));
        description.setColour(juce::Label::textColourId, juce::Colour(0xff8f9ba6));
        description.setInterceptsMouseClicks(false, false);
        routingPreviews.addAndMakeVisible(description);
    }

    loadBankButton.setTooltip("Load Magicstomp UB99 banks or bulk patch dumps (.ub9, .syx, .mid)");
    loadBankButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff49355c));
    loadBankButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd5dde3));
    loadBankButton.onClick = [this] { chooseUb99Bank(); };
    addChildComponent(loadBankButton);
    savePresetButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff49355c));
    savePresetButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xfff1e9fa));
    savePresetButton.onClick = [this] { savePresetAs(); };
    addChildComponent(savePresetButton);

    patchSelector.setName("Preset");
    patchSelector.setTooltip("Select a full MagicFoot preset or an imported single-effect patch");
    patchSelector.setTextWhenNothingSelected("SELECT PRESET");
    patchSelector.setLookAndFeel(&knobLookAndFeel);
    patchSelector.setColour(juce::ComboBox::backgroundColourId, MagicFootTheme::lime);
    patchSelector.setColour(juce::ComboBox::textColourId, MagicFootTheme::lcdInk);
    patchSelector.setColour(juce::ComboBox::arrowColourId, MagicFootTheme::lcdInk);
    patchSelector.setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff7c8919));
    patchSelector.onChange = [this] { loadSelectedPatch(); };
    addChildComponent(patchSelector);

    patchStatusLabel.setFont(juce::Font(juce::FontOptions(11.0f)));
    patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffe6d9ed));
    addChildComponent(patchStatusLabel);
    restorePresetBrowserState();

    const auto configureSlider = [](juce::Slider& slider, const juce::String& suffix)
    {
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 90, 24);
        slider.setTextValueSuffix(suffix);
        slider.setColour(juce::Slider::trackColourId, juce::Colour(0xff31404b));
        slider.setColour(juce::Slider::thumbColourId, juce::Colour(0xff62e0bd));
        slider.setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffe6ebef));
        slider.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff151b21));
        slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff303b44));
    };

    configureSlider(mixSlider, "");
    configureSlider(feedbackSlider, "");
    mixSlider.setName("Mix");
    feedbackSlider.setName("Master Feedback");
    mixSlider.setTooltip("Dry/wet balance");
    feedbackSlider.setTooltip("Master feedback amount, scaled by each tap's feedback setting");
    delayControls.addAndMakeVisible(mixSlider);
    delayControls.addAndMakeVisible(feedbackSlider);

    mixAttachment = std::make_unique<SliderAttachment>(attachmentPoller, processor.parameters, "mix", mixSlider);
    feedbackAttachment = std::make_unique<SliderAttachment>(
        attachmentPoller, processor.parameters, "feedback", feedbackSlider);

    routingSelector.setTitle("Delay Routing");
    routingSelector.setTooltip("Dual Series runs taps 1-4 and 5-8 as two parallel chains");
    routingSelector.addItemList({ "Parallel", "Series", "Dual Series" }, 1);
    delayControls.addAndMakeVisible(routingSelector);
    routingAttachment = std::make_unique<ComboBoxAttachment>(
        attachmentPoller, processor.parameters, MagicFootAudioProcessor::routingParameterID, routingSelector);

    configureSlider(feedbackLowCutSlider, " Hz");
    configureSlider(feedbackHighCutSlider, " Hz");
    feedbackLowCutSlider.setName("Feedback Low Cut");
    feedbackHighCutSlider.setName("Feedback High Cut");
    feedbackLowCutSlider.setTitle("Feedback Low Cut");
    feedbackHighCutSlider.setTitle("Feedback High Cut");
    feedbackLowCutSlider.setTooltip("Remove bass from repeats only; 0 Hz = off");
    feedbackHighCutSlider.setTooltip("Remove treble from repeats only; 0 Hz = off");
    delayControls.addAndMakeVisible(feedbackLowCutSlider);
    delayControls.addAndMakeVisible(feedbackHighCutSlider);
    lowCutAttachment = std::make_unique<SliderAttachment>(
        attachmentPoller, processor.parameters, MagicFootAudioProcessor::lowCutParameterID, feedbackLowCutSlider);
    highCutAttachment = std::make_unique<SliderAttachment>(
        attachmentPoller, processor.parameters, MagicFootAudioProcessor::highCutParameterID, feedbackHighCutSlider);

    tapShapePageButton.setTooltip("Edit each tap's filters, LFO waveform and LFO source");
    tapShapePageButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff26363b));
    tapShapePageButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffd5dde3));
    tapShapePageButton.onClick = [this] { showTapShapePage(!showingTapShapePage); };
    delayControls.addAndMakeVisible(tapShapePageButton);
    tapMainPageButton.onClick = [this] { showTapShapePage(false); };
    delayControls.addAndMakeVisible(tapMainPageButton);

    for (int tap = 0; tap < static_cast<int>(MagicFootAudioProcessor::tapCount); ++tap)
    {
        const auto index = static_cast<std::size_t>(tap);
        const auto tapNumber = juce::String(tap + 1);
        const auto enabledID = MagicFootAudioProcessor::getTapParameterID(tap, "Enabled");
        const auto timeID = MagicFootAudioProcessor::getTapParameterID(tap, "TimeMs");
        const auto levelID = MagicFootAudioProcessor::getTapParameterID(tap, "Level");
        const auto panID = MagicFootAudioProcessor::getTapParameterID(tap, "Pan");
        const auto feedbackID = MagicFootAudioProcessor::getTapParameterID(tap, "Feedback");

        auto& enabledButton = tapEnabledButtons[index];
        enabledButton.setButtonText("ON");
        enabledButton.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffd5dde3));
        enabledButton.setColour(juce::ToggleButton::tickColourId, juce::Colour(0xff62e0bd));
        enabledButton.setTooltip("Enable or bypass this tap");
        delayControls.addAndMakeVisible(enabledButton);
        tapEnabledAttachments[index] = std::make_unique<ButtonAttachment>(
            attachmentPoller, processor.parameters, enabledID, enabledButton);

        auto& timeSlider = tapTimeSliders[index];
        configureSlider(timeSlider, " ms");
        timeSlider.setName("Tap " + tapNumber + " Time");
        timeSlider.setNumDecimalPlacesToDisplay(1);
        timeSlider.setTooltip("Delay time for tap " + tapNumber);
        delayControls.addAndMakeVisible(timeSlider);
        tapTimeAttachments[index] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters, timeID, timeSlider);

        auto& levelSlider = tapLevelSliders[index];
        configureSlider(levelSlider, "");
        levelSlider.setName("Tap " + tapNumber + " Level");
        levelSlider.setTooltip("Output level for tap " + tapNumber);
        delayControls.addAndMakeVisible(levelSlider);
        tapLevelAttachments[index] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters, levelID, levelSlider);

        auto& panSlider = tapPanSliders[index];
        configureSlider(panSlider, "");
        panSlider.setName("Tap " + tapNumber + " Pan");
        panSlider.setNumDecimalPlacesToDisplay(2);
        panSlider.setTooltip("Stereo position for tap " + tapNumber);
        delayControls.addAndMakeVisible(panSlider);
        tapPanAttachments[index] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters, panID, panSlider);

        auto& tapFeedbackSlider = tapFeedbackSliders[index];
        configureSlider(tapFeedbackSlider, "");
        tapFeedbackSlider.setName("Tap " + tapNumber + " Feedback");
        tapFeedbackSlider.setNumDecimalPlacesToDisplay(2);
        tapFeedbackSlider.setTooltip(
            "Feedback amount for tap " + tapNumber + ", scaled by master feedback");
        delayControls.addAndMakeVisible(tapFeedbackSlider);
        tapFeedbackAttachments[index] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters, feedbackID, tapFeedbackSlider);

        constexpr const char* lfoIDs[] { "LfoRateHz", "LfoDepthMs", "LfoPhaseDeg" };
        constexpr const char* lfoNames[] { "Rate", "Depth", "Phase" };
        constexpr const char* lfoUnits[] { " Hz", " ms", " deg" };
        for (std::size_t control = 0; control < tapLfoSliders[index].size(); ++control)
        {
            auto& slider = tapLfoSliders[index][control];
            configureSlider(slider, lfoUnits[control]);
            slider.setName("Tap " + tapNumber + " LFO " + lfoNames[control]);
            slider.setTooltip(slider.getName());
            delayControls.addAndMakeVisible(slider);
            tapLfoAttachments[index][control] = std::make_unique<SliderAttachment>(
                attachmentPoller, processor.parameters, MagicFootAudioProcessor::getTapParameterID(tap, lfoIDs[control]),
                slider);
        }

        auto& lowCutSlider = tapLowCutSliders[index];
        configureSlider(lowCutSlider, " Hz");
        lowCutSlider.setName("Tap " + tapNumber + " Low Cut");
        lowCutSlider.setTooltip("Per-tap high-pass filter; 0 Hz = Thru. Imported values use an approximate mapping.");
        delayControls.addAndMakeVisible(lowCutSlider);
        tapLowCutAttachments[index] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters, MagicFootAudioProcessor::getTapParameterID(tap, "LowCutHz"),
            lowCutSlider);

        auto& highCutSlider = tapHighCutSliders[index];
        configureSlider(highCutSlider, " Hz");
        highCutSlider.setName("Tap " + tapNumber + " High Cut");
        highCutSlider.setTooltip("Per-tap low-pass filter; 0 Hz = Thru. Imported values use an approximate mapping.");
        delayControls.addAndMakeVisible(highCutSlider);
        tapHighCutAttachments[index] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters, MagicFootAudioProcessor::getTapParameterID(tap, "HighCutHz"),
            highCutSlider);

        auto& waveSelector = tapLfoWaveSelectors[index];
        waveSelector.setName("Tap " + tapNumber + " LFO Waveform");
        waveSelector.setTitle(waveSelector.getName());
        waveSelector.setTooltip("LFO waveform used by this tap");
        waveSelector.addItemList({ "Sine", "Triangle", "Saw Up", "Saw Down" }, 1);
        waveSelector.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff151b21));
        waveSelector.setColour(juce::ComboBox::textColourId, juce::Colour(0xffe6ebef));
        waveSelector.setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff303b44));
        waveSelector.setColour(juce::ComboBox::arrowColourId, juce::Colour(0xff62e0bd));
        delayControls.addAndMakeVisible(waveSelector);
        tapLfoWaveAttachments[index] = std::make_unique<ComboBoxAttachment>(
            attachmentPoller, processor.parameters, MagicFootAudioProcessor::getTapParameterID(tap, "LfoWave"),
            waveSelector);

        auto& syncSelector = tapLfoSyncSelectors[index];
        syncSelector.setName("Tap " + tapNumber + " LFO Source");
        syncSelector.setTitle(syncSelector.getName());
        syncSelector.setTooltip("Follow the selected tap's LFO cycle; this is not tempo sync");
        juce::StringArray lfoSources;
        for (int source = 0; source < static_cast<int>(MagicFootAudioProcessor::tapCount); ++source)
            lfoSources.add("Tap " + juce::String(source + 1));
        syncSelector.addItemList(lfoSources, 1);
        syncSelector.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff151b21));
        syncSelector.setColour(juce::ComboBox::textColourId, juce::Colour(0xffe6ebef));
        syncSelector.setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff303b44));
        syncSelector.setColour(juce::ComboBox::arrowColourId, juce::Colour(0xff62e0bd));
        delayControls.addAndMakeVisible(syncSelector);
        tapLfoSyncAttachments[index] = std::make_unique<ComboBoxAttachment>(
            attachmentPoller, processor.parameters, MagicFootAudioProcessor::getTapParameterID(tap, "LfoSync"),
            syncSelector);

        tapTimeValues[index] = processor.parameters.getRawParameterValue(timeID);
        tapLevelValues[index] = processor.parameters.getRawParameterValue(levelID);
        tapPanValues[index] = processor.parameters.getRawParameterValue(panID);
    }

    lfoRangeButton.setTooltip("On: UB99 hardware LFO rate range (0.05-40 Hz). "
                              "Off: legacy 0.05-10 Hz rate parameters used by older sessions.");
    delayControls.addAndMakeVisible(lfoRangeButton);
    lfoRangeAttachment = std::make_unique<ButtonAttachment>(
        attachmentPoller, processor.parameters, MagicFootAudioProcessor::lfoExtendedRangeParameterID, lfoRangeButton);
    lfoRangeValue = processor.parameters.getRawParameterValue(
        MagicFootAudioProcessor::lfoExtendedRangeParameterID);
    updateLfoRateAttachments();

    MagicFootTheme::formatSlider(mixSlider, "", 2);
    MagicFootTheme::formatSlider(feedbackSlider, "", 2);
    for (auto* slider : { &feedbackLowCutSlider, &feedbackHighCutSlider })
        MagicFootTheme::formatSlider(*slider, "Hz", 0);
    for (std::size_t tap = 0; tap < MagicFootAudioProcessor::tapCount; ++tap)
    {
        MagicFootTheme::formatSlider(tapTimeSliders[tap], "ms", 1);
        for (auto* slider : { &tapLevelSliders[tap], &tapFeedbackSliders[tap], &tapPanSliders[tap] })
            MagicFootTheme::formatSlider(*slider, "", 2);
        MagicFootTheme::formatSlider(tapLfoSliders[tap][1], "ms", 1);
        MagicFootTheme::formatSlider(tapLfoSliders[tap][0], "Hz", 2);
        MagicFootTheme::formatSlider(tapLfoSliders[tap][2], "deg", 0);
        MagicFootTheme::formatSlider(tapLowCutSliders[tap], "Hz", 0);
        MagicFootTheme::formatSlider(tapHighCutSliders[tap], "Hz", 0);
        for (auto* slider : { &tapTimeSliders[tap], &tapLevelSliders[tap], &tapFeedbackSliders[tap],
                              &tapPanSliders[tap], &tapLfoSliders[tap][0], &tapLfoSliders[tap][1],
                              &tapLfoSliders[tap][2] })
            slider->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 96, 18);
    }
    for (auto& knob : overviewKnobs) MagicFootTheme::sliderColours(knob);
    spxEditor.onPageChanged = [this] { timerCallback(); };
    editingViewport.setName("Editing Scroll View");
    editingViewport.setViewedComponent(&editingContent, false);
    editingViewport.setScrollBarsShown(true, true);
    editingViewport.setScrollBarThickness(14);
    editingViewport.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
    for (auto* scrollbar : { &editingViewport.getVerticalScrollBar(), &editingViewport.getHorizontalScrollBar() })
        scrollbar->setColour(juce::ScrollBar::thumbColourId, MagicFootTheme::mint.withAlpha(0.65f));
    addChildComponent(editingViewport);
    addAndMakeVisible(midiButton);
    addChildComponent(midiPanel);
    midiButton.onClick = [this] {
        midiPanel.setVisible(true);
        midiPanel.toFront(true);
    };
    setResizeLimits(1000, 400, 1256, 924);
    showTapShapePage(false);
    showDelayEditor(false);
}

void MagicFootAudioProcessorEditor::resizeForEditing()
{
    auto height = editingSpx ? 716 : editingAmp ? 924 : 824;
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* display = displays.getDisplayForRect(getScreenBounds());
    if (display == nullptr) display = displays.getPrimaryDisplay();
    if (display != nullptr)
    {
        const auto availableHeight = static_cast<int>(display->userBounds.getHeight());
        height = juce::jlimit(400, height, availableHeight - 160);
    }
    setSize(1000, height);
    editingViewport.setViewPosition(0, 0);
}

void MagicFootAudioProcessorEditor::updateLfoRateAttachments()
{
    const auto extended = lfoRangeValue->load(std::memory_order_relaxed) >= 0.5f;
    if (tapLfoAttachments[0][0] != nullptr && extended == showingExtendedLfoRate)
        return;
    showingExtendedLfoRate = extended;
    for (int tap = 0; tap < static_cast<int>(MagicFootAudioProcessor::tapCount); ++tap)
    {
        const auto index = static_cast<std::size_t>(tap);
        tapLfoAttachments[index][0].reset();
        tapLfoAttachments[index][0] = std::make_unique<SliderAttachment>(
            attachmentPoller, processor.parameters,
            MagicFootAudioProcessor::getTapParameterID(tap, extended ? "LfoExtendedRateHz" : "LfoRateHz"),
            tapLfoSliders[index][0]);
        MagicFootTheme::formatSlider(tapLfoSliders[index][0], "Hz", 2);
    }
}

MagicFootAudioProcessorEditor::~MagicFootAudioProcessorEditor()
{
    stopTimer();
    for (std::size_t i = 0; i < overviewKnobs.size(); ++i)
        if (overviewKnobDragging[i])
            overviewKnobParameters[i]->endChangeGesture();
    for (auto& knob : overviewKnobs) knob.setLookAndFeel(nullptr);
    patchSelector.setLookAndFeel(nullptr);
    setLookAndFeel(nullptr);
}

void MagicFootAudioProcessorEditor::showDelayEditor(bool show)
{
    setResizable(show, false);
    editingDelay = show;
    editingSpx = false;
    editingAmp = false;
    showTapShapePage(false);
    delayEnabledButton.setButtonText("Delay");
    spxEditor.setVisible(false);
    ampEditor.setVisible(false);
    delayControls.setVisible(show);
    editingViewport.setVisible(show);
    routingPreviews.setVisible(!show);
    backButton.setVisible(show);
    editDelayButton.setVisible(!show);
    editSpxButton.setVisible(!show);
    for (auto& button : spxEnabledButtons) button.setVisible(!show);
    ampEnabledButton.setVisible(!show);
    delayEnabledButton.setVisible(!show);
    rackBypassButton.setVisible(!show);
    moduleEnabledToggle.setVisible(show);
    miniPatchLabel.setVisible(show);
    for (auto& knob : overviewKnobs)
        knob.setVisible(!show);
    if (!show)
    {
        refreshSpxOverview();
        refreshPresetSelection();
    }
    loadBankButton.setVisible(!show);
    savePresetButton.setVisible(!show);
    patchSelector.setVisible(!show);
    patchStatusLabel.setVisible(!show);
    subtitleLabel.setText(show ? "8-TAP MODULATED DELAY" : "", juce::dontSendNotification);
    if (show) resizeForEditing();
    else setSize(1256, 538);
    resized();
    startTimerHz(30);
    timerCallback();
    repaint();
}

void MagicFootAudioProcessorEditor::showTapShapePage(bool show)
{
    showingTapShapePage = show;
    tapShapePageButton.setButtonText("FILTERS & LFO");
    tapShapePageButton.setToggleState(show, juce::dontSendNotification);
    tapMainPageButton.setToggleState(!show, juce::dontSendNotification);
    for (std::size_t tap = 0; tap < MagicFootAudioProcessor::tapCount; ++tap)
    {
        tapEnabledButtons[tap].setVisible(!show);
        tapTimeSliders[tap].setVisible(!show);
        tapLevelSliders[tap].setVisible(!show);
        tapFeedbackSliders[tap].setVisible(!show);
        tapPanSliders[tap].setVisible(!show);
        for (auto& slider : tapLfoSliders[tap])
            slider.setVisible(!show);

        tapLowCutSliders[tap].setVisible(show);
        tapHighCutSliders[tap].setVisible(show);
        tapLfoWaveSelectors[tap].setVisible(show);
        tapLfoSyncSelectors[tap].setVisible(show);
    }
    repaint();
}

void MagicFootAudioProcessorEditor::showModulePage(bool amp)
{
    setResizable(true, false);
    editingDelay = false;
    editingSpx = !amp;
    editingAmp = amp;
    delayEnabledButton.setButtonText("Delay");
    delayControls.setVisible(false);
    routingPreviews.setVisible(false);
    delayEnabledButton.setVisible(false);
    editingViewport.setVisible(true);
    spxEditor.setVisible(!amp);
    ampEditor.setVisible(amp);
    if (amp) ampEditor.refreshParameters();
    else spxEditor.refreshParameters();
    backButton.setVisible(true);
    editDelayButton.setVisible(false);
    editSpxButton.setVisible(false);
    for (auto& button : spxEnabledButtons) button.setVisible(false);
    ampEnabledButton.setVisible(false);
    rackBypassButton.setVisible(false);
    moduleEnabledToggle.setVisible(true);
    miniPatchLabel.setVisible(true);
    for (auto& knob : overviewKnobs)
        knob.setVisible(false);
    loadBankButton.setVisible(false);
    savePresetButton.setVisible(false);
    patchSelector.setVisible(false);
    patchStatusLabel.setVisible(false);
    subtitleLabel.setText(amp ? "AMP / DIST" : "SPX / MOD / REVERB", juce::dontSendNotification);
    startTimerHz(30);
    resizeForEditing();
    resized();
    timerCallback();
    repaint();
}

void MagicFootAudioProcessorEditor::paintModuleOverview(juce::Graphics& graphics)
{
    MagicFootTheme::bezel(graphics, { 24, 64, 592, 260 });
    graphics.setColour(MagicFootTheme::screen);
    graphics.fillRoundedRectangle(35.0f, 89.0f, 302.0f, 53.0f, 4.0f);
    graphics.setColour(juce::Colour(0xffe6e9dc));
    graphics.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
    graphics.drawText("PRESET MEMORY", 42, 69, 300, 16, juce::Justification::left);
    graphics.setColour(juce::Colour(0xfff0f1e7));
    graphics.drawText("DELAY MIX", 87, 177, 110, 18, juce::Justification::centred);
    graphics.drawText(overviewUsesCombinedFeedback ? "CHAIN FEEDBACK" : "FEEDBACK",
                      265, 177, 110, 18, juce::Justification::centred);
    graphics.drawText("REVERB MIX", 443, 177, 110, 18, juce::Justification::centred);

    MagicFootTheme::bezel(graphics, { 24, 334, 592, 112 });

    graphics.saveState();
    graphics.addTransform(juce::AffineTransform::translation(
        static_cast<float>(moduleColumnOffsetX), static_cast<float>(moduleColumnOffsetY)));
    const auto drawModuleStatus = [&graphics](int y, const juce::String& name, bool active)
    {
        graphics.setColour(juce::Colour(0xffd5c1e6));
        graphics.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        graphics.drawText(name, 42, y, 390, 18, juce::Justification::left);
        const auto badge = juce::Rectangle<float>(502.0f, static_cast<float>(y + 1), 88.0f, 16.0f);
        graphics.setColour(active ? juce::Colour(0xff214b42) : juce::Colour(0xff39323f));
        graphics.fillRoundedRectangle(badge, 8.0f);
        graphics.setColour(active ? juce::Colour(0xff72e2bf) : juce::Colour(0xffa99db2));
        graphics.setFont(juce::Font(juce::FontOptions(9.0f, juce::Font::bold)));
        graphics.drawText(active ? "ACTIVE" : "BYPASSED", badge.toNearestInt(),
                          juce::Justification::centred);
    };

    graphics.setColour(juce::Colour(0xff292135));
    graphics.fillRoundedRectangle(24.0f, 456.0f, 592.0f, 76.0f, 10.0f);
    drawModuleStatus(461, "UD-STOMP MULTI-TAP", delayCardActive);
    graphics.setColour(juce::Colour(0xfff1f3f5));
    graphics.setFont(juce::Font(juce::FontOptions(22.0f, juce::Font::bold)));
    graphics.drawText("8-Tap Modulated Delay", 42, 480, 360, 28, juce::Justification::left);
    graphics.setColour(juce::Colour(0xff8f9ba6));
    graphics.setFont(juce::Font(juce::FontOptions(13.0f)));
    graphics.drawText("8-band parallel, series, and dual-series routing.",
                      42, 507, 410, 20, juce::Justification::left);

    graphics.setColour(juce::Colour(0xff292135));
    graphics.fillRoundedRectangle(24.0f, 542.0f, 592.0f, 76.0f, 10.0f);
    drawModuleStatus(547, "SPX-INSPIRED", spxCardActive);
    graphics.setColour(juce::Colour(0xfff1f3f5));
    graphics.setFont(juce::Font(juce::FontOptions(22.0f, juce::Font::bold)));
    graphics.drawText("Modulation, Dual Pitch & Reverb", 42, 566, 420, 28, juce::Justification::left);
    graphics.setColour(juce::Colour(0xff8f9ba6));
    graphics.setFont(juce::Font(juce::FontOptions(13.0f)));
    graphics.drawText("Independent modules. Hardware sound parity is not verified.",
                      42, 593, 420, 20, juce::Justification::left);
    graphics.setColour(juce::Colour(0xff292135));
    graphics.fillRoundedRectangle(24.0f, 628.0f, 592.0f, 76.0f, 10.0f);
    drawModuleStatus(633, "AMP / DIST MULTI", ampCardActive);
    graphics.restoreState();
}

void MagicFootAudioProcessorEditor::paint(juce::Graphics& graphics)
{
    graphics.setGradientFill(juce::ColourGradient(MagicFootTheme::purple, 0, 0,
        MagicFootTheme::purpleDark, 0, static_cast<float>(getHeight()), false));
    graphics.fillAll();
    if (editingDelay || editingSpx || editingAmp)
    {
        graphics.setColour(MagicFootTheme::well);
        graphics.fillRoundedRectangle(208, 18, 176, 32, 4);
    }
    if (editingSpx || editingAmp)
        return;
    if (!editingDelay)
    {
        paintModuleOverview(graphics);
        graphics.setColour(MagicFootTheme::well);
        graphics.fillRoundedRectangle(24, 466, 1208, 58, 9);
        graphics.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));
        for (std::size_t i = 0; i < 2; ++i)
        {
            const int y = 474 + static_cast<int>(i) * 22;
            graphics.setColour(MagicFootTheme::mint);
            graphics.drawText(i == 0 ? "PATCH TRIM" : "GLOBAL OUTPUT",
                              i == 0 ? 42 : 437, 480, 120, 30, juce::Justification::left);
            graphics.drawText(i == 0 ? "IN" : "OUT", 866, y, 34, 20, juce::Justification::left);
            graphics.setColour(MagicFootTheme::screen);
            graphics.fillRect(906, y + 5, 211, 10);
            graphics.setColour(meterDb[i] >= -1.01f ? juce::Colour(0xffffb457) : MagicFootTheme::mint);
            graphics.fillRect(906, y + 5, juce::roundToInt(211 * juce::jlimit(0.f, 1.f, 1 + meterDb[i] / 60)), 10);
            graphics.drawText(meterDb[i] <= -60 ? juce::String("< -60 dBFS") : juce::String(meterDb[i], 1) + " dBFS",
                              1120, y, 94, 20, juce::Justification::right);
        }
        return;
    }
}

void MagicFootAudioProcessorEditor::EditingContent::paint(juce::Graphics& graphics)
{
    if (owner.editingDelay)
    {
        graphics.addTransform(juce::AffineTransform::translation(0.0f, -76.0f));
        owner.paintDelayEditor(graphics);
    }
}

void MagicFootAudioProcessorEditor::paintDelayEditor(juce::Graphics& graphics)
{
    const auto row = MagicFootTheme::well;
    const auto accent = MagicFootTheme::mint;
    const auto muted = MagicFootTheme::muted;
    MagicFootTheme::bezel(graphics, { 24, 88, 260, 174 });
    MagicFootTheme::bezel(graphics, { 300, 88, 676, 174 });
    MagicFootTheme::bezel(graphics, { 24, 266, 952, 458 });
    MagicFootTheme::bezel(graphics, { 24, 740, 952, 52 });
    graphics.setColour(MagicFootTheme::well);
    graphics.fillRoundedRectangle(32, 94, 244, 160, 6);
    graphics.setColour(MagicFootTheme::screen);
    graphics.fillRoundedRectangle(308, 94, 660, 160, 6);

    graphics.setColour(muted);
    graphics.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    graphics.drawText("ROUTING", 40, 100, 70, 18, juce::Justification::left);
    graphics.drawText("MIX", 40, 137, 60, 24, juce::Justification::left);
    graphics.drawText("FEEDBACK", 40, 198, 70, 24, juce::Justification::left);
    graphics.drawText("TAP TIMELINE / BASE TIMES", 320, 100, 220, 18, juce::Justification::left);

    const juce::Rectangle<float> plotArea(326.0f, 155.0f, 624.0f, 81.0f);
    graphics.setColour(juce::Colour(0xff26323b));
    for (int milliseconds = 0; milliseconds <= 2500; milliseconds += 500)
    {
        const auto x = plotArea.getX() + plotArea.getWidth()
            * static_cast<float>(milliseconds) / MultiTapDelay::maximumDelayMilliseconds;
        graphics.drawVerticalLine(static_cast<int>(x), plotArea.getY(), plotArea.getBottom());
        graphics.setColour(muted);
        graphics.setFont(juce::Font(juce::FontOptions(10.0f)));
        graphics.drawText(juce::String(milliseconds) + " ms",
                          static_cast<int>(x) - 22, 238, 48, 14,
                          juce::Justification::centred);
        graphics.setColour(juce::Colour(0xff26323b));
    }
    graphics.drawHorizontalLine(static_cast<int>(plotArea.getBottom()),
                                plotArea.getX(), plotArea.getRight());

    for (std::size_t tap = 0; tap < MagicFootAudioProcessor::tapCount; ++tap)
    {
        const auto delayMilliseconds = tapTimeValues[tap]->load(std::memory_order_relaxed);
        const auto level = tapLevelValues[tap]->load(std::memory_order_relaxed);
        const auto pan = tapPanValues[tap]->load(std::memory_order_relaxed);
        const auto x = plotArea.getX() + plotArea.getWidth()
            * delayMilliseconds / MultiTapDelay::maximumDelayMilliseconds;
        const auto barHeight = juce::jmax(3.0f, level * 70.0f);
        const auto baseline = plotArea.getBottom() - 3.0f;
        const auto colour = (pan < -0.1f ? accent : pan > 0.1f ? juce::Colour(0xff7d9cff) : MagicFootTheme::lime)
            .withAlpha(tapEnabledButtons[tap].getToggleState() ? 1.0f : 0.25f);
        const auto depth = static_cast<float>(tapLfoSliders[tap][1].getValue());
        const auto halo = 4 + plotArea.getWidth() * depth / MultiTapDelay::maximumDelayMilliseconds;
        graphics.setColour(colour.withMultipliedAlpha(0.12f));
        graphics.fillRoundedRectangle(x - halo, baseline - barHeight - 4, halo * 2, barHeight + 4, 4);

        graphics.setColour(colour.withAlpha(0.35f));
        graphics.fillRoundedRectangle(x - 5.0f, baseline - barHeight, 10.0f, barHeight, 4.0f);
        graphics.setColour(colour);
        graphics.fillEllipse(x - 4.0f, baseline - barHeight - 4.0f, 8.0f, 8.0f);
        const auto labelX = 326 + static_cast<int>(tap) * 78;
        graphics.setColour(colour.withMultipliedAlpha(0.3f));
        graphics.drawLine(static_cast<float>(labelX + 30), 145, x, baseline - barHeight, 0.7f);
        graphics.setColour(colour);
        const auto panLabel = pan < -0.1f ? "L" : (pan > 0.1f ? "R" : "C");
        graphics.drawText("T" + juce::String(static_cast<int>(tap + 1)) + " " + panLabel,
                          labelX, 126, 60, 18, juce::Justification::centred);
    }

    graphics.setColour(MagicFootTheme::charcoal);
    graphics.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    graphics.drawText("TAP", 36, 294, 45, 20, juce::Justification::left);
    if (showingTapShapePage)
    {
        graphics.drawText("HPF", 150, 294, 200, 20, juce::Justification::left);
        graphics.drawText("LPF", 365, 294, 200, 20, juce::Justification::left);
        graphics.drawText("WAVEFORM", 580, 294, 170, 20, juce::Justification::left);
        graphics.drawText("LFO SOURCE", 765, 294, 200, 20, juce::Justification::left);
    }
    else
    {
        graphics.drawText("ENABLE", 78, 294, 64, 20, juce::Justification::centred);
        graphics.drawText("TIME", 150, 294, 150, 20, juce::Justification::left);
        graphics.drawText("LEVEL", 310, 294, 96, 20, juce::Justification::left);
        graphics.drawText("FEEDBACK", 415, 294, 96, 20, juce::Justification::left);
        graphics.drawText("PAN", 520, 294, 96, 20, juce::Justification::left);
        graphics.drawText("LFO RATE", 625, 294, 108, 20, juce::Justification::left);
        graphics.drawText("LFO DEPTH", 740, 294, 108, 20, juce::Justification::left);
        graphics.drawText("LFO PHASE", 855, 294, 110, 20, juce::Justification::left);
    }

    for (int tap = 0; tap < static_cast<int>(MagicFootAudioProcessor::tapCount); ++tap)
    {
        const auto y = 316 + tap * 50;
        graphics.setColour(row);
        graphics.fillRoundedRectangle(32.0f, static_cast<float>(y), 936.0f, 46.0f, 5.0f);
        graphics.setColour(accent);
        graphics.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));
        graphics.drawText(juce::String::formatted("%02d", tap + 1),
                          36, y + 8, 36, 24, juce::Justification::left);
    }

    graphics.setColour(MagicFootTheme::charcoal);
    graphics.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    graphics.drawText("FEEDBACK LOW CUT", 36, 752, 130, 26, juce::Justification::left);
    graphics.drawText("FEEDBACK HIGH CUT", 460, 752, 134, 26, juce::Justification::left);
    graphics.drawText("0 Hz = off", 875, 752, 84, 26, juce::Justification::right);
}

void MagicFootAudioProcessorEditor::resized()
{
    midiPanel.setBounds(getLocalBounds());
    midiButton.setVisible(!editingDelay && !editingAmp && !editingSpx);
    midiButton.setBounds(getWidth()-166,15,142,32);
    for (auto& slider : levelSliders) slider.setVisible(!editingDelay && !editingSpx && !editingAmp);
    levelSliders[0].setBounds(132, 478, 281, 34);
    levelSliders[1].setBounds(555, 478, 280, 34);
    editingViewport.setBounds(0, 76, getWidth(), juce::jmax(0, getHeight() - 76));
    editingContent.setSize(984, editingSpx ? 640 : editingAmp ? 848 : 748);
    delayControls.setBounds(0, -76, 1000, 824);
    routingPreviews.setBounds(getLocalBounds());
    titleLabel.setBounds(24, 14, 184, 38);
    subtitleLabel.setBounds(212, 22, 168, 24);
    if (!editingDelay && !editingSpx && !editingAmp)
    {
        patchSelector.setBounds(43, 97, 286, 37);
        savePresetButton.setBounds(350, 97, 106, 37);
        loadBankButton.setBounds(466, 97, 132, 37);
        patchStatusLabel.setBounds(42, 151, 556, 24);
        for (std::size_t i = 0; i < overviewKnobs.size(); ++i)
            overviewKnobs[i].setBounds(94 + static_cast<int>(i) * 178, 193, 96, 112);
        ampEnabledButton.setBounds(38, 343, 104, 94);
        delayEnabledButton.setBounds(154, 343, 104, 94);
        spxEnabledButtons[0].setBounds(270, 343, 104, 94);
        spxEnabledButtons[1].setBounds(386, 343, 104, 94);
        rackBypassButton.setBounds(502, 343, 104, 94);
        editDelayButton.setBounds(478 + moduleColumnOffsetX, 479 + moduleColumnOffsetY, 120, 34);
        editSpxButton.setBounds(478 + moduleColumnOffsetX, 565 + moduleColumnOffsetY, 120, 34);
        routingPreviewHeading.setBounds(37 + moduleColumnOffsetX, 712 + moduleColumnOffsetY, 560, 18);
        const auto cardX = 24 + moduleColumnOffsetX;
        routingPreviewTitles[0].setBounds(42 + moduleColumnOffsetX, 650 + moduleColumnOffsetY, 300, 28);
        routingPreviewDescriptions[0].setBounds(42 + moduleColumnOffsetX, 677 + moduleColumnOffsetY, 320, 20);
        ampEnabledToggle.setBounds(cardX + 318, 642 + moduleColumnOffsetY, 128, 24);
        ampChainToggle.setBounds(cardX + 318, 670 + moduleColumnOffsetY, 128, 24);
        editAmpButton.setBounds(478 + moduleColumnOffsetX, 651 + moduleColumnOffsetY, 120, 34);
        for (std::size_t i = 0; i < routingModeButtons.size(); ++i)
        {
            const auto y = 734 + moduleColumnOffsetY + static_cast<int>(i) * 54;
            routingModeButtons[i].setBounds(cardX, y, 592, 48);
            routingPreviewTitles[i + 1].setBounds(37 + moduleColumnOffsetX, y + 4, 552, 18);
            routingPreviewDescriptions[i + 1].setBounds(37 + moduleColumnOffsetX, y + 24, 552, 20);
        }
        return;
    }

    backButton.setBounds(392, 18, 110, 32);
    moduleEnabledToggle.setBounds(508, 18, 224, 32);
    miniPatchLabel.setBounds(740, 18, 236, 32);
    if (editingAmp)
    {
        ampEditor.setBounds(24, 0, 952, 840);
        return;
    }
    if (editingSpx)
    {
        spxEditor.setBounds(24, 0, 952, 640);
        return;
    }
    mixSlider.setBounds(108, 128, 158, 42);
    feedbackSlider.setBounds(108, 190, 158, 42);
    lfoRangeButton.setBounds(36, 236, 240, 22);
    routingSelector.setBounds(108, 95, 158, 27);
    feedbackLowCutSlider.setBounds(170, 751, 245, 28);
    feedbackHighCutSlider.setBounds(597, 751, 265, 28);
    tapMainPageButton.setBounds(36, 272, 160, 22);
    tapShapePageButton.setBounds(196, 272, 164, 22);

    for (int tap = 0; tap < static_cast<int>(MagicFootAudioProcessor::tapCount); ++tap)
    {
        const auto index = static_cast<std::size_t>(tap);
        const auto y = 316 + tap * 50;
        tapEnabledButtons[index].setBounds(82, y + 7, 58, 26);
        tapTimeSliders[index].setBounds(150, y + 3, 150, 40);
        tapLevelSliders[index].setBounds(310, y + 3, 96, 40);
        tapFeedbackSliders[index].setBounds(415, y + 3, 96, 40);
        tapPanSliders[index].setBounds(520, y + 3, 96, 40);
        tapLfoSliders[index][0].setBounds(625, y + 3, 108, 40);
        tapLfoSliders[index][1].setBounds(740, y + 3, 108, 40);
        tapLfoSliders[index][2].setBounds(855, y + 3, 110, 40);
        tapLowCutSliders[index].setBounds(140, y + 5, 210, 30);
        tapHighCutSliders[index].setBounds(355, y + 5, 210, 30);
        tapLfoWaveSelectors[index].setBounds(580, y + 5, 170, 30);
        tapLfoSyncSelectors[index].setBounds(765, y + 5, 200, 30);
    }
}

void MagicFootAudioProcessorEditor::timerCallback()
{
    const auto activity = processor.midiMap.activity();
    if (activity != lastMidiActivity)
    {
        lastMidiActivity = activity;
        midiFlash = 6;
        midiButton.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff007b61));
    }
    else if (midiFlash>0 && --midiFlash==0)
        midiButton.removeColour(juce::TextButton::buttonColourId);
    if (levelSliders[0].isVisible())
    {
        const auto previous = meterDb;
        for (std::size_t i = 0; i < 2; ++i)
        {
            const auto peak = (i == 0 ? processor.inputPeak : processor.outputPeak).exchange(0.f);
            meterDb[i] = std::max(meterDb[i] - 1.f, juce::Decibels::gainToDecibels(peak, -60.f));
        }
        if (meterDb != previous) repaint(860, 470, 365, 52);
    }
    if (presetBrowserRevision != processor.getPresetBrowserRevision())
        restorePresetBrowserState();
    updateLfoRateAttachments();
    attachmentPoller.poll();
    refreshSpxOverview();
    refreshPresetSelection();
    miniPatchLabel.setText(selectedPresetName.isNotEmpty() ? selectedPresetName + (presetModified ? " *" : "")
                                                  : "SESSION / UNSAVED PATCH", juce::dontSendNotification);
    const auto reverbPage = editingSpx && spxEditor.getPage() == 1;
    moduleEnabledToggle.setButtonText(editingAmp ? "Amp / Dist Enabled" : editingDelay ? "Delay Enabled"
                                                                               : reverbPage ? "SPX / Reverb Enabled" : "SPX / Mod Enabled");
    moduleEnabledToggle.setToggleState(editingAmp ? ampEnabledButton.getToggleState()
        : editingDelay ? delayEnabledButton.getToggleState()
        : spxEnabledButtons[reverbPage ? 1 : 0].getToggleState(), juce::dontSendNotification);
    if (editingDelay)
        editingContent.repaint(300, 12, 676, 174);
}

void MagicFootAudioProcessorEditor::refreshSpxOverview()
{
    const auto delayActive = delayEnabledValue->load(std::memory_order_relaxed) > 0.5f;
    delayEnabledButton.setToggleState(delayActive, juce::dontSendNotification);
    for (std::size_t i = 0; i < spxEnabledButtons.size(); ++i)
        spxEnabledButtons[i].setToggleState(spxEnabledValues[i]->load(std::memory_order_relaxed) > 0.5f,
                                            juce::dontSendNotification);
    rackBypassButton.setToggleState(rackBypassValue->load(std::memory_order_relaxed) > 0.5f,
                                   juce::dontSendNotification);
    const auto routing = combinedRoutingValue->load(std::memory_order_relaxed);
    const auto ampChain = ampMultiChainValue->load(std::memory_order_relaxed) > 0.5f;
    ampChainToggle.setToggleState(ampChain, juce::dontSendNotification);
    const auto routingLabel = routing > 1.5f ? "ROUTING MODE / DUAL-EFFECT SERIES"
        : routing > 0.5f ? "ROUTING MODE / DUAL-EFFECT PARALLEL"
        : ampChain ? "ROUTING MODE / AMP MULTI SERIES"
        : "ROUTING MODE / STANDARD";
    if (routingPreviewHeading.getText() != routingLabel)
    {
        routingPreviewHeading.setText(routingLabel, juce::dontSendNotification);
        repaint();
    }
    for (std::size_t i = 0; i < routingModeButtons.size(); ++i)
        routingModeButtons[i].setToggleState(std::abs(routing - static_cast<float>(i + 1)) < 0.5f,
                                             juce::dontSendNotification);
    const auto ampActive = ampEnabledValue->load(std::memory_order_relaxed) > 0.5f;
    ampEnabledButton.setToggleState(ampActive, juce::dontSendNotification);
    const auto spxActive = std::any_of(spxEnabledValues.begin(), spxEnabledValues.end(),
        [](const auto* value) { return value->load(std::memory_order_relaxed) > 0.5f; });
    const auto rackBypassed = rackBypassValue->load(std::memory_order_relaxed) > 0.5f;
    const auto delayCardOn = delayActive && !rackBypassed;
    const auto spxCardOn = spxActive && !rackBypassed;
    const auto ampCardOn = ampActive && !rackBypassed;
    const auto statusChanged = delayCardOn != delayCardActive
        || spxCardOn != spxCardActive || ampCardOn != ampCardActive;
    delayCardActive = delayCardOn;
    spxCardActive = spxCardOn;
    ampCardActive = ampCardOn;
    const auto useCombinedFeedback = routing > 0.5f || ampChain;
    if (!overviewKnobDragging[1])
    {
        auto* const feedbackParameter = processor.parameters.getParameter(useCombinedFeedback
            ? spx::parameterInfo()[spx::combinedFeedback].id : "feedback");
        if (feedbackParameter != overviewKnobParameters[1])
        {
            overviewKnobParameters[1] = feedbackParameter;
            overviewKnobValues[1] = processor.parameters.getRawParameterValue(useCombinedFeedback
                ? spx::parameterInfo()[spx::combinedFeedback].id : "feedback");
            const auto range = feedbackParameter->getNormalisableRange();
            overviewKnobs[1].setNormalisableRange(juce::NormalisableRange<double>(
                range.start, range.end, range.interval, range.skew, range.symmetricSkew));
            overviewKnobs[1].setNumDecimalPlacesToDisplay(useCombinedFeedback ? 0 : 3);
            overviewKnobs[1].setTextValueSuffix(useCombinedFeedback ? " %" : "");
            overviewKnobs[1].setName(useCombinedFeedback ? "Chain Feedback" : "Delay Feedback");
            overviewKnobs[1].setTitle(overviewKnobs[1].getName());
            overviewKnobs[1].setTooltip(useCombinedFeedback
                ? "Feedback used by the active multi-effect routing chain"
                : "Master feedback amount, scaled by each tap's feedback setting");
        }
    }
    if (useCombinedFeedback != overviewUsesCombinedFeedback)
    {
        overviewUsesCombinedFeedback = useCombinedFeedback;
        repaint();
    }
    else if (statusChanged)
        repaint();
    for (std::size_t i = 0; i < overviewKnobs.size(); ++i)
        if (!overviewKnobDragging[i])
            overviewKnobs[i].setValue(overviewKnobValues[i]->load(std::memory_order_relaxed),
                                      juce::dontSendNotification);
    // Dual-effect routing sets delay/reverb levels from Combined Wet Level / Balance; chains set feedback.
    const auto dual = routing > 0.5f;
    const auto setActive = [](juce::Component& component, bool active, const juce::String& activeTip,
                              const juce::String& overriddenBy)
    {
        if (component.isEnabled() == active) return;
        component.setEnabled(active);
        component.setAlpha(active ? 1.0f : 0.4f);
        if (auto* tip = dynamic_cast<juce::SettableTooltipClient*>(&component))
            tip->setTooltip(active ? activeTip : "Inactive in this routing: set by " + overriddenBy);
    };
    setActive(overviewKnobs[0], !dual, overviewKnobs[0].getName(), "Combined Wet Level / Balance");
    setActive(overviewKnobs[2], !dual, overviewKnobs[2].getName(), "Combined Wet Level / Balance");
    setActive(mixSlider, !dual, "Dry/wet balance", "Combined Wet Level / Balance");
    setActive(feedbackSlider, !useCombinedFeedback, "Master feedback amount, scaled by each tap's feedback setting",
              "the routing chain feedback");
}

void MagicFootAudioProcessorEditor::rebuildPresetSelector()
{
    auto listing = juce::Result::ok();
    userPresetFiles = userPresets.list(listing);
    patchSelector.clear(juce::dontSendNotification);
    if (!userPresetFiles.isEmpty())
    {
        patchSelector.addSectionHeading("MAGICFOOT PRESETS");
        for (int i = 0; i < userPresetFiles.size(); ++i)
            patchSelector.addItem(userPresetFiles[i].getFileNameWithoutExtension(), i + 1);
    }
    if (!supportedPatchIndices.empty())
    {
        for (std::size_t i = 0; i < supportedPatchIndices.size(); ++i)
        {
            const auto index = supportedPatchIndices[i];
            if (i == 0 && index < importedPatchCount)
                patchSelector.addSectionHeading("IMPORTED PATCHES");
            if (index >= importedPatchCount && (i == 0 || supportedPatchIndices[i - 1] < importedPatchCount))
                patchSelector.addSectionHeading("FACTORY PATCHES");
            const auto& patch = patchBank[index];
            const auto label = patch.name.empty() ? "Unnamed patch " + juce::String(static_cast<int>(index + 1))
                                                  : juce::String(patch.name);
            patchSelector.addItem(label, userPresetFiles.size() + static_cast<int>(i) + 1);
        }
        if (listing.failed())
        {
            patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffffb1a9));
            patchStatusLabel.setText(listing.getErrorMessage(), juce::dontSendNotification);
        }
    }
}

void MagicFootAudioProcessorEditor::capturePresetSelection(int selectedId)
{
    lastSelectedPresetId = selectedId;
    selectedPresetName = patchSelector.getItemText(selectedId - 1);
    selectedPresetValues.clear();
    for (auto* parameter : processor.getParameters())
        selectedPresetValues.push_back(parameter->getValue());
    presetModified = false;
    storePresetBrowserState();
}

void MagicFootAudioProcessorEditor::storePresetBrowserState()
{
    juce::ValueTree state(MagicFootAudioProcessor::presetBrowserStateType);
    for (std::size_t i = 0; i < importedPatchCount; ++i)
    {
        const auto& patch = patchBank[i];
        juce::ValueTree entry("Patch");
        entry.setProperty("name", juce::String(patch.name), nullptr);
        entry.setProperty("kind", static_cast<int>(patch.effectKind), nullptr);
        entry.setProperty("data", juce::MemoryBlock(patch.data.data(), patch.data.size()).toBase64Encoding(), nullptr);
        state.appendChild(entry, nullptr);
    }
    state.setProperty("selectedName", selectedPresetName, nullptr);
    if (lastSelectedPresetId > 0 && lastSelectedPresetId <= userPresetFiles.size())
        state.setProperty("presetFile", userPresetFiles[lastSelectedPresetId - 1].getFullPathName(), nullptr);
    else if (lastSelectedPresetId > userPresetFiles.size())
    {
        const auto index = static_cast<std::size_t>(lastSelectedPresetId - userPresetFiles.size() - 1);
        state.setProperty("patchIndex", static_cast<int>(supportedPatchIndices[index]), nullptr);
    }
    const auto& parameters = processor.getParameters();
    for (std::size_t i = 0; i < selectedPresetValues.size(); ++i)
    {
        juce::ValueTree value("Value");
        value.setProperty("id", static_cast<juce::RangedAudioParameter*>(parameters[static_cast<int>(i)])->getParameterID(), nullptr);
        value.setProperty("value", selectedPresetValues[i], nullptr);
        state.appendChild(value, nullptr);
    }
    presetBrowserRevision = processor.setPresetBrowserState(state);
    processor.updateHostDisplay(juce::AudioProcessor::ChangeDetails{}.withNonParameterStateChanged(true));
}

void MagicFootAudioProcessorEditor::restorePresetBrowserState()
{
    presetBrowserRevision = processor.getPresetBrowserRevision();
    const auto state = processor.getPresetBrowserState();
    std::vector<Ub99Bank::Patch> imported;
    for (const auto& entry : state)
    {
        if (!entry.hasType("Patch"))
            continue;
        juce::MemoryBlock data;
        const auto kind = static_cast<int>(entry.getProperty("kind", -1));
        if (!data.fromBase64Encoding(entry.getProperty("data").toString())
            || data.getSize() != Ub99Bank::patchSize || kind < 0 || kind > 255)
        {
            juce::Logger::writeToLog("MagicFoot: invalid patch in saved preset browser state.");
            patchStatusLabel.setText("Could not restore an invalid saved patch.", juce::dontSendNotification);
            continue;
        }
        Ub99Bank::Patch patch;
        patch.name = entry.getProperty("name").toString().toStdString();
        patch.effectKind = static_cast<std::uint8_t>(kind);
        std::copy_n(static_cast<const std::uint8_t*>(data.getData()), patch.data.size(), patch.data.begin());
        imported.push_back(std::move(patch));
    }
    setPatchBank(std::move(imported));
    rebuildPresetSelector();
    lastSelectedPresetId = 0;
    selectedPresetName = state.getProperty("selectedName").toString();
    const auto presetFile = state.getProperty("presetFile").toString();
    if (presetFile.isNotEmpty())
        lastSelectedPresetId = userPresetFiles.indexOf(juce::File(presetFile)) + 1;
    else if (state.hasProperty("patchIndex"))
    {
        const auto index = static_cast<std::size_t>(static_cast<int>(state.getProperty("patchIndex")));
        const auto found = std::find(supportedPatchIndices.begin(), supportedPatchIndices.end(), index);
        if (found != supportedPatchIndices.end())
            lastSelectedPresetId = userPresetFiles.size() + static_cast<int>(found - supportedPatchIndices.begin()) + 1;
    }
    selectedPresetValues.clear();
    for (auto* parameter : processor.getParameters())
    {
        const auto id = static_cast<juce::RangedAudioParameter*>(parameter)->getParameterID();
        const auto value = state.getChildWithProperty("id", id);
        if (!value.isValid())
            break;
        selectedPresetValues.push_back(static_cast<float>(value.getProperty("value")));
    }
    presetModified = false;
    patchSelector.setSelectedId(lastSelectedPresetId, juce::dontSendNotification);
    if (selectedPresetName.isNotEmpty())
        patchSelector.setText(selectedPresetName, juce::dontSendNotification);
    refreshPresetSelection();
}

void MagicFootAudioProcessorEditor::refreshPresetSelection()
{
    if (selectedPresetName.isEmpty())
        return;
    const auto& parameters = processor.getParameters();
    auto modified = selectedPresetValues.size() != static_cast<std::size_t>(parameters.size());
    for (int i = 0; !modified && i < parameters.size(); ++i)
        modified = parameters[i] != processor.parameters.getParameter(MagicFootAudioProcessor::outputID)
            && std::abs(parameters[i]->getValue() - selectedPresetValues[static_cast<std::size_t>(i)]) > 0.000001f;
    if (modified == presetModified)
        return;
    presetModified = modified;
    if (modified)
        patchSelector.setText(selectedPresetName + " *", juce::dontSendNotification);
    else
    {
        patchSelector.setSelectedId(lastSelectedPresetId, juce::dontSendNotification);
        if (lastSelectedPresetId == 0)
            patchSelector.setText(selectedPresetName, juce::dontSendNotification);
    }
}

void MagicFootAudioProcessorEditor::savePresetAs()
{
    auto* dialog = new juce::AlertWindow("Save MagicFoot Preset", "Save all module settings under a new name.",
                                         juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor("name", {}, "Preset name");
    dialog->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    dialog->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    const juce::Component::SafePointer<MagicFootAudioProcessorEditor> safeThis(this);
    dialog->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, dialog](int result)
    {
        if (safeThis == nullptr || result != 1)
            return;
        const auto name = dialog->getTextEditorContents("name");
        juce::File saved;
        std::vector<float> savedValues;
        const auto outcome = safeThis->userPresets.save(name, saved, &savedValues);
        if (outcome.failed())
        {
            safeThis->patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffffb1a9));
            safeThis->patchStatusLabel.setText(outcome.getErrorMessage(), juce::dontSendNotification);
            return;
        }
        safeThis->rebuildPresetSelector();
        const auto index = safeThis->userPresetFiles.indexOf(saved);
        if (index >= 0)
        {
            safeThis->patchSelector.setSelectedId(index + 1, juce::dontSendNotification);
            safeThis->capturePresetSelection(index + 1);
            safeThis->selectedPresetValues = std::move(savedValues);
            safeThis->storePresetBrowserState();
            safeThis->refreshPresetSelection();
        }
        else
        {
            safeThis->lastSelectedPresetId = 0;
            safeThis->patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffffb1a9));
            safeThis->patchStatusLabel.setText("Preset saved, but could not be listed.", juce::dontSendNotification);
            return;
        }
        safeThis->patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffe6d9ed));
        safeThis->patchStatusLabel.setText("Saved " + name + " with all module settings.", juce::dontSendNotification);
    }), true);
}

void MagicFootAudioProcessorEditor::chooseUb99Bank()
{
    fileChooser = std::make_unique<juce::FileChooser>(
        "Open Magicstomp patches",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory),
        "*.ub9;*.syx;*.mid;*.midi");
    fileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& chooser)
        {
            const auto file = chooser.getResult();
            if (file.existsAsFile())
                loadPatchFile(file);
        });
}

void MagicFootAudioProcessorEditor::loadPatchFile(const juce::File& file)
{
    juce::MemoryBlock data;
    if (!file.loadFileAsData(data))
    {
        patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffff7b78));
        patchStatusLabel.setText("Could not read the selected patch file.",
                                 juce::dontSendNotification);
        return;
    }

    std::string error;
    std::vector<Ub99Bank::Patch> parsedPatches;
    bool parsed = false;
    if (file.hasFileExtension("ub9"))
    {
        Ub99Bank bank;
        parsed = Ub99Bank::parse(static_cast<const std::uint8_t*>(data.getData()), data.getSize(), bank, error);
        if (parsed) parsedPatches.assign(bank.getPatches().begin(), bank.getPatches().end());
    }
    else
    {
        juce::MemoryBlock sysex;
        if (file.hasFileExtension("mid;midi"))
        {
            juce::MemoryInputStream stream(data, false);
            juce::MidiFile midi;
            if (midi.readFrom(stream))
            {
                for (int track = 0; track < midi.getNumTracks(); ++track)
                {
                    const auto* events = midi.getTrack(track);
                    for (int i = 0; i < events->getNumEvents(); ++i)
                    {
                        const auto& message = events->getEventPointer(i)->message;
                        if (message.isSysEx())
                            sysex.append(message.getRawData(), static_cast<std::size_t>(message.getRawDataSize()));
                    }
                }
            }
            else error = "Could not read the MIDI file.";
        }
        else
            sysex = data;
        if (error.empty())
            parsed = spx::parseSysEx(static_cast<const std::uint8_t*>(sysex.getData()), sysex.getSize(),
                                    parsedPatches, error);
    }
    if (!parsed)
    {
        patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffff7b78));
        patchStatusLabel.setText(juce::String(error), juce::dontSendNotification);
        return;
    }

    setPatchBank(std::move(parsedPatches));

    rebuildPresetSelector();
    lastSelectedPresetId = 0;
    selectedPresetName.clear();
    selectedPresetValues.clear();
    presetModified = false;
    storePresetBrowserState();
    if (supportedPatchIndices.empty() || supportedPatchIndices.front() >= importedPatchCount)
    {
        patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffffc36b));
        patchStatusLabel.setText("No supported delay, Symphonic, Dual Pitch, reverb or amp patches found.",
                                 juce::dontSendNotification);
        return;
    }

    const auto importedSupported = std::count_if(supportedPatchIndices.begin(), supportedPatchIndices.end(),
                                                 [this](std::size_t index) { return index < importedPatchCount; });
    patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xff8f9ba6));
    patchStatusLabel.setText(
        juce::String(static_cast<int>(importedSupported))
            + " supported patches found. SPX audio is behavioural, not hardware-verified.",
        juce::dontSendNotification);
    patchSelector.setSelectedId(userPresetFiles.size() + 1, juce::sendNotificationSync);
}

void MagicFootAudioProcessorEditor::setPatchBank(std::vector<Ub99Bank::Patch> imported)
{
    importedPatchCount = imported.size();
    patchBank = std::move(imported);
    for (auto& patch : spx::factoryPatches())
        patchBank.push_back(std::move(patch));
    supportedPatchIndices.clear();
    for (std::size_t index = 0; index < patchBank.size(); ++index)
        if (patchBank[index].supportsEightTapDelay() || spx::supportsPatch(patchBank[index])
            || spx::supportsCombinedPatch(patchBank[index]) || spx::supportsAmpPatch(patchBank[index]))
            supportedPatchIndices.push_back(index);
}

void MagicFootAudioProcessorEditor::loadSelectedPatch()
{
    const auto selectedID = patchSelector.getSelectedId();
    if (selectedID <= 0)
        return;
    patchStatusLabel.setTooltip(juce::String{});

    if (selectedID <= userPresetFiles.size())
    {
        const auto result = userPresets.load(userPresetFiles[selectedID - 1]);
        if (result.failed())
        {
            patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffffb1a9));
            patchStatusLabel.setText(result.getErrorMessage(), juce::dontSendNotification);
            patchSelector.setSelectedId(lastSelectedPresetId, juce::dontSendNotification);
            if (presetModified) patchSelector.setText(selectedPresetName + " *", juce::dontSendNotification);
            return;
        }
        capturePresetSelection(selectedID);
        refreshSpxOverview();
        patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffe6d9ed));
        patchStatusLabel.setText("Loaded " + selectedPresetName + " with all module settings.", juce::dontSendNotification);
        return;
    }

    const auto index = selectedID - userPresetFiles.size() - 1;
    if (index < 0 || index >= static_cast<int>(supportedPatchIndices.size()))
        return;
    const auto patchIndex = supportedPatchIndices[static_cast<std::size_t>(index)];
    const auto& patch = patchBank[patchIndex];
    std::string error;
    const auto isDelay = patch.supportsEightTapDelay();
    const auto combined = spx::supportsCombinedPatch(patch);
    const auto ampPatch = spx::supportsAmpPatch(patch);
    juce::StringArray provisionalFields;
    const auto factoryIndex = patchIndex - importedPatchCount;
    const auto song = patchIndex >= importedPatchCount && factoryIndex >= spx::originalFactoryPatchCount;
    const auto applied = song ? processor.applySongFactoryPreset(factoryIndex - spx::originalFactoryPatchCount, error)
        : isDelay ? processor.applyUb99Patch(patch, &provisionalFields)
        : combined ? processor.applyCombinedPatch(patch, error, &provisionalFields)
        : ampPatch ? processor.applyAmpPatch(patch, error, &provisionalFields)
        : processor.applySpxPatch(patch, error);
    if (!applied)
    {
        patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffff7b78));
        patchStatusLabel.setText(error.empty() ? "Could not map the selected delay patch." : juce::String(error),
                                 juce::dontSendNotification);
        patchSelector.setSelectedId(lastSelectedPresetId, juce::dontSendNotification);
        if (presetModified) patchSelector.setText(selectedPresetName + " *", juce::dontSendNotification);
        return;
    }

    if (!song) processor.setFactoryTrim(factoryIndex);
    capturePresetSelection(selectedID);
    refreshSpxOverview();
    if (editingSpx) spxEditor.refreshParameters();
    if (editingAmp) ampEditor.refreshParameters();
    patchStatusLabel.setColour(juce::Label::textColourId, juce::Colour(0xffe6d9ed));
    const auto ampMulti = ampMultiChainValue->load(std::memory_order_relaxed) > 0.5f;
    auto status = selectedPresetName;
    if (song)
        status += " | Approximate song rig";
    else if (ampPatch && ampMulti)
        status += " | AMP / DIST MULTI chain";
    else if (combined)
        status += " | Delay / Reverb dual-effect";
    else if (ampPatch)
        status += " | AMP / DIST effect";
    else if (isDelay)
        status += " | 8-Tap Delay";
    else
        status += " | single effect; other modules disabled";

    if (provisionalFields.isEmpty())
        patchStatusLabel.setTooltip(juce::String{});
    else
    {
        juce::StringArray readableFields;
        for (const auto& field : provisionalFields)
        {
            juce::String readable;
            for (int i = 0; i < field.length(); ++i)
            {
                const auto character = field[i];
                if (i > 0 && juce::CharacterFunctions::isUpperCase(character)
                    && juce::CharacterFunctions::isLowerCase(field[i - 1]))
                    readable += " ";
                readable += juce::String::charToString(character);
            }
            readableFields.add(readable);
        }
        patchStatusLabel.setTooltip("Approximate parameter mappings: "
                                    + readableFields.joinIntoString(", "));
        status += " | Approx. " + juce::String(provisionalFields.size()) + " mappings";
    }
    patchStatusLabel.setText(status, juce::dontSendNotification);
}
