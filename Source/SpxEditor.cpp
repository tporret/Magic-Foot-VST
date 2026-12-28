#include "SpxEditor.h"
#include "MagicFootLookAndFeel.h"
#include "dsp/AmpEngine.h"
#include "dsp/SpxEffects.h"

#include <cmath>
#include <complex>
#include <vector>

namespace
{
const std::array<std::array<std::vector<spx::Parameter>, 2>, 3> groups {{
    {{
        { spx::modEnabled, spx::modMode, spx::modMix, spx::modRate, spx::modDepth, spx::modDelay,
          spx::modWave, spx::modFeedback, spx::symHighPass, spx::symLowPass,
          spx::lowShelfFrequency, spx::lowShelfGain, spx::peakFrequency, spx::peakGain,
          spx::peakQ, spx::highShelfFrequency, spx::highShelfGain, spx::phaseStages },
        { spx::pitchEngine, spx::pitchMode, spx::pitch1, spx::pitch2, spx::fine1, spx::fine2,
          spx::pitchDelay1, spx::pitchDelay2, spx::pitchFeedback1, spx::pitchFeedback2,
          spx::pitchLevel1, spx::pitchLevel2, spx::pitchPan1, spx::pitchPan2,
          spx::microCross, spx::microWidth, spx::phaseOffset, spx::phaseVoice }
    }},
    {{
        { spx::revEnabled, spx::revMode, spx::revType, spx::revMix, spx::revTime, spx::revPreDelay,
          spx::revDiffusion, spx::revDensity, spx::revErDelay, spx::revErBalance,
          spx::revRoomSize, spx::revLiveness, spx::revErNumber, spx::revFeedback, spx::infinitySize },
        { spx::revEngine, spx::infinityFreeze, spx::infinityRate, spx::infinityDepth,
          spx::revHighRatio, spx::revLowRatio, spx::revHighPass, spx::revLowPass,
          spx::revGateLevel, spx::revGateAttack, spx::revGateHold, spx::revGateDecay }
    }},
    {{
        { spx::routing, spx::combinedRouting, spx::vintageClock, spx::parallelMix,
          spx::parallelBalance, spx::combinedMix, spx::combinedBalance,
          spx::combinedFeedbackTime, spx::combinedFeedback },
        { spx::eq1Frequency, spx::eq1Gain, spx::eq1Q, spx::eq2Frequency,
          spx::eq2Gain, spx::eq2Q, spx::dynamicDepth }
    }}
}};
constexpr const char* pageNames[] { "MODULATION & PITCH", "REVERB & EARLY REFLECTIONS", "SPX ROUTING & WET EQ" };
constexpr const char* panelNames[][2] {
    { "MODULATION / SHELF & PARAMETRIC EQ", "DUAL PITCH / MODULATION EQ CURVE" },
    { "REVERB / EARLY REFLECTIONS", "ENGINE / DECAY RATIOS / FILTERS / GATE" },
    { "ROUTING / HARDWARE CLOCK", "2-BAND WET EQ / DYNAMIC FILTER" }
};
}

