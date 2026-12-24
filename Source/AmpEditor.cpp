#include "AmpEditor.h"
#include "MagicFootLookAndFeel.h"
#include "PluginProcessor.h"

#include <cmath>
#include <complex>

namespace
{
const auto accent = MagicFootTheme::mint, silver = MagicFootTheme::silver, lcd = MagicFootTheme::screen,
           ink = MagicFootTheme::ink, muted = MagicFootTheme::muted;
const std::array<juce::Colour, 4> bandColours { juce::Colour(0xff62e0bd), juce::Colour(0xff7d9cff),
                                                juce::Colour(0xffe0a862), juce::Colour(0xffd57de0) };
constexpr float minHz = 20, maxHz = 20000, rangeDb = 15, curveRate = 48000;

template <typename Info>
juce::String valueText(const Info& info, double value)
{
    const juce::String unit(info.unit);
    const auto fixed = [](double v, int places) { return juce::String::formatted("%.*f", places, std::abs(v) < 0.005 ? 0.0 : v); };
    if (unit == "Hz") return value >= 1000 ? fixed(value / 1000, 2) + " kHz" : fixed(value, 0) + " Hz";
    if (unit == "dB") return (value >= 0.05 ? "+" : "") + fixed(value, 1) + " dB";
    if (unit == "ms") return value >= 1000 ? fixed(value / 1000, 2) + " s" : fixed(value, value < 10 ? 1 : 0) + " ms";
    if (juce::String(info.name).endsWith(" Q")) return "Q " + fixed(value, 2);
    return fixed(value, 1);
}
}

