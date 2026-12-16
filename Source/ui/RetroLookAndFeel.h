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
        // D1 (priority 19): text on the orange mainAccent highlight is
        // textMain, not white (white on #FF8C00 is only 2.33:1).
        setColour(juce::PopupMenu::highlightedTextColourId, palette.textMain);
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
        // D4 (priority 4): the floor is 10.5 px, raised from 10.0 px.
        return monoFont(juce::jlimit(10.5f, juce::jmax(10.5f, 14.0f * uiScale),
                                     static_cast<float>(cb.getHeight()) * 0.68f));
    }

    juce::Font getPopupMenuFont() override
    {
        // D5 (priority 17): follow the editor scale, 10.5 px floor.
        return monoFont(juce::jmax(10.5f, 13.0f * uiScale));
    }

    // D5 (priority 17): the right margin reserved for the drop-down
    // arrow grows with the combo height (the JUCE default is a fixed
    // 30 px, which starves the text at small sizes and wastes space
    // at large ones). The arrow drawn in drawComboBox() is centred
    // at w - 0.625 h with a half-width of 0.19 h, so its left tip is
    // at w - 0.815 h; a 0.92 h margin keeps the text clear of it.
    void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override
    {
        const int h = box.getHeight();
        const int rightMargin = juce::roundToInt(static_cast<float>(h) * 0.92f);
        const int leftInset = juce::roundToInt(static_cast<float>(h) * 0.15f);
        label.setBounds(leftInset, 1,
                        juce::jmax(0, box.getWidth() - rightMargin - leftInset),
                        juce::jmax(0, h - 2));
        label.setFont(getComboBoxFont(box));
    }

    // K1 (priority 2): the knob value text box gets Share Tech Mono
    // with the editor scale and a 10.5 px floor. Without this the
    // JUCE default 15 px font overflowed the 12 px-high box at the
    // minimum window size. Slider::setTextBoxStyle() recreates the
    // text box through lookAndFeelChanged() whenever the box size
    // changes, so the font follows resized() (setUiScale runs first).
    juce::Label* createSliderTextBox(juce::Slider& slider) override
    {
        auto* label = juce::LookAndFeel_V4::createSliderTextBox(slider);
        label->setFont(monoFont(juce::jmax(10.5f, 12.0f * uiScale)));
        label->setMinimumHorizontalScale(0.65f);
        return label;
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
        // Priority 15: pass the display render scale so drawKnob can
        // snap the knob centre to a physical pixel centre.
        const float renderScale = juce::jlimit(1.0f, 4.0f,
            juce::Component::getApproximateScaleFactorForComponent(&s));
        sd::ui::drawKnob(g, juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(w), static_cast<float>(h)),
                         sliderPos, s.isMouseOverOrDragging(), s.isMouseButtonDown(),
                         s.isEnabled(), bipolar, center, renderScale);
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

        // D6 (priority 24): a momentary (single-shot) action button,
        // marked with the "momentaryAction" property, is told apart
        // from state toggles by a white fill, a mainAccent frame and
        // a filled triangle in the top-right corner. SD-Duck has no
        // such button today (every button holds state); the branch
        // exists so the distinction is available by property alone.
        const bool momentary = b.getProperties().getWithDefault("momentaryAction", false);
        if (momentary)
        {
            g.setColour(p.baseBg);
            g.fillRoundedRectangle(bounds, rad);
            g.setColour(border);
            g.drawRoundedRectangle(bounds, rad, sd::ui::kFrameLine * uiScale);
            const float tri = 7.0f * uiScale;
            juce::Path marker;
            marker.startNewSubPath(bounds.getRight() - tri - 2.0f * uiScale,
                                   bounds.getY() + 2.0f * uiScale);
            marker.lineTo(bounds.getRight() - 2.0f * uiScale,
                          bounds.getY() + 2.0f * uiScale);
            marker.lineTo(bounds.getRight() - 2.0f * uiScale,
                          bounds.getY() + tri + 2.0f * uiScale);
            marker.closeSubPath();
            g.fillPath(marker);
            return;
        }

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
        const bool isDark = b.getProperties().getWithDefault("darkStyle", false);
        const bool momentary = b.getProperties().getWithDefault("momentaryAction", false);
        // D1 (priority 19): ON-state text on the orange mainAccent
        // fill is textMain; white stays only on the darkStyle fill
        // (textMain background, e.g. the A/B button).
        g.setColour(!b.isEnabled() ? p.textDisabled
                    : (on && isDark && !momentary) ? p.textInverted
                    : p.textMain);
        // Cap the font size so tall buttons (Split / Target cells) do not
        // get oversized text that is then truncated with "...".
        // D4 (priority 4): the floor is 10.5 px, raised from 10.0 px.
        float fs = juce::jlimit(10.5f, juce::jmax(10.5f, 14.0f * uiScale),
                                static_cast<float>(b.getHeight()) * 0.52f);
        // K8 (priority 24): shrink the font size itself (not just the
        // horizontal squeeze) when the text is wider than the button,
        // down to the 10.5 px floor; drawFittedText's 0.65 squeeze
        // remains only as the last resort at the minimum size, so no
        // button text is ellipsised.
        auto font = monoFont(fs);
        const float availW = juce::jmax(1.0f, static_cast<float>(b.getWidth()) - 6.0f);
        const float textW = font.getStringWidthFloat(b.getButtonText());
        if (textW > availW && textW > 0.0f)
        {
            fs = juce::jmax(10.5f, fs * availW / textW);
            font = monoFont(fs);
        }
        g.setFont(font);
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
