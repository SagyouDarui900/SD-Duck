#pragma once

#include "PluginProcessor.h"
#include "ui/RetroLookAndFeel.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>
#include <vector>

// SD-Verb と共通のパレットを使うテーマ色。旧 ThemeColors のメソッド名を残し、
// 返値は sdduck::ColorPalette への対応表で決める。
//   bgMain / bgPanel / bgCanvas / bgControl -> baseBg
//   bgHover / borderLight / gridLine -> subDecor
//   borderDark / textPrimary / textSecondary / gridLabel / wavePost -> textMain
//   borderFocus / accent / barFill / grLow -> mainAccent
//   textDisabled -> textDisabled（専用色、白背景でも読めるコントラスト）
//   wavePostFill -> postFill（グリッド線の subDecor と区別できる色）
//   grMid / grHigh -> パレットの grMid / grHigh（テーマごとに選んだ色）
//   statusWarn -> ライト 0xFFC03222 / ダーク 0xFFC94A38
struct ThemeColors
{
    sdduck::ThemeId themeId = sdduck::ThemeId::LightOrange;
    sdduck::ColorPalette palette = sdduck::getPalette(themeId);

    void setThemeId(sdduck::ThemeId id)
    {
        themeId = id;
        palette = sdduck::getPalette(id);
    }

    bool isLight() const noexcept { return (static_cast<int>(themeId) & 1) == 0; }
    bool isCyan() const noexcept  { return (static_cast<int>(themeId) & 2) != 0; }

    juce::Colour bgMain() const       { return palette.baseBg; }
    juce::Colour bgPanel() const      { return palette.baseBg; }
    juce::Colour bgCanvas() const     { return palette.baseBg; }
    juce::Colour bgControl() const    { return palette.baseBg; }
    juce::Colour bgHover() const      { return palette.subDecor; }
    juce::Colour borderDark() const   { return palette.textMain; }
    juce::Colour borderLight() const  { return palette.subDecor; }
    juce::Colour borderFocus() const  { return palette.mainAccent; }
    juce::Colour gridLine() const     { return palette.subDecor; }
    juce::Colour textPrimary() const  { return palette.textMain; }
    juce::Colour textSecondary() const{ return palette.textMain; }
    juce::Colour textDisabled() const { return palette.textDisabled; }
    juce::Colour gridLabel() const    { return palette.textMain; }
    juce::Colour accent() const       { return palette.mainAccent; }
    juce::Colour barFill() const      { return palette.mainAccent; }
    juce::Colour wavePost() const     { return palette.textMain; }
    juce::Colour wavePostFill() const { return palette.postFill; }
    juce::Colour grLow() const        { return palette.mainAccent; }
    juce::Colour grMid() const        { return palette.grMid; }
    juce::Colour grHigh() const       { return palette.grHigh; }
    juce::Colour statusWarn() const   { return isLight() ? juce::Colour(0xFFC03222) : juce::Colour(0xFFC94A38); }
};

namespace sdduck
{

// Rotary knob (SD-Verb's RetroSlider). Double-click resets to the
// parameter default (handled by Slider); Alt+Click / Shift+
// Double-click opens the text box; right-click is left for the host
// context menu (mouseDown returns early on popup clicks).
class RetroSlider : public juce::Slider
{
public:
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isAltDown())
        {
            showTextBox();
            return;
        }
        if (e.mods.isPopupMenu())
            return;

        juce::Slider::mouseDown(e);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (e.mods.isShiftDown())
        {
            showTextBox();
            return;
        }
        juce::Slider::mouseDoubleClick(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        juce::Slider::mouseUp(e);
    }
};

} // namespace sdduck

// メインビジュアライザーコンポーネント
class VisualizerComponent : public juce::Component
{
public:
    VisualizerComponent(SDDuckAudioProcessor& processor, const sdduck::RetroLookAndFeel& laf);
    ~VisualizerComponent() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void updateFromFifo();
    void setTimebaseIndex(int index);
    float getCurrentMaxGrDb() const noexcept { return peakHoldGrDb; }
    void setTheme(const ThemeColors& newTheme)
    {
        theme = newTheme;
        rebuildBackgroundCache();
        repaint();
    }

private:
    void rebuildBackgroundCache();
    juce::Colour getGrColor(float grDb) const;