AmpEditor::AmpEditor(juce::AudioProcessorValueTreeState& parameters, std::atomic<float>* gainReductionMeter,
                     MagicFootAudioProcessor* processor)
    : preCurve(*this, { amp::preEq1Freq, amp::preEq2Freq, amp::preEq3Freq },
               { EqCurve::Kind::lowShelf, EqCurve::Kind::peak, EqCurve::Kind::highShelf }),
      postCurve(*this, { amp::postEq1Freq, amp::postEq2Freq, amp::postEq3Freq, amp::postEq4Freq },
                { EqCurve::Kind::peak, EqCurve::Kind::peak, EqCurve::Kind::peak, EqCurve::Kind::peak }),
      processor(processor), gainReductionMeter(gainReductionMeter)
{
    constexpr const char* headingTexts[] { "AMP / DISTORTION", "NOISE GATE",
                                           "3-BAND PRE-EQ  |  PRE-CLIPPING", "4-BAND PARAMETRIC POST-EQ  |  POST-CLIPPING",
                                           "COMPRESSOR  |  PRE-GATE" };
    for (std::size_t i = 0; i < headings.size(); ++i)
    {
        headings[i].setText(headingTexts[i], juce::dontSendNotification);
        headings[i].setFont(MagicFootTheme::mono(12.0f));
        headings[i].setColour(juce::Label::textColourId, juce::Colour(0xff26282a));
        addAndMakeVisible(headings[i]);
    }
    const auto setup = [this, &parameters](std::size_t i, const auto& info, bool band, bool compact)
    {
        auto& control = controls[i];
        control.parameter = parameters.getParameter(info.id);
        control.value = parameters.getRawParameterValue(info.id);
        control.label.setText(juce::String(info.name).replace("Comp ", ""), juce::dontSendNotification);
        control.label.setColour(juce::Label::textColourId, ink);
        if (compact) control.label.setJustificationType(juce::Justification::centred);
        if (!band && i != amp::enabled && i != compControl(comp::enabled)) addAndMakeVisible(control.label);
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(control.parameter))
        {
            control.choice.setName(info.name);
            control.choice.addItemList(choice->choices, 1);
            if (i == amp::type) control.choice.addItem("NAM Capture", amp::namType + 1);
            control.choice.onChange = [this, i]
            {
                const auto selected = controls[i].choice.getSelectedItemIndex();
                if (i == amp::type)
                {
                    setValue(amp::namEnabled, selected == amp::namType ? 1.0f : 0.0f);
                    if (selected == amp::namType) return;
                }
                setValue(i, static_cast<float>(selected));
            };
            addAndMakeVisible(control.choice);
        }
        else if (dynamic_cast<juce::AudioParameterBool*>(control.parameter) != nullptr)
        {
            control.toggle.setButtonText("Enabled");
            control.toggle.setColour(juce::ToggleButton::tickColourId, accent);
            control.toggle.onClick = [this, i] { setValue(i, controls[i].toggle.getToggleState() ? 1.0f : 0.0f); };
            addAndMakeVisible(control.toggle);
        }
        else
        {
            auto& slider = control.slider;
            slider.setName(info.name);
            slider.setTooltip(info.name);
            const auto range = control.parameter->getNormalisableRange();
            slider.setNormalisableRange({ range.start, range.end, range.interval, range.skew, range.symmetricSkew });
            slider.setSliderStyle(juce::Slider::LinearHorizontal);
            slider.setTextBoxStyle(compact ? juce::Slider::TextBoxBelow : juce::Slider::TextBoxLeft,
                                   false, compact ? 100 : band ? 82 : 86, compact ? 18 : 22);
            MagicFootTheme::sliderColours(slider);
            slider.textFromValueFunction = [this, i, &info](double value)
            {
                if (i == amp::gain && namVisible)
                    return juce::String((value - 5) * 4.8, 1) + " dB";
                return valueText(info, value);
            };
            slider.updateText();
            slider.valueFromTextFunction = [this, i](const juce::String& text)
            {
                const auto number = text.retainCharacters("0123456789.-").getDoubleValue();
                if (i == amp::gain && namVisible) return number / 4.8 + 5;
                return text.containsIgnoreCase("k") || text.endsWithIgnoreCase(" s") ? number * 1000 : number;
            };
            slider.onDragStart = [this, i] { beginDrag(i); };
            slider.onValueChange = [this, i] { setValue(i, static_cast<float>(controls[i].slider.getValue())); };
            slider.onDragEnd = [this, i] { endDrag(i); };
            addAndMakeVisible(slider);
        }
    };
    for (std::size_t i = 0; i < amp::parameterCount; ++i)
        setup(i, amp::parameterInfo()[i], i >= amp::preEq1Freq && i <= amp::postEq4Q, false);
    for (std::size_t i = 0; i < comp::parameterCount; ++i)
        setup(amp::parameterCount + i, comp::parameterInfo()[i], false, true);
    controls[compControl(comp::enabled)].toggle.setButtonText("Compressor");
    controls[compControl(comp::enabled)].toggle.setTooltip(
        "MULTI compressor ahead of the noise gate; off (or 1:1 at 0 dB) is a clean bypass.");
    controls[amp::enabled].toggle.setButtonText("Amp / Dist Enabled");
    controls[amp::namEnabled].toggle.setVisible(false);
    controls[amp::namEnabled].label.setVisible(false);
    controls[amp::cabinet].label.setText("Speaker Model", juce::dontSendNotification);
    controls[amp::type].label.setText("Amp / Dist Type", juce::dontSendNotification);
    speakerSimButton.setTooltip("Off bypasses the cabinet emulation, e.g. when feeding a real power amp / cab.");
    speakerSimButton.setColour(juce::ToggleButton::tickColourId, accent);
    speakerSimButton.onClick = [this]
    {
        const auto cabinet = value(amp::cabinet);
        if (cabinet > 0.5f) lastCabinet = cabinet;
        setValue(amp::cabinet, speakerSimButton.getToggleState() ? lastCabinet : 0.0f);
    };
    addAndMakeVisible(speakerSimButton);
    loadNamButton.setName("Load NAM Capture");
    loadNamButton.setEnabled(processor != nullptr);
    loadNamButton.onClick = [this]
    {
        namChooser = std::make_unique<juce::FileChooser>("Load NAM Capture", juce::File(), "*.nam");
        const juce::Component::SafePointer<AmpEditor> safe(this);
        namChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe](const juce::FileChooser& chooser)
            {
                if (safe == nullptr || chooser.getResult() == juce::File()) return;
                const auto result = safe->processor->loadNamFile(chooser.getResult());
                if (result.failed())
                    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                          "NAM Capture", result.getErrorMessage());
                safe->refreshParameters();
            });
    };
    namFilename.setName("NAM Capture Filename");
    namFilename.setFont(MagicFootTheme::mono(11.0f));
    namFilename.setColour(juce::Label::backgroundColourId, MagicFootTheme::lime);
    namFilename.setColour(juce::Label::textColourId, MagicFootTheme::lcdInk);
    namFilename.setJustificationType(juce::Justification::centredLeft);
    addChildComponent(loadNamButton);
    addChildComponent(namFilename);
    preCurve.setTitle("Pre-Clipping EQ Curve");
    postCurve.setTitle("Post-Clipping EQ Curve");
    addAndMakeVisible(preCurve);
    addAndMakeVisible(postCurve);
    refreshParameters();
    startTimerHz(30);
}

