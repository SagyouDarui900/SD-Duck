#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <BinaryData.h>
#include <cmath>

namespace sdduck
{

// Fixed Light / Orange palette, identical to SD-EQ. There is no theme
// switching: the extra colours are fixed values used only inside the
// visualizer (gain-reduction fill) and for disabled text.
struct ColorPalette
{
    juce::Colour baseBg;        // #FFFFFF
    juce::Colour sidebarBg;     // #FF9800
    juce::Colour mainAccent;    // #FF8C00
    juce::Colour subDecor;      // #FFCC80
    juce::Colour textMain;      // #3B2E25
    juce::Colour textInverted;  // #FFFFFF
    juce::Colour headerBandBg;  // #3B2E25 (same as textMain)
    juce::Colour borderLine;    // #D6D6D6
    juce::Colour textDisabled;  // #7A6A5E (disabled text only)
    juce::Colour postFill;      // #EF6C00 (visualizer post-waveform fill only)
    juce::Colour grMid;         // #D99B26 (visualizer gain-reduction mid only)
    juce::Colour grHigh;        // #D9483B (visualizer gain-reduction high only)
};

inline ColorPalette getPalette() noexcept
{
    return {
        juce::Colour(0xFFFFFFFF), // baseBg
        juce::Colour(0xFFFF9800), // sidebarBg
        juce::Colour(0xFFFF8C00), // mainAccent
        juce::Colour(0xFFFFCC80), // subDecor
        juce::Colour(0xFF3B2E25), // textMain
        juce::Colour(0xFFFFFFFF), // textInverted
        juce::Colour(0xFF3B2E25), // headerBandBg
        juce::Colour(0xFFD6D6D6), // borderLine
        juce::Colour(0xFF7A6A5E), // textDisabled
        juce::Colour(0xFFEF6C00), // postFill
        juce::Colour(0xFFD99B26), // grMid
        juce::Colour(0xFFD9483B)  // grHigh
    };
}

// Flat-top hexagon (60-degree vertices), as used by SD-EQ's drawHexagon
// with a 0 start angle. Used for the sidebar honeycomb decor.
inline void addHexagonToPath(juce::Path& path, float cx, float cy, float radius)
{
    for (int i = 0; i < 6; ++i)
    {
        const float a = static_cast<float>(i) * juce::MathConstants<float>::pi / 3.0f;
        const float x = cx + std::cos(a) * radius;
        const float y = cy + std::sin(a) * radius;
        if (i == 0) path.startNewSubPath(x, y);
        else        path.lineTo(x, y);
    }
    path.closeSubPath();
}

// ---------------------------------------------------------------------------
// Shared decor helpers (SD-Series decoration density / line-quality rules).
// All decor coordinates and line widths use the uniform scale
// sc = min(scaleX, scaleY) so 45-degree lines and hexagons never distort.
// ---------------------------------------------------------------------------

// Vertex shift for a parallel trace turning from horizontal/vertical into
// a 45-degree segment: tan(22.5 deg) = sqrt(2) - 1. Using 0.5 * off would
// make the perpendicular spacing wider on the diagonal than elsewhere.
inline constexpr float kTan22_5 = 0.41421356f;

// Pixel snapping for horizontal/vertical lines: a 1 px line sits on a pixel
// centre (+0.5), a 2 px line on a pixel boundary (integer), so the stroke
// does not split across two pixel rows/columns.
inline float snapOdd(float v)  { return std::round(v) + 0.5f; }
inline float snapEven(float v) { return std::round(v); }

// Corner gusset: right triangle with a 45-degree hypotenuse, drawn as a
// double outline (outer triangle plus a similar triangle offset 3 px
// toward the corner). (cx, cy) is the right-angle corner; dirX/dirY are
// the leg directions (+1/-1); leg is the leg length in scaled pixels.
inline void addGussetToPath(juce::Path& path, float cx, float cy,
                            float dirX, float dirY, float leg, float sc)
{
    path.startNewSubPath(cx, cy);
    path.lineTo(cx + dirX * leg, cy);
    path.lineTo(cx, cy + dirY * leg);
    path.closeSubPath();

    const float inset = 3.0f * sc;
    const float innerLeg = leg - inset * 2.0f;
    if (innerLeg > 0.0f)
    {
        path.startNewSubPath(cx + dirX * inset, cy + dirY * inset);
        path.lineTo(cx + dirX * (inset + innerLeg), cy + dirY * inset);
        path.lineTo(cx + dirX * inset, cy + dirY * (inset + innerLeg));
        path.closeSubPath();
    }
}

// Stepped fade via array: 4 ring vias in a vertical column, outer diameter
// 6.5 px, stroke 1.5 px, centre spacing 10 px, alpha stepping down
// 1.00 / 0.72 / 0.45 / 0.22 from the top. Coordinates are already scaled.
inline void drawFadeViaArray(juce::Graphics& g, float cx, float cyTop,
                             juce::Colour colour, float sc)
{
    const float alphas[4] = { 1.00f, 0.72f, 0.45f, 0.22f };
    const float r = 3.25f * sc;
    for (int i = 0; i < 4; ++i)
    {
        const float cy = cyTop + static_cast<float>(i) * 10.0f * sc;
        g.setColour(colour.withAlpha(alphas[i]));
        g.drawEllipse(cx - r, cy - r, r * 2.0f, r * 2.0f, 1.5f * sc);
    }
}

/**
 * Y2K high-contrast opaque vector LookAndFeel, same drawing rules as
 * SD-EQ v1.1.3:
 *  - 9 outer dot ticks + butt-capped value arc + solid center circle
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

        setColour(juce::ComboBox::backgroundColourId, palette.baseBg);
        setColour(juce::ComboBox::textColourId, palette.textMain);
        setColour(juce::ComboBox::outlineColourId, palette.textMain);
        setColour(juce::ComboBox::arrowColourId, palette.textMain);

        setColour(juce::PopupMenu::backgroundColourId, palette.baseBg);
        setColour(juce::PopupMenu::textColourId, palette.textMain);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, palette.mainAccent);
        setColour(juce::PopupMenu::highlightedTextColourId, palette.textInverted);
    }

    const ColorPalette& getCurrentPalette() const noexcept { return palette; }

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
                          float sliderPos, float startAngle, float endAngle, juce::Slider& s) override
    {
        const auto& p = palette;
        const bool enabled = s.isEnabled();
        const float cx = x + w * 0.5f;
        const float cy = y + h * 0.5f;
        const float r = std::min(w, h) * 0.36f;
        const float ang = startAngle + sliderPos * (endAngle - startAngle);
        // All small dimensions scale with the knob width so the dots and arcs
        // keep their proportions at any editor size.
        const float unit = w / 44.0f;
        // Dot ring radius: keep the dots inside the knob bounds.
        const float dotR = std::min(r + 4.8f * unit, std::min(w, h) * 0.5f - 2.5f * unit);
        const float dotRad = 1.5f * unit;

        // Bipolar knobs (property "bipolar", e.g. CURVE -1..+1) light
        // the dots and the value arc from the centre angle instead of
        // the left end, same as SD-Tune.
        const bool isBipolar = static_cast<bool>(s.getProperties().getWithDefault("bipolar", false));
        const float midAngle = 0.5f * (startAngle + endAngle);

        for (int i = 0; i < 9; ++i)
        {
            const float t = i / 8.0f;
            const float da = startAngle + (endAngle - startAngle) * t - juce::MathConstants<float>::halfPi;
            const float dx = cx + std::cos(da) * dotR;
            const float dy = cy + std::sin(da) * dotR;

            bool reached = false;
            if (isBipolar)
            {
                const float lo = std::min(0.5f, sliderPos) - 0.01f;
                const float hi = std::max(0.5f, sliderPos) + 0.01f;
                reached = (t >= lo && t <= hi);
            }
            else
            {
                reached = da <= (ang - juce::MathConstants<float>::halfPi + 0.01f);
            }

            g.setColour(enabled && reached ? p.mainAccent : p.borderLine);
            g.fillEllipse(dx - dotRad, dy - dotRad, dotRad * 2.0f, dotRad * 2.0f);
        }

        juce::Path bgArc, valArc;
        bgArc.addCentredArc(cx, cy, r, r, 0.0f, startAngle, endAngle, true);
        g.setColour(p.borderLine);
        g.strokePath(bgArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));

        if (isBipolar)
        {
            if (enabled && std::abs(sliderPos - 0.5f) > 0.005f)
            {
                valArc.addCentredArc(cx, cy, r, r, 0.0f,
                                     std::min(midAngle, ang), std::max(midAngle, ang), true);
                g.setColour(p.mainAccent);
                g.strokePath(valArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
        }
        else if (enabled && sliderPos > 0.005f)
        {
            valArc.addCentredArc(cx, cy, r, r, 0.0f, startAngle, ang, true);
            g.setColour(p.mainAccent);
            g.strokePath(valArc, juce::PathStrokeType(2.8f * unit, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
        }

        const float ir = r - 3.6f * unit;
        g.setColour(p.baseBg);
        g.fillEllipse(cx - ir, cy - ir, ir * 2.0f, ir * 2.0f);
        g.setColour(enabled ? (s.isMouseOverOrDragging() ? p.mainAccent : p.textMain) : p.borderLine);
        g.drawEllipse(cx - ir, cy - ir, ir * 2.0f, ir * 2.0f, 1.5f * unit);
        g.fillEllipse(cx - 1.8f * unit, cy - 1.8f * unit, 3.6f * unit, 3.6f * unit);

        const float pa = ang - juce::MathConstants<float>::halfPi;
        g.drawLine(cx, cy, cx + std::cos(pa) * (ir - 1.5f * unit), cy + std::sin(pa) * (ir - 1.5f * unit), 1.6f * unit);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&,
                              bool, bool) override
    {
        const auto& p = palette;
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
            g.drawRoundedRectangle(bounds, rad, bounds.getHeight() * 0.07f);
        }
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const auto& p = palette;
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
        const auto& p = palette;
        auto bounds = juce::Rectangle<float>(0.8f, 0.8f, w - 1.6f, h - 1.6f);
        // Same border weight as the buttons (1.4 px at scale 1); the old
        // h * 0.08f made the combo outline visibly heavier.
        const float rad = std::min(5.0f * uiScale, h * 0.28f);
        g.setColour(p.baseBg);
        g.fillRoundedRectangle(bounds, rad);
        g.setColour(p.textMain);
        g.drawRoundedRectangle(bounds, rad, 1.4f * uiScale);

        juce::Path arrow;
        const float ax = w - h * 0.625f, ay = h * 0.5f;
        const float ahw = h * 0.19f;
        arrow.addTriangle(ax - ahw, ay - h * 0.125f, ax + ahw, ay - h * 0.125f, ax, ay + h * 0.156f);
        g.fillPath(arrow);
    }

private:
    juce::Typeface::Ptr displayTypeface, monoTypeface;
    ColorPalette palette = getPalette();
    float uiScale = 1.0f;
};

} // namespace sdduck
