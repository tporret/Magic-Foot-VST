#pragma once

#include "dsp/SpxParameters.h"

#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <functional>

class SpxEditor final : public juce::Component, private juce::Timer
{
public:
    explicit SpxEditor(juce::AudioProcessorValueTreeState& parameters);
    ~SpxEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void refreshParameters();
    void setPage(int page);
    int getPage() const { return currentPage; }
    std::function<void()> onPageChanged;

private:
    struct Control
    {
        juce::Label label;
        juce::Slider slider;
        juce::ComboBox choice;
        juce::ToggleButton toggle;
        juce::RangedAudioParameter* parameter = nullptr;
        std::atomic<float>* value = nullptr;
        bool dragging = false;
    };
    void timerCallback() override { refreshParameters(); }
    void setValue(std::size_t index, float value);
    juce::Label description;
    int currentPage = 0;
    double lfoPhase = 0, lastRefresh = 0;
    std::array<juce::TextButton, 3> tabs;
    std::array<juce::Label, 2> sectionHeadings;
    std::array<Control, spx::parameterCount> controls;
    std::atomic<float>* ampChainValue = nullptr;
};