AmpEditor::~AmpEditor()
{
    stopTimer();
    for (auto& control : controls)
        if (control.dragging) control.parameter->endChangeGesture();
}

void AmpEditor::setValue(std::size_t index, float newValue)
{
    auto& control = controls[index];
    if (!control.dragging) control.parameter->beginChangeGesture();
    control.parameter->setValueNotifyingHost(control.parameter->convertTo0to1(newValue));
    if (!control.dragging) control.parameter->endChangeGesture();
}

void AmpEditor::beginDrag(std::size_t index)
{
    controls[index].dragging = true;
    controls[index].parameter->beginChangeGesture();
}

void AmpEditor::endDrag(std::size_t index)
{
    if (!controls[index].dragging) return;
    controls[index].parameter->endChangeGesture();
    controls[index].dragging = false;
}

void AmpEditor::refreshParameters()
{
    for (std::size_t i = 0; i < controls.size(); ++i)
    {
        auto& control = controls[i];
        const auto current = control.value->load(std::memory_order_relaxed);
        if (!control.dragging) control.slider.setValue(current, juce::dontSendNotification);
        if (control.choice.getNumItems() > 0)
            control.choice.setSelectedItemIndex(i == amp::type && value(amp::namEnabled) > 0.5f
                ? amp::namType : juce::roundToInt(current), juce::dontSendNotification);
        control.toggle.setToggleState(current > 0.5f, juce::dontSendNotification);
    }
    const auto cabinet = value(amp::cabinet);
    if (cabinet > 0.5f) lastCabinet = cabinet;
    speakerSimButton.setToggleState(cabinet > 0.5f, juce::dontSendNotification);
    const auto showNam = value(amp::namEnabled) > 0.5f;
    if (showNam != namVisible)
    {
        namVisible = showNam;
        loadNamButton.setVisible(showNam);
        namFilename.setVisible(showNam);
        for (const auto index : { amp::tone, amp::presence })
        {
            controls[index].slider.setVisible(!showNam);
            controls[index].label.setVisible(!showNam);
        }
        controls[amp::namInputCalDbu].slider.setVisible(showNam);
        controls[amp::namInputCalDbu].label.setVisible(showNam);
        controls[amp::gain].slider.updateText();
        resized();
    }
    if (processor != nullptr && showNam)
    {
        const auto path = processor->getNamPath();
        const auto status = processor->getNamStatus();
        const auto filename = path.isEmpty() ? juce::String("NO CAPTURE") : juce::File(path).getFileName();
        namFilename.setText(status.startsWith("READY") ? filename : status, juce::dontSendNotification);
        namFilename.setTooltip(path + "\n" + status);
    }
    preCurve.repaint();
    postCurve.repaint();
    // Instant attack, ~300 ms visual fall-back at the 30 Hz refresh.
    const auto reduction = gainReductionMeter != nullptr ? gainReductionMeter->load(std::memory_order_relaxed) : 0.0f;
    shownGainReductionDb = std::max(reduction, shownGainReductionDb * 0.9f);
    if (shownGainReductionDb < 0.05f) shownGainReductionDb = 0;
    repaint(meterBounds());
}

juce::Rectangle<int> AmpEditor::meterBounds() { return { 804, 676, 140, 56 }; }

