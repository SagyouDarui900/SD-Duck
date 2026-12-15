#include "PluginEditor.h"
#include <cmath>

// SD-Duck editor: 720x560, fixed aspect ratio, 164 px left sidebar
// with SD-Duck honeycomb / trigger-trace decor, rotary knobs
// (RetroSlider) in three sections, the Duck visualizer on top.
// The DSP, parameters and mode-dependent behaviour are unchanged
// from the bar-slider editor.

// ボタン / コンボボックスの描画は sdduck::RetroLookAndFeel が行う。

namespace
{
constexpr int kBaseWidth  = 720;
constexpr int kBaseHeight = 560;
constexpr int kVisHeight  = 172;

// Shared layout geometry (SD-EQ Layout policy): paint() and resized()
// both derive every coordinate from these base 720x560 values, so the
// two functions can never drift apart.
struct Layout
{
    float scaleX = 1.0f, scaleY = 1.0f, scale = 1.0f;
    float sidebarW = 164.0f, visH = 172.0f;
    float modeY = 178.0f, modeH = 24.0f;
    float bandY = 208.0f, bandH = 18.0f, knobTop = 230.0f;
    float ctrlX = 164.0f, ctrlW = 556.0f, colW = 0.0f;
};

Layout computeLayout(int width, int height)
{
    Layout l;
    l.scaleX = static_cast<float>(width) / static_cast<float>(kBaseWidth);
    l.scaleY = static_cast<float>(height) / static_cast<float>(kBaseHeight);
    l.scale = juce::jmin(l.scaleX, l.scaleY);
    l.sidebarW = sd::ui::kSidebarW * l.scaleX;
    l.visH = static_cast<float>(kVisHeight) * l.scaleY;
    l.modeY = l.visH + 6.0f * l.scaleY;
    l.modeH = 24.0f * l.scaleY;
    l.bandY = l.modeY + l.modeH + 6.0f * l.scaleY;
    // Header band height uses the uniform scale (shared SD-Series rule),
    // not scaleY, so the band matches the other plug-ins at any size.
    l.bandH = sd::ui::kHeaderBandH * l.scale;
    l.knobTop = l.bandY + l.bandH + 4.0f * l.scaleY;
    l.ctrlX = l.sidebarW;
    l.ctrlW = static_cast<float>(width) - l.sidebarW;
    l.colW = l.ctrlW / 3.0f;
    return l;
}

double parseStandardUnitValue(const juce::String& text)
{
    return text.trim().getDoubleValue();
}

double parseFreqUnitValue(const juce::String& text)
{
    const auto trimmed = text.trim();
    const double val = trimmed.getDoubleValue();
    if (trimmed.containsIgnoreCase("k"))
        return val * 1000.0;
    return val;
}
} // namespace

// ==============================================================================
// VisualizerComponent 実装
// ==============================================================================
VisualizerComponent::VisualizerComponent(SDDuckAudioProcessor& p, const sdduck::RetroLookAndFeel& laf)
    : processor(p), lookAndFeel(&laf)
{
    setName("visualizer");
    history.resize(maxHistoryPoints);
    coordsCache.resize(static_cast<size_t>(maxHistoryPoints));
}

void VisualizerComponent::setTimebaseIndex(int index)
{
    timebaseIdx = index;
    rebuildBackgroundCache();
    repaint();
}

void VisualizerComponent::rebuildBackgroundCache()
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    // 物理解像度で描画する（SD-Tune と同じ方法）。論理サイズで作ると、
    // ホストの表示倍率が 125% の場合にグリッド線とラベルが拡大されてぼやける。
    const float scale = juce::Component::getApproximateScaleFactorForComponent(this);
    backgroundCacheScale = scale;
    const int pw = std::max(1, static_cast<int>(std::round(static_cast<float>(w) * scale)));
    const int ph = std::max(1, static_cast<int>(std::round(static_cast<float>(h) * scale)));

    backgroundCache = juce::Image(juce::Image::RGB, pw, ph, true);
    juce::Graphics g(backgroundCache);
    g.addTransform(juce::AffineTransform::scale(scale));

    g.setColour(theme.bgCanvas());
    g.fillRect(0, 0, w, h);

    // All label geometry is in logical coordinates (the physical
    // transform above only sharpens the rasterisation), scaled from
    // the base visualizer size 556x172 so the labels grow with the
    // window. w / 556 equals the editor's scaleX, which is what
    // comboTimebase's placement uses.
    const float sc = juce::jmin(static_cast<float>(w) / 556.0f,
                                static_cast<float>(h) / 172.0f);
    const float scaleX = static_cast<float>(w) / 556.0f;
    const int labelW = juce::roundToInt(42.0f * sc);
    const int labelH = juce::roundToInt(14.0f * sc);

    const float dbLevels[] = { 0.0f, -6.0f, -12.0f, -24.0f };
    if (lookAndFeel != nullptr)
        g.setFont(lookAndFeel->monoFont(11.5f * sc));
    else
        g.setFont(juce::FontOptions(11.5f * sc, juce::Font::bold));

    for (float db : dbLevels)
    {
        const float norm = -db / 24.0f;
        // Grid lines are 1 physical px hairlines. The cache is drawn
        // under an AffineTransform::scale(scale), so a logical integer
        // Y would land between physical rows at non-integer display
        // scales and blur; snap in physical pixel space instead
        // (snapForWidthScaled) and draw with a 1/scale logical width.
        const float y = sd::ui::snapForWidthScaled(norm * static_cast<float>(h - 1),
                                                   1.0f / scale, scale);

        g.setColour(theme.gridLine());
        g.drawLine(0.0f, y, static_cast<float>(w), y, 1.0f / scale);

        g.setColour(theme.gridLabel());
        juce::String text = juce::String(static_cast<int>(db)) + " dB";
        // -24dB は左下の comboTimebase (幅110px, x=8、右端 118*scaleX)
        // と重ならないよう x=122*scaleX に配置する
        const int textX = (db <= -23.0f) ? juce::roundToInt(122.0f * scaleX)
                                         : juce::roundToInt(6.0f * sc);
        if (db >= -0.5f)
        {
            // The 0 dB line sits on the top edge (y = 0), so the label goes
            // below the line; above it the glyphs clip at the frame edge.
            g.drawText(text, textX, juce::roundToInt(y) + juce::roundToInt(2.0f * sc), labelW, labelH,
                       juce::Justification::topLeft);
        }
        else
        {
            g.drawText(text, textX, std::max(0, juce::roundToInt(y) - labelH), labelW, labelH,
                       juce::Justification::bottomLeft);
        }
    }

    g.setColour(theme.gridLine());
    int numVerticalLines = 4;
    if (timebaseIdx == 1) numVerticalLines = 8;
    else if (timebaseIdx == 3 || timebaseIdx == 4) numVerticalLines = 5;

    for (int i = 1; i < numVerticalLines; ++i)
    {
        const float x = sd::ui::snapForWidthScaled(static_cast<float>(w * i) / static_cast<float>(numVerticalLines),
                                                   1.0f / scale, scale);
        g.drawLine(x, 0.0f, x, static_cast<float>(h), 1.0f / scale);
    }
}

void VisualizerComponent::resized()
{
    rebuildBackgroundCache();
    rebuildCornerDecorPath();
}

// Zone D: 45-degree chamfer corner lines + 3 px vias in the visualizer
// frame corners. Only the top corners are free: the bottom corners are
// covered by the timebase combo (left) and the Max GR label (right).
void VisualizerComponent::rebuildCornerDecorPath()
{
    cornerDecorPath.clear();
    cornerViaPath.clear();
    const float w = static_cast<float>(getWidth());
    // Uniform scale from the base visualizer size (556x172) so the 45-degree
    // corner lines keep their angle at any editor size.
    const float sc = juce::jmin(w / 556.0f, static_cast<float>(getHeight()) / 172.0f);
    const float cut = 10.0f * sc;
    const float inset = 2.0f * sc;
    // The 45-degree segments end on the inset lines x = inset / w - inset
    // and y = inset. Snap those inset coordinates for the stroke width
    // and derive both endpoints from the snapped values, so the segments
    // keep dx == dy while their ends sit on pixel-aligned lines.
    const float lineW = sd::ui::strokeWidth(sd::ui::kLineSub, sc);
    const float insetX = sd::ui::snapForWidth(inset, lineW);
    const float insetY = sd::ui::snapForWidth(inset, lineW);
    const float rightX = sd::ui::snapForWidth(w - inset, lineW);
    cornerDecorPath.startNewSubPath(insetX, insetY + cut);
    cornerDecorPath.lineTo(insetX + cut, insetY);
    cornerDecorPath.startNewSubPath(rightX - cut, insetY);
    cornerDecorPath.lineTo(rightX, insetY + cut);
    sd::ui::addViaToPath(cornerViaPath, 16.0f * sc, 16.0f * sc, 3.0f * sc);
    sd::ui::addViaToPath(cornerViaPath, w - 16.0f * sc, 16.0f * sc, 3.0f * sc);
}

