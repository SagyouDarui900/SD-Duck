#include "PluginEditor.h"
#include <cmath>
#include <iomanip>
#include <sstream>

// SD-Verb-style editor: 720x560, fixed aspect ratio, 164 px left
// sidebar with honeycomb decor, rotary knobs (RetroSlider) in three
// sections, the Duck visualizer on top. The DSP, parameters and
// mode-dependent behaviour are unchanged from the bar-slider editor.

// ボタン / コンボボックスの描画は sdduck::RetroLookAndFeel（SD-Verb と共通）が行う。

namespace
{
constexpr int kBaseWidth  = 720;
constexpr int kBaseHeight = 560;
constexpr int kVisHeight  = 172;

void addHexagonToPath(juce::Path& path, float cx, float cy, float radius)
{
    constexpr float kDeg60 = 1.0471975511965977f; // pi / 3 (flat-top hexagon)
    for (int i = 0; i < 6; ++i)
    {
        const float angle = static_cast<float>(i) * kDeg60;
        const float px = cx + radius * std::cos(angle);
        const float py = cy + radius * std::sin(angle);
        if (i == 0)
            path.startNewSubPath(px, py);
        else
            path.lineTo(px, py);
    }
    path.closeSubPath();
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
    const int pw = std::max(1, static_cast<int>(std::round(static_cast<float>(w) * scale)));
    const int ph = std::max(1, static_cast<int>(std::round(static_cast<float>(h) * scale)));

    backgroundCache = juce::Image(juce::Image::RGB, pw, ph, true);
    juce::Graphics g(backgroundCache);
    g.addTransform(juce::AffineTransform::scale(scale));

    g.setColour(theme.bgCanvas());
    g.fillRect(0, 0, w, h);

    const float dbLevels[] = { 0.0f, -6.0f, -12.0f, -24.0f };
    if (lookAndFeel != nullptr)
        g.setFont(lookAndFeel->getNumericFontOptions(11.5f));
    else
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));

    for (float db : dbLevels)
    {
        const float norm = -db / 24.0f;
        const int y = static_cast<int>(std::round(norm * (h - 1)));

        g.setColour(theme.gridLine());
        g.drawHorizontalLine(y, 0.0f, static_cast<float>(w));

        g.setColour(theme.gridLabel());
        juce::String text = juce::String(static_cast<int>(db)) + "dB";
        // -24dB は左下の comboTimebase (幅110px, x=8) と重ならないよう x=122 に配置
        const int textX = (db <= -23.0f) ? 122 : 6;
        g.drawText(text, textX, std::max(0, y - 14), 42, 14, juce::Justification::bottomLeft);
    }

    g.setColour(theme.gridLine());
    int numVerticalLines = 4;
    if (timebaseIdx == 1) numVerticalLines = 8;
    else if (timebaseIdx == 3 || timebaseIdx == 4) numVerticalLines = 5;

    for (int i = 1; i < numVerticalLines; ++i)
    {
        const int x = (w * i) / numVerticalLines;
        g.drawVerticalLine(x, 0.0f, static_cast<float>(h));
    }
}

void VisualizerComponent::resized()
{
    rebuildBackgroundCache();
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

    // 約1.0秒相当 (345パケット以上) でフリーズ休止
    if (silenceFrames > 345)
    {
        isFrozen = true;
        return;
    }

    isFrozen = false;
    if (hasNewData)
        repaint();
}