void AmpEditor::paint(juce::Graphics& graphics)
{
    for (const auto& area : { juce::Rectangle<float>(0, 0, 300, 640), juce::Rectangle<float>(312, 0, 640, 316),
                              juce::Rectangle<float>(312, 324, 640, 316), juce::Rectangle<float>(0, 648, 952, 92) })
    {
        MagicFootTheme::bezel(graphics, area);
    }
    graphics.setColour(MagicFootTheme::well);
    graphics.fillRoundedRectangle(8, 34, 284, 336, 8.0f);
    graphics.fillRoundedRectangle(8, 406, 284, 226, 8.0f);
    graphics.fillRoundedRectangle(320, 226, 624, 84, 8.0f);
    graphics.fillRoundedRectangle(320, 550, 624, 84, 8.0f);
    graphics.fillRoundedRectangle(8, 676, 788, 56, 8.0f);

    // Gain-reduction meter (0-24 dB, grows leftwards from the right edge like a hardware GR bar).
    const auto meter = meterBounds().toFloat();
    graphics.setColour(lcd);
    graphics.fillRoundedRectangle(meter, 8.0f);
    graphics.setColour(silver);
    graphics.drawRoundedRectangle(meter.reduced(0.5f), 8.0f, 1.0f);
    const auto bar = meter.reduced(10, 0).withTrimmedTop(30).withHeight(14);
    graphics.setColour(juce::Colour(0xff26362f));
    graphics.fillRoundedRectangle(bar, 3.0f);
    const auto active = value(compControl(comp::enabled)) > 0.5f;
    const auto fraction = juce::jlimit(0.0f, 1.0f, shownGainReductionDb / 24.0f);
    graphics.setColour(juce::Colour(0xffe0a862));
    graphics.fillRoundedRectangle(bar.withLeft(bar.getRight() - bar.getWidth() * fraction), 3.0f);
    graphics.setColour(juce::Colour(0xff3c5248));
    for (const auto db : { 3.0f, 6.0f, 12.0f, 18.0f })
        graphics.drawVerticalLine(juce::roundToInt(bar.getRight() - bar.getWidth() * db / 24.0f), bar.getY(), bar.getBottom());
    graphics.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    graphics.setColour(active ? accent : muted);
    graphics.drawText("GR", meter.reduced(10, 6).withHeight(16), juce::Justification::left);
    graphics.drawText(active ? "-" + juce::String(shownGainReductionDb, 1) + " dB" : "BYPASS",
                      meter.reduced(10, 6).withHeight(16), juce::Justification::right);
}

void AmpEditor::resized()
{
    const auto row = [this](std::size_t index, int y)
    {
        auto& control = controls[index];
        control.label.setBounds(16, y, 104, 28);
        const juce::Rectangle<int> bounds(120, y, 164, 28);
        control.slider.setBounds(bounds);
        control.choice.setBounds(bounds);
        control.toggle.setBounds(16, y, 268, 28);
    };
    headings[0].setBounds(12, 4, 280, 26);
    controls[amp::namInputCalDbu].slider.setVisible(namVisible);
    controls[amp::namInputCalDbu].label.setVisible(namVisible);
    auto y = 40;
    row(amp::type, y);
    y += 36;
    if (namVisible)
    {
        loadNamButton.setBounds(16, y, 88, 28);
        namFilename.setBounds(110, y, 174, 28);
        y += 36;
    }
    for (const auto index : { amp::inputTrim, amp::gain, amp::tone, amp::presence, amp::master, amp::cabinet })
    {
        if (namVisible && (index == amp::tone || index == amp::presence)) continue;
        row(index, y);
        y += 36;
    }
    if (namVisible)
    {
        row(amp::namInputCalDbu, y);
        controls[amp::namInputCalDbu].label.setText("Input Cal (dBu)", juce::dontSendNotification);
        y += 36;
    }
    speakerSimButton.setBounds(16, y, 268, 28);
    row(amp::enabled, y + 36);
    headings[1].setBounds(12, 374, 280, 26);
    y = 412;
    for (const auto index : { amp::gateThreshold, amp::gateAttack, amp::gateHold, amp::gateDecay })
    {
        row(index, y);
        y += 52;
    }

    const auto bandColumns = [this](const std::array<amp::Parameter, 4>& firsts, std::size_t count, int top)
    {
        for (std::size_t band = 0; band < count; ++band)
            for (int k = 0; k < 3; ++k)
                controls[static_cast<std::size_t>(firsts[band]) + static_cast<std::size_t>(k)].slider.setBounds(
                    326 + static_cast<int>(band) * 155, top + k * 26, 150, 24);
    };
    headings[2].setBounds(324, 4, 600, 26);
    preCurve.setBounds(320, 32, 624, 188);
    bandColumns({ amp::preEq1Freq, amp::preEq2Freq, amp::preEq3Freq, amp::preEq3Freq }, 3, 230);
    controls[amp::preEqLevel].label.setBounds(791, 230, 150, 24);
    controls[amp::preEqLevel].slider.setBounds(791, 256, 150, 24);
    headings[3].setBounds(324, 328, 600, 26);
    postCurve.setBounds(320, 356, 624, 188);
    bandColumns(amp::postEqBands, 4, 554);

    headings[4].setBounds(12, 650, 400, 24);
    controls[compControl(comp::enabled)].toggle.setBounds(16, 690, 112, 28);
    auto x = 132;
    for (const auto parameter : { comp::threshold, comp::ratio, comp::attack, comp::release, comp::knee, comp::level })
    {
        auto& control = controls[compControl(parameter)];
        control.label.setBounds(x, 678, 106, 18);
        control.slider.setBounds(x, 697, 106, 34);
        control.choice.setBounds(x, 705, 106, 26);
        x += 110;
    }
}

