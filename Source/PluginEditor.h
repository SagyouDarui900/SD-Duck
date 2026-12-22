#pragma once

#include "PluginProcessor.h"
#include "ui/RetroLookAndFeel.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>
#include <vector>

// Fixed Light / Orange palette (same as SD-EQ). The old ThemeColors method
// names are kept so the visualizer and editor code below reads unchanged:
//   bgMain / bgPanel / bgCanvas / bgControl -> baseBg
//   bgHover / borderLight / gridLine -> subDecor
//   borderDark / textPrimary / textSecondary / gridLabel / wavePost -> textMain
//   borderFocus / accent / barFill / grLow -> mainAccent
//   textDisabled -> textDisabled (dedicated colour, readable on white)
//   wavePostFill -> postFill (distinguishable from the subDecor grid lines)
//   grMid / grHigh -> palette grMid / grHigh (visualizer only)
//   statusWarn -> light value 0xFFC03222
// There is no theme switching. The processor still round-trips a saved
// themeId in its state for old sessions, but the editor ignores it.
struct ThemeColors
{
    sd::ui::ThemePalette palette = sd::ui::kPalette;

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
    juce::Colour statusWarn() const   { return juce::Colour(0xFFC03222); }
};

namespace sdduck
{

// Rotary knob, same drag handling as SD-Tune. The value is tracked
// incrementally (accumulatedNorm + per-event delta) instead of through
// juce::Slider's drag-start mapping, so pressing or releasing Shift
// mid-drag changes only the sensitivity of the following movement and
// never makes the value jump. Double-click / Ctrl+Click reset to the
// parameter default; Alt+Click / Shift+Double-click opens the text
// box; right-click is left for the host context menu (mouseDown
// returns early on popup clicks, the editor opens the menu in
// mouseUp).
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

        if (e.mods.isCtrlDown() && isDoubleClickReturnEnabled())
        {
            startedDragging();
            setValue(getDoubleClickReturnValue(), juce::sendNotificationSync);
            stoppedDragging();
            wasCtrlReset = true;
            return;
        }

        wasCtrlReset = false;
        accumulatedNorm = valueToProportionOfLength(getValue());
        lastDragPos = e.position;
        juce::Slider::mouseDown(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!isEnabled() || e.mods.isPopupMenu() || e.mods.isAltDown() || e.mods.isCtrlDown())
            return;

        const float dx = e.position.x - lastDragPos.x;
        const float dy = lastDragPos.y - e.position.y;
        lastDragPos = e.position;

        // Shift = 10x finer drag (250 -> 2500 px per full range), the
        // same sensitivities as before; only the increment changes.
        const double pixelsPerFullSweep = e.mods.isShiftDown() ? 2500.0 : 250.0;
        const double deltaNorm = static_cast<double>(dx + dy) / pixelsPerFullSweep;
        accumulatedNorm = juce::jlimit(0.0, 1.0, accumulatedNorm + deltaNorm);
        setValue(snapValue(proportionOfLengthToValue(accumulatedNorm), notDragging),
                 juce::sendNotificationSync);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (e.mods.isShiftDown())
        {
            showTextBox();
            return;
        }
        juce::Slider::mouseDoubleClick(e);
        accumulatedNorm = valueToProportionOfLength(getValue());
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;

        if (wasCtrlReset)
        {
            wasCtrlReset = false;
            return;
        }

        juce::Slider::mouseUp(e);
    }

private:
    juce::Point<float> lastDragPos {};
    double accumulatedNorm = 0.0;
    bool wasCtrlReset = false;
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
    // K6 (priority 23): true while the scope shows the envelope
    // guide curve (silence / stopped). The editor timer watches the
    // envelope parameters and repaints the guide when they change.
    bool isGuideActive() const noexcept { return guideActive; }
    void setTheme(const ThemeColors& newTheme)
    {
        theme = newTheme;
        rebuildBackgroundCache();
        repaint();
    }