juce::Colour VisualizerComponent::getGrColor(float grDb) const
{
    if (grDb >= -6.0f)
    {
        return theme.grLow();
    }
    else if (grDb >= -15.0f)
    {
        const float t = (grDb - (-6.0f)) / (-9.0f);
        return theme.grLow().interpolatedWith(theme.grMid(), juce::jlimit(0.0f, 1.0f, t));
    }
    else
    {
        const float t = (grDb - (-15.0f)) / (-9.0f);
        return theme.grMid().interpolatedWith(theme.grHigh(), juce::jlimit(0.0f, 1.0f, t));
    }
}

void VisualizerComponent::updateFromFifo()
{
    auto& fifo = processor.getVisualFifo();
    VisualPacket packet;
    bool hasNewData = false;

    float minGainFound = 1.0f;

    while (fifo.pop(packet))
    {
        hasNewData = true;
        history[historyIndex].prePeak = packet.prePeak;
        history[historyIndex].postPeak = packet.postPeak;
        history[historyIndex].minGain = packet.minGain;

        minGainFound = std::min(minGainFound, packet.minGain);

        historyIndex = (historyIndex + 1) % maxHistoryPoints;

        if (packet.bpm > 0.0)
            lastBpm = packet.bpm;

        if (packet.prePeak < 0.0001f && !packet.isPlaying)
            silenceFrames++;
        else
            silenceFrames = 0;
    }

    if (minGainFound < 0.999f)
    {
        const float grDb = 20.0f * std::log10(std::max(0.00001f, minGainFound));
        currentMaxGrDb = grDb;

        if (grDb < peakHoldGrDb)
        {
            peakHoldGrDb = grDb;
            peakHoldFrames = 45;
        }
    }
    else
    {
        currentMaxGrDb = 0.0f;
    }

    if (peakHoldFrames > 0)
    {
        peakHoldFrames--;
    }
    else
    {
        peakHoldGrDb = std::min(0.0f, peakHoldGrDb + 0.4f);
    }

    // 約1.0秒の無音でフリーズ休止。パケットは128サンプル単位のため、
    // 閾値はサンプルレートから算出する（44.1kHzでは345パケット）。
    const double sr = processor.getSampleRate();
    const int silenceThreshold = static_cast<int>((sr > 0.0 ? sr : 44100.0) / 128.0);
    if (silenceFrames > silenceThreshold)
        return;

    if (hasNewData)
        repaint();
}

void VisualizerComponent::paint(juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    // The background cache is rendered at the display scale factor.
    // resized() does not fire when only the display scale changes (the
    // window moved to a monitor with different scaling), so compare the
    // current factor against the cached one here and rebuild if needed.
    const float currentScale = juce::Component::getApproximateScaleFactorForComponent(this);
    if (std::abs(currentScale - backgroundCacheScale) > 1.0e-6f)
        rebuildBackgroundCache();

    // Uniform scale from the base visualizer size (556x172), shared by
    // the waveform stroke widths, the badge and the corner decor.
    const float sc = juce::jmin(static_cast<float>(w) / 556.0f,
                                static_cast<float>(h) / 172.0f);

    if (backgroundCache.isValid())
        g.drawImage(backgroundCache, getLocalBounds().toFloat());

    // タイムベースに応じた表示パケット数の算出
    const double sr = processor.getSampleRate();
    const double sampleRate = (sr > 0.0) ? sr : 44100.0;
    const double effectiveBpm = (lastBpm > 0.0) ? lastBpm : 120.0;

    double targetTimeSec = 0.5;
    if (timebaseIdx == 0)      targetTimeSec = 60.0 / effectiveBpm;       // 1 Beat
    else if (timebaseIdx == 1) targetTimeSec = 120.0 / effectiveBpm;      // 2 Beats
    else if (timebaseIdx == 2) targetTimeSec = 240.0 / effectiveBpm;      // 1 Bar (4 Beats)
    else if (timebaseIdx == 3) targetTimeSec = 0.5;                       // 500 ms
    else if (timebaseIdx == 4) targetTimeSec = 1.0;                       // 1000 ms

    const int calculatedPoints = static_cast<int>(std::round((targetTimeSec * sampleRate) / 128.0));
    const int pointsToShow = juce::jlimit(16, maxHistoryPoints, calculatedPoints);

    juce::Path postPath;

    for (int i = 0; i < pointsToShow; ++i)
    {
        const int idx = (static_cast<int>(historyIndex) - pointsToShow + i + maxHistoryPoints) % maxHistoryPoints;
        const auto& pt = history[idx];

        coordsCache[i].x = (static_cast<float>(i) / static_cast<float>(pointsToShow - 1)) * static_cast<float>(w);

        const float grDb = (pt.minGain > 0.00001f) ? (20.0f * std::log10(pt.minGain)) : -100.0f;
        coordsCache[i].grDb = grDb;
        const float grNorm = juce::jlimit(0.0f, 1.0f, -grDb / 24.0f);
        coordsCache[i].yGr = grNorm * static_cast<float>(h);

        const float preAmp = juce::jlimit(0.0f, 1.0f, pt.prePeak);
        coordsCache[i].yPre = static_cast<float>(h) - (preAmp * static_cast<float>(h) * 0.85f);

        const float postAmp = juce::jlimit(0.0f, 1.0f, pt.postPeak);
        coordsCache[i].yPost = static_cast<float>(h) - (postAmp * static_cast<float>(h) * 0.85f);

        if (i == 0)
        {
            postPath.startNewSubPath(coordsCache[i].x, static_cast<float>(h));
            postPath.lineTo(coordsCache[i].x, coordsCache[i].yPost);
        }
        else
        {
            postPath.lineTo(coordsCache[i].x, coordsCache[i].yPost);
        }
    }

    // 1. 残存波形（Post波形）の塗りつぶし（postFill、不透明。グリッド線の subDecor と区別できる色）
    if (pointsToShow > 1)
    {
        postPath.lineTo(coordsCache[pointsToShow - 1].x, static_cast<float>(h));
        postPath.closeSubPath();

        g.setColour(theme.wavePostFill());
        g.fillPath(postPath);
    }

    // 2. Pre波形とPost波形の間の差分領域（削られた量）をセグメントごとに動的カラーで塗りつぶし（GR色、不透明）
    for (int i = 0; i < pointsToShow - 1; ++i)
    {
        const auto& p0 = coordsCache[i];
        const auto& p1 = coordsCache[i + 1];

        const float segGrDb = std::min(p0.grDb, p1.grDb);

        // Pre波形がPost波形より上（振幅が大きい＝音が削られている）の場合に差分を描画
        if (p0.yPre < p0.yPost || p1.yPre < p1.yPost)
        {
            // ポリゴンのねじれ（Post座標がPre座標を上回る逆転）を防止
            const float y0Post = std::max(p0.yPre, p0.yPost);
            const float y1Post = std::max(p1.yPre, p1.yPost);

            // Reuse one Path (member) across segments and frames:
            // clear() keeps the allocated storage, so no per-segment
            // heap allocation happens here.
            diffSegmentPath.clear();
            diffSegmentPath.startNewSubPath(p0.x, y0Post);
            diffSegmentPath.lineTo(p0.x, p0.yPre);
            diffSegmentPath.lineTo(p1.x, p1.yPre);
            diffSegmentPath.lineTo(p1.x, y1Post);
            diffSegmentPath.closeSubPath();

            g.setColour(getGrColor(segGrDb));
            g.fillPath(diffSegmentPath);
        }
    }

    // 3. 残存波形（Post波形）の輪郭線（textMain、kLineMid）
    if (pointsToShow > 1)
    {
        g.setColour(theme.wavePost());
        g.strokePath(postPath, sd::ui::strokeType(sd::ui::kLineMid, sc));
    }

    // 4. 上端のGR折れ線（時間軸動的カラー、線幅 kLineMid）
    for (int i = 0; i < pointsToShow - 1; ++i)
    {
        const auto& p0 = coordsCache[i];
        const auto& p1 = coordsCache[i + 1];
        const float segGrDb = std::min(p0.grDb, p1.grDb);

        g.setColour(getGrColor(segGrDb));
        g.drawLine(p0.x, p0.yGr, p1.x, p1.yGr, sd::ui::strokeWidth(sd::ui::kLineMid, sc));
    }

    // DUCKING SCOPE capsule badge (same shape as the other SD-Series
    // visualizer headings: headerBandBg fill, textInverted text). Placed
    // right of the 0 dB label (x 6..48) and clear of the A/B button at the
    // top-right corner.
    if (lookAndFeel != nullptr)
    {
        const auto badgeFont = lookAndFeel->displayFont(10.5f * sc);
        const float badgeH = 16.0f * sc;
        const float badgeW = badgeFont.getStringWidthFloat("DUCKING SCOPE") + 18.0f * sc;
        const juce::Rectangle<float> badge(54.0f * sc, 4.0f * sc, badgeW, badgeH);
        g.setColour(theme.palette.headerBandBg);
        g.fillRoundedRectangle(badge, badgeH * 0.5f);
        g.setColour(theme.palette.textInverted);
        g.setFont(badgeFont);
        g.drawFittedText("DUCKING SCOPE", badge.toNearestInt(),
                         juce::Justification::centred, 1, 0.65f);
    }

    // Frame: snap each edge for the stroke width and stroke the snapped
    // rectangle, so the frame lines sit on pixel-aligned centrelines
    // (drawRect draws inside the rectangle and cannot be snapped). The
    // rectangle is inset by half the stroke width first so the whole
    // stroke stays inside the bounds like the old drawRect frame did;
    // snapping the bounds edges directly would centre the stroke on
    // the edge (half clipped) and snapOdd could push an edge to -0.5
    // at small scales, nearly erasing that side of the frame.
    {
        const float frameW = sd::ui::strokeWidth(sd::ui::kLineMid, sc);
        auto frameRect = getLocalBounds().toFloat().reduced(frameW * 0.5f);
        frameRect.setX(sd::ui::snapForWidth(frameRect.getX(), frameW));
        frameRect.setY(sd::ui::snapForWidth(frameRect.getY(), frameW));
        frameRect.setRight(sd::ui::snapForWidth(frameRect.getRight(), frameW));
        frameRect.setBottom(sd::ui::snapForWidth(frameRect.getBottom(), frameW));
        juce::Path frame;
        frame.addRectangle(frameRect);
        g.setColour(theme.borderDark());
        g.strokePath(frame, sd::ui::decorStroke(frameW));
    }

    // Zone D corner decor (cached path, drawn over the waveform).
    g.setColour(theme.palette.borderLine);
    g.strokePath(cornerDecorPath, sd::ui::strokeType(sd::ui::kLineSub, sc));
    g.fillPath(cornerViaPath);
}