SpxEditor::SpxEditor(juce::AudioProcessorValueTreeState& parameters)
{
    description.setText("EXPERIMENTAL SPX | Displays are parameter previews, not audio measurements | Vintage: 31.25 kHz / PCM16",
                        juce::dontSendNotification);
    description.setColour(juce::Label::textColourId, juce::Colour(0xff62e0bd));
    addAndMakeVisible(description);
    for (std::size_t i = 0; i < tabs.size(); ++i)
    {
        tabs[i].setButtonText(pageNames[i]);
        tabs[i].onClick = [this, i] { setPage(static_cast<int>(i)); };
        addAndMakeVisible(tabs[i]);
    }
    for (std::size_t i = 0; i < sectionHeadings.size(); ++i)
    {
        auto& heading = sectionHeadings[i];
        heading.setFont(MagicFootTheme::mono(12.0f));
        heading.setColour(juce::Label::textColourId, MagicFootTheme::charcoal);
        heading.setBorderSize(juce::BorderSize<int>(0, 12, 0, 0));
        addAndMakeVisible(heading);
    }
    for (std::size_t i = 0; i < controls.size(); ++i)
    {
        auto& control = controls[i];
        const auto& info = spx::parameterInfo()[i];
        control.parameter = parameters.getParameter(info.id);
        control.value = parameters.getRawParameterValue(info.id);
        control.slider.setName(info.name);
        control.choice.setName(info.name);
        control.toggle.setName(info.name);
        control.label.setText(info.name, juce::dontSendNotification);
        control.label.setColour(juce::Label::textColourId, juce::Colour(0xffd5dde3));
        control.label.setFont(juce::Font(juce::FontOptions(11.0f)));
        addAndMakeVisible(control.label);
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(control.parameter))
        {
            control.choice.addItemList(choice->choices, 1);
            control.choice.onChange = [this, i]
            {
                setValue(i, static_cast<float>(controls[i].choice.getSelectedItemIndex()));
            };
            addAndMakeVisible(control.choice);
        }
        else if (dynamic_cast<juce::AudioParameterBool*>(control.parameter) != nullptr)
        {
            control.toggle.setButtonText(i == spx::vintageClock ? "31.25 kHz / PCM16" : i == spx::infinityFreeze ? "FREEZE" : "Enabled");
            control.toggle.onClick = [this, i] { setValue(i, controls[i].toggle.getToggleState() ? 1.0f : 0.0f); };
            addAndMakeVisible(control.toggle);
        }
        else
        {
            auto& slider = control.slider;
            slider.setRange(info.minimum, info.maximum, info.step);
            slider.setSliderStyle(juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle(juce::Slider::TextBoxRight, info.display != spx::Display::number, 90, 22);
            MagicFootTheme::sliderColours(slider);
            slider.textFromValueFunction = [i](double value)
            {
                const auto& info = spx::parameterInfo()[i];
                if (info.display == spx::Display::number && juce::String(info.unit) == "Hz" && value > 0)
                    return value >= 1000 ? juce::String(value / 1000, 2) + " kHz" : juce::String(value, 2) + " Hz";
                return juce::String(spx::valueText(static_cast<spx::Parameter>(i), static_cast<float>(value)));
            };
            slider.valueFromTextFunction = [i](const juce::String& text)
            {
                const auto number = text.getDoubleValue();
                return juce::String(spx::parameterInfo()[i].unit) == "Hz" && text.containsIgnoreCase("k")
                    ? number * 1000 : number;
            };
            slider.updateText();
            slider.onDragStart = [this, i]
            {
                controls[i].dragging = true;
                controls[i].parameter->beginChangeGesture();
            };
            slider.onValueChange = [this, i] { setValue(i, static_cast<float>(controls[i].slider.getValue())); };
            slider.onDragEnd = [this, i]
            {
                controls[i].parameter->endChangeGesture();
                controls[i].dragging = false;
            };
            if (i == spx::peakQ || i == spx::revGateDecay || i == spx::pitchMode)
                slider.setTooltip("Hardware index preserved; its acoustic control law is an uncalibrated behavioural hypothesis.");
            else if (info.display != spx::Display::number)
                slider.setTooltip("Stepped hardware index. Display conversion follows the public editor; exact Yamaha rounding is unverified.");
            addAndMakeVisible(slider);
        }
    }
    ampChainValue = parameters.getRawParameterValue("ampMultiChain");
    refreshParameters();
    setPage(0);
    startTimerHz(30);
}

SpxEditor::~SpxEditor()
{
    stopTimer();
    for (auto& control : controls)
        if (control.dragging)
            control.parameter->endChangeGesture();
}

void SpxEditor::setValue(std::size_t index, float value)
{
    auto& control = controls[index];
    if (!control.dragging) control.parameter->beginChangeGesture();
    control.parameter->setValueNotifyingHost(control.parameter->convertTo0to1(value));
    if (!control.dragging) control.parameter->endChangeGesture();
    if (index == spx::revMode)
        setValue(spx::revType, 0);
}