AmpEditor::EqCurve::EqCurve(AmpEditor& owner, std::vector<amp::Parameter> bands, std::vector<Kind> kinds)
    : owner(owner), bands(std::move(bands)), kinds(std::move(kinds))
{
    setTooltip("Drag a band handle to set Freq / Gain; mouse wheel over a handle sets Q.");
}

float AmpEditor::EqCurve::xForFrequency(float frequency) const
{
    return static_cast<float>(getWidth()) * std::log(frequency / minHz) / std::log(maxHz / minHz);
}

float AmpEditor::EqCurve::yForDb(float db) const
{
    const auto half = static_cast<float>(getHeight()) * 0.5f;
    return half - db / rangeDb * (half - 10.0f);
}

float AmpEditor::EqCurve::responseDb(float frequency) const
{
    const auto w = 2 * juce::MathConstants<double>::pi * frequency / curveRate;
    const auto z1 = std::polar(1.0, -w), z2 = z1 * z1;
    double magnitude = 1;
    for (std::size_t band = 0; band < bands.size(); ++band)
    {
        const auto first = static_cast<std::size_t>(bands[band]);
        auto q = owner.value(first + 2);
        // Matches AmpEngine: shelf slopes are limited to Q 0.3-2.
        if (kinds[band] != Kind::peak) q = juce::jlimit(0.3f, 2.0f, q);
        amp::Engine::Biquad biquad;
        biquad.set(curveRate, kinds[band], owner.value(first), owner.value(first + 1), q);
        const auto c = [&biquad](std::size_t k) { return static_cast<double>(biquad.coefficients[k]); };
        magnitude *= std::abs((c(0) + c(1) * z1 + c(2) * z2) / (1.0 + c(3) * z1 + c(4) * z2));
    }
    return static_cast<float>(20 * std::log10(std::max(1.0e-6, magnitude)));
}

juce::Point<float> AmpEditor::EqCurve::handlePosition(std::size_t band) const
{
    const auto first = static_cast<std::size_t>(bands[band]);
    return { xForFrequency(owner.value(first)), yForDb(owner.value(first + 1)) };
}