private:
    void rebuildBackgroundCache();
    void rebuildCornerDecorPath();
    juce::Colour getGrColor(float grDb) const;

    // K2 (priority 3): the plot area inside the scope frame. The
    // bottom margin (30 px at scale 1) keeps the -24 dB grid line
    // and its label clear of the frame and of the timebase combo /
    // Max GR strip below; the top margin keeps the 0 dB line off
    // the frame. Background cache and paint() share this geometry.
    struct PlotArea
    {
        float top = 0.0f;
        float bottom = 0.0f;
        float height = 0.0f;
    };
    PlotArea getPlotArea() const;

    SDDuckAudioProcessor& processor;
    const sdduck::RetroLookAndFeel* lookAndFeel = nullptr;
    juce::Image backgroundCache;
    // Display scale factor the background cache was rendered at. paint()
    // compares it against the current factor and rebuilds the cache when
    // only the display scale changed (e.g. the window moved to a monitor
    // with a different scaling), which resized() alone does not catch.
    float backgroundCacheScale = 0.0f;
    ThemeColors theme;

    // 波形描画履歴リングバッファ
    struct HistoryPoint
    {
        float prePeak = 0.0f;
        float postPeak = 0.0f;
        float minGain = 1.0f;
        float scPeak = 0.0f; // Kick View: フィルタ後 SC ピーク
    };

    std::vector<HistoryPoint> history;
    size_t historyIndex = 0;
    int maxHistoryPoints = 2048;

    float currentMaxGrDb = 0.0f;
    float peakHoldGrDb = 0.0f;
    int peakHoldFrames = 0;
    int timebaseIdx = 0; // 0: 1 Beat, 1: 2 Beats, 2: 1 Bar, 3: 500 ms, 4: 1000 ms

    // Zone D corner decor, cached in resized() (see rebuildCornerDecorPath).
    juce::Path cornerDecorPath;
    juce::Path cornerViaPath;

    // 描画座標キャッシュ (ヒープ確保排除)
    struct PointCoord
    {
        float x = 0.0f;
        float yPre = 0.0f;
        float yPost = 0.0f;
        float yGr = 0.0f;
        float ySc = 0.0f; // Kick View: SC ピークの描画 Y
        float grDb = 0.0f;
    };
    std::vector<PointCoord> coordsCache;

    int silenceFrames = 0;
    double lastBpm = 120.0;

    // K6 (priority 23): guide-curve state. Starts active (the
    // history is all zeros until audio arrives) and follows the
    // silence detection in updateFromFifo().
    bool guideActive = true;

    // K4 (priority 8): batched drawing paths, reused across frames
    // so paint() allocates nothing per segment. diffRunPath holds
    // the difference quads of one colour run, grRunPath the GR
    // polyline of one colour run, guidePath / guideDashedPath the
    // K6 envelope guide and its dashed stroke outline.
    juce::Path diffRunPath;
    juce::Path grRunPath;
    juce::Path guidePath;
    juce::Path guideDashedPath;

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
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void showAbMenu();
    void applyTheme();
    void setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                   std::function<juce::String(double)> textFormatter = nullptr,
                   std::function<double(const juce::String&)> textParser = nullptr);
    void rebuildSidebarDecorPath();
    void rebuildMainDecorPath();

    SDDuckAudioProcessor& audioProcessor;
    // Fixed Light / Orange theme (no switching). Named `theme` instead of
    // the old `currentTheme` to make the fixed palette explicit.
    ThemeColors theme;
    sdduck::RetroLookAndFeel lookAndFeel;

    // Visualizer (top-right, over the sidebar's right side)
    VisualizerComponent visualizer;
    juce::ComboBox comboTimebase;
    juce::Label lblMaxGr;

    // Mode row (below the visualizer): mode tabs + mode combo + MON.
    // The SC status text is shown in the sidebar only.
    juce::TextButton btnModeSync { "SYNC" };
    juce::TextButton btnModeAudio { "AUDIO" };
    juce::TextButton btnModeMidi { "MIDI" };

    juce::ComboBox comboSyncRate;
    juce::ComboBox comboScDetect;
    juce::ComboBox comboMidiNote;
    // Lookahead 選択 (Audio モードでのみ表示。Detect コンボと
    // モード行を半分ずつ使う)。
    juce::ComboBox comboLookahead;

    juce::TextButton btnScListen { "MON" };

    // A/B slot compare, over the visualizer's top-right corner.
    juce::TextButton abBtn { "A" };

    // Knobs, in three sections:
    // 1. DUCKING: Depth / Attack / Hold / Release
    // 2. DETECT: Curve / Threshold-or-Vel / SC HPF / SC LPF
    // 3. OUTPUT: Mix / Split Freq (+ Split toggle / Target button cells)
    LabeledKnob knobDepth, knobAttack, knobHold, knobRelease;
    LabeledKnob knobCurve, knobThreshOrVel, knobScHpf, knobScLpf;
    LabeledKnob knobMix, knobSplitFreq;

    // Split toggle and Target buttons (cells in the OUTPUT section).
    // K8 (priority 24): all-caps labels, like SYNC / MON.
    juce::TextButton btnSplitToggle { "SPLIT: OFF" };
    juce::TextButton btnTargetChannel { "TARGET: STEREO" };

    // Cached SD-Duck decor paths, rebuilt in resized() only (see
    // rebuildSidebarDecorPath / rebuildMainDecorPath). Line widths come
    // from the shared hierarchy in SDCommonUI.h (kLineSub 1.4 /
    // kLineMid 1.8 / kLineMain 2.2 px, times the uniform scale).
    // D3 (priority 20): honeycomb cells use the white / subDecor
    // gradation only (no headerBandBg fills):
    //   sidebarFillWhitePath  - textInverted fills (honeycomb cells,
    //                           Zone A core, node centre, via dots)
    //   sidebarFillSubPath    - subDecor-filled accent honeycomb cells
    //   sidebarStrokeWhitePath - kLineMain textInverted main frame + main line
    //   sidebarStrokeWhiteThinPath - kLineSub textInverted aux lines + gussets
    //   sidebarHexThickPath   - kLineMain textInverted honeycomb cell outlines
    //   sidebarHexInnerPath   - kLineSub mainAccent honeycomb inner frames
    //   sidebarNodePath       - kLineMid textInverted control-node rings
    //   sidebarStrokeSubPath  - kLineSub subDecor trigger line + Zone A hexagon
    //   mainDecorStrokePath   - Zone C gutter trace (kLineSub)
    //   mainDecorFillPath     - Zone C via dots (filled)
    juce::Path sidebarFillWhitePath;
    juce::Path sidebarFillSubPath;
    juce::Path sidebarStrokeWhitePath;
    juce::Path sidebarStrokeWhiteThinPath;
    juce::Path sidebarHexThickPath;
    juce::Path sidebarHexInnerPath;
    juce::Path sidebarNodePath;
    juce::Path sidebarStrokeSubPath;
    juce::Path mainDecorStrokePath;
    juce::Path mainDecorFillPath;

    // Sidebar readout cache (updated by the timer, drawn by paint()).
    int lastModeIdx = 0;
    float lastDepthVal = 80.0f;
    juce::String lastScText = "SC: READY";

    // Timer change-detection caches: text is only rebuilt and set when
    // the displayed value actually changes (see timerCallback()).
    int lastMaxGrTenths = 0;   // Max GR in 0.1 dB units (0 = " 0.0 dB")
    int lastTargetMode = -1;   // channel_mode shown on btnTargetChannel
    int lastSplitShown = -1;   // split_enabled shown (-1 = not yet synced)

    // K6 (priority 23): envelope parameters the guide curve was
    // last drawn with; the timer repaints the visualizer when one
    // changes while the guide is active, so the guide follows the
    // knobs during silence. -1 / 999 = not yet recorded.
    float lastGuideDepth = -1.0f;
    float lastGuideAttack = -1.0f;
    float lastGuideHold = -1.0f;
    float lastGuideRelease = -1.0f;
    float lastGuideCurve = 999.0f;

    // Set at the end of the constructor; resized() returns early until then.
    bool uiReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SDDuckAudioProcessorEditor)
};