// ==============================================================================
// SDDuckAudioProcessorEditor 実装
// ==============================================================================
SDDuckAudioProcessorEditor::SDDuckAudioProcessorEditor(SDDuckAudioProcessor& p)
    : AudioProcessorEditor(&p), audioProcessor(p), visualizer(p, lookAndFeel)
{
    // 既存パケットを安全に読み捨て (SPSC スレッド安全な FIFO フラッシュ)
    VisualPacket dummy;
    while (audioProcessor.getVisualFifo().pop(dummy)) {}

    // No theme switching: the fixed Light / Orange palette is always used
    // (a themeId in an old session state is ignored on load).
    setLookAndFeel(&lookAndFeel);

    auto& apvts = audioProcessor.getAPVTS();

    addAndMakeVisible(visualizer);

    comboTimebase.addItemList({ "View: 1 Beat", "View: 2 Beats", "View: 1 Bar", "View: 500 ms", "View: 1000 ms" }, 1);
    comboTimebase.setSelectedId(1, juce::dontSendNotification);
    comboTimebase.onChange = [this]()
    {
        visualizer.setTimebaseIndex(comboTimebase.getSelectedId() - 1);
    };
    addAndMakeVisible(comboTimebase);

    lblMaxGr.setFont(lookAndFeel.monoFont(11.0f));
    lblMaxGr.setText("Max GR:  0.0 dB", juce::dontSendNotification);
    lblMaxGr.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(lblMaxGr);

    auto setupModeButton = [this](juce::TextButton& btn, int modeValue)
    {
        btn.setClickingTogglesState(true);
        btn.setRadioGroupId(1001);
        btn.onClick = [this, modeValue]()
        {
            if (auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramMode))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(modeValue)));
                param->endChangeGesture();
            }
            updateModeDependencies();
        };
        addAndMakeVisible(btn);
    };

    setupModeButton(btnModeSync, 0);
    setupModeButton(btnModeAudio, 1);
    setupModeButton(btnModeMidi, 2);

    const int initialMode = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramMode));
    if (initialMode == 0) btnModeSync.setToggleState(true, juce::dontSendNotification);
    else if (initialMode == 1) btnModeAudio.setToggleState(true, juce::dontSendNotification);
    else btnModeMidi.setToggleState(true, juce::dontSendNotification);

    comboSyncRate.addItemList({ "Rate: 1/1", "Rate: 1/2", "Rate: 1/4", "Rate: 1/8", "Rate: 1/16", "Rate: 1/4T", "Rate: 1/8D" }, 1);
    comboSyncRate.setSelectedId(static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramSyncRate)) + 1, juce::dontSendNotification);
    comboSyncRate.onChange = [this]()
    {
        if (auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramSyncRate))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(comboSyncRate.getSelectedId() - 1)));
            param->endChangeGesture();
        }
    };
    addAndMakeVisible(comboSyncRate);

    comboScDetect.addItemList({ "Detect: Follow", "Detect: One-Shot" }, 1);
    comboScDetect.setSelectedId(static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramScDetect)) + 1, juce::dontSendNotification);
    comboScDetect.onChange = [this]()
    {
        if (auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramScDetect))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(comboScDetect.getSelectedId() - 1)));
            param->endChangeGesture();
        }
        updateModeDependencies();
    };
    addAndMakeVisible(comboScDetect);

    comboMidiNote.addItem("Note: Any", 1);
    for (int note = 0; note < 128; ++note)
    {
        comboMidiNote.addItem("Note: " + juce::MidiMessage::getMidiNoteName(note, true, true, 3) + " (" + juce::String(note) + ")", note + 2);
    }
    comboMidiNote.setSelectedId(static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramMidiNote)) + 1, juce::dontSendNotification);
    comboMidiNote.onChange = [this]()
    {
        if (auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramMidiNote))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(comboMidiNote.getSelectedId() - 1)));
            param->endChangeGesture();
        }
    };
    addAndMakeVisible(comboMidiNote);

    // A/B slot compare (same pattern as SD-EQ). The button sits over the
    // visualizer's top-right corner; the slot is swapped with no
    // automation notification (see SDDuckAudioProcessor::toggleAB).
    abBtn.getProperties().set("darkStyle", true);
    abBtn.onClick = [this]()
    {
        audioProcessor.toggleAB();
        abBtn.setButtonText(audioProcessor.isSlotBActive() ? "B" : "A");
        abBtn.setToggleState(audioProcessor.isSlotBActive(), juce::dontSendNotification);
        updateModeDependencies();
        repaint();
    };
    // Sync the initial display with the processor's current slot, so the
    // button does not fall back to "A" when the editor is reopened with
    // Slot B selected. Right-click opens the copy menu (SD-Tune pattern).
    abBtn.setButtonText(audioProcessor.isSlotBActive() ? "B" : "A");
    abBtn.setToggleState(audioProcessor.isSlotBActive(), juce::dontSendNotification);
    abBtn.setTooltip("A/B compare: click to switch slots, right-click to copy the current slot to the other");
    abBtn.addMouseListener(this, false);
    addAndMakeVisible(abBtn);

    btnScListen.setClickingTogglesState(true);
    btnScListen.onClick = [this]()
    {
        if (auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramScListen))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(btnScListen.getToggleState() ? 1.0f : 0.0f);
            param->endChangeGesture();
        }
    };
    addAndMakeVisible(btnScListen);

    auto pctFormatter = [](double v) { return juce::String(v, 1) + " %"; };
    auto msFormatter = [](double v)
    {
        if (v < 100.0)
            return juce::String(v, 1) + " ms";
        return juce::String(static_cast<int>(std::round(v))) + " ms";
    };
    auto dbFormatter = [](double v)
    {
        // Suppress negative zero: -0.04 dB must read "+0.0 dB", not "-0.0 dB".
        if (std::abs(v) < 0.05)
            v = 0.0;
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, 1) + " dB";
    };
    auto hzFormatter = [](double v)
    {
        if (v >= 1000.0)
            return juce::String(v / 1000.0, 1) + " kHz";
        return juce::String(static_cast<int>(std::round(v))) + " Hz";
    };
    auto curveFormatter = [](double v)
    {
        if (std::abs(v) < 0.005)
            v = 0.0;
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, 2);
    };

    setupKnob(knobDepth,     SDDuckAudioProcessor::paramDepth,     "DEPTH",    pctFormatter, parseStandardUnitValue);
    setupKnob(knobAttack,    SDDuckAudioProcessor::paramAttack,    "ATTACK",   msFormatter,  parseStandardUnitValue);
    setupKnob(knobHold,      SDDuckAudioProcessor::paramHold,      "HOLD",     msFormatter,  parseStandardUnitValue);
    setupKnob(knobRelease,   SDDuckAudioProcessor::paramRelease,   "RELEASE",  msFormatter,  parseStandardUnitValue);
    setupKnob(knobCurve,     SDDuckAudioProcessor::paramCurve,     "CURVE",    curveFormatter, parseStandardUnitValue);
    knobCurve.slider.getProperties().set("bipolar", true); // CURVE is -1..+1, centre = 0
    setupKnob(knobThreshOrVel, SDDuckAudioProcessor::paramThreshold, "THRESHOLD", dbFormatter, parseStandardUnitValue);
    setupKnob(knobScHpf,     SDDuckAudioProcessor::paramScHpf,     "SC HPF",   hzFormatter,  parseFreqUnitValue);
    setupKnob(knobScLpf,     SDDuckAudioProcessor::paramScLpf,     "SC LPF",   hzFormatter,  parseFreqUnitValue);
    setupKnob(knobMix,       SDDuckAudioProcessor::paramMix,       "MIX",      pctFormatter, parseStandardUnitValue);
    setupKnob(knobSplitFreq, SDDuckAudioProcessor::paramSplitFreq, "SPLIT FREQ", hzFormatter, parseFreqUnitValue);

    btnSplitToggle.setClickingTogglesState(true);
    const bool initialSplit = *apvts.getRawParameterValue(SDDuckAudioProcessor::paramSplitEnabled) > 0.5f;
    btnSplitToggle.setToggleState(initialSplit, juce::dontSendNotification);
    btnSplitToggle.setButtonText(initialSplit ? "Split: ON" : "Split: OFF");
    btnSplitToggle.onClick = [this]()
    {
        const bool active = btnSplitToggle.getToggleState();
        btnSplitToggle.setButtonText(active ? "Split: ON" : "Split: OFF");
        knobSplitFreq.slider.setEnabled(active);
        if (auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramSplitEnabled))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(active ? 1.0f : 0.0f);
            param->endChangeGesture();
        }
    };
    addAndMakeVisible(btnSplitToggle);

    const int initialTarget = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramChannelMode));
    btnTargetChannel.setButtonText(initialTarget == 0 ? "Target: Stereo" : "Target: Mid Only");
    btnTargetChannel.onClick = [this]()
    {
        auto* param = audioProcessor.getAPVTS().getParameter(SDDuckAudioProcessor::paramChannelMode);
        if (param == nullptr) return;

        const int current = static_cast<int>(param->convertFrom0to1(param->getValue()));
        const int next = (current + 1) % 2;
        param->beginChangeGesture();
        param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(next)));
        param->endChangeGesture();
        btnTargetChannel.setButtonText(next == 0 ? "Target: Stereo" : "Target: Mid Only");
    };
    addAndMakeVisible(btnTargetChannel);

    lastModeIdx = initialMode;
    if (auto* depthParam = apvts.getParameter(SDDuckAudioProcessor::paramDepth))
        lastDepthVal = depthParam->convertFrom0to1(depthParam->getValue());

    updateModeDependencies();
    applyTheme();
    uiReady = true;
    // Aspect-ratio locked resizing (540x420 .. 1440x1120).
    // setSize / setResizable / setResizeLimits are called after applyTheme
    // (editor crash fix, SD-Blast 2026-12-05).
    setResizable(true, true);
    if (auto* boundsConstrainer = getConstrainer())
    {
        boundsConstrainer->setFixedAspectRatio(static_cast<double>(kBaseWidth) / static_cast<double>(kBaseHeight));
        boundsConstrainer->setMinimumSize(540, 420);
        boundsConstrainer->setMaximumSize(1440, 1120);
    }
    setSize(kBaseWidth, kBaseHeight);

    startTimerHz(60);
}