void VisualizerComponent::paint(juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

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

            juce::Path diffSegment;
            diffSegment.startNewSubPath(p0.x, y0Post);
            diffSegment.lineTo(p0.x, p0.yPre);
            diffSegment.lineTo(p1.x, p1.yPre);
            diffSegment.lineTo(p1.x, y1Post);
            diffSegment.closeSubPath();

            g.setColour(getGrColor(segGrDb));
            g.fillPath(diffSegment);
        }
    }

    // 3. 残存波形（Post波形）の輪郭線（textMain、1.5px）
    if (pointsToShow > 1)
    {
        g.setColour(theme.wavePost());
        g.strokePath(postPath, juce::PathStrokeType(1.5f));
    }

    // 4. 上端のGR折れ線（時間軸動的カラー、線幅1.5px）
    for (int i = 0; i < pointsToShow - 1; ++i)
    {
        const auto& p0 = coordsCache[i];
        const auto& p1 = coordsCache[i + 1];
        const float segGrDb = std::min(p0.grDb, p1.grDb);

        g.setColour(getGrColor(segGrDb));
        g.drawLine(p0.x, p0.yGr, p1.x, p1.yGr, 1.5f);
    }

    g.setColour(theme.borderDark());
    g.drawRect(getLocalBounds(), 1.5f);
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

    currentTheme.setThemeId(static_cast<sdduck::ThemeId>(juce::jlimit(0, 3, audioProcessor.getSavedThemeId())));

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

    lblMaxGr.setFont(lookAndFeel.getNumericFontOptions(11.0f));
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

    lblScStatus.setFont(lookAndFeel.getNumericFontOptions(11.0f));
    lblScStatus.setText("SC: READY", juce::dontSendNotification);
    addAndMakeVisible(lblScStatus);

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

    // テーマ切り替えボタン (表示は現在のテーマ: LIGHT/DARK、ORG/CYN)
    btnThemeToggle.onClick = [this]()
    {
        const auto id = static_cast<sdduck::ThemeId>(
            (static_cast<int>(currentTheme.themeId) & 2) | (currentTheme.isLight() ? 1 : 0));
        currentTheme.setThemeId(id);
        applyTheme();
    };
    addAndMakeVisible(btnThemeToggle);
    btnColorTheme.onClick = [this]()
    {
        const auto id = static_cast<sdduck::ThemeId>(
            (currentTheme.isCyan() ? 0 : 2) | (static_cast<int>(currentTheme.themeId) & 1));
        currentTheme.setThemeId(id);
        applyTheme();
    };
    addAndMakeVisible(btnColorTheme);

    auto pctFormatter = [](double v) { return juce::String(v, 1) + " %"; };
    auto msFormatter = [](double v)
    {
        if (v < 100.0)
            return juce::String(v, 1) + " ms";
        return juce::String(static_cast<int>(std::round(v))) + " ms";
    };
    auto dbFormatter = [](double v)
    {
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
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, 2);
    };

    setupKnob(knobDepth,     SDDuckAudioProcessor::paramDepth,     "DEPTH",    pctFormatter, parseStandardUnitValue);
    setupKnob(knobAttack,    SDDuckAudioProcessor::paramAttack,    "ATTACK",   msFormatter,  parseStandardUnitValue);
    setupKnob(knobHold,      SDDuckAudioProcessor::paramHold,      "HOLD",     msFormatter,  parseStandardUnitValue);
    setupKnob(knobRelease,   SDDuckAudioProcessor::paramRelease,   "RELEASE",  msFormatter,  parseStandardUnitValue);
    setupKnob(knobCurve,     SDDuckAudioProcessor::paramCurve,     "CURVE",    curveFormatter, parseStandardUnitValue);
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
    // Aspect-ratio locked resizing (540x420 .. 1440x1120), SD-Verb style.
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
    setLookAndFeel(nullptr);
}

