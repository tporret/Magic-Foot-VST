#pragma once

#include "dsp/AmpEngine.h"

#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <vector>

class MagicFootAudioProcessor;
// AMP MULTI / DIST MULTI page: compressor, amp front end, noise gate and visual pre/post-clipping EQ.
class AmpEditor final : public juce::Component, private juce::Timer
{
public:
    // gainReductionMeter: optional compressor GR (dB) published by the processor.
    explicit AmpEditor(juce::AudioProcessorValueTreeState& parameters,
                       std::atomic<float>* gainReductionMeter = nullptr,
                       MagicFootAudioProcessor* processor = nullptr);
    ~AmpEditor() override;
    void paint(juce::Graphics& graphics) override;
    void resized() override;
    void refreshParameters();

    // Frequency-response display; drag a handle for freq/gain, mouse wheel for Q.
    class EqCurve final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        using Kind = amp::Engine::Biquad::Kind;
        EqCurve(AmpEditor& owner, std::vector<amp::Parameter> bands, std::vector<Kind> kinds);
        void paint(juce::Graphics& graphics) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;
        float responseDb(float frequency) const;
        juce::Point<float> handlePosition(std::size_t band) const;

    private:
        float xForFrequency(float frequency) const;
        float yForDb(float db) const;
        int nearestBand(juce::Point<float> position) const;
        AmpEditor& owner;
        std::vector<amp::Parameter> bands;
        std::vector<Kind> kinds;
        int dragBand = -1;
    };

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
    static juce::Rectangle<int> meterBounds();
    void setValue(std::size_t index, float value);
    void beginDrag(std::size_t index);
    void endDrag(std::size_t index);
    float value(std::size_t index) const { return controls[index].value->load(std::memory_order_relaxed); }

    std::array<Control, amp::parameterCount + comp::parameterCount> controls;
    static constexpr std::size_t compControl(comp::Parameter parameter) { return amp::parameterCount + parameter; }
    juce::ToggleButton speakerSimButton { "Speaker Sim" };
    juce::TextButton loadNamButton { "LOAD .NAM" };
    juce::Label namFilename, checkResult;
    juce::ComboBox interfaceProfile;
    juce::TextButton checkInput { "Test 10s" };
    bool checking = false;
    std::unique_ptr<juce::FileChooser> namChooser;
    MagicFootAudioProcessor* processor = nullptr;
    bool namVisible = false;
    float lastCabinet = 2;
    std::array<juce::Label, 5> headings;
    EqCurve preCurve, postCurve;
    std::atomic<float>* gainReductionMeter = nullptr;
    float shownGainReductionDb = 0, gateDb = 0, limiterDb = 0;
};