SDDuckAudioProcessorEditor::~SDDuckAudioProcessorEditor()
{
    stopTimer();
    // Close any open async PopupMenu (A/B copy menu, host parameter
    // menu) before the lookAndFeel it references is destroyed.
    juce::PopupMenu::dismissAllActiveMenus();
    setLookAndFeel(nullptr);
}

void SDDuckAudioProcessorEditor::setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                                           std::function<juce::String(double)> textFormatter,
                                           std::function<double(const juce::String&)> textParser)
{
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    // Value text box: 74x16 at scale 1, re-scaled in resized() (shared
    // SD-Series size; the old fixed 78x17 did not follow the window).
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 74, 16);
    // Same 270-degree rotary range as the shared knob drawing
    // (sd::ui::drawKnob), so the drawn angle matches the value.
    knob.slider.setRotaryParameters(sd::ui::kKnobStartAngle,
                                    sd::ui::kKnobEndAngle, true);
    knob.slider.setComponentID(paramId);
    // The editor receives the knob's mouse events (including the text
    // box child) so right-click can open the host parameter menu in
    // mouseUp(), same as SD-Tune.
    knob.slider.addMouseListener(this, true);
    addAndMakeVisible(knob.slider);

    if (auto* param = audioProcessor.getAPVTS().getParameter(paramId))
    {
        const float defNorm = param->getDefaultValue();
        knob.slider.setDoubleClickReturnValue(true, param->convertFrom0to1(defNorm));
    }

    // Create SliderAttachment first, then apply custom text formatters so
    // the attachment doesn't overwrite them.
    knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        audioProcessor.getAPVTS(), paramId, knob.slider);

    if (textFormatter)
        knob.slider.textFromValueFunction = std::move(textFormatter);
    if (textParser)
        knob.slider.valueFromTextFunction = std::move(textParser);

    knob.slider.updateText();

    knob.label.setText(name, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setFont(lookAndFeel.monoFont(11.5f));
    addAndMakeVisible(knob.label);
}

void SDDuckAudioProcessorEditor::applyTheme()
{
    // Fixed Light / Orange palette; there is no theme switching.
    const auto& pal = lookAndFeel.getCurrentPalette();
    for (auto* lbl : { &knobDepth.label, &knobAttack.label, &knobHold.label, &knobRelease.label,
                       &knobCurve.label, &knobThreshOrVel.label, &knobScHpf.label, &knobScLpf.label,
                       &knobMix.label, &knobSplitFreq.label })
    {
        lbl->setColour(juce::Label::textColourId, pal.textMain);
    }

    for (auto* sl : { &knobDepth.slider, &knobAttack.slider, &knobHold.slider, &knobRelease.slider,
                      &knobCurve.slider, &knobThreshOrVel.slider, &knobScHpf.slider, &knobScLpf.slider,
                      &knobMix.slider, &knobSplitFreq.slider })
    {
        sl->setColour(juce::Slider::textBoxTextColourId, pal.textMain);
        sl->setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    // ボタンの色は RetroLookAndFeel がトグル状態から描く。個別の setColour はしない。
    lblMaxGr.setColour(juce::Label::backgroundColourId, theme.bgCanvas());
    lblMaxGr.setColour(juce::Label::textColourId, theme.textPrimary());
    lblMaxGr.setColour(juce::Label::outlineColourId, theme.borderDark());

    visualizer.setTheme(theme);

    sendLookAndFeelChange();
    for (auto* box : { &comboSyncRate, &comboScDetect, &comboMidiNote, &comboTimebase })
    {
        box->setColour(juce::ComboBox::textColourId, pal.textMain);
        box->setColour(juce::ComboBox::backgroundColourId, pal.baseBg);
        box->setColour(juce::ComboBox::outlineColourId, pal.mainAccent);
    }
    repaint();
}

void SDDuckAudioProcessorEditor::updateModeDependencies()
{
    auto& apvts = audioProcessor.getAPVTS();
    const int mode = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramMode));
    const int scDetect = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramScDetect));

    btnModeSync.setToggleState(mode == 0, juce::dontSendNotification);
    btnModeAudio.setToggleState(mode == 1, juce::dontSendNotification);
    btnModeMidi.setToggleState(mode == 2, juce::dontSendNotification);

    comboSyncRate.setVisible(mode == 0);
    comboScDetect.setVisible(mode == 1);
    comboMidiNote.setVisible(mode == 2);

    // Threshold / Vel Sens は同じノブを共有する。モードが MIDI のときだけ
    // Vel Sens に結び直し、それ以外は Threshold に戻す。
    const juce::String targetId = (mode == 2) ? SDDuckAudioProcessor::paramMidiVelSens
                                              : SDDuckAudioProcessor::paramThreshold;
    if (knobThreshOrVel.slider.getComponentID() != targetId)
    {
        knobThreshOrVel.attachment.reset();
        knobThreshOrVel.slider.setComponentID(targetId);

        if (auto* param = apvts.getParameter(targetId))
        {
            const float defNorm = param->getDefaultValue();
            knobThreshOrVel.slider.setDoubleClickReturnValue(true, param->convertFrom0to1(defNorm));
        }

        knobThreshOrVel.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            apvts, targetId, knobThreshOrVel.slider);

        if (mode == 2)
        {
            knobThreshOrVel.slider.textFromValueFunction = [](double v) { return juce::String(v, 1) + " %"; };
            knobThreshOrVel.label.setText("VEL SENS", juce::dontSendNotification);
        }
        else
        {
            knobThreshOrVel.slider.textFromValueFunction = [](double v)
            {
                if (std::abs(v) < 0.05)
                    v = 0.0; // suppress "-0.0 dB"
                return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, 1) + " dB";
            };
            knobThreshOrVel.label.setText("THRESHOLD", juce::dontSendNotification);
        }
        knobThreshOrVel.slider.valueFromTextFunction = parseStandardUnitValue;
        knobThreshOrVel.slider.updateText();
        knobThreshOrVel.label.setColour(juce::Label::textColourId, lookAndFeel.getCurrentPalette().textMain);
    }

    if (mode == 0) // Sync
    {
        knobThreshOrVel.slider.setEnabled(false);
        knobHold.slider.setEnabled(true);
        knobScHpf.slider.setEnabled(false);
        knobScLpf.slider.setEnabled(false);
    }
    else if (mode == 1) // Audio
    {
        knobThreshOrVel.slider.setEnabled(true);
        // Follow モード時は Hold を無効化、One-Shot のみ有効化
        knobHold.slider.setEnabled(scDetect == 1);
        knobScHpf.slider.setEnabled(true);
        knobScLpf.slider.setEnabled(true);
    }
    else // MIDI
    {
        knobThreshOrVel.slider.setEnabled(true);
        knobHold.slider.setEnabled(true);
        knobScHpf.slider.setEnabled(false);
        knobScLpf.slider.setEnabled(false);
    }

    const bool splitActive = *apvts.getRawParameterValue(SDDuckAudioProcessor::paramSplitEnabled) > 0.5f;
    btnSplitToggle.setToggleState(splitActive, juce::dontSendNotification);
    btnSplitToggle.setButtonText(splitActive ? "Split: ON" : "Split: OFF");
    knobSplitFreq.slider.setEnabled(splitActive);
}

