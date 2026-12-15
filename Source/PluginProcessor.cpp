#include "PluginProcessor.h"
#include "PluginEditor.h"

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
}

SDDuckAudioProcessor::~SDDuckAudioProcessor() = default;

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

void SDDuckAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    preparedBlockSize = std::max(samplesPerBlock, 8192);
    preparedSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;

    duckingEngine.prepare(sampleRate, preparedBlockSize);
    crossoverFilter.prepare(sampleRate, preparedBlockSize);

    filteredScBuffer.setSize(2, preparedBlockSize);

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
    const double cycleLengthInBeats = std::max(0.0625, rateMultiplier);
    double phaseInBeats = DuckingEngine::wrapPhaseInBeats(ppqPosition, cycleLengthInBeats);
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
    apvts.replaceState(next);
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
    auto state = apvts.copyState();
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
        apvts.replaceState(tree);

        // A/B slot state belongs to the previous session; reset it so the
        // A/B button cannot switch back to a stale state after loading.
        otherSlotState = juce::ValueTree();
        slotBActive = false;
    }
}

// プラグインインスタンス生成関数
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SDDuckAudioProcessor();
}
