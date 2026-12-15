#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>
#include <cmath>

#include "SDCommonUI.h"

namespace sdduck
{

// The palette, pixel snapping, decor geometry and knob drawing are
// shared by all five SD-Series plug-ins and live in SDCommonUI.h
// (namespace sd::ui, synced from the SD-CommonUI source of truth; do
// not edit the copy). This file keeps only the SD-Duck font getters
// and the button / combo / popup drawing.

/**
 * Y2K high-contrast opaque vector LookAndFeel, same drawing rules as
 * the other SD-Series plug-ins:
 *  - Knobs are drawn by sd::ui::drawKnob (9 outer dot ticks +
 *    butt-capped value arc + solid center circle)
 *  - Solid accent/base fills with crisp borders, no gradients or shadows
 *  - Small dimensions scale with the knob width / control height
 */
class RetroLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RetroLookAndFeel()
    {
        displayTypeface = juce::Typeface::createSystemTypefaceFor(
            BinaryData::AudiowideRegular_ttf, BinaryData::AudiowideRegular_ttfSize);
        monoTypeface = juce::Typeface::createSystemTypefaceFor(
            BinaryData::ShareTechMonoRegular_ttf, BinaryData::ShareTechMonoRegular_ttfSize);

        const auto& palette = sd::ui::kPalette;
        setColour(juce::ComboBox::backgroundColourId, palette.baseBg);
        setColour(juce::ComboBox::textColourId, palette.textMain);
        setColour(juce::ComboBox::outlineColourId, palette.textMain);
        setColour(juce::ComboBox::arrowColourId, palette.textMain);

        setColour(juce::PopupMenu::backgroundColourId, palette.baseBg);
        setColour(juce::PopupMenu::textColourId, palette.textMain);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, palette.mainAccent);
        setColour(juce::PopupMenu::highlightedTextColourId, palette.textInverted);
    }

    const sd::ui::ThemePalette& getCurrentPalette() const noexcept { return sd::ui::kPalette; }

    // Uniform editor scale (min(scaleX, scaleY)), set by the editor in
    // resized(). Button/combo dimensions that must not grow with the
    // control height are expressed through this scale.
    void setUiScale(float newScale) noexcept { uiScale = newScale; }
    float getUiScale() const noexcept { return uiScale; }

    juce::Font displayFont(float height) const
    {
        return juce::Font(juce::FontOptions(displayTypeface).withHeight(height));
    }

    juce::Font monoFont(float height) const
    {
        return juce::Font(juce::FontOptions(monoTypeface).withHeight(height));
    }

    juce::Font getComboBoxFont(juce::ComboBox& cb) override
    {
        return monoFont(juce::jlimit(10.0f, 14.0f * uiScale,
                                     static_cast<float>(cb.getHeight()) * 0.68f));
    }

    juce::Font getPopupMenuFont() override
    {
        return monoFont(13.0f);
    }

    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h,
                          float sliderPos, float, float, juce::Slider& s) override
    {
        // Bipolar knobs (property "bipolar", e.g. CURVE -1..+1) light
        // the dots and the value arc from the centre instead of the
        // left end. The sweep is fixed at 270 degrees in drawKnob;
        // setupKnob sets the same range on the sliders.
        const bool bipolar = static_cast<bool>(s.getProperties().getWithDefault("bipolar", false));
        const float center = juce::jlimit(0.0f, 1.0f,
            static_cast<float>(static_cast<double>(s.getProperties().getWithDefault("bipolarCenter", 0.5))));
        sd::ui::drawKnob(g, juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(w), static_cast<float>(h)),
                         sliderPos, s.isMouseOverOrDragging(), s.isMouseButtonDown(),
                         s.isEnabled(), bipolar, center);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&,
                              bool, bool) override
    {
        const auto& p = sd::ui::kPalette;
        auto bounds = b.getLocalBounds().toFloat().reduced(0.8f);
        // Cap the corner radius by width as well as height so tall, narrow
        // buttons keep a rounded-rectangle shape instead of collapsing
        // into an ellipse.
        const float rad = juce::jmin(5.0f * uiScale,
                                     bounds.getWidth() * 0.25f,
                                     bounds.getHeight() * 0.45f);
        const bool on = b.getToggleState();
        const bool isDark = b.getProperties().getWithDefault("darkStyle", false);
        const juce::Colour accent = isDark ? p.textMain : p.mainAccent;
        const juce::Colour border = b.isEnabled() ? accent : p.borderLine;

        g.setColour(on ? border : p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        if (!on)
        {
            g.setColour(border);
            g.drawRoundedRectangle(bounds, rad, sd::ui::kFrameLine * uiScale);
        }
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const auto& p = sd::ui::kPalette;
        const bool on = b.getToggleState();
        g.setColour(!b.isEnabled() ? p.textDisabled : on ? p.textInverted : p.textMain);
        // Cap the font size so tall buttons (Split / Target cells) do not
        // get oversized text that is then truncated with "...".
        const float fs = juce::jlimit(10.0f, 14.0f * uiScale,
                                      static_cast<float>(b.getHeight()) * 0.52f);
        g.setFont(monoFont(fs));
        g.drawFittedText(b.getButtonText(), b.getLocalBounds().reduced(3, 1),
                         juce::Justification::centred, 1, 0.65f);
    }

    void drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&) override
    {
        const auto& p = sd::ui::kPalette;
        auto bounds = juce::Rectangle<float>(0.8f, 0.8f, w - 1.6f, h - 1.6f);
        // Same border weight as the buttons (kFrameLine at scale 1); the
        // old h * 0.08f made the combo outline visibly heavier.
        const float rad = std::min(5.0f * uiScale, h * 0.28f);
        g.setColour(p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        g.setColour(p.textMain);
        g.drawRoundedRectangle(bounds, rad, sd::ui::kFrameLine * uiScale);

        juce::Path arrow;
        const float ax = w - h * 0.625f, ay = h * 0.5f;
        const float ahw = h * 0.19f;
        arrow.addTriangle(ax - ahw, ay - h * 0.125f, ax + ahw, ay - h * 0.125f, ax, ay + h * 0.156f);
        g.fillPath(arrow);
    }

private:
    juce::Typeface::Ptr displayTypeface, monoTypeface;
    float uiScale = 1.0f;
};

} // namespace sdduck