void SDDuckAudioProcessorEditor::mouseDown(const juce::MouseEvent& event)
{
    // Right-click on the A/B button opens the copy menu (the editor is
    // registered as a mouse listener on abBtn; plain clicks still reach
    // the button's own onClick). Same pattern as SD-Tune.
    if (event.mods.isPopupMenu() && event.eventComponent == &abBtn)
        showAbMenu();
}

void SDDuckAudioProcessorEditor::mouseUp(const juce::MouseEvent& event)
{
    // Right-click on a knob opens the host's parameter context menu
    // (the editor is registered as a mouse listener on every knob
    // slider; the slider itself suppresses the drag on popup clicks).
    // Same pattern as SD-Tune, except clicks on the slider's text box
    // label are skipped so the text box keeps its own right-click
    // behaviour.
    if (!event.mods.isPopupMenu() || event.eventComponent == nullptr)
        return;
    if (dynamic_cast<juce::Label*>(event.eventComponent) != nullptr)
        return;

    juce::String paramId = event.eventComponent->getComponentID();
    if (paramId.isEmpty())
    {
        if (auto* parentSlider = event.eventComponent->findParentComponentOfClass<sdduck::RetroSlider>())
            paramId = parentSlider->getComponentID();
    }

    if (paramId.isEmpty())
        return;

    if (auto* param = audioProcessor.getAPVTS().getParameter(paramId))
    {
        if (auto* hostCtx = getHostContext())
        {
            if (auto menu = hostCtx->getContextMenuForParameter(param))
                menu->getEquivalentPopupMenu().showMenuAsync(
                    juce::PopupMenu::Options().withParentComponent(this));
        }
    }
}

void SDDuckAudioProcessorEditor::showAbMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel(&lookAndFeel);
    menu.addItem(1, audioProcessor.isSlotBActive() ? "Copy B -> A" : "Copy A -> B");
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&abBtn),
                       [safeThis = juce::Component::SafePointer<SDDuckAudioProcessorEditor>(this)](int result)
                       {
                           if (safeThis != nullptr && result == 1)
                               safeThis->audioProcessor.copyCurrentToOtherAB();
                       });
}

void SDDuckAudioProcessorEditor::timerCallback()
{
    visualizer.updateFromFifo();

    auto& apvts = audioProcessor.getAPVTS();

    // A/B slot display (kept in sync on preset apply, state load and clicks)
    const bool isSlotB = audioProcessor.isSlotBActive();
    if (abBtn.getToggleState() != isSlotB)
    {
        abBtn.setButtonText(isSlotB ? "B" : "A");
        abBtn.setToggleState(isSlotB, juce::dontSendNotification);
    }

    // APVTS と GUI コントロールの同期 (DAW オートメーション・プリセット切替対応)
    const int apvtsMode = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramMode));
    const bool isModeMismatch = (apvtsMode == 0 && !btnModeSync.getToggleState()) ||
                                (apvtsMode == 1 && !btnModeAudio.getToggleState()) ||
                                (apvtsMode == 2 && !btnModeMidi.getToggleState());
    if (isModeMismatch)
    {
        updateModeDependencies();
    }

    const int apvtsSyncRateId = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramSyncRate)) + 1;
    if (comboSyncRate.getSelectedId() != apvtsSyncRateId)
        comboSyncRate.setSelectedId(apvtsSyncRateId, juce::dontSendNotification);

    const int apvtsScDetectId = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramScDetect)) + 1;
    if (comboScDetect.getSelectedId() != apvtsScDetectId)
    {
        comboScDetect.setSelectedId(apvtsScDetectId, juce::dontSendNotification);
        updateModeDependencies();
    }

    const int apvtsMidiNoteId = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramMidiNote)) + 1;
    if (comboMidiNote.getSelectedId() != apvtsMidiNoteId)
        comboMidiNote.setSelectedId(apvtsMidiNoteId, juce::dontSendNotification);

    // Max GR readout: rebuild the text only when the displayed value
    // (0.1 dB units) changes.
    const float maxGrDb = visualizer.getCurrentMaxGrDb();
    const int maxGrTenths = (maxGrDb > -0.05f) ? 0
                                               : static_cast<int>(std::round(maxGrDb * 10.0f));
    if (maxGrTenths != lastMaxGrTenths)
    {
        lastMaxGrTenths = maxGrTenths;
        lblMaxGr.setText(maxGrTenths == 0 ? juce::String("Max GR:  0.0 dB")
                                          : "Max GR: " + juce::String(maxGrTenths * 0.1, 1) + " dB",
                         juce::dontSendNotification);
    }

    const int mode = apvtsMode;
    const bool scListen = *apvts.getRawParameterValue(SDDuckAudioProcessor::paramScListen) > 0.5f;
    if (btnScListen.getToggleState() != scListen)
        btnScListen.setToggleState(scListen, juce::dontSendNotification);

    juce::String scText;
    if (mode == 1) // Audioモード
    {
        const bool scActive = audioProcessor.getIsSidechainActive();
        float scPeak = audioProcessor.getLastSidechainPeakDb();
        if (std::abs(scPeak) < 0.05f)
            scPeak = 0.0f; // suppress "-0.0 dB"
        scText = scActive ? "SC: ACTIVE (" + juce::String(scPeak, 1) + " dB)"
                          : juce::String("SC: NO SIGNAL");
    }
    else
    {
        scText = "SC: READY";
    }
    if (scText != lastScText)
    {
        lastScText = scText;
        // The SC status line lives in the sidebar; repaint it at once
        // instead of waiting for a MODE/DEPTH change or a visualizer
        // repaint (which stops when the visualizer is frozen).
        repaint(juce::Rectangle<int>(0, 0,
                                     juce::roundToInt(sd::ui::kSidebarW * static_cast<float>(getWidth())
                                                      / static_cast<float>(kBaseWidth)),
                                     getHeight()));
    }

    const int currentTarget = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramChannelMode));
    if (currentTarget != lastTargetMode)
    {
        lastTargetMode = currentTarget;
        btnTargetChannel.setButtonText(currentTarget == 0 ? "Target: Stereo" : "Target: Mid Only");
    }

    const bool splitActive = *apvts.getRawParameterValue(SDDuckAudioProcessor::paramSplitEnabled) > 0.5f;
    if (static_cast<int>(splitActive) != lastSplitShown)
    {
        lastSplitShown = static_cast<int>(splitActive);
        btnSplitToggle.setToggleState(splitActive, juce::dontSendNotification);
        btnSplitToggle.setButtonText(splitActive ? "Split: ON" : "Split: OFF");
        knobSplitFreq.slider.setEnabled(splitActive);
    }

    // Sidebar readout cache (MODE / DEPTH).
    const float depthNow = [&]() -> float
    {
        if (auto* p = apvts.getParameter(SDDuckAudioProcessor::paramDepth))
            return p->convertFrom0to1(p->getValue());
        return lastDepthVal;
    }();
    if (mode != lastModeIdx || std::abs(depthNow - lastDepthVal) > 0.05f)
    {
        lastModeIdx = mode;
        lastDepthVal = depthNow;
        repaint();
    }
}