    SDDuckAudioProcessor& processor;
    const sdduck::RetroLookAndFeel* lookAndFeel = nullptr;
    juce::Image backgroundCache;
    ThemeColors theme;

    // 波形描画履歴リングバッファ
    struct HistoryPoint
    {
        float prePeak = 0.0f;
        float postPeak = 0.0f;
        float minGain = 1.0f;
    };

    std::vector<HistoryPoint> history;
    size_t historyIndex = 0;
    int maxHistoryPoints = 2048;

    float currentMaxGrDb = 0.0f;
    float peakHoldGrDb = 0.0f;
    int peakHoldFrames = 0;
    int timebaseIdx = 0; // 0: 1 Beat, 1: 2 Beats, 2: 1 Bar, 3: 500 ms, 4: 1000 ms

    // 描画座標キャッシュ (ヒープ確保排除)
    struct PointCoord
    {
        float x = 0.0f;
        float yPre = 0.0f;
        float yPost = 0.0f;
        float yGr = 0.0f;
        float grDb = 0.0f;
    };
    std::vector<PointCoord> coordsCache;

    int silenceFrames = 0;
    bool isFrozen = false;
    double lastBpm = 120.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VisualizerComponent)
};

// プラグインEditor本体
class SDDuckAudioProcessorEditor : public juce::AudioProcessorEditor,
                                   private juce::Timer
{
public:
    explicit SDDuckAudioProcessorEditor(SDDuckAudioProcessor&);
    ~SDDuckAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    struct LabeledKnob
    {
        sdduck::RetroSlider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void timerCallback() override;
    void updateModeDependencies();
    void applyTheme();
    void setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                   std::function<juce::String(double)> textFormatter = nullptr,
                   std::function<double(const juce::String&)> textParser = nullptr);
    void rebuildSidebarDecorPath();

    SDDuckAudioProcessor& audioProcessor;
    ThemeColors currentTheme;
    sdduck::RetroLookAndFeel lookAndFeel;

    // Visualizer (top-right, over the sidebar's right side)
    VisualizerComponent visualizer;
    juce::ComboBox comboTimebase;
    juce::Label lblMaxGr;

    // Mode row (below the visualizer): mode tabs + mode combo + SC status + MON
    juce::TextButton btnModeSync { "SYNC" };
    juce::TextButton btnModeAudio { "AUDIO" };
    juce::TextButton btnModeMidi { "MIDI" };

    juce::ComboBox comboSyncRate;
    juce::ComboBox comboScDetect;
    juce::ComboBox comboMidiNote;

    juce::Label lblScStatus;
    juce::TextButton btnScListen { "MON" };

    // Sidebar theme buttons (bottom of the sidebar)
    juce::TextButton btnThemeToggle { "LIGHT" };
    juce::TextButton btnColorTheme { "ORG" };

    // Knobs, in three sections:
    // 1. DUCKING: Depth / Attack / Hold / Release
    // 2. DETECT: Curve / Threshold-or-Vel / SC HPF / SC LPF
    // 3. OUTPUT: Mix / Split Freq (+ Split toggle / Target button cells)
    LabeledKnob knobDepth, knobAttack, knobHold, knobRelease;
    LabeledKnob knobCurve, knobThreshOrVel, knobScHpf, knobScLpf;
    LabeledKnob knobMix, knobSplitFreq;

    // Split toggle and Target buttons (cells in the OUTPUT section)
    juce::TextButton btnSplitToggle { "Split: OFF" };
    juce::TextButton btnTargetChannel { "Target: Stereo" };

    // Cached Y2K honeycomb clusters & geometric vector decor (SD-Verb).
    juce::Path sidebarDecorStrokePath;
    juce::Path sidebarDecorFillPath;
    juce::Path sidebarDecorSubFillPath;

    // Sidebar readout cache (updated by the timer, drawn by paint()).
    int lastModeIdx = 0;
    float lastDepthVal = 80.0f;
    juce::String lastScText = "SC: READY";

    // Set at the end of the constructor; resized() returns early until then.
    bool uiReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDDuckAudioProcessorEditor)
};