void SDDuckAudioProcessorEditor::setupKnob(LabeledKnob& knob, const juce::String& paramId, const juce::String& name,
                                           std::function<juce::String(double)> textFormatter,
                                           std::function<double(const juce::String&)> textParser)
{
    knob.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    knob.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 78, 17);
    knob.slider.setComponentID(paramId);
    addAndMakeVisible(knob.slider);

    if (auto* param = audioProcessor.getAPVTS().getParameter(paramId))
    {
        const float defNorm = param->getDefaultValue();
        knob.slider.setDoubleClickReturnValue(true, param->convertFrom0to1(defNorm));
    }

    // Create SliderAttachment first, then apply custom text formatters so
    // the attachment doesn't overwrite them (SD-Verb order).
    knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        audioProcessor.getAPVTS(), paramId, knob.slider);

    if (textFormatter)
        knob.slider.textFromValueFunction = std::move(textFormatter);
    if (textParser)
        knob.slider.valueFromTextFunction = std::move(textParser);

    knob.slider.updateText();

    knob.label.setText(name, juce::dontSendNotification);
    knob.label.setJustificationType(juce::Justification::centred);
    knob.label.setFont(lookAndFeel.getNumericFontOptions(11.5f));
    addAndMakeVisible(knob.label);
}

void SDDuckAudioProcessorEditor::applyTheme()
{
    lookAndFeel.setTheme(currentTheme.themeId);
    audioProcessor.setSavedThemeId(static_cast<int>(currentTheme.themeId));
    btnThemeToggle.setButtonText(currentTheme.isLight() ? "LIGHT" : "DARK");
    btnColorTheme.setButtonText(currentTheme.isCyan() ? "CYN" : "ORG");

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
    lblMaxGr.setColour(juce::Label::backgroundColourId, currentTheme.bgCanvas());
    lblMaxGr.setColour(juce::Label::textColourId, currentTheme.textPrimary());
    lblMaxGr.setColour(juce::Label::outlineColourId, currentTheme.borderDark());

    visualizer.setTheme(currentTheme);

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

void SDDuckAudioProcessorEditor::timerCallback()
{
    visualizer.updateFromFifo();

    auto& apvts = audioProcessor.getAPVTS();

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

    const float maxGrDb = visualizer.getCurrentMaxGrDb();
    std::ostringstream ss;
    ss << "Max GR: ";
    if (maxGrDb > -0.05f)
        ss << " 0.0 dB";
    else
        ss << std::fixed << std::setprecision(1) << maxGrDb << " dB";
    lblMaxGr.setText(ss.str(), juce::dontSendNotification);

    const int mode = apvtsMode;
    const bool scListen = *apvts.getRawParameterValue(SDDuckAudioProcessor::paramScListen) > 0.5f;
    btnScListen.setToggleState(scListen, juce::dontSendNotification);

    juce::String scText;
    juce::Colour scColour = currentTheme.textSecondary();
    if (mode == 1) // Audioモード
    {
        const bool scActive = audioProcessor.getIsSidechainActive();
        const float scPeak = audioProcessor.getLastSidechainPeakDb();
        if (scActive)
        {
            std::ostringstream scSs;
            scSs << "SC: ACTIVE (" << std::fixed << std::setprecision(1) << scPeak << "dB)";
            scText = juce::String(scSs.str());
            scColour = currentTheme.accent();
        }
        else
        {
            scText = "SC: NO SIGNAL";
            scColour = currentTheme.statusWarn();
        }
    }
    else
    {
        scText = "SC: READY";
    }
    if (scText != lastScText)
        lastScText = scText;
    lblScStatus.setText(scText, juce::dontSendNotification);
    lblScStatus.setColour(juce::Label::textColourId, scColour);

    const int currentTarget = static_cast<int>(*apvts.getRawParameterValue(SDDuckAudioProcessor::paramChannelMode));
    btnTargetChannel.setButtonText(currentTarget == 0 ? "Target: Stereo" : "Target: Mid Only");

    const bool splitActive = *apvts.getRawParameterValue(SDDuckAudioProcessor::paramSplitEnabled) > 0.5f;
    btnSplitToggle.setToggleState(splitActive, juce::dontSendNotification);
    btnSplitToggle.setButtonText(splitActive ? "Split: ON" : "Split: OFF");
    knobSplitFreq.slider.setEnabled(splitActive);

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

void SDDuckAudioProcessorEditor::rebuildSidebarDecorPath()
{
    sidebarDecorStrokePath.clear();
    sidebarDecorFillPath.clear();
    sidebarDecorSubFillPath.clear();

    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float scale  = juce::jmin(scaleX, scaleY);

    const float sbW = static_cast<float>(getWidth()) * (164.0f / static_cast<float>(kBaseWidth));

    // --- 1. Upper-right accent honeycomb + 45-deg parallel lines (SD-Verb) ---
    {
        const float rTop = 13.5f * scale;
        const float cx1 = sbW - 14.0f * scaleX;
        const float cy1 = 22.0f * scaleY;
        addHexagonToPath(sidebarDecorSubFillPath, cx1, cy1, rTop * 0.72f);
        addHexagonToPath(sidebarDecorStrokePath, cx1, cy1, rTop);
        addHexagonToPath(sidebarDecorStrokePath, cx1 - rTop * 1.55f, cy1 + rTop * 0.88f, rTop * 0.56f);

        for (int k = 0; k < 2; ++k)
        {
            const float off = static_cast<float>(k) * 4.0f * scale;
            sidebarDecorStrokePath.startNewSubPath(cx1 - 36.0f * scaleX, 6.0f * scaleY + off);
            sidebarDecorStrokePath.lineTo(sbW - 22.0f * scaleX - off, 6.0f * scaleY + off);
            sidebarDecorStrokePath.lineTo(sbW - 8.0f * scaleX - off, 20.0f * scaleY + off * 1.6f);
            sidebarDecorStrokePath.lineTo(sbW - 8.0f * scaleX - off, 125.0f * scaleY);
        }
    }

    // --- 2. Main Y2K Honeycomb Cluster (y = 240..360, below the readouts) ---
    struct HexSpec { float x; float y; float r; int style; }; // 0: double-stroke, 1: solid white, 2: solid subDecor + stroke
    const HexSpec cluster[] = {
        {  38.0f, 276.0f, 20.0f, 0 },
        {  72.0f, 295.0f, 20.0f, 1 },
        {  38.0f, 315.0f, 19.0f, 2 },
        { 104.0f, 275.0f, 15.0f, 0 },
        { 105.0f, 313.0f, 16.0f, 0 },
        {  72.0f, 334.0f, 15.0f, 1 },
        {  14.0f, 297.0f, 12.0f, 1 },
        {  16.0f, 340.0f, 11.0f, 0 },
        { 128.0f, 338.0f, 12.0f, 2 },
        { 132.0f, 250.0f, 10.0f, 0 }
    };

    for (const auto& h : cluster)
    {
        const float cx = h.x * scaleX;
        const float cy = h.y * scaleY;
        const float r  = h.r * scale;

        if (h.style == 1)
        {
            addHexagonToPath(sidebarDecorFillPath, cx, cy, r * 0.82f);
        }
        else if (h.style == 2)
        {
            addHexagonToPath(sidebarDecorSubFillPath, cx, cy, r * 0.78f);
            addHexagonToPath(sidebarDecorStrokePath, cx, cy, r);
        }
        else
        {
            addHexagonToPath(sidebarDecorStrokePath, cx, cy, r);
            addHexagonToPath(sidebarDecorStrokePath, cx, cy, r * 0.64f);
        }
    }

    // --- 3. 2 parallel 45-degree bent vector lines around lower cluster ---
    for (int k = 0; k < 2; ++k)
    {
        const float off = static_cast<float>(k) * 4.0f * scale;
        sidebarDecorStrokePath.startNewSubPath(0.0f, 246.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(28.0f * scaleX - off * 0.5f, 246.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(48.0f * scaleX - off * 0.5f, 266.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(118.0f * scaleX, 266.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(138.0f * scaleX + off * 0.5f, 246.0f * scaleY + off);
        sidebarDecorStrokePath.lineTo(sbW - 6.0f * scaleX, 246.0f * scaleY + off);

        sidebarDecorStrokePath.startNewSubPath(0.0f, 355.0f * scaleY - off);
        sidebarDecorStrokePath.lineTo(86.0f * scaleX, 355.0f * scaleY - off);
        sidebarDecorStrokePath.lineTo(106.0f * scaleX + off * 0.5f, 335.0f * scaleY - off);
        sidebarDecorStrokePath.lineTo(sbW - 6.0f * scaleX, 335.0f * scaleY - off);
    }
}

void SDDuckAudioProcessorEditor::paint(juce::Graphics& g)
{
    const auto& pal = lookAndFeel.getCurrentPalette();
    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);
    const float scale  = juce::jmin(scaleX, scaleY);

    const float sidebarW = 164.0f * scaleX;
    const float visH     = static_cast<float>(kVisHeight) * scaleY;

    // 1. Main background (solid opaque baseBg)
    g.fillAll(pal.baseBg);

    // 2. Left Sidebar (solid opaque sidebarBg)
    const juce::Rectangle<float> sidebarRect(0.0f, 0.0f, sidebarW, static_cast<float>(getHeight()));
    g.setColour(pal.sidebarBg);
    g.fillRect(sidebarRect);

    // Cached Y2K honeycomb clusters & parallel lines inside sidebar
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(sidebarRect.toNearestInt());

        g.setColour(pal.subDecor);
        g.fillPath(sidebarDecorSubFillPath);

        g.setColour(pal.textInverted);
        g.fillPath(sidebarDecorFillPath);
        g.strokePath(sidebarDecorStrokePath, juce::PathStrokeType(juce::jmax(1.1f, 1.35f * scale)));

        // 4 vertical circular dot rings at right side of lower cluster
        const float dotCx = sidebarW - 14.0f * scaleX;
        const float dotStartY = 264.0f * scaleY;
        const float dotDia = 6.0f * scale;
        const float dotStep = 10.5f * scaleY;
        for (int i = 0; i < 4; ++i)
        {
            const float cy = dotStartY + static_cast<float>(i) * dotStep;
            if (i == 0)
                g.fillEllipse(dotCx - dotDia * 0.5f, cy - dotDia * 0.5f, dotDia, dotDia);
            else
                g.drawEllipse(dotCx - dotDia * 0.5f, cy - dotDia * 0.5f, dotDia, dotDia, 1.4f * scale);
        }
    }

    // Divider line inside right edge of sidebar + crisp outer edge
    g.setColour(pal.baseBg);
    g.fillRect(sidebarW - 4.0f * scaleX, 0.0f, 2.0f, static_cast<float>(getHeight()));
    g.setColour(pal.textMain);
    g.fillRect(sidebarW - 1.5f, 0.0f, 1.5f, static_cast<float>(getHeight()));

    // Sidebar text: Title & sub-label. 20 pt keeps "SD-Duck" (7 chars)
    // inside the 164 px sidebar (the old editor had no title at all).
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.getHeavyFontOptions(20.0f * scaleY));
    g.drawFittedText("SD-Duck", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(11.0f * scaleY),
                                                      juce::roundToInt(sidebarW - 30.0f * scaleX), juce::roundToInt(30.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.getNumericFontOptions(10.8f * scaleY));
    g.drawFittedText("DUCKING & SIDECHAIN", juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(41.0f * scaleY),
                                                                  juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(14.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Micro spec graphic line below title
    g.setColour(pal.headerBandBg);
    g.fillRect(12.0f * scaleX, 57.0f * scaleY, sidebarW - 26.0f * scaleX, 13.0f * scaleY);
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.getNumericFontOptions(8.0f * scaleY));
    g.drawFittedText("DUCK // TRACK INSERT // VST3",
                     juce::Rectangle<int>(juce::roundToInt(15.0f * scaleX), juce::roundToInt(57.0f * scaleY),
                                          juce::roundToInt(sidebarW - 32.0f * scaleX), juce::roundToInt(13.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // Sidebar readouts: MODE & DEPTH
    static const char* kModeNames[3] = { "Sync", "Audio", "MIDI" };
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.getNumericFontOptions(11.5f * scaleY));
    g.drawText("MODE", juce::Rectangle<float>(12.0f * scaleX, 82.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.getHeavyFontOptions(22.5f * scaleY));
    g.drawFittedText(juce::String(kModeNames[juce::jlimit(0, 2, lastModeIdx)]),
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(97.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    g.setFont(lookAndFeel.getNumericFontOptions(11.5f * scaleY));
    g.drawText("DEPTH", juce::Rectangle<float>(12.0f * scaleX, 136.0f * scaleY, sidebarW - 24.0f * scaleX, 15.0f * scaleY),
               juce::Justification::centredLeft, false);

    g.setFont(lookAndFeel.getHeavyFontOptions(22.5f * scaleY));
    g.drawFittedText(juce::String(lastDepthVal, 1) + " %",
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(151.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(27.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // SC status line (updated by the timer).
    g.setColour(pal.textInverted);
    g.setFont(lookAndFeel.getNumericFontOptions(11.5f * scaleY));
    g.drawFittedText(lastScText,
                     juce::Rectangle<int>(juce::roundToInt(12.0f * scaleX), juce::roundToInt(186.0f * scaleY),
                                          juce::roundToInt(sidebarW - 24.0f * scaleX), juce::roundToInt(15.0f * scaleY)),
                     juce::Justification::centredLeft, 1, 0.80f);

    // 3. Area Divider Lines (solid opaque 1.5px)
    g.setColour(pal.textMain);
    g.fillRect(sidebarW, visH - 1.0f, static_cast<float>(getWidth()) - sidebarW, 1.5f);

    const float ctrlX = sidebarW;
    const float ctrlW = static_cast<float>(getWidth()) - sidebarW;
    const float colW  = ctrlW / 3.0f;

    g.fillRect(ctrlX + colW - 0.75f, visH, 1.5f, static_cast<float>(getHeight()) - visH);
    g.fillRect(ctrlX + colW * 2.0f - 0.75f, visH, 1.5f, static_cast<float>(getHeight()) - visH);

    // 4. Y2K Solid-band Section Headers (height 18px scaled)
    const float bandH = 18.0f * scaleY;
    const float bandY = visH + 6.0f * scaleY + 24.0f * scaleY + 6.0f * scaleY;
    const char* colTitles[3] = { "1. DUCKING", "2. DETECT", "3. OUTPUT" };
    for (int i = 0; i < 3; ++i)
    {
        const auto bandRect = juce::Rectangle<float>(ctrlX + colW * static_cast<float>(i) + 4.0f * scaleX,
                                                     bandY,
                                                     colW - 8.0f * scaleX,
                                                     bandH);
        g.setColour(pal.headerBandBg);
        g.fillRect(bandRect);

        g.setColour(pal.textInverted);
        g.setFont(lookAndFeel.getHeavyFontOptions(10.2f * scaleY));
        g.drawFittedText(colTitles[i], bandRect.reduced(6.0f * scaleX, 0.0f).toNearestInt(),
                         juce::Justification::centredLeft, 1, 0.80f);
    }
}

void SDDuckAudioProcessorEditor::resized()
{
    if (!uiReady)
        return;

    rebuildSidebarDecorPath();

    const float scaleX = static_cast<float>(getWidth()) / static_cast<float>(kBaseWidth);
    const float scaleY = static_cast<float>(getHeight()) / static_cast<float>(kBaseHeight);

    const int sidebarW = juce::roundToInt(164.0f * scaleX);
    const int visH     = juce::roundToInt(static_cast<float>(kVisHeight) * scaleY);

    // Top-right Visualizer.
    visualizer.setBounds(sidebarW, 0, getWidth() - sidebarW, visH);

    // Timebase combo + Max GR label over the visualizer's bottom strip.
    comboTimebase.setBounds(sidebarW + 8, visH - 26, 110, 20);
    lblMaxGr.setBounds(getWidth() - 130, visH - 26, 122, 20);

    // Sidebar Theme buttons at bottom
    const int btnW = juce::roundToInt(64.0f * scaleX);
    const int btnH = juce::roundToInt(24.0f * scaleY);
    const int btnY = getHeight() - btnH - juce::roundToInt(15.0f * scaleY);
    btnThemeToggle.setBounds(juce::roundToInt(12.0f * scaleX), btnY, btnW, btnH);
    btnColorTheme.setBounds(sidebarW - btnW - juce::roundToInt(12.0f * scaleX), btnY, btnW, btnH);

    // Mode row: tabs + mode combo + SC status + MON (below the visualizer)
    const int modeY = visH + juce::roundToInt(6.0f * scaleY);
    const int modeH = juce::roundToInt(24.0f * scaleY);
    const int ctrlX = sidebarW;
    const int ctrlW = getWidth() - sidebarW;
    const int tabW = juce::roundToInt(52.0f * scaleX);
    const int comboW = juce::roundToInt(140.0f * scaleX);
    const int monW = juce::roundToInt(45.0f * scaleX);
    const int gap = juce::roundToInt(4.0f * scaleX);
    btnModeSync.setBounds(ctrlX, modeY, tabW, modeH);
    btnModeAudio.setBounds(ctrlX + tabW, modeY, tabW, modeH);
    btnModeMidi.setBounds(ctrlX + tabW * 2, modeY, tabW, modeH);
    const int modeComboX = ctrlX + tabW * 3 + gap;
    comboSyncRate.setBounds(modeComboX, modeY, comboW, modeH);
    comboScDetect.setBounds(modeComboX, modeY, comboW, modeH);
    comboMidiNote.setBounds(modeComboX, modeY, comboW, modeH);
    btnScListen.setBounds(getWidth() - monW, modeY, monW, modeH);
    const int scStatusX = modeComboX + comboW + gap;
    lblScStatus.setBounds(scStatusX, modeY, getWidth() - monW - gap - scStatusX, modeH);

    // Three sections below the mode row.
    const int bandY = modeY + modeH + juce::roundToInt(6.0f * scaleY);
    const int knobTop = bandY + juce::roundToInt(18.0f * scaleY) + juce::roundToInt(4.0f * scaleY);
    const int knobH = getHeight() - knobTop - juce::roundToInt(8.0f * scaleY);
    const int colW = ctrlW / 3;

    auto placeKnob = [this, scaleY](LabeledKnob& k, juce::Rectangle<int> cell)
    {
        const int lblH = juce::roundToInt(14.0f * scaleY);
        k.label.setFont(lookAndFeel.getNumericFontOptions(juce::jmax(10.0f, 11.5f * scaleY)));
        k.label.setBounds(cell.removeFromTop(lblH));
        k.slider.setBounds(cell.reduced(0, juce::roundToInt(1.0f * scaleY)));
    };

    auto placeButton = [](juce::TextButton& btn, juce::Rectangle<int> cell)
    {
        btn.setBounds(cell.reduced(4, juce::roundToInt(cell.getHeight() * 0.28f)));
    };

    const int rowH = knobH / 2;
    const int halfW = colW / 2;

    // Column 1: 1. DUCKING (2x2 knobs)
    {
        auto col = juce::Rectangle<int>(ctrlX, knobTop, colW, knobH).reduced(juce::roundToInt(4.0f * scaleX), 0);
        auto row1 = col.removeFromTop(rowH);
        placeKnob(knobDepth,  row1.removeFromLeft(halfW));
        placeKnob(knobAttack, row1);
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
        auto row2 = col;
        placeButton(btnSplitToggle,   row2.removeFromLeft(halfW));
        placeButton(btnTargetChannel, row2);
    }
}