// SD-Duck decor (Zone A top-right, Zone B lower sidebar). Dense rosette /
// parallel-frame / gusset / fade-via layout per the SD-Series decoration
// rules. All coordinates are base 720x560 coords multiplied by the uniform
// scale sc = min(scaleX, scaleY) (never scaleX/scaleY separately), line
// widths come from the shared hierarchy (kLineSub / kLineMid / kLineMain),
// and horizontal/vertical segments are pixel-snapped with snapForWidth()
// using the actual scaled width. The 45-degree segments shift by the same
// snap delta as the horizontal/vertical runs they connect to, so dx == dy
// is preserved. Nothing overlaps the title, subtitle, spec tag,
// MODE/DEPTH readouts or the SC status line (which end at y = 201).
void SDDuckAudioProcessorEditor::rebuildSidebarDecorPath()
{
    sidebarFillDarkPath.clear();
    sidebarFillWhitePath.clear();
    sidebarFillSubPath.clear();
    sidebarStrokeWhitePath.clear();
    sidebarStrokeWhiteThinPath.clear();
    sidebarHexThickPath.clear();
    sidebarNodePath.clear();
    sidebarStrokeSubPath.clear();

    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float sc = juce::jmin(scaleX, scaleY);
    auto s = [sc](float v) { return v * sc; };

    // Scaled stroke widths of the paths built below; the snap parity of
    // each axis-aligned run is chosen from its own width (snapForWidth).
    const float wMain = sd::ui::strokeWidth(sd::ui::kLineMain, sc);
    const float wSub  = sd::ui::strokeWidth(sd::ui::kLineSub, sc);

    // --- Zone A: small hexagon in the top-right corner, clear of the title
    // text (which ends near x = 118) and the subtitle (which ends near
    // x = 138), plus a short 45-degree lead-out trace with a ring via.
    sd::ui::addHexagon(sidebarStrokeSubPath, s(146.0f), s(20.0f), 9.0f * sc);
    sd::ui::addHexagon(sidebarFillWhitePath, s(146.0f), s(20.0f), 4.0f * sc);
    {
        // Snap the ring-via centre (the trace start) and shift the far
        // endpoint by the same delta, keeping the 45-degree slope exact.
        const float viaX = sd::ui::snapForWidth(s(153.0f), wSub);
        const float viaY = sd::ui::snapForWidth(s(13.0f), wSub);
        const float dx = viaX - s(153.0f);
        const float dy = viaY - s(13.0f);
        sidebarStrokeSubPath.startNewSubPath(viaX, viaY);
        sidebarStrokeSubPath.lineTo(s(160.0f) + dx, s(6.0f) + dy);
        sidebarStrokeSubPath.addEllipse(viaX - 2.5f * sc, viaY - 2.5f * sc,
                                        5.0f * sc, 5.0f * sc);
    }

    // --- Zone B: dense honeycomb rosette, 5 flat-top cells in a horizontal
    // row, all R = 11 px, gap = 2.2 px. Centre distance
    // d = sqrt(3)*R + gap = 21.25 px; neighbours sit on the exact lattice
    // diagonal (+-d*0.8660254, +-d*0.5), so the row zigzags by +-d/4 and
    // every facing edge pair keeps the same 2.2 px groove. Styles left to
    // right (periodic attenuation): headerBandBg fill, textInverted frame,
    // subDecor fill, textInverted frame, headerBandBg fill. Filled cells
    // get a kLineMain textInverted outline.
    const float hexR = 11.0f;
    const float hexGap = 2.2f;
    const float hexD = std::sqrt(3.0f) * hexR + hexGap;      // 21.25
    const float hexDx = hexD * 0.8660254f;                    // 18.41
    const float hexDy = hexD * 0.5f;                          // 10.63
    for (int i = 0; i < 5; ++i)
    {
        const float cx = 88.0f + static_cast<float>(i - 2) * hexDx;
        const float cy = 246.0f + ((i % 2 == 1) ? hexDy * 0.5f : -hexDy * 0.5f);
        if (i == 0 || i == 4)
            sd::ui::addHexagon(sidebarFillDarkPath, s(cx), s(cy), hexR * sc);
        else if (i == 2)
            sd::ui::addHexagon(sidebarFillSubPath, s(cx), s(cy), hexR * sc);
        sd::ui::addHexagon(sidebarHexThickPath, s(cx), s(cy), hexR * sc);
    }

    // --- Zone B: multi-parallel 45-degree frames above and below the
    // rosette. Main line kLineMain, aux line kLineSub at 3.5 px
    // perpendicular offset; the aux vertices use tan(22.5 deg) so the
    // spacing stays exactly 3.5 px on the diagonal segments too. The
    // horizontal runs are snapped with snapForWidth() per stroke width,
    // and the 45-degree endpoints shift by the same delta.
    const float off = sd::ui::kFrameGap;
    const float shift = sd::ui::kTan22_5 * off;               // 1.45
    const float diagOff = off * 0.70710678f;                  // 2.47
    // Top frame: main (28,238) -> (44,222) -> (132,222) -> (148,238).
    {
        const float yMain = sd::ui::snapForWidth(s(222.0f), wMain);
        const float dMain = yMain - s(222.0f);
        const float yAux  = sd::ui::snapForWidth(s(222.0f - off), wSub);
        const float dAux  = yAux - s(222.0f - off);
        sidebarStrokeWhitePath.startNewSubPath(s(28.0f), s(238.0f) + dMain);
        sidebarStrokeWhitePath.lineTo(s(44.0f), yMain);
        sidebarStrokeWhitePath.lineTo(s(132.0f), yMain);
        sidebarStrokeWhitePath.lineTo(s(148.0f), s(238.0f) + dMain);
        sidebarStrokeWhiteThinPath.startNewSubPath(s(28.0f - diagOff), s(238.0f - diagOff) + dAux);
        sidebarStrokeWhiteThinPath.lineTo(s(44.0f - shift), yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(132.0f + shift), yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(148.0f + diagOff), s(238.0f - diagOff) + dAux);
    }
    // Bottom frame: main (28,254) -> (44,270) -> (132,270) -> (148,254).
    {
        const float yMain = sd::ui::snapForWidth(s(270.0f), wMain);
        const float dMain = yMain - s(270.0f);
        const float yAux  = sd::ui::snapForWidth(s(270.0f + off), wSub);
        const float dAux  = yAux - s(270.0f + off);
        sidebarStrokeWhitePath.startNewSubPath(s(28.0f), s(254.0f) + dMain);
        sidebarStrokeWhitePath.lineTo(s(44.0f), yMain);
        sidebarStrokeWhitePath.lineTo(s(132.0f), yMain);
        sidebarStrokeWhitePath.lineTo(s(148.0f), s(254.0f) + dMain);
        sidebarStrokeWhiteThinPath.startNewSubPath(s(28.0f - diagOff), s(254.0f + diagOff) + dAux);
        sidebarStrokeWhiteThinPath.lineTo(s(44.0f - shift), yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(132.0f + shift), yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(148.0f + diagOff), s(254.0f + diagOff) + dAux);
    }
    // Gusset in the outer pocket of the top-left frame corner. The
    // corner is snapped for the aux stroke width so the legs (the
    // axis-aligned parts) sit on pixel-aligned centrelines.
    sd::ui::addCornerGusset(sidebarStrokeWhiteThinPath,
                            sd::ui::snapForWidth(s(20.0f), wSub),
                            sd::ui::snapForWidth(s(230.0f), wSub),
                            1.0f, -1.0f, 16.0f * sc, true, 2.1f * sc);

    // --- Zone B: main signal line (kLineMain) with a switch break, a
    // kLineSub aux parallel 3.5 px below it, and the 45-degree trigger
    // line (subDecor) merging into the double-circle control node at
    // (108, 340). The old single white cross line is replaced by this
    // double line.
    const float yMain340 = sd::ui::snapForWidth(s(340.0f), wMain);
    {
        const float yAux  = sd::ui::snapForWidth(s(340.0f + off), wSub);
        sidebarStrokeWhitePath.startNewSubPath(0.0f, yMain340);
        sidebarStrokeWhitePath.lineTo(s(92.0f), yMain340);
        sidebarStrokeWhitePath.startNewSubPath(s(108.0f), yMain340);
        sidebarStrokeWhitePath.lineTo(s(164.0f), yMain340);
        // Switch blade: 45-degree diagonal from (92, 340) to (108, 324).
        // The top endpoint derives from the snapped main-line Y so the
        // blade keeps dx == dy (16 px each way).
        sidebarStrokeWhitePath.startNewSubPath(s(92.0f), yMain340);
        sidebarStrokeWhitePath.lineTo(s(108.0f), yMain340 - s(16.0f));
        // Aux parallel, broken around the control node ring (x 100..116).
        sidebarStrokeWhiteThinPath.startNewSubPath(0.0f, yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(100.0f), yAux);
        sidebarStrokeWhiteThinPath.startNewSubPath(s(116.0f), yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(164.0f), yAux);
    }
    // Switch contact ring.
    sidebarNodePath.addEllipse(s(92.0f) - 3.0f * sc, s(340.0f) - 3.0f * sc,
                               6.0f * sc, 6.0f * sc);
    // Trigger line: ring via at (140, 284), vertical to (140, 308), then
    // 45 degrees into the control node at (108, 340). The vertical run's
    // X is snapped for the aux stroke width; the bend Y derives from the
    // snapped X and the node centre so the diagonal stays at 45 degrees.
    {
        const float xTrig = sd::ui::snapForWidth(s(140.0f), wSub);
        const float bendY = s(340.0f) - (xTrig - s(108.0f));
        sidebarStrokeSubPath.startNewSubPath(xTrig, s(284.0f));
        sidebarStrokeSubPath.lineTo(xTrig, bendY);
        sidebarStrokeSubPath.lineTo(s(108.0f), s(340.0f));
        sidebarStrokeSubPath.addEllipse(xTrig - 3.0f * sc, s(284.0f) - 3.0f * sc,
                                        6.0f * sc, 6.0f * sc);
    }
    // Control node: double circle at the trigger/main junction.
    sidebarNodePath.addEllipse(s(108.0f) - 5.5f * sc, s(340.0f) - 5.5f * sc,
                               11.0f * sc, 11.0f * sc);
    sd::ui::addViaToPath(sidebarFillWhitePath, s(108.0f), s(340.0f), 5.0f * sc);

    // --- Zone B lower circuit: double parallel trace dropping from the
    // main line, 45-degree bend, horizontal run ending in a ring via.
    // Main (kLineMain): (36,340) -> (36,452) -> (68,484) -> (132,484).
    // Aux (kLineSub) offset 3.5 px inside, tan(22.5 deg) corner shifts.
    // The bend vertices shift by the snap deltas of the vertical and
    // horizontal runs so the 45-degree segment keeps dx == dy.
    {
        const float xMain = sd::ui::snapForWidth(s(36.0f), wMain);
        const float dXMain = xMain - s(36.0f);
        const float yRun  = sd::ui::snapForWidth(s(484.0f), wMain);
        const float dYMain = yRun - s(484.0f);
        sidebarStrokeWhitePath.startNewSubPath(xMain, yMain340);
        sidebarStrokeWhitePath.lineTo(xMain, s(452.0f) + dYMain);
        sidebarStrokeWhitePath.lineTo(s(68.0f) + dXMain, yRun);
        sidebarStrokeWhitePath.lineTo(s(132.0f), yRun);
        const float xAux = sd::ui::snapForWidth(s(36.0f + off), wSub);
        const float dXAux = xAux - s(36.0f + off);
        const float yAux = sd::ui::snapForWidth(s(484.0f - off), wSub);
        const float dYAux = yAux - s(484.0f - off);
        sidebarStrokeWhiteThinPath.startNewSubPath(xAux, s(340.0f + off));
        sidebarStrokeWhiteThinPath.lineTo(xAux, s(452.0f - shift) + dYAux);
        sidebarStrokeWhiteThinPath.lineTo(s(68.0f + shift) + dXAux, yAux);
        sidebarStrokeWhiteThinPath.lineTo(s(132.0f), yAux);
    }
    sidebarNodePath.addEllipse(s(132.0f) - 3.0f * sc, s(484.0f) - 3.0f * sc,
                               6.0f * sc, 6.0f * sc);

    // Corner gussets in the bottom sidebar corners (double triangle).
    sd::ui::addCornerGusset(sidebarStrokeWhiteThinPath,
                            sd::ui::snapForWidth(s(8.0f), wSub),
                            sd::ui::snapForWidth(s(552.0f), wSub),
                            1.0f, -1.0f, 16.0f * sc, true, 2.1f * sc);
    sd::ui::addCornerGusset(sidebarStrokeWhiteThinPath,
                            sd::ui::snapForWidth(s(156.0f), wSub),
                            sd::ui::snapForWidth(s(552.0f), wSub),
                            -1.0f, -1.0f, 16.0f * sc, true, 2.1f * sc);
}

