#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>
#include <utility>
#include <vector>

const juce::String SDDuckAudioProcessor::paramMode         = "mode";
const juce::String SDDuckAudioProcessor::paramSyncRate     = "sync_rate";
const juce::String SDDuckAudioProcessor::paramScDetect     = "sc_detect";
const juce::String SDDuckAudioProcessor::paramThreshold    = "threshold";
const juce::String SDDuckAudioProcessor::paramDepth        = "depth";
const juce::String SDDuckAudioProcessor::paramAttack       = "attack";
const juce::String SDDuckAudioProcessor::paramHold         = "hold";
const juce::String SDDuckAudioProcessor::paramRelease      = "release";
const juce::String SDDuckAudioProcessor::paramCurve        = "curve";
const juce::String SDDuckAudioProcessor::paramSplitEnabled = "split_enabled";
const juce::String SDDuckAudioProcessor::paramSplitFreq    = "split_freq";
const juce::String SDDuckAudioProcessor::paramChannelMode  = "channel_mode";
const juce::String SDDuckAudioProcessor::paramMidiNote     = "midi_note";
const juce::String SDDuckAudioProcessor::paramMidiVelSens  = "midi_vel_sens";
const juce::String SDDuckAudioProcessor::paramScHpf        = "sc_hpf";
const juce::String SDDuckAudioProcessor::paramScLpf        = "sc_lpf";
const juce::String SDDuckAudioProcessor::paramScListen     = "sc_listen";
const juce::String SDDuckAudioProcessor::paramMix          = "mix";
const juce::String SDDuckAudioProcessor::paramLookahead    = "lookahead";
const juce::String SDDuckAudioProcessor::paramSyncPhase    = "sync_phase";

int SDDuckAudioProcessor::lookaheadSamplesFor(double sampleRate, int lookaheadIndex) noexcept
{
    if (sampleRate <= 0.0)
        return 0;
    if (lookaheadIndex == 1)
        return static_cast<int>(std::llround(sampleRate * 2.0 / 1000.0));
    if (lookaheadIndex == 2)
        return static_cast<int>(std::llround(sampleRate * 5.0 / 1000.0));
    return 0;
}

SDDuckAudioProcessor::SDDuckAudioProcessor()
    : AudioProcessor(BusesProperties()
        .withInput  ("Input",      juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output",     juce::AudioChannelSet::stereo(), true)
        .withInput  ("Side Chain", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Parameters", createParameterLayout())
{
    pMode         = apvts.getRawParameterValue(paramMode);
    pSyncRate     = apvts.getRawParameterValue(paramSyncRate);
    pScDetect     = apvts.getRawParameterValue(paramScDetect);
    pThreshold    = apvts.getRawParameterValue(paramThreshold);
    pDepth        = apvts.getRawParameterValue(paramDepth);
    pAttack       = apvts.getRawParameterValue(paramAttack);
    pHold         = apvts.getRawParameterValue(paramHold);
    pRelease      = apvts.getRawParameterValue(paramRelease);
    pCurve        = apvts.getRawParameterValue(paramCurve);
    pSplitEnabled = apvts.getRawParameterValue(paramSplitEnabled);
    pSplitFreq    = apvts.getRawParameterValue(paramSplitFreq);
    pChannelMode  = apvts.getRawParameterValue(paramChannelMode);
    pMidiNote     = apvts.getRawParameterValue(paramMidiNote);
    pMidiVelSens  = apvts.getRawParameterValue(paramMidiVelSens);
    pScHpf        = apvts.getRawParameterValue(paramScHpf);
    pScLpf        = apvts.getRawParameterValue(paramScLpf);
    pScListen     = apvts.getRawParameterValue(paramScListen);
    pMix          = apvts.getRawParameterValue(paramMix);
    pLookahead    = apvts.getRawParameterValue(paramLookahead);
    pSyncPhase    = apvts.getRawParameterValue(paramSyncPhase);

    // プリセット追跡: 全パラメータの変更を監視する (SD-Voice 方式)。
    for (auto* p : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p))
            apvts.addParameterListener(ranged->getParameterID(), this);
}

SDDuckAudioProcessor::~SDDuckAudioProcessor()
{
    for (auto* p : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p))
            apvts.removeParameterListener(ranged->getParameterID(), this);
}

void SDDuckAudioProcessor::parameterChanged(const juce::String& parameterID, float)
{
    // Lookahead と SC Listen はプリセット外のため、編集しても
    // 現在のプリセットを Custom 化しない。
    if (parameterID == paramLookahead || parameterID == paramScListen)
        return;

    // 手動編集 (ノブ、オートメーション、ホスト) は状態を Custom
    // にする。プリセット適用 / 状態復元中は抑制される。
    if (suppressPresetWatch.load() == 0)
        savedPresetIndex.store(-1);
}

juce::AudioProcessorValueTreeState::ParameterLayout SDDuckAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    // Mode: Sync / Audio / MIDI
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramMode, 1), "Mode",
        juce::StringArray { "Sync", "Audio", "MIDI" }, 0));

    // Sync Rate: 1/1, 1/2, 1/4, 1/8, 1/16, 1/4T, 1/8D
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramSyncRate, 1), "Rate",
        juce::StringArray { "1/1", "1/2", "1/4", "1/8", "1/16", "1/4T", "1/8D" }, 2)); // デフォルト 1/4

    // SC Detect: Follow / One-Shot
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramScDetect, 1), "Detect Type",
        juce::StringArray { "Follow", "One-Shot" }, 1)); // デフォルト One-Shot

    // Threshold: -60.0 〜 0.0 dB
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramThreshold, 1), "Threshold",
        juce::NormalisableRange<float>(-60.0f, 0.0f, 0.1f), -18.0f));

    // Depth: 0.0 〜 100.0 %
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramDepth, 1), "Depth",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 80.0f));

    // Attack: 0.0 〜 100.0 ms (対数スキュー: 中央値 10.0 ms)
    juce::NormalisableRange<float> attackRange(0.0f, 100.0f, 0.1f);
    attackRange.setSkewForCentre(10.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramAttack, 1), "Attack", attackRange, 2.0f));

    // Hold: 0.0 〜 500.0 ms (対数スキュー: 中央値 50.0 ms)
    juce::NormalisableRange<float> holdRange(0.0f, 500.0f, 0.1f);
    holdRange.setSkewForCentre(50.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramHold, 1), "Hold", holdRange, 20.0f));

    // Release: 10.0 〜 1000.0 ms (対数スキュー: 中央値 150.0 ms)
    juce::NormalisableRange<float> releaseRange(10.0f, 1000.0f, 0.1f);
    releaseRange.setSkewForCentre(150.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramRelease, 1), "Release", releaseRange, 150.0f));

    // Curve: -1.0 〜 +1.0
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramCurve, 1), "Curve",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));

    // Split Enabled: Off / On
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramSplitEnabled, 1), "Split Active", false));

    // Split Freq: 30.0 〜 500.0 Hz
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramSplitFreq, 1), "Split Freq",
        juce::NormalisableRange<float>(30.0f, 500.0f, 0.1f), 120.0f));

    // Target Channel: Stereo / Mid Only
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramChannelMode, 1), "Target",
        juce::StringArray { "Stereo", "Mid Only" }, 0));

    // MIDI Note: 0 〜 128 (0 = Any Note, 1〜128 = Note 0〜127)
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID(paramMidiNote, 1), "MIDI Note", 0, 128, 0));

    // MIDI Vel Sens: 0.0 〜 100.0 %
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramMidiVelSens, 1), "Vel Sens",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 0.0f));

    // SC HPF: 20.0 〜 2000.0 Hz
    juce::NormalisableRange<float> hpfRange(20.0f, 2000.0f, 0.1f);
    hpfRange.setSkewForCentre(150.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramScHpf, 1), "SC HPF", hpfRange, 20.0f));

    // SC LPF: 200.0 〜 20000.0 Hz
    juce::NormalisableRange<float> lpfRange(200.0f, 20000.0f, 1.0f);
    lpfRange.setSkewForCentre(2000.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramScLpf, 1), "SC LPF", lpfRange, 20000.0f));

    // SC Listen: Off / On
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID(paramScListen, 1), "SC Listen", false));

    // Mix: 0.0 〜 100.0 %
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramMix, 1), "Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f), 100.0f));

    // Lookahead: Off / 2 ms / 5 ms (Audio モードのみ有効、PDC 連動)。
    // レイテンシが変わるためオートメーション対象外にする (SD-Voice
    // の Deesser Lookahead と同じ扱い)。既定は Off。
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID(paramLookahead, 1), "Lookahead",
        juce::StringArray { "Off", "2 ms", "5 ms" }, 0,
        juce::AudioParameterChoiceAttributes().withAutomatable(false)));

    // Sync Phase: -50.0 〜 +50.0 % (周期に対する割合)。Sync モードで
    // エンベロープの開始位置をずらす。既定は 0 %。
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID(paramSyncPhase, 1), "Sync Phase",
        juce::NormalisableRange<float>(-50.0f, 50.0f, 0.1f), 0.0f));

    return { params.begin(), params.end() };
}