void SpxEditor::refreshParameters()
{
    const auto now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (lastRefresh > 0)
        lfoPhase = std::fmod(lfoPhase + (now - lastRefresh) * controls[spx::modRate].value->load(), 1.0);
    lastRefresh = now;
    for (auto& control : controls)
    {
        const auto value = control.value->load(std::memory_order_relaxed);
        if (!control.dragging) control.slider.setValue(value, juce::dontSendNotification);
        if (control.choice.getNumItems() > 0)
            control.choice.setSelectedItemIndex(static_cast<int>(value), juce::dontSendNotification);
        control.toggle.setToggleState(value > 0.5f, juce::dontSendNotification);
    }
    const auto mode = static_cast<int>(controls[spx::revMode].value->load(std::memory_order_relaxed));
    const auto types = mode == 0 ? 4 : mode == 1 ? 6 : 2;
    for (int i = 1; i <= 6; ++i)
        controls[spx::revType].choice.setItemEnabled(i, i <= types);
    // Dim controls the active routing ignores, so every live knob changes the sound.
    const auto load = [this](spx::Parameter p) { return controls[p].value->load(std::memory_order_relaxed); };
    const auto combined = load(spx::combinedRouting) > 0.5f;
    const auto ampChain = !combined && ampChainValue != nullptr && ampChainValue->load(std::memory_order_relaxed) > 0.5f;
    const auto parallel = !combined && !ampChain && static_cast<int>(load(spx::routing)) == 3;
    const auto overridden = [&](std::size_t p) -> const char*
    {
        switch (p)
        {
            case spx::revEngine: return mode == 0 ? nullptr : "Reverb Algorithm (Reverb only)";
            case spx::infinityFreeze: case spx::infinitySize: case spx::infinityDepth: case spx::infinityRate:
                return mode == 0 && load(spx::revEngine) > 0.5f ? nullptr : "Reverb Engine (SPX Infinity only)";
            case spx::microCross: case spx::microWidth:
                return load(spx::pitchEngine) == 2 ? nullptr : "Dual Pitch Engine (MicroPitch only)";
            case spx::phaseOffset: case spx::phaseVoice:
                return load(spx::phaseStages) > 0 ? nullptr : "Stereo Phasing Stages (all-pass only)";
            case spx::modMix: return parallel ? "Reverb + Symphonic Level / Balance" : nullptr;
            case spx::revMix: return combined ? "Combined Wet Level / Balance"
                                    : parallel ? "Reverb + Symphonic Level / Balance" : nullptr;
            case spx::routing: return combined ? "Delay / Reverb Routing" : ampChain ? "AMP MULTI series chain" : nullptr;
            case spx::parallelMix: case spx::parallelBalance: return parallel ? nullptr : "SPX Routing (Reverb + Symphonic only)";
            case spx::combinedMix: case spx::combinedBalance: return combined ? nullptr : "Delay / Reverb Routing (dual-effect only)";
            case spx::combinedFeedback: case spx::combinedFeedbackTime:
                return combined || ampChain ? nullptr : "per-tap delay feedback";
            default: return nullptr;
        }
    };
    for (std::size_t i = 0; i < controls.size(); ++i)
    {
        const auto* reason = overridden(i);
        auto& control = controls[i];
        if (control.label.isEnabled() == (reason == nullptr)) continue;
        const auto tip = reason == nullptr ? juce::String() : "Inactive in this routing: set by " + juce::String(reason);
        for (auto* component : std::initializer_list<juce::Component*> { &control.label, &control.slider, &control.choice, &control.toggle })
        {
            component->setEnabled(reason == nullptr);
            component->setAlpha(reason == nullptr ? 1.0f : 0.4f);
        }
        control.label.setTooltip(tip);
    }
    if (isVisible()) repaint();
}

void SpxEditor::setPage(int page)
{
    jassert(page >= 0 && page < 3);
    currentPage = juce::jlimit(0, 2, page);
    for (std::size_t i = 0; i < tabs.size(); ++i)
        tabs[i].setToggleState(static_cast<int>(i) == currentPage, juce::dontSendNotification);
    resized();
    repaint();
    if (onPageChanged) onPageChanged();
}

void SpxEditor::resized()
{
    const auto half = getWidth() / 2;
    for (std::size_t i = 0; i < tabs.size(); ++i)
        tabs[i].setBounds(static_cast<int>(i) * getWidth() / 3, 0, getWidth() / 3 - 4, 28);
    description.setBounds(8, getHeight() - 24, getWidth() - 16, 22);
    for (auto& control : controls)
    {
        control.label.setVisible(false);
        control.slider.setVisible(false);
        control.choice.setVisible(false);
        control.toggle.setVisible(false);
    }
    for (std::size_t panel = 0; panel < 2; ++panel)
    {
        const auto x = static_cast<int>(panel) * half;
        sectionHeadings[panel].setText(panelNames[currentPage][panel], juce::dontSendNotification);
        sectionHeadings[panel].setBounds(x + 8, 36, half - 16, 24);
        const auto& indices = groups[static_cast<std::size_t>(currentPage)][panel];
        const auto cellWidth = (half - 40) / 2;
        for (std::size_t position = 0; position < indices.size(); ++position)
        {
            auto& control = controls[indices[position]];
            const auto slot = position;
            const auto cx = x + 16 + static_cast<int>(slot % 2) * (cellWidth + 8);
            const auto cy = 198 + static_cast<int>(slot / 2) * 44;
            control.label.setVisible(true);
            control.slider.setVisible(control.choice.getNumItems() == 0
                                       && dynamic_cast<juce::AudioParameterBool*>(control.parameter) == nullptr);
            control.choice.setVisible(control.choice.getNumItems() > 0);
            control.toggle.setVisible(dynamic_cast<juce::AudioParameterBool*>(control.parameter) != nullptr);
            control.label.setBounds(cx, cy, cellWidth, 18);
            const juce::Rectangle<int> bounds(cx, cy + 18, cellWidth, 26);
            control.slider.setBounds(bounds);
            control.choice.setBounds(bounds);
            control.toggle.setBounds(bounds);
        }
    }
}