// Zone C: divider vias plus a short vertical guide trace confined to the
// outer right gutter (between the 3. OUTPUT header band's right edge and
// the window edge). The old 45-degree guide crossed the OUTPUT header and
// the MON button; it is removed. Rebuilt in resized().
void SDDuckAudioProcessorEditor::rebuildMainDecorPath()
{
    mainDecorStrokePath.clear();
    mainDecorFillPath.clear();

    const Layout L = computeLayout(getWidth(), getHeight());
    const float scaleY = L.scaleY;
    const float scale  = L.scale;
    const float visH = L.visH;
    const float ctrlX = L.ctrlX;
    const float colW = L.colW;

    // Divider vias (top just below the visualizer, bottom near the edge).
    for (int i = 1; i <= 2; ++i)
    {
        const float dx = ctrlX + colW * static_cast<float>(i);
        sd::ui::addViaToPath(mainDecorFillPath, dx, visH + 3.0f * scaleY, 3.0f * scale);
        sd::ui::addViaToPath(mainDecorFillPath, dx, static_cast<float>(getHeight()) - 5.0f * scaleY, 3.0f * scale);
    }

    // Gutter guide: vertical kLineSub trace at the right edge, spanning the
    // mode-row bottom to below the section header band, vias at both ends.
    // At base size the band ends at x = 712 and MON ends at y = 202, so
    // x = 716.5 (pixel-snapped), y = 205..232 touches neither.
    const float gx = sd::ui::snapForWidth(static_cast<float>(getWidth()) - 3.5f * scale,
                                          sd::ui::strokeWidth(sd::ui::kLineSub, scale));
    const float gy0 = L.modeY + L.modeH + 3.0f * scaleY;
    const float gy1 = L.bandY + L.bandH + 6.0f * scaleY;
    mainDecorStrokePath.startNewSubPath(gx, gy0);
    mainDecorStrokePath.lineTo(gx, gy1);
    sd::ui::addViaToPath(mainDecorFillPath, gx, gy0, 3.0f * scale);
    sd::ui::addViaToPath(mainDecorFillPath, gx, gy1, 3.0f * scale);
}

