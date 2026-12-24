#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>

namespace MagicFootTheme
{
inline const juce::Colour purple(0xff432569), purpleDark(0xff381e59);
inline const juce::Colour silver(0xff9a9d9e), silverLight(0xffb4b7b8);
inline const juce::Colour well(0xff261b38), charcoal(0xff1b2026);
inline const juce::Colour lime(0xffb8d418), lcdInk(0xff1a2205);
inline const juce::Colour screen(0xff16221c), mint(0xff68e8c8);
inline const juce::Colour ink(0xffeef0e7), muted(0xffbdb0ca);

inline juce::Font mono(float size = 11.0f)
{
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), size, juce::Font::bold));
}

inline void bezel(juce::Graphics& g, juce::Rectangle<float> area)
{
    g.setGradientFill(juce::ColourGradient(silverLight, area.getX(), area.getY(),
                                          silver, area.getX(), area.getBottom(), false));
    g.fillRoundedRectangle(area, 10.0f);
    g.setColour(juce::Colours::white.withAlpha(0.08f));
    for (auto y = area.getY() + 2.0f; y < area.getBottom() - 2.0f; y += 3.0f)
        g.drawHorizontalLine(juce::roundToInt(y), area.getX() + 8.0f, area.getRight() - 8.0f);
    g.setColour(charcoal);
    g.drawRoundedRectangle(area.reduced(1.0f), 10.0f, 2.0f);
}

inline void sliderColours(juce::Slider& slider)
{
    slider.setColour(juce::Slider::trackColourId, mint.withAlpha(0.45f));
    slider.setColour(juce::Slider::thumbColourId, mint);
    slider.setColour(juce::Slider::textBoxTextColourId, lcdInk);
    slider.setColour(juce::Slider::textBoxBackgroundColourId, lime);
    slider.setColour(juce::Slider::textBoxOutlineColourId, screen);
}

inline void formatSlider(juce::Slider& slider, juce::String unit, int decimals)
{
    sliderColours(slider);
    slider.setTextValueSuffix({});
    slider.textFromValueFunction = [unit, decimals](double value)
    {
        if (unit == "Hz" && value >= 1000.0)
            return juce::String(value / 1000.0, 2) + " kHz";
        return juce::String(value, decimals) + (unit.isEmpty() ? "" : " " + unit);
    };
    slider.valueFromTextFunction = [unit](const juce::String& text)
    {
        const auto value = text.getDoubleValue();
        return unit == "Hz" && text.containsIgnoreCase("k") ? value * 1000.0 : value;
    };
    slider.updateText();
}
}

class MagicFootLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    MagicFootLookAndFeel()
    {
        using namespace MagicFootTheme;
        setColour(juce::ComboBox::backgroundColourId, screen);
        setColour(juce::ComboBox::textColourId, lime);
        setColour(juce::ComboBox::arrowColourId, mint);
        setColour(juce::ComboBox::outlineColourId, silver);
        setColour(juce::TextButton::buttonColourId, well);
        setColour(juce::TextButton::buttonOnColourId, lime);
        setColour(juce::TextButton::textColourOffId, ink);
        setColour(juce::TextButton::textColourOnId, lcdInk);
        setColour(juce::ToggleButton::textColourId, ink);
        setColour(juce::ToggleButton::tickColourId, lime);
        setColour(juce::Label::textColourId, ink);
        setColour(juce::PopupMenu::backgroundColourId, well);
        setColour(juce::PopupMenu::textColourId, ink);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, lime);
        setColour(juce::PopupMenu::highlightedTextColourId, lcdInk);
    }

    void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float position,
                          float startAngle, float endAngle, juce::Slider&) override
    {
        const auto diameter = juce::jmin(static_cast<float>(width), static_cast<float>(height)) - 8.0f;
        const auto centre = juce::Point<float>(static_cast<float>(x) + static_cast<float>(width) * 0.5f,
                                               static_cast<float>(y) + static_cast<float>(height) * 0.5f);
        const auto radius = diameter * 0.5f;
        const juce::Rectangle<float> outer(centre.x - radius, centre.y - radius, diameter, diameter);
        g.setColour(MagicFootTheme::charcoal);
        g.fillEllipse(outer);
        g.setColour(MagicFootTheme::silverLight);
        g.drawEllipse(outer.reduced(1.0f), 1.0f);
        for (int tick = 0; tick <= 10; ++tick)
        {
            const auto angle = startAngle + (endAngle - startAngle) * static_cast<float>(tick) / 10.0f;
            const auto direction = juce::Point<float>(std::sin(angle), -std::cos(angle));
            g.drawLine(centre.x + direction.x * radius * 0.77f, centre.y + direction.y * radius * 0.77f,
                       centre.x + direction.x * radius * 0.94f, centre.y + direction.y * radius * 0.94f, 1.5f);
        }
        const auto cap = outer.reduced(radius * 0.34f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xfff2f1e5), cap.getX(), cap.getY(),
                                               MagicFootTheme::silver, cap.getRight(), cap.getBottom(), false));
        g.fillEllipse(cap);
        g.setColour(MagicFootTheme::charcoal);
        g.drawEllipse(cap, 1.5f);
        const auto angle = startAngle + position * (endAngle - startAngle);
        const auto direction = juce::Point<float>(std::sin(angle), -std::cos(angle));
        g.fillEllipse(centre.x + direction.x * radius * 0.42f - 2.0f,
                      centre.y + direction.y * radius * 0.42f - 2.0f, 4.0f, 4.0f);
    }

    juce::Font getComboBoxFont(juce::ComboBox& box) override
    {
        return MagicFootTheme::mono(box.getHeight() > 34 ? 16.0f : 11.0f);
    }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return MagicFootTheme::mono(); }
    juce::Font getLabelFont(juce::Label& label) override
    {
        return dynamic_cast<juce::Slider*>(label.getParentComponent()) != nullptr
            ? MagicFootTheme::mono() : label.getFont();
    }

    void drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height,
                          float position, float minimum, float maximum,
                          juce::Slider::SliderStyle style, juce::Slider& slider) override
    {
        if (style != juce::Slider::LinearHorizontal)
        {
            LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, position, minimum, maximum, style, slider);
            return;
        }
        const auto cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
        const auto left = static_cast<float>(x);
        g.setColour(MagicFootTheme::screen);
        g.fillRect(left, cy - 3.0f, static_cast<float>(width), 6.0f);
        for (int step = 0; step < width; step += 5)
        {
            const auto sx = left + static_cast<float>(step);
            g.setColour(sx <= position ? MagicFootTheme::mint : MagicFootTheme::silver.withAlpha(0.25f));
            g.fillRect(sx, cy - 2.0f, 3.0f, 4.0f);
        }
        g.setColour(MagicFootTheme::silverLight);
        g.fillRoundedRectangle(position - 3.0f, cy - 6.0f, 6.0f, 12.0f, 2.0f);
    }
};