void SpxEditor::paint(juce::Graphics& g)
{
    using namespace MagicFootTheme;
    const auto half = getWidth() / 2;
    const auto value = [this](spx::Parameter p) { return controls[p].value->load(std::memory_order_relaxed); };
    const auto physical = [&](spx::Parameter p) { return spx::physicalValue(p, value(p)); };
    for (int panel = 0; panel < 2; ++panel)
    {
        const auto x = static_cast<float>(panel * half);
        bezel(g, { x, 32.0f, static_cast<float>(half - 8), static_cast<float>(getHeight() - 60) });
        g.setColour(well);
        g.fillRoundedRectangle(x + 8, 190, static_cast<float>(half - 24), static_cast<float>(getHeight() - 226), 6);
        const juce::Rectangle<float> display(x + 12, 64, static_cast<float>(half - 32), 120);
        g.setColour(screen);
        g.fillRoundedRectangle(display, 6);
        g.setColour(mint.withAlpha(0.12f));
        for (int k = 1; k < 8; ++k)
        {
            const auto gx = display.getX() + display.getWidth() * static_cast<float>(k) / 8;
            g.drawVerticalLine(juce::roundToInt(gx), display.getY() + 22, display.getBottom());
        }
        g.setFont(mono(10));
        g.setColour(lime);
        const auto caption = currentPage == 0 ? (panel == 0 ? "QUADRATURE LFO / 0  90  180  270 DEG" : "MODULATION EQ / 20 Hz - 20 kHz")
            : currentPage == 1 ? (panel == 0 ? "EARLY REFLECTIONS / PARAMETER PREVIEW" : "REVERB DECAY / PARAMETER PREVIEW")
            : (panel == 0 ? "SIGNAL ROUTING / HARDWARE CLOCK" : "WET EQ / 20 Hz - 20 kHz");
        g.drawText(caption, display.reduced(8, 4).withHeight(18), juce::Justification::left);
        auto plot = display.reduced(10, 10).withTrimmedTop(22);
        if (currentPage == 0 && panel == 0)
        {
            const std::array<juce::Colour, 4> colours { mint, lime, juce::Colour(0xff7d9cff), juce::Colour(0xffd57de0) };
            for (int voice = 0; voice < 4; ++voice)
            {
                juce::Path wave;
                for (int pixel = 0; pixel <= static_cast<int>(plot.getWidth()); ++pixel)
                {
                    const auto phase = static_cast<float>(lfoPhase) + static_cast<float>(pixel) / plot.getWidth()
                        + static_cast<float>(voice) * 0.25f;
                    const auto sample = value(spx::modWave) < 0.5f ? std::sin(phase * juce::MathConstants<float>::twoPi)
                        : 1 - 4 * std::abs(std::fmod(phase + 0.25f, 1.0f) - 0.5f);
                    const auto y = plot.getCentreY() - sample * plot.getHeight() * 0.43f * value(spx::modDepth) / 100;
                    if (pixel == 0) wave.startNewSubPath(plot.getX(), y);
                    else wave.lineTo(plot.getX() + static_cast<float>(pixel), y);
                }
                g.setColour(colours[static_cast<std::size_t>(voice)].withAlpha(0.8f));
                g.strokePath(wave, juce::PathStrokeType(1.3f));
            }
        }
        else if (currentPage != 1 && panel == 1)
        {
            using Biquad = amp::Engine::Biquad;
            std::array<Biquad, 3> filters;
            if (currentPage == 0)
            {
                filters[0].set(44100, Biquad::Kind::lowShelf, physical(spx::lowShelfFrequency), value(spx::lowShelfGain), 0.7f);
                filters[1].set(44100, Biquad::Kind::peak, physical(spx::peakFrequency), value(spx::peakGain),
                               std::max(0.1f, value(spx::peakQ) * spx::Tuning{}.rawQScale));
                filters[2].set(44100, Biquad::Kind::highShelf, physical(spx::highShelfFrequency), value(spx::highShelfGain), 0.7f);
            }
            else
            {
                filters[0].set(44100, Biquad::Kind::peak, value(spx::eq1Frequency), value(spx::eq1Gain), value(spx::eq1Q));
                filters[1].set(44100, Biquad::Kind::peak, value(spx::eq2Frequency), value(spx::eq2Gain), value(spx::eq2Q));
            }
            juce::Path curve;
            for (int pixel = 0; pixel <= static_cast<int>(plot.getWidth()); ++pixel)
            {
                const auto frequency = 20 * std::pow(1000.0, static_cast<double>(pixel) / plot.getWidth());
                const auto z = std::polar(1.0, -juce::MathConstants<double>::twoPi * frequency / 44100);
                double magnitude = 1;
                for (int band = 0; band < (currentPage == 0 ? 3 : 2); ++band)
                {
                    const auto& c = filters[static_cast<std::size_t>(band)].coefficients;
                    magnitude *= std::abs((static_cast<double>(c[0]) + static_cast<double>(c[1]) * z + static_cast<double>(c[2]) * z * z)
                        / (1.0 + static_cast<double>(c[3]) * z + static_cast<double>(c[4]) * z * z));
                }
                const auto db = static_cast<float>(20 * std::log10(std::max(1.0e-6, magnitude)));
                const auto y = plot.getCentreY() - juce::jlimit(-24.0f, 24.0f, db) / 48 * plot.getHeight();
                if (pixel == 0) curve.startNewSubPath(plot.getX(), y);
                else curve.lineTo(plot.getX() + static_cast<float>(pixel), y);
            }
            g.setColour(mint);
            g.strokePath(curve, juce::PathStrokeType(2));
        }
        else if (currentPage == 1)
        {
            if (panel == 0)
            {
                const spx::Tuning tuning;
                const auto count = juce::jlimit(1, 19, static_cast<int>(value(spx::revErNumber)));
                for (int i = 0; i < count; ++i)
                {
                    const auto fraction = tuning.reflectionMs[static_cast<std::size_t>(i)] / 110;
                    const auto px = plot.getX() + fraction * plot.getWidth();
                    const auto height = plot.getHeight() * std::exp(-fraction * (1 + value(spx::revLiveness) * 0.3f));
                    g.setColour(i % 2 == 0 ? mint : lime);
                    g.drawLine(px, plot.getBottom(), px, plot.getBottom() - height, 2);
                }
            }
            else
            {
                juce::Path envelope;
                const bool infinity = value(spx::revEngine) > 0.5f && value(spx::revMode) == 0;
                const bool frozen = infinity && value(spx::infinityFreeze) > 0.5f;
                if (frozen)
                {
                    g.setColour(juce::Colour(0xffffbf54));
                    g.setFont(mono(18));
                    g.drawText(value(spx::revEnabled) > 0.5f ? "SPX INFINITY  /  FROZEN" : "FREEZE  /  BYPASSED",
                               plot.toNearestInt(), juce::Justification::centred);
                    continue;
                }
                const auto seconds = physical(spx::revTime);
                for (int pixel = 0; pixel <= static_cast<int>(plot.getWidth()); ++pixel)
                {
                    const auto time = static_cast<float>(pixel) / plot.getWidth() * (seconds + 0.5f);
                    const auto amplitude = time < value(spx::revPreDelay) * 0.001f ? 0.0f
                        : std::exp(-6.9078f * (time - value(spx::revPreDelay) * 0.001f) / seconds);
                    const auto y = plot.getBottom() - amplitude * plot.getHeight();
                    if (pixel == 0) envelope.startNewSubPath(plot.getX(), y);
                    else envelope.lineTo(plot.getX() + static_cast<float>(pixel), y);
                }
                g.setColour(mint);
                g.strokePath(envelope, juce::PathStrokeType(2));
                g.setColour(lime);
                g.drawText(juce::String(seconds, 1) + " s / nominal RT60", plot.toNearestInt(), juce::Justification::bottomRight);
            }
        }
        else
        {
            g.setColour(mint);
            g.setFont(mono(12));
            g.drawFittedText(controls[spx::routing].choice.getText() + "\n"
                + controls[spx::combinedRouting].choice.getText() + "\n"
                + (value(spx::vintageClock) > 0.5f ? "VINTAGE 31.25 kHz / PCM16" : "MODERN CLOCK"),
                plot.toNearestInt(), juce::Justification::centred, 3);
        }
    }
}