void SDDuckAudioProcessorEditor::paint(juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    const Layout L = computeLayout(getWidth(), getHeight());
    const float scaleX = L.scaleX;
    const float scaleY = L.scaleY;
    const float scale  = L.scale;

    const float sidebarW = L.sidebarW;
    const float visH     = L.visH;

    // 1. Main background (solid opaque baseBg)
    g.fillAll(pal.baseBg);

    // 2. Left Sidebar (solid opaque sidebarBg)
    const juce::Rectangle<float> sidebarRect(0.0f, 0.0f, sidebarW, static_cast<float>(getHeight()));
    g.setColour(pal.sidebarBg);
    g.fillRect(sidebarRect);

    // Cached SD-Duck decor inside the sidebar (Zone A / B), drawn right
    // after the background fill. Line widths come from the shared
    // hierarchy (kLineSub / kLineMid / kLineMain) and are stroked
    // mitered/butt so 45-degree corners stay sharp.
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(sidebarRect.toNearestInt());

        const auto stroke = [&g](const juce::Path& path, float width)
        {
            g.strokePath(path, sd::ui::decorStroke(width));
        };

        g.setColour(pal.headerBandBg);
        g.fillPath(sidebarFillDarkPath);
        g.setColour(pal.subDecor);
        g.fillPath(sidebarFillSubPath);
        g.setColour(pal.textInverted);
        g.fillPath(sidebarFillWhitePath);
        g.setColour(pal.subDecor);
        stroke(sidebarStrokeSubPath, sd::ui::strokeWidth(sd::ui::kLineSub, scale));
        g.setColour(pal.textInverted);
        stroke(sidebarHexThickPath, sd::ui::strokeWidth(sd::ui::kLineMain, scale));
        stroke(sidebarStrokeWhitePath, sd::ui::strokeWidth(sd::ui::kLineMain, scale));
        stroke(sidebarStrokeWhiteThinPath, sd::ui::strokeWidth(sd::ui::kLineSub, scale));
        stroke(sidebarNodePath, sd::ui::strokeWidth(sd::ui::kLineMid, scale));

        // Stepped fade vias at the right end of Zone B (x = 152, top via
        // centre y = 284, alpha 1.00 / 0.72 / 0.45 / 0.22).
        sd::ui::drawFadeVias(g, 152.0f * scale, 284.0f * scale, 10.0f, scale,
                             pal.textInverted);
    }

    // Sidebar boundary, SD-EQ style: textMain kLineMain line with
    // mainAccent vias at the top and bottom ends.
    g.setColour(pal.textMain);
    const float boundaryW = sd::ui::kLineMain * scaleX;
    g.fillRect(sidebarW - boundaryW, 0.0f, boundaryW, static_cast<float>(getHeight()));
    g.setColour(pal.mainAccent);
    const float viaDia = 3.6f * scale;
    const float viaCx = sidebarW - boundaryW * 0.5f;
    g.fillEllipse(viaCx - viaDia * 0.5f, 4.0f * scaleY - viaDia * 0.5f, viaDia, viaDia);
    g.fillEllipse(viaCx - viaDia * 0.5f, static_cast<float>(getHeight()) - 4.0f * scaleY - viaDia * 0.5f, viaDia, viaDia);

    // Sidebar text: Title & sub-label. Labels use displayFont, values use
    // displayFont 18 pt, the spec tag uses monoFont 10.5 pt (SD-EQ hierarchy).
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.displayFont(21.0f * scaleY));
    g.drawFittedText("SD-Duck", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(11.0f * scaleY),
                                                      juce::roundToInt(sidebarW - 30.0f * scaleX), juce::roundToInt(30.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
    g.drawFittedText("SIDECHAIN DUCKER", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(41.0f * scaleY),
                                                               juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(14.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Micro spec tag below the title (headerBandBg background, mono text).
    g.setColour(pal.headerBandBg);
    g.fillRect(12.0f * scaleX, 57.0f * scaleY, sidebarW - 26.0f * scaleX, 14.0f * scaleY);
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.monoFont(10.5f * scaleY));
    g.drawFittedText("DUCK // SIDECHAIN",
                     juce::Rectangle<int>(juce::roundToInt(15.0f * scaleX), juce::roundToInt(57.0f * scaleY),
                                          juce::roundToInt(sidebarW - 32.0f * scaleX), juce::roundToInt(14.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Sidebar readouts: MODE & DEPTH
    static const char* kModeNames[3] = { "Sync", "Audio", "MIDI" };
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
    g.drawText("MODE", juce::Rectangle<float>(12.0f * scaleX, 82.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.displayFont(18.0f * scaleY));
    g.drawFittedText(juce::String(kModeNames[juce::jlimit(0, 2, lastModeIdx)]),
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(97.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
    g.drawText("DEPTH", juce::Rectangle<float>(12.0f * scaleX, 136.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.displayFont(18.0f * scaleY));
    g.drawFittedText(juce::String(lastDepthVal, 1) + " %",
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(151.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // SC status line (updated by the timer).
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.monoFont(11.5f * scaleY));
    g.drawFittedText(lastScText,
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(186.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(15.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // 3. Area Divider Lines (solid opaque, kLineMid thick). These are
    // filled rectangles, so the thickness is a rectangle dimension
    // scaled like the other dividers, centred on the boundary.
    g.setColour(pal.textMain);
    const float divH = sd::ui::kLineMid * scaleY;
    g.fillRect(sidebarW, visH - divH * 0.5f, static_cast<float>(getWidth()) - sidebarW, divH);

    const float ctrlX = L.ctrlX;
    const float ctrlW = L.ctrlW;
    const float colW  = L.colW;

    const float divY = L.bandY;
    const float divW = sd::ui::kLineMid * scaleX;
    g.fillRect(ctrlX + colW - divW * 0.5f, divY, divW, static_cast<float>(getHeight()) - divY);
    g.fillRect(ctrlX + colW * 2.0f - divW * 0.5f, divY, divW, static_cast<float>(getHeight()) - divY);

    // 4. Y2K Section Headers: 45-degree chamfered bands, same shape as
    // the other SD-Series plug-ins (height kHeaderBandH, uniform scale).
    // Column 2 uses mainAccent, the others use headerBandBg.
    const float bandH = L.bandH;
    const float bandY = L.bandY;
    const char* colTitles[3] = { "1. DUCKING", "2. DETECT", "3. OUTPUT" };
    for (int i = 0; i < 3; ++i)
    {
        const auto bandRect = juce::Rectangle<float>(ctrlX + colW * static_cast<float>(i) + 4.0f * scaleX,
                                                     bandY,
                                                     colW - 8.0f * scaleX,
                                                     bandH);
        g.setColour(i == 1 ? pal.mainAccent : pal.headerBandBg);
        sd::ui::drawChamferedRect(g, bandRect, sd::ui::kChamfer * scale);

        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.displayFont(10.5f * scaleY));
        g.drawFittedText(colTitles[i], bandRect.reduced(6.0f * scaleX, 0.0f).toNearestInt(),
                         juce::Justification::centredLeft, 1, 0.80f);
    }

    // Zone C decor (cached path): gutter guide trace + divider vias.
    g.setColour(pal.borderLine);
    g.strokePath(mainDecorStrokePath, sd::ui::strokeType(sd::ui::kLineSub, scale));
    g.fillPath(mainDecorFillPath);
}

void SDDuckAudioProcessorEditor::resized()
{
    if (!uiReady)
        return;

    rebuildSidebarDecorPath();

    const Layout L = computeLayout(getWidth(), getHeight());
    const float scaleX = L.scaleX;
    const float scaleY = L.scaleY;
    lookAndFeel.setUiScale(L.scale);

    const int sidebarW = juce::roundToInt(L.sidebarW);
    const int visH     = juce::roundToInt(L.visH);

    // Top-right Visualizer.
    visualizer.setBounds(sidebarW, 0, getWidth() - sidebarW, visH);

    // Timebase combo + Max GR label over the visualizer's bottom strip.
    comboTimebase.setBounds(sidebarW + juce::roundToInt(8.0f * scaleX),
                            visH - juce::roundToInt(26.0f * scaleY),
                            juce::roundToInt(110.0f * scaleX),
                            juce::roundToInt(20.0f * scaleY));
    lblMaxGr.setFont(lookAndFeel.monoFont(juce::jmax(10.0f, 11.0f * scaleY)));
    lblMaxGr.setBounds(getWidth() - juce::roundToInt(130.0f * scaleX),
                       visH - juce::roundToInt(26.0f * scaleY),
                       juce::roundToInt(122.0f * scaleX),
                       juce::roundToInt(20.0f * scaleY));

    // A/B button over the visualizer's top-right corner, shifted left so it
    // clears the Zone D corner decor (chamfer line at visualizer-local
    // x w-12..w-2 and via at w-16, y=16): the right edge sits 24*scaleX px
    // from the window's right edge, 6.5 px clear of the via at scale 1.
    // No theme buttons: the sidebar bottom is decor / empty space.
    const int abW = juce::roundToInt(32.0f * scaleX);
    const int abH = juce::roundToInt(16.0f * scaleY);
    abBtn.setBounds(getWidth() - juce::roundToInt(24.0f * scaleX) - abW,
                    juce::roundToInt(6.0f * scaleY), abW, abH);

    // Mode row: tabs + mode combo + MON (below the visualizer). The SC
    // status text lives in the sidebar only, so the mode combo takes the
    // width the old status label used. Left/right edges use the same
    // 4 px inset as the section header bands below.
    const int modeY = juce::roundToInt(L.modeY);
    const int modeH = juce::roundToInt(L.modeH);
    const int ctrlX = sidebarW;
    const int ctrlW = getWidth() - sidebarW;
    const int inset = juce::roundToInt(4.0f * scaleX);
    const int tabW = juce::roundToInt(52.0f * scaleX);
    const int monW = juce::roundToInt(45.0f * scaleX);
    const int gap = juce::roundToInt(4.0f * scaleX);
    const int tabsX = ctrlX + inset;
    btnModeSync.setBounds(tabsX, modeY, tabW, modeH);
    btnModeAudio.setBounds(tabsX + tabW, modeY, tabW, modeH);
    btnModeMidi.setBounds(tabsX + tabW * 2, modeY, tabW, modeH);
    const int modeComboX = tabsX + tabW * 3 + gap;
    const int monX = getWidth() - inset - monW;
    const int comboW = juce::jmax(0, monX - gap - modeComboX);
    comboSyncRate.setBounds(modeComboX, modeY, comboW, modeH);
    comboScDetect.setBounds(modeComboX, modeY, comboW, modeH);
    comboMidiNote.setBounds(modeComboX, modeY, comboW, modeH);
    btnScListen.setBounds(monX, modeY, monW, modeH);

    // Three sections below the mode row.
    const int bandY = juce::roundToInt(L.bandY);
    const int knobTop = juce::roundToInt(L.knobTop);
    const int knobH = getHeight() - knobTop - juce::roundToInt(8.0f * scaleY);
    const int colW = ctrlW / 3;

    auto placeKnob = [this, scaleX, scaleY](LabeledKnob& k, juce::Rectangle<int> cell)
    {
        const int lblH = juce::roundToInt(14.0f * scaleY);
        k.label.setFont(lookAndFeel.monoFont(juce::jmax(10.0f, 11.5f * scaleY)));
        k.label.setBounds(cell.removeFromTop(lblH));
        // Value text box follows the window scale (74x16 at scale 1).
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false,
                                 juce::roundToInt(74.0f * scaleX),
                                 juce::roundToInt(16.0f * scaleY));
        k.slider.setBounds(cell.reduced(0, juce::roundToInt(1.0f * scaleY)));
    };

    auto placeButton = [scaleX, scaleY](juce::TextButton& btn, juce::Rectangle<int> cell)
    {
        const int btnH = juce::roundToInt(26.0f * scaleY);
        const int padX = juce::roundToInt(4.0f * scaleX);
        const int yOff = juce::jmax(0, (cell.getHeight() - btnH) / 2);
        btn.setBounds(cell.getX() + padX, cell.getY() + yOff,
                      cell.getWidth() - padX * 2, btnH);
    };

    // Vertical gap between the knob rows: without it the upper row's value
    // text sat 1 px above the lower row's labels (HOLD / RELEASE /
    // SC HPF / SC LPF). Knob diameter is width-limited, so the gap does
    // not shrink the knobs.
    const int rowGap = juce::roundToInt(12.0f * scaleY);
    const int rowH = (knobH - rowGap) / 2;
    const int halfW = colW / 2;

    // Column 1: 1. DUCKING (2x2 knobs)
    {
        auto col = juce::Rectangle<int>(ctrlX, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobDepth,  row1.removeFromLeft(halfW));
        placeKnob(knobAttack, row1);
        col.removeFromTop(rowGap);
        auto row2 = col;
        placeKnob(knobHold,    row2.removeFromLeft(halfW));
        placeKnob(knobRelease, row2);
    }

    // Column 2: 2. DETECT (2x2 knobs)
    {
        auto col = juce::Rectangle<int>(ctrlX + colW, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobCurve,       row1.removeFromLeft(halfW));
        placeKnob(knobThreshOrVel, row1);
        col.removeFromTop(rowGap);
        auto row2 = col;
        placeKnob(knobScHpf, row2.removeFromLeft(halfW));
        placeKnob(knobScLpf, row2);
    }

    // Column 3: 3. OUTPUT (Mix / Split Freq + Split toggle / Target button)
    {
        auto col = juce::Rectangle<int>(ctrlX + colW * 2, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobMix,       row1.removeFromLeft(halfW));
        placeKnob(knobSplitFreq, row1);
        col.removeFromTop(rowGap);
        auto row2 = col;
        placeButton(btnSplitToggle,   row2.removeFromLeft(halfW));
        placeButton(btnTargetChannel, row2);
    }

    rebuildMainDecorPath();
}