double SDDuckAudioProcessor::getRateMultiplier(int rateIndex)
{
    // Choice: 1/1, 1/2, 1/4, 1/8, 1/16, 1/4T, 1/8D
    switch (rateIndex)
    {
        case 0: return 4.0;              // 1/1
        case 1: return 2.0;              // 1/2
        case 2: return 1.0;              // 1/4
        case 3: return 0.5;              // 1/8
        case 4: return 0.25;             // 1/16
        case 5: return 2.0 / 3.0;        // 1/4T
        case 6: return 0.75;             // 1/8D
        default: return 1.0;
    }
}

bool SDDuckAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    // メイン出力はStereo必須
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    // メイン入力はStereo必須
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    // サイドチェイン入力は無効またはStereo
    const auto sc = layouts.getChannelSet(true, 1);
    if (sc != juce::AudioChannelSet::disabled() && sc != juce::AudioChannelSet::stereo())
        return false;

    return true;
}

// ---------------------------------------------------------------------------
// ファクトリープリセット 12 種。載っていないパラメータは既定値に
// 戻す。Lookahead と SC Listen はプリセットで上書きしない。
// ---------------------------------------------------------------------------
namespace
{
struct DuckPreset
{
    const char* name;
    int mode; // 0 Sync, 1 Audio, 2 MIDI
    int syncRate; // 0:1/1 1:1/2 2:1/4 3:1/8 4:1/16 5:1/4T 6:1/8D
    int scDetect; // 0 Follow, 1 One-Shot
    float thresholdDb;
    float depthPct;
    float attackMs;
    float holdMs;
    float releaseMs;
    float curve;
    bool splitEnabled;
    float splitFreqHz;
    int channelMode; // 0 Stereo, 1 Mid Only
    int midiNote; // 0 Any, 1-128 Note 0-127
    float midiVelSensPct;
    float scHpfHz;
    float scLpfHz;
    float mixPct;
};

constexpr DuckPreset kDuckPresets[] = {
    // 0 Default: 現行のパラメータ既定値そのもの。
    { "Default",          0, 2, 1, -18.0f, 80.0f,   2.0f,  20.0f, 150.0f,  0.0f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 1 Four-on-the-Floor: 4 つ打ち定番。深めに、少し長めに引く。
    { "Four-on-the-Floor", 0, 2, 1, -18.0f, 85.0f,   1.0f,  30.0f, 180.0f,  0.2f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 2 Short Kick: 短キック向け。短く切ってすぐ戻す。
    { "Short Kick",        0, 2, 1, -18.0f, 90.0f,   1.0f,   5.0f,  80.0f,  0.0f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 3 Slap Bass: スラップ向け。Audio/Follow でアタックに追従する。
    { "Slap Bass",         1, 2, 0, -24.0f, 60.0f,   5.0f,  10.0f, 120.0f, -0.2f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 4 Vocal Duck: ボーカル逃げ。浅めに、ゆっくり戻す。
    { "Vocal Duck",        1, 2, 0, -24.0f, 40.0f,  10.0f,  50.0f, 300.0f,  0.3f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 5 Bass Pump: ベースを強くポンピングさせる。
    { "Bass Pump",         0, 2, 1, -18.0f, 100.0f,  1.0f,  30.0f, 200.0f,  0.0f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 6 Pad Breathe: パッドをキックに合わせて呼吸させる。
    { "Pad Breathe",       1, 2, 1, -30.0f, 70.0f,   5.0f, 100.0f, 400.0f,  0.0f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 7 Kick & Bass Tight: 低域だけを 1/8 で締める。
    { "Kick & Bass Tight", 0, 3, 1, -18.0f, 85.0f,   1.0f,  10.0f, 100.0f,  0.0f, true,  120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 8 Gentle Glue: 浅く、なだらかにかける。
    { "Gentle Glue",       0, 2, 1, -18.0f, 30.0f,  10.0f,  40.0f, 250.0f,  0.5f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 9 MIDI Trigger: MIDI ノートオンで駆動する。
    { "MIDI Trigger",      2, 2, 1, -18.0f, 80.0f,   2.0f,  20.0f, 150.0f,  0.0f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 10 YTPMV Fast: 16 分の速いダッキング。
    { "YTPMV Fast",        0, 4, 1, -18.0f, 90.0f,   0.5f,   5.0f,  60.0f,  0.0f, false, 120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
    // 11 Deep House: 低域だけを 1/4 で引く。
    { "Deep House",        0, 2, 1, -18.0f, 75.0f,   3.0f,  25.0f, 180.0f,  0.0f, true,  120.0f, 0, 0,   0.0f,   20.0f, 20000.0f, 100.0f },
};

// 全パラメータを 1 回のジェスチャブロックで書き換える (SD-Voice
// 方式)。変更のあるパラメータから beginChangeGesture を呼び、
// 全値を書き、endChangeGesture を呼ぶ。ジェスチャをまとめる
// ホスト (REAPER) ではプリセット適用が 1 回の Undo になる。
// ジェスチャをまとめないホストでは複数段になる場合があるため、
// REAPER での実機確認が必要。
void applyParamsInOneGesture(juce::AudioProcessorValueTreeState& apvts,
                             const std::vector<std::pair<juce::String, float>>& targets)
{
    std::vector<std::pair<juce::RangedAudioParameter*, float>> changed;
    changed.reserve(targets.size());
    for (const auto& kv : targets)
    {
        auto* p = apvts.getParameter(kv.first);
        if (p == nullptr)
            continue;
        const float norm = juce::jlimit(0.0f, 1.0f, kv.second);
        if (std::abs(p->getValue() - norm) <= 1e-7f)
            continue;
        changed.emplace_back(p, norm);
    }
    for (const auto& kv : changed)
        kv.first->beginChangeGesture();
    for (const auto& kv : changed)
        kv.first->setValueNotifyingHost(kv.second);
    for (const auto& kv : changed)
        kv.first->endChangeGesture();
}

void setPlain(juce::AudioProcessorValueTreeState& apvts,
              std::vector<std::pair<juce::String, float>>& targets,
              const juce::String& id, float plain)
{
    if (auto* p = apvts.getParameter(id))
    {
        const float norm = p->convertTo0to1(plain);
        for (auto& kv : targets)
        {
            if (kv.first == id)
            {
                kv.second = norm;
                return;
            }
        }
        targets.emplace_back(id, norm);
    }
}

void setChoice(juce::AudioProcessorValueTreeState& apvts,
               std::vector<std::pair<juce::String, float>>& targets,
               const juce::String& id, int index)
{
    setPlain(apvts, targets, id, static_cast<float>(index));
}

void setBool(juce::AudioProcessorValueTreeState& apvts,
             std::vector<std::pair<juce::String, float>>& targets,
             const juce::String& id, bool v)
{
    setPlain(apvts, targets, id, v ? 1.0f : 0.0f);
}
} // namespace

juce::String SDDuckAudioProcessor::getPresetName(int presetIndex)
{
    const int i = juce::jlimit(0, getNumPresets() - 1, presetIndex);
    return juce::String(kDuckPresets[static_cast<size_t>(i)].name);
}

void SDDuckAudioProcessor::applyPreset(juce::AudioProcessorValueTreeState& apvts, int presetIndex)
{
    // まず全パラメータを既定値に戻し、プリセット値を上書きする。
    // Lookahead / SC Listen / Sync Phase はプリセットで上書きしない
    // (Lookahead はレイテンシ、SC Listen はモニター、Sync Phase は
    // 周期に対する微調整のため、現在の値を保つ)。
    std::vector<std::pair<juce::String, float>> targets;
    targets.reserve(18);
    for (auto* p : apvts.processor.getParameters())
    {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(p))
        {
            const juce::String id = ranged->getParameterID();
            if (id == SDDuckAudioProcessor::paramLookahead
                || id == SDDuckAudioProcessor::paramScListen
                || id == SDDuckAudioProcessor::paramSyncPhase)
                continue;
            targets.emplace_back(id, ranged->getDefaultValue());
        }
    }

    const int i = juce::jlimit(0, getNumPresets() - 1, presetIndex);
    const DuckPreset& preset = kDuckPresets[static_cast<size_t>(i)];
    setChoice(apvts, targets, paramMode, preset.mode);
    setChoice(apvts, targets, paramSyncRate, preset.syncRate);
    setChoice(apvts, targets, paramScDetect, preset.scDetect);
    setPlain(apvts, targets, paramThreshold, preset.thresholdDb);
    setPlain(apvts, targets, paramDepth, preset.depthPct);
    setPlain(apvts, targets, paramAttack, preset.attackMs);
    setPlain(apvts, targets, paramHold, preset.holdMs);
    setPlain(apvts, targets, paramRelease, preset.releaseMs);
    setPlain(apvts, targets, paramCurve, preset.curve);
    setBool(apvts, targets, paramSplitEnabled, preset.splitEnabled);
    setPlain(apvts, targets, paramSplitFreq, preset.splitFreqHz);
    setChoice(apvts, targets, paramChannelMode, preset.channelMode);
    setPlain(apvts, targets, paramMidiNote, static_cast<float>(preset.midiNote));
    setPlain(apvts, targets, paramMidiVelSens, preset.midiVelSensPct);
    setPlain(apvts, targets, paramScHpf, preset.scHpfHz);
    setPlain(apvts, targets, paramScLpf, preset.scLpfHz);
    setPlain(apvts, targets, paramMix, preset.mixPct);

    applyParamsInOneGesture(apvts, targets);
}

void SDDuckAudioProcessor::applyPresetByIndex(int presetIndex)
{
    const int i = juce::jlimit(0, getNumPresets() - 1, presetIndex);
    suppressPresetWatch.fetch_add(1);
    applyPreset(apvts, i);
    savedPresetIndex.store(i);
    suppressPresetWatch.fetch_sub(1);
}

int SDDuckAudioProcessor::getNumPrograms()
{
    return getNumPresets();
}

int SDDuckAudioProcessor::getCurrentProgram()
{
    const int idx = savedPresetIndex.load();
    return idx < 0 ? 0 : idx;
}

void SDDuckAudioProcessor::setCurrentProgram(int index)
{
    if (index < 0 || index >= getNumPresets())
        return;
    applyPresetByIndex(index);
}

const juce::String SDDuckAudioProcessor::getProgramName(int index)
{
    return getPresetName(index);
}

void SDDuckAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    preparedBlockSize = std::max(samplesPerBlock, 8192);
    preparedSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;

    duckingEngine.prepare(sampleRate, preparedBlockSize);
    crossoverFilter.prepare(sampleRate, preparedBlockSize);

    filteredScBuffer.setSize(2, preparedBlockSize);

    // 先読み遅延線は 5 ms 分 + 1 サンプルを確保する。Audio モードで
    // 2 ms / 5 ms を選んだときに再確保が起きない。
    mainDelayCapacity = lookaheadSamplesFor(preparedSampleRate, 2) + 1;
    mainDelayBuffer.setSize(2, mainDelayCapacity);
    mainDelayBuffer.clear();
    mainDelayWritePos = 0;
    reportedLatencySamples = 0;
    // prepareToPlay() で遅延を 0 に戻すとき、保留中の古いレイテンシも
    // 消す。消さないと post 済みの AsyncUpdater メッセージが後で古い
    // 値を setLatencySamples() してしまう (SD-Blast と同じ)。
    pendingLatencySamples.store(-1, std::memory_order_release);
    setLatencySamples(0);

    // Mix 平滑化は現在のパラメータ値から始める（開始時のランプを出さない）
    mixSmooth.reset(sampleRate, 0.010);
    mixSmooth.setCurrentAndTargetValue(pMix != nullptr ? pMix->load(std::memory_order_relaxed) * 0.01f : 1.0f);
    mixSmoothPrepared = true;

    visualFifo.reset();
    sampleAccumulator = 0;
    currentPacketPrePeak = 0.0f;
    currentPacketPostPeak = 0.0f;
    currentPacketMinGain = 1.0f;
    currentPacketScPeak = 0.0f;
}

void SDDuckAudioProcessor::releaseResources()
{
    duckingEngine.reset();
    crossoverFilter.reset();
    mixSmoothPrepared = false;
    mainDelayWritePos = 0;
}

void SDDuckAudioProcessor::updateReportedLatency(int newDelaySamples)
{
    if (newDelaySamples == reportedLatencySamples)
        return;
    reportedLatencySamples = newDelaySamples;
    // setLatencySamples() はホスト側コールバックを発火させるため、
    // オーディオスレッドから直接呼ぶと DAW によってはロックや
    // グリッチ / クラッシュの原因になる。ここでは保留値への書き込み
    // と triggerAsyncUpdate() だけを行い、実際の setLatencySamples()
    // は handleAsyncUpdate() (メッセージスレッド) で行う (SD-Blast 方式)。
    pendingLatencySamples.store(newDelaySamples, std::memory_order_release);
    triggerAsyncUpdate();
    // 遅延段数が変わったら遅延線を空にする。古い音声が残ると、
    // モード切替や Lookahead 切替の直後に古い音声が出てしまう。
    // 遅延線はオーディオスレッドの状態のため、ここで直接空にする。
    mainDelayBuffer.clear();
    mainDelayWritePos = 0;
}

void SDDuckAudioProcessor::handleAsyncUpdate()
{
    // メッセージスレッドのみ。保留中のレイテンシを 1 件だけ取り出し、
    // あれば setLatencySamples() を呼ぶ。複数回の triggerAsyncUpdate()
    // は coalesce されるため、常に最新の値だけが適用される。
    const int lat = pendingLatencySamples.exchange(-1, std::memory_order_acq_rel);
    if (lat >= 0)
        setLatencySamples(lat);
}

void SDDuckAudioProcessor::resetAnalysisState() noexcept
{
    // バイパス時とバイパス解除時の解析状態リセット。ゲイン、
    // エンベロープフォロワー、One-Shot タイマー、SC フィルタ状態、
    // クロスオーバー状態、ビジュアライザを初期状態に戻す。
    // 遅延線そのものはリセットしない (バイパス中も遅延を保ち、
    // 解除後の時間整合を維持するため)。
    duckingEngine.reset();
    crossoverFilter.reset();
    visualFifo.reset();
    lastScPeakDb.store(-100.0f, std::memory_order_relaxed);
    lastScActive.store(false, std::memory_order_relaxed);
    sampleAccumulator = 0;
    currentPacketPrePeak = 0.0f;
    currentPacketPostPeak = 0.0f;
    currentPacketMinGain = 1.0f;
    currentPacketScPeak = 0.0f;
    if (mixSmoothPrepared && pMix != nullptr)
        mixSmooth.setCurrentAndTargetValue(pMix->load(std::memory_order_relaxed) * 0.01f);
}

void SDDuckAudioProcessor::delayMainInPlace(juce::AudioBuffer<float>& mainBus, int offset, int numSamples, int delaySamples)
{
    if (delaySamples <= 0 || mainDelayCapacity <= 0 || numSamples <= 0)
        return;
    if (mainDelayBuffer.getNumChannels() < 2 || mainDelayBuffer.getNumSamples() < mainDelayCapacity)
        return;

    const int cap = mainDelayCapacity;
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* out = mainBus.getWritePointer(ch, offset);
        auto* delay = mainDelayBuffer.getWritePointer(ch);
        int writePos = mainDelayWritePos;
        for (int i = 0; i < numSamples; ++i)
        {
            const int readPos = writePos - delaySamples + (writePos < delaySamples ? cap : 0);
            const float delayed = delay[readPos];
            delay[writePos] = out[i];
            out[i] = delayed;
            if (++writePos >= cap)
                writePos = 0;
        }
        // 両チャンネルで同じ writePos を進める。2ch 目は 1ch 目と
        // 同じ位置から始めるため、ここでは mainDelayWritePos を
        // 更新しない。
        if (ch == 1)
            mainDelayWritePos = writePos;
    }
}

void SDDuckAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalNumOutputChannels = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    // 未使用チャンネルのクリア
    for (int i = 2; i < totalNumOutputChannels; ++i)
        buffer.clear(i, 0, numSamples);

    // メインバスとサイドチェインバスは getBusBuffer 経由で参照する
    auto mainBus = getBusBuffer(buffer, false, 0);
    if (numSamples == 0 || mainBus.getNumChannels() < 2)
        return;

    // 非有限値の入力ガード: NaN / inf が入るとエンベロープフォロワーが NaN になり、
    // 比較がすべて偽になるためリセットされるまで回復しない。入力を 0 に置き換える。
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        auto* data = buffer.getWritePointer(ch);
        for (int i = 0; i < numSamples; ++i)
        {
            if (!std::isfinite(data[i]))
                data[i] = 0.0f;
        }
    }

    // パラメータ取得（コンストラクタでキャッシュしたポインタから読む）
    const auto mode = static_cast<DuckingEngine::TriggerMode>(static_cast<int>(pMode->load(std::memory_order_relaxed)));
    const int syncRateIdx = static_cast<int>(pSyncRate->load(std::memory_order_relaxed));
    const auto scDetect = static_cast<DuckingEngine::DetectType>(static_cast<int>(pScDetect->load(std::memory_order_relaxed)));
    const float thresholdDb = pThreshold->load(std::memory_order_relaxed);
    const float depthNormalized = pDepth->load(std::memory_order_relaxed) * 0.01f;
    const float attackMs = pAttack->load(std::memory_order_relaxed);
    const float holdMs = pHold->load(std::memory_order_relaxed);
    const float releaseMs = pRelease->load(std::memory_order_relaxed);
    const float curve = pCurve->load(std::memory_order_relaxed);
    const bool splitEnabled = pSplitEnabled->load(std::memory_order_relaxed) > 0.5f;
    const float splitFreq = pSplitFreq->load(std::memory_order_relaxed);
    const int channelMode = static_cast<int>(pChannelMode->load(std::memory_order_relaxed)); // 0: Stereo, 1: Mid Only
    const int midiNoteParam = static_cast<int>(pMidiNote->load(std::memory_order_relaxed));
    const float midiVelSens = pMidiVelSens->load(std::memory_order_relaxed) * 0.01f;
    const float scHpf = pScHpf->load(std::memory_order_relaxed);
    const float scLpf = pScLpf->load(std::memory_order_relaxed);
    const bool scListen = pScListen->load(std::memory_order_relaxed) > 0.5f;
    const float mixTarget = pMix->load(std::memory_order_relaxed) * 0.01f;
    const int lookaheadIdx = static_cast<int>(pLookahead->load(std::memory_order_relaxed));
    const float syncPhasePct = pSyncPhase->load(std::memory_order_relaxed);

    // 先読み遅延と PDC: Audio モードでのみ lookahead 分だけメインを
    // 遅らせ、同じ段数をホストへ報告する。Sync / MIDI モードでは
    // エンベロープが PPQ / MIDI 時刻に紐づくため遅延は 0。
    // prepareToPlay 前 (遅延線未確保) も 0。
    const int effectiveDelay = (mode == DuckingEngine::TriggerMode::Audio && mainDelayCapacity > 0)
        ? std::min(lookaheadSamplesFor(preparedSampleRate, lookaheadIdx), mainDelayCapacity - 1) : 0;
    updateReportedLatency(effectiveDelay);

    // PlayHead タイムライン情報取得
    double bpm = 120.0;
    double ppqPosition = 0.0;
    bool isPlaying = false;

    if (auto* playHead = getPlayHead())
    {
        if (auto posOpt = playHead->getPosition())
        {
            if (posOpt->getBpm().hasValue())
                bpm = *posOpt->getBpm();
            if (posOpt->getPpqPosition().hasValue())
                ppqPosition = *posOpt->getPpqPosition();
            isPlaying = posOpt->getIsPlaying();
        }
    }

    const double rateMultiplier = getRateMultiplier(syncRateIdx);
    const double sr = preparedSampleRate;
    const float samplePeriod = static_cast<float>(1.0 / sr);
    const float attackSec = std::max(0.0001f, attackMs * 0.001f);
    const float holdSec = std::max(0.0f, holdMs * 0.001f);
    const float releaseSec = std::max(0.001f, releaseMs * 0.001f);
    const float thresholdLinear = std::pow(10.0f, thresholdDb / 20.0f);
    const float hysteresisLinear = std::pow(10.0f, (thresholdDb - 3.0f) / 20.0f);
    // Follow モードのエンベロープフォロワーの時定数は、Attack / Release パラメータ値の
    // 0.33 倍とする（tau = 0.33 * attackSec / releaseSec）。0.33 という係数の
    // 選定理由は記録されていないため、ここでは時定数の定義として記す。
    // フル Depth に到達するしきい値超過量は 6 dB（DuckingEngine.h の kFullDepthOverDb）。
    constexpr float kFollowerTauFactor = 0.33f;
    const float attCoeff = std::exp(-samplePeriod / std::max(0.0001f, attackSec * kFollowerTauFactor));
    const float relCoeff = std::exp(-samplePeriod / std::max(0.001f, releaseSec * kFollowerTauFactor));
    const double ppqAdvancePerSample = (bpm / 60.0) / sr;

    // Mix 平滑化の目標値を更新する。prepareToPlay 前に呼ばれた場合は
    // ここで初期化する（reset は確保を行わない）。
    if (!mixSmoothPrepared)
    {
        mixSmooth.reset(sr, 0.010);
        mixSmooth.setCurrentAndTargetValue(mixTarget);
        mixSmoothPrepared = true;
    }
    else
    {
        mixSmooth.setTargetValue(mixTarget);
    }

    // ブロック単位の設定（チャンクループの外で 1 回だけ行う）
    duckingEngine.updateSidechainFilters(scHpf, scLpf);
    crossoverFilter.setEnabled(splitEnabled);
    if (splitEnabled)
        crossoverFilter.setFrequency(splitFreq);

    // サイドチェインバス（無効なバスではチャンネル数が 0 になる）
    auto scBus = getBusBuffer(buffer, true, 1);
    const int scChannelOffset = getChannelIndexInProcessBlockBuffer(true, 1, 0);
    const bool hasSidechain = scBus.getNumChannels() >= 2
        && scChannelOffset >= 0
        && buffer.getNumChannels() >= scChannelOffset + 2;

    float* mainLeft = mainBus.getWritePointer(0);
    float* mainRight = mainBus.getWritePointer(1);

    // Sync 位相はブロック先頭で 1 回だけ fmod し、サンプルループ内では
    // 加算と減算ラップで進める。位相と PPQ はブロック内の絶対位置で扱う。
    // sync_phase は周期に対する割合で位相をずらす (+50% で半周期遅れる)。
    const double cycleLengthInBeats = std::max(0.0625, rateMultiplier);
    const double phaseShiftBeats = (syncPhasePct * 0.01) * cycleLengthInBeats;
    double phaseInBeats = DuckingEngine::wrapPhaseInBeats(ppqPosition + phaseShiftBeats, cycleLengthInBeats);
    const bool syncActive = isPlaying && bpm > 0.0;
    const double secondsPerBeat = syncActive ? (60.0 / bpm) : 0.0;
    const double cycleDurationSec = cycleLengthInBeats * secondsPerBeat;

    // MIDI イテレータ（samplePosition はブロック内の絶対位置）
    auto midiIt = midiMessages.begin();

    // ビジュアライザ用パケットの送出（128 サンプルごと）
    auto emitPacket = [this, bpm, isPlaying](double samplePpq) {
        VisualPacket packet;
        packet.prePeak = currentPacketPrePeak;
        packet.postPeak = currentPacketPostPeak;
        packet.minGain = currentPacketMinGain;
        packet.scPeak = currentPacketScPeak;

        const float scDb = (currentPacketScPeak > 1e-5f) ? (20.0f * std::log10(currentPacketScPeak)) : -100.0f;
        const bool scActive = (currentPacketScPeak > 0.00003f); // 約 -90dB
        packet.scPeakDb = scDb;
        packet.isSidechainActive = scActive;
        packet.ppqPosition = samplePpq;
        packet.bpm = bpm;
        packet.isPlaying = isPlaying;

        lastScPeakDb.store(scDb, std::memory_order_relaxed);
        lastScActive.store(scActive, std::memory_order_relaxed);

        visualFifo.push(packet);

        sampleAccumulator = 0;
        currentPacketPrePeak = 0.0f;
        currentPacketPostPeak = 0.0f;
        currentPacketMinGain = 1.0f;
        currentPacketScPeak = 0.0f;
    };

    // ゲイン適用（Stereo / Mid-Only）
    auto applyGain = [channelMode](float& left, float& right, float gain) {
        if (channelMode == 1) // Mid Only
        {
            float mid = 0.0f;
            float side = 0.0f;
            CrossoverFilter::encodeMidSide(left, right, mid, side);
            mid *= gain;
            CrossoverFilter::decodeMidSide(mid, side, left, right);
        }
        else // Stereo
        {
            left *= gain;
            right *= gain;
        }
    };

    // チャンク分割処理: 1 回の処理長を preparedBlockSize 以下に制限し、
    // 内部バッファの setSize / resize を一切行わない。
    // prepareToPlay 前に呼ばれた場合でも内部バッファの範囲を超えないよう、
    // チャンク上限は確保済みの大きさでも制限する。
    int chunkLimit = std::min(preparedBlockSize, filteredScBuffer.getNumSamples());
    if (splitEnabled)
        chunkLimit = std::min(chunkLimit, crossoverFilter.getLowBuffer().getNumSamples());
    if (chunkLimit <= 0)
        return;

    for (int offset = 0; offset < numSamples; offset += chunkLimit)
    {
        const int chunk = std::min(chunkLimit, numSamples - offset);
        jassert(chunk <= preparedBlockSize);
        jassert(chunk <= filteredScBuffer.getNumSamples());

        // サイドチェインチャンクの準備とフィルタ適用
        if (hasSidechain)
        {
            filteredScBuffer.copyFrom(0, 0, scBus, 0, offset, chunk);
            filteredScBuffer.copyFrom(1, 0, scBus, 1, offset, chunk);
        }
        else
        {
            filteredScBuffer.clear(0, chunk);
        }
        duckingEngine.filterSidechainBuffer(filteredScBuffer, chunk);

        const float* scLeft = filteredScBuffer.getReadPointer(0);
        const float* scRight = filteredScBuffer.getReadPointer(1);

        // SC Listen モード: サイドチェイン音声をメイン出力へスルー出力しつつ
        // ステータス・ビジュアライザを更新する
        if (scListen)
        {
            mainBus.copyFrom(0, offset, filteredScBuffer, 0, 0, chunk);
            mainBus.copyFrom(1, offset, filteredScBuffer, 1, 0, chunk);

            // Listen 中も Mix の平滑化を目標値へ進めておく
            mixSmooth.skip(chunk);

            for (int i = 0; i < chunk; ++i)
            {
                const int sample = offset + i;
                const float scAmp = std::max(std::abs(scLeft[i]), std::abs(scRight[i]));

                currentPacketPrePeak = std::max(currentPacketPrePeak, scAmp);
                currentPacketPostPeak = std::max(currentPacketPostPeak, scAmp);
                currentPacketMinGain = 1.0f;
                currentPacketScPeak = std::max(currentPacketScPeak, scAmp);

                if (++sampleAccumulator >= 128)
                    emitPacket(ppqPosition + static_cast<double>(sample) * ppqAdvancePerSample);
            }
            continue;
        }

        // Split-Band 分割（平滑化の alpha はチャンク長から計算される）
        // 先読み: Audio モードではここでメインを遅らせる。検出に
        // 使う SC は遅らせないため、ゲインが SC より先に掛かる。
        if (effectiveDelay > 0)
            delayMainInPlace(mainBus, offset, chunk, effectiveDelay);
        if (splitEnabled)
            crossoverFilter.split(mainBus, offset, chunk);

        const float* lowLeft = splitEnabled ? crossoverFilter.getLowBuffer().getReadPointer(0) : nullptr;
        const float* lowRight = splitEnabled ? crossoverFilter.getLowBuffer().getReadPointer(1) : nullptr;
        const float* highLeft = splitEnabled ? crossoverFilter.getHighBuffer().getReadPointer(0) : nullptr;
        const float* highRight = splitEnabled ? crossoverFilter.getHighBuffer().getReadPointer(1) : nullptr;

        // サンプル単位の処理を 1 パスで行う:
        // ゲイン算出 -> ゲイン適用 -> 再結合 -> Mix -> ビジュアライザ集計。
        // Post 振幅は再結合と Mix 後の最終出力から取る。
        for (int i = 0; i < chunk; ++i)
        {
            const int sample = offset + i;

            // 現在サンプル位置でのMIDIノートオン確認（絶対位置で比較する）
            while (midiIt != midiMessages.end() && (*midiIt).samplePosition <= sample)
            {
                const auto msg = (*midiIt).getMessage();
                if (msg.isNoteOn())
                {
                    const int noteNumber = msg.getNoteNumber();
                    // midiNoteParam == 0 (Any) または (midiNoteParam - 1 == noteNumber)
                    if (midiNoteParam == 0 || (midiNoteParam - 1 == noteNumber))
                    {
                        const float vel = static_cast<float>(msg.getVelocity());
                        const float effectiveDepth = depthNormalized * ((1.0f - midiVelSens) + midiVelSens * (vel / 127.0f));
                        duckingEngine.triggerOneShot(effectiveDepth);
                    }
                }
                ++midiIt;
            }

            // サイドチェインサンプル（L/Rの最大振幅）
            const float scSample = std::max(std::abs(scLeft[i]), std::abs(scRight[i]));

            // ゲイン係数算出（Sync の周期内時刻は位相から求める）
            const double syncTimeInCycleSec = phaseInBeats * secondsPerBeat;
            const float gain = duckingEngine.processSampleWithSyncTime(
                mode, scDetect, depthNormalized,
                attackSec, holdSec, releaseSec, curve,
                scSample, thresholdLinear, hysteresisLinear, thresholdDb,
                attCoeff, relCoeff,
                syncTimeInCycleSec, cycleDurationSec, syncActive);

            // Sync 位相を進める（減算ラップ。通常は 1 回の減算で収まる）
            phaseInBeats += ppqAdvancePerSample;
            if (phaseInBeats >= cycleLengthInBeats)
            {
                phaseInBeats -= cycleLengthInBeats;
                if (phaseInBeats >= cycleLengthInBeats)
                    phaseInBeats = DuckingEngine::wrapPhaseInBeats(phaseInBeats, cycleLengthInBeats);
            }

            // 未処理原音（Dry / Pre）を上書き前に読む
            const float inLeft = mainLeft[sample];
            const float inRight = mainRight[sample];

            // ゲイン適用と再結合
            float wetLeft = 0.0f;
            float wetRight = 0.0f;
            if (splitEnabled)
            {
                wetLeft = lowLeft[i];
                wetRight = lowRight[i];
                applyGain(wetLeft, wetRight, gain);
                wetLeft += highLeft[i];
                wetRight += highRight[i];
            }
            else
            {
                wetLeft = inLeft;
                wetRight = inRight;
                applyGain(wetLeft, wetRight, gain);
            }

            // Dry / Wet ミックス（10 ms 平滑化した Mix をサンプルごとに適用）
            const float mix = mixSmooth.getNextValue();
            const float outLeft = (1.0f - mix) * inLeft + mix * wetLeft;
            const float outRight = (1.0f - mix) * inRight + mix * wetRight;
            mainLeft[sample] = outLeft;
            mainRight[sample] = outRight;

            // ビジュアライザ用集計（Post は最終出力から取る）
            const float preAmp = std::max(std::abs(inLeft), std::abs(inRight));
            const float postAmp = std::max(std::abs(outLeft), std::abs(outRight));
            currentPacketPrePeak = std::max(currentPacketPrePeak, preAmp);
            currentPacketPostPeak = std::max(currentPacketPostPeak, postAmp);
            currentPacketMinGain = std::min(currentPacketMinGain, gain);
            currentPacketScPeak = std::max(currentPacketScPeak, scSample);

            if (++sampleAccumulator >= 128)
                emitPacket(ppqPosition + static_cast<double>(sample) * ppqAdvancePerSample);
        }
    }
}

void SDDuckAudioProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    // バイパス時は音声を素通しする。ただし次の 2 点が JUCE 既定と違う:
    // 1. 解析状態をリセットする。バイパス中に duckingEngine.reset()
    //    や visualFifo.reset() が呼ばれないと、解除後にゲインや
    //    エンベロープフォロワー、One-Shot タイマーがバイパス直前の
    //    古い値から再開してしまう。
    // 2. Lookahead 有効時はバイパス信号も同じ段数だけ遅らせる。
    //    ホストは報告済みレイテンシで補正するため、遅らせないと
    //    バイパス中だけタイミングがずれる。
    // ヒープ確保は行わない。
    const int numSamples = buffer.getNumSamples();
    if (numSamples > 0 && buffer.getNumChannels() >= 2)
    {
        const int lookaheadIdx = pLookahead != nullptr
            ? static_cast<int>(pLookahead->load(std::memory_order_relaxed)) : 0;
        const int modeIdx = pMode != nullptr
            ? static_cast<int>(pMode->load(std::memory_order_relaxed)) : 0;
        const int delay = (modeIdx == 1 && mainDelayCapacity > 0)
            ? std::min(lookaheadSamplesFor(preparedSampleRate, lookaheadIdx), mainDelayCapacity - 1) : 0;
        updateReportedLatency(delay);
        if (delay > 0)
        {
            auto mainBus = getBusBuffer(buffer, false, 0);
            if (mainBus.getNumChannels() >= 2)
                delayMainInPlace(mainBus, 0, numSamples, delay);
        }
    }

    resetAnalysisState();
}

void SDDuckAudioProcessor::toggleAB()
{
    auto cur = apvts.copyState();
    if (!otherSlotState.isValid())
    {
        otherSlotState = cur.createCopy();
        slotBActive = true;
        return;
    }
    auto next = otherSlotState.createCopy();
    otherSlotState = cur.createCopy();
    suppressPresetWatch.fetch_add(1);
    apvts.replaceState(next);
    suppressPresetWatch.fetch_sub(1);
    // 交換後の状態は任意のスロット状態のため、プリセット追跡は
    // Custom にする。replaceState 自体は従来どおりオートメーション
    // 通知なし (エディタは valueTreeRedirected で再同期する)。
    savedPresetIndex.store(-1);
    slotBActive = !slotBActive;
}

void SDDuckAudioProcessor::copyCurrentToOtherAB()
{
    otherSlotState = apvts.copyState().createCopy();
}

juce::AudioProcessorEditor* SDDuckAudioProcessor::createEditor()
{
    return new SDDuckAudioProcessorEditor(*this);
}

void SDDuckAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    // 状態保存形式 schemaVersion 2 (SD-Voice 方式の流用)。v2 は
    // A/B スロット (もう一方のスロットの状態と、現在どちらの
    // スロットか) と現在のプリセット番号を APVTS 状態に載せる。
    // v1 / プロパティなしの旧状態は A/B データを持たない。
    auto state = apvts.copyState();
    state.setProperty("schemaVersion", 2, nullptr);
    state.setProperty("slotBActive", slotBActive, nullptr);
    state.setProperty("presetIndex", savedPresetIndex.load(), nullptr);
    if (otherSlotState.isValid())
    {
        juce::ValueTree holder("ABSlotOther");
        holder.addChild(otherSlotState.createCopy(), -1, nullptr);
        state.addChild(holder, -1, nullptr);
    }
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    if (xml != nullptr)
        copyXmlToBinary(*xml, destData);
}

void SDDuckAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName(apvts.state.getType()))
    {
        // themeId / isLightTheme from old sessions are ignored (theme
        // selection was removed); they must not fail loading.
        auto tree = juce::ValueTree::fromXml(*xmlState);

        // schemaVersion は v1 / 最古の状態にはなく、その場合は 1 と
        // みなす。A/B データがない旧状態は、従来どおりスロットを
        // リセットして読み込む (読み込み後に A/B ボタンで古い状態に
        // 戻れないようにする)。
        const int schemaVersion = static_cast<int>(tree.getProperty("schemaVersion", 1));
        const bool restoredSlotB = static_cast<bool>(tree.getProperty("slotBActive", false));
        const int presetIndex = static_cast<int>(tree.getProperty("presetIndex", -1));

        juce::ValueTree restoredOther;
        if (schemaVersion >= 2)
        {
            if (auto holder = tree.getChildWithName("ABSlotOther"); holder.isValid()
                && holder.getNumChildren() > 0)
                restoredOther = holder.getChild(0).createCopy();
        }
        if (auto holder = tree.getChildWithName("ABSlotOther"); holder.isValid())
            tree.removeChild(holder, nullptr);
        tree.removeProperty("schemaVersion", nullptr);
        tree.removeProperty("slotBActive", nullptr);
        tree.removeProperty("presetIndex", nullptr);

        suppressPresetWatch.fetch_add(1);
        apvts.replaceState(tree);
        suppressPresetWatch.fetch_sub(1);

        if (schemaVersion >= 2)
        {
            // もう一方のスロットが壊れた型の場合は未保存として扱う。
            otherSlotState = (restoredOther.isValid() && restoredOther.hasType(apvts.state.getType()))
                ? restoredOther : juce::ValueTree();
            slotBActive = restoredSlotB;
        }
        else
        {
            otherSlotState = juce::ValueTree();
            slotBActive = false;
        }
        savedPresetIndex.store(juce::jlimit(-1, getNumPresets() - 1, presetIndex));
    }
}

// プラグインインスタンス生成関数
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SDDuckAudioProcessor();
}