void AmpEditor::EqCurve::paint(juce::Graphics& graphics)
{
    const auto bounds = getLocalBounds().toFloat();
    graphics.setColour(lcd);
    graphics.fillRoundedRectangle(bounds, 8.0f);
    graphics.setFont(juce::Font(juce::FontOptions(10.0f)));
    for (const auto hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const auto x = xForFrequency(hz);
        graphics.setColour(juce::Colour(0xff26362f));
        graphics.drawVerticalLine(juce::roundToInt(x), 4.0f, bounds.getBottom() - 4.0f);
        graphics.setColour(muted);
        graphics.drawText(hz >= 1000 ? juce::String(hz / 1000, 0) + "k" : juce::String(hz, 0),
                          juce::roundToInt(x) + 3, getHeight() - 16, 32, 12, juce::Justification::left);
    }
    for (const auto db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        graphics.setColour(db == 0 ? juce::Colour(0xff3c5248) : juce::Colour(0xff26362f));
        graphics.drawHorizontalLine(juce::roundToInt(yForDb(db)), 4.0f, bounds.getRight() - 4.0f);
        graphics.setColour(muted);
        graphics.drawText(juce::String(static_cast<int>(db)) + " dB", 6, juce::roundToInt(yForDb(db)) - 12, 44, 12,
                          juce::Justification::left);
    }
    juce::Path response;
    for (int x = 0; x <= getWidth(); x += 2)
    {
        const auto hz = minHz * std::pow(maxHz / minHz, static_cast<float>(x) / static_cast<float>(getWidth()));
        const auto y = juce::jlimit(2.0f, bounds.getBottom() - 2.0f, yForDb(responseDb(hz)));
        if (x == 0) response.startNewSubPath(0, y);
        else response.lineTo(static_cast<float>(x), y);
    }
    graphics.setColour(accent.withAlpha(0.25f));
    graphics.strokePath(response, juce::PathStrokeType(6.0f));
    graphics.setColour(accent);
    graphics.strokePath(response, juce::PathStrokeType(2.0f));
    for (std::size_t band = 0; band < bands.size(); ++band)
    {
        const auto position = handlePosition(band);
        graphics.setColour(bandColours[band].withAlpha(dragBand == static_cast<int>(band) ? 1.0f : 0.8f));
        graphics.fillEllipse(position.x - 8, position.y - 8, 16, 16);
        graphics.setColour(lcd);
        graphics.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        graphics.drawText(juce::String(static_cast<int>(band) + 1), juce::Rectangle<float>(position.x - 8, position.y - 8, 16, 16),
                          juce::Justification::centred);
    }
    graphics.setColour(silver);
    graphics.drawRoundedRectangle(bounds.reduced(0.5f), 8.0f, 1.0f);
}

int AmpEditor::EqCurve::nearestBand(juce::Point<float> position) const
{
    auto best = -1;
    auto bestDistance = 18.0f;
    for (std::size_t band = 0; band < bands.size(); ++band)
    {
        const auto distance = handlePosition(band).getDistanceFrom(position);
        if (distance < bestDistance)
        {
            best = static_cast<int>(band);
            bestDistance = distance;
        }
    }
    return best;
}

void AmpEditor::EqCurve::mouseDown(const juce::MouseEvent& event)
{
    dragBand = nearestBand(event.position);
    if (dragBand < 0) return;
    const auto first = static_cast<std::size_t>(bands[static_cast<std::size_t>(dragBand)]);
    owner.beginDrag(first);
    owner.beginDrag(first + 1);
}

void AmpEditor::EqCurve::mouseDrag(const juce::MouseEvent& event)
{
    if (dragBand < 0) return;
    const auto first = static_cast<std::size_t>(bands[static_cast<std::size_t>(dragBand)]);
    const auto x = juce::jlimit(0.0f, 1.0f, event.position.x / static_cast<float>(juce::jmax(1, getWidth())));
    const auto half = static_cast<float>(getHeight()) * 0.5f;
    const auto db = (half - event.position.y) / (half - 10.0f) * rangeDb;
    owner.setValue(first, minHz * std::pow(maxHz / minHz, x));
    owner.setValue(first + 1, juce::jlimit(-12.0f, 12.0f, db));
    owner.refreshParameters();
}

void AmpEditor::EqCurve::mouseUp(const juce::MouseEvent&)
{
    if (dragBand < 0) return;
    const auto first = static_cast<std::size_t>(bands[static_cast<std::size_t>(dragBand)]);
    owner.endDrag(first);
    owner.endDrag(first + 1);
    dragBand = -1;
    repaint();
}

void AmpEditor::EqCurve::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    const auto band = nearestBand(event.position);
    if (band < 0) return;
    const auto qIndex = static_cast<std::size_t>(bands[static_cast<std::size_t>(band)]) + 2;
    owner.setValue(qIndex, owner.value(qIndex) * std::exp(wheel.deltaY));
    owner.refreshParameters();
}
