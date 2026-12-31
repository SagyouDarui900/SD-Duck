#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>
#include <algorithm>
#include "BiquadFilter.h"

class DuckingEngine
{
public:
    enum class TriggerMode
    {
        Sync = 0,
        Audio,
        MIDI
    };

    enum class DetectType
    {
        Follow = 0,
        OneShot
    };

    DuckingEngine() = default;

    void prepare(double sampleRate, int /*samplesPerBlock*/)
    {
        currentSampleRate = sampleRate;
        samplePeriod = static_cast<float>(1.0 / (currentSampleRate > 0.0 ? currentSampleRate : 44100.0));

        // 時定数 tau = 1.0ms のワンポールローパススムージングフィルタ係数を事前計算
        constexpr float tau = 0.001f; // 1.0 ms
        smoothAlpha = std::exp(-samplePeriod / tau);

        // curveLut のテーブル構築（16384 点の std::pow）をオーディオ
        // スレッドの初回サンプル処理ではなくここで済ませる。
        (void) curveLut(0.0f, 1.0f);

        reset();
    }

    void reset()
    {
        for (auto& f : scHpf)
            f.reset();
        for (auto& f : scLpf)
            f.reset();
        currentGain = 1.0f;
        targetGain = 1.0f;
        triggerStartGain = 1.0f;
        oneShotTimeSec = 100.0; // 終了状態
        envelopeFollower = 0.0f;
        isArmReady = true;
        activeDepth = 0.8f;
        lastHpf = -1.0f;
        lastLpf = -1.0f;
    }

    // applyCurve の std::pow 置き換え用ルックアップテーブル。
    // power in [1, 4] を 64 段階、x in [0, 1] を 256 段階で量子化し、
    // 双線形補間する。std::pow との誤差は 1e-4 程度（DuckingEngineTest で確認）。
    // テーブルは初回呼び出し時に 1 回だけ構築される（magic static）。
    static float curveLut(float x, float power) noexcept
    {
        static const std::array<float, 64 * 256> table = [] {
            std::array<float, 64 * 256> t {};
            for (int p = 0; p < 64; ++p)
            {
                const float pw = 1.0f + 3.0f * (static_cast<float>(p) / 63.0f);
                for (int i = 0; i < 256; ++i)
                {
                    const float xv = static_cast<float>(i) / 255.0f;
                    t[static_cast<size_t>(p) * 256 + static_cast<size_t>(i)] = std::pow(xv, pw);
                }
            }
            return t;
        }();

        // 範囲外の直接呼び出しでも範囲外アクセスにならないよう、
        // ここで x と power をクランプする (通常経路の applyCurve() は
        // 呼び出し前にクランプ済みのため、動作は変わらない)。
        x = std::clamp(x, 0.0f, 1.0f);
        power = std::clamp(power, 1.0f, 4.0f);

        const float pPos = (power - 1.0f) / 3.0f * 63.0f;
        const int p0 = static_cast<int>(pPos);
        const int p1 = std::min(63, p0 + 1);
        const float pFrac = pPos - static_cast<float>(p0);

        const float xPos = x * 255.0f;
        const int x0 = static_cast<int>(xPos);
        const int x1 = std::min(255, x0 + 1);
        const float xFrac = xPos - static_cast<float>(x0);

        // table は static 変数のため、ラムダにキャプチャせず直接参照する。
        // [&table] と書くと MSVC が C3495 エラーになる。
        const auto at = [](int p, int i) noexcept {
            return table[static_cast<size_t>(p) * 256 + static_cast<size_t>(i)];
        };
        const float v00 = at(p0, x0), v01 = at(p0, x1);
        const float v10 = at(p1, x0), v11 = at(p1, x1);
        const float v0 = v00 + (v01 - v00) * xFrac;
        const float v1 = v10 + (v11 - v10) * xFrac;
        return v0 + (v1 - v0) * pFrac;
    }

    static float applyCurve(float x, float curve) noexcept
    {
        x = juce::jlimit(0.0f, 1.0f, x);
        if (std::abs(curve) < 0.001f)
            return x;

        if (curve > 0.0f)
        {
            // 指数カーブ: 最初ゆっくり、最後に急復帰
            const float power = 1.0f + 3.0f * curve;
            return curveLut(x, power);
        }
        else
        {
            // 対数カーブ: 最初急激、後半なだらか
            const float power = 1.0f + 3.0f * (-curve);
            return 1.0f - curveLut(1.0f - x, power);
        }
    }

    // SC HPF / LPF フィルタ係数更新。BiquadFilter は係数と状態を double で
    // 保持するため、JUCE の IIR::Coefficients::makeHighPass / makeLowPass の
    // ようなオーディオスレッドでのヒープ確保は起きない。変化したときだけ更新する。
    void updateSidechainFilters(float hpfHz, float lpfHz)
    {
        if (currentSampleRate <= 0.0)
            return;

        const float safeHpf = juce::jlimit(20.0f, 2000.0f, hpfHz);
        // 帯域逆転防止: effective_lpf = max(sc_lpf, sc_hpf + 10.0 Hz)
        const float safeLpf = juce::jlimit(safeHpf + 10.0f, 20000.0f, std::max(lpfHz, safeHpf + 10.0f));

        if (std::abs(safeHpf - lastHpf) > 0.1f)
        {
            lastHpf = safeHpf;
            for (auto& f : scHpf)
                f.setHighPass(currentSampleRate, safeHpf);
        }
        if (std::abs(safeLpf - lastLpf) > 0.1f)
        {
            lastLpf = safeLpf;
            for (auto& f : scLpf)
                f.setLowPass(currentSampleRate, safeLpf);
        }
    }

    // サイドチェイン入力のフィルタリング（HPF -> LPF、チャンネルごと）
    void filterSidechainBuffer(juce::AudioBuffer<float>& scBuffer, int numSamples)
    {
        const int numChannels = std::min(2, scBuffer.getNumChannels());
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* data = scBuffer.getWritePointer(ch);
            for (int i = 0; i < numSamples; ++i)
                data[i] = scLpf[static_cast<size_t>(ch)].process(scHpf[static_cast<size_t>(ch)].process(data[i]));
        }
    }

    // ワンショットのトリガー開始 (現在ゲインを記録して音量跳ね上がりを防止)
    void triggerOneShot(float customDepth = -1.0f)
    {
        oneShotTimeSec = 0.0;
        triggerStartGain = currentGain;
        if (customDepth >= 0.0f)
            activeDepth = customDepth;
    }

    // ppqPos を周期長で割った余り（周期内位相、単位は拍、[0, cycle)）。
    // ブロック先頭で 1 回だけ呼び、サンプルループ内では呼び出し側が
    // 位相を加算と減算ラップで進める（サンプルごとの std::fmod を避ける）。
    static double wrapPhaseInBeats(double ppqPos, double cycleLengthInBeats) noexcept
    {
        const double cycle = std::max(0.0625, cycleLengthInBeats);
        double phaseInBeats = std::fmod(ppqPos, cycle);
        if (phaseInBeats < 0.0)
            phaseInBeats += cycle;
        return phaseInBeats;
    }

    // サンプル単位のゲイン計算（高効率・インライン化）
    float processSample(TriggerMode mode,
                        DetectType detectType,
                        float depth,
                        float attackSec,
                        float holdSec,
                        float releaseSec,
                        float curve,
                        float scSample,
                        float thresholdLinear,
                        float hysteresisLinear,
                        float thresholdDb,
                        float attCoeff,
                        float relCoeff,
                        double ppqPos,
                        double bpm,
                        double rateBeats,
                        bool isPlaying)
    {
        // Sync 用の周期内時刻を ppqPos から求めて共通処理へ渡す
        const bool syncActive = isPlaying && bpm > 0.0;
        double syncTimeInCycleSec = 0.0;
        double cycleDurationSec = 0.0;
        if (syncActive)
        {
            const double cycleLengthInBeats = std::max(0.0625, rateBeats);
            const double secondsPerBeat = 60.0 / bpm;
            cycleDurationSec = cycleLengthInBeats * secondsPerBeat;
            syncTimeInCycleSec = wrapPhaseInBeats(ppqPos, cycleLengthInBeats) * secondsPerBeat;
        }

        return processSampleWithSyncTime(mode, detectType, depth,
                                         attackSec, holdSec, releaseSec, curve,
                                         scSample, thresholdLinear, hysteresisLinear, thresholdDb,
                                         attCoeff, relCoeff,
                                         syncTimeInCycleSec, cycleDurationSec, syncActive);
    }

    // Sync の周期内時刻（秒）を呼び出し側で進める版。
    // syncTimeInCycleSec は現在の周期の先頭からの経過秒数、
    // cycleDurationSec は周期の長さ（秒）、syncActive は再生中かつ BPM 有効。
    float processSampleWithSyncTime(TriggerMode mode,
                                    DetectType detectType,
                                    float depth,
                                    float attackSec,
                                    float holdSec,
                                    float releaseSec,
                                    float curve,
                                    float scSample,
                                    float thresholdLinear,
                                    float hysteresisLinear,
                                    float thresholdDb,
                                    float attCoeff,
                                    float relCoeff,
                                    double syncTimeInCycleSec,
                                    double cycleDurationSec,
                                    bool syncActive)
    {
        if (mode == TriggerMode::Sync)
        {
            if (!syncActive)
            {
                // 再生停止時は目標ゲインを1.0にセットし、スムージング経由で約3〜5msで収束
                targetGain = 1.0f;
            }
            else
            {
                const double t = syncTimeInCycleSec;

                activeDepth = depth;
                // リリースを周期内に収める: Attack + Hold + Release が周期より長い場合、
                // リリースを (周期 - attack - hold) に制限する。下限は 0。
                // こうするとエンベロープが周期の終わりまでに 1.0 へ戻り、周期の始めで
                // ゲインが跳ばない。attack + hold 自体が周期以上の場合はリリースが 0 になり、
                // その場合の境界の跳びは 1 ms の出力平滑化でなだらかにするだけになる。
                const float effectiveReleaseSec = std::min(releaseSec, std::max(0.0f, static_cast<float>(cycleDurationSec) - attackSec - holdSec));
                targetGain = evaluateEnvelope(static_cast<float>(t), attackSec, holdSec, effectiveReleaseSec, curve, activeDepth, 1.0f);
            }
        }
        else if (mode == TriggerMode::Audio)
        {
            const float absVal = std::abs(scSample);

            if (detectType == DetectType::OneShot)
            {
                // ヒステリシス (-3 dB) と不応期 (30 ms) をリニア値で高速判定
                constexpr double refractoryPeriodSec = 0.030; // 30ms

                if (oneShotTimeSec >= refractoryPeriodSec && absVal < hysteresisLinear)
                {
                    isArmReady = true;
                }

                if (isArmReady && absVal >= thresholdLinear)
                {
                    isArmReady = false;
                    triggerOneShot(depth);
                }

                targetGain = evaluateEnvelope(static_cast<float>(oneShotTimeSec), attackSec, holdSec, releaseSec, curve, activeDepth, triggerStartGain);
                oneShotTimeSec += samplePeriod;
            }
            else // Follow モード
            {
                // 事前計算済みの係数による高速エンベロープフォロワー
                if (absVal > envelopeFollower)
                    envelopeFollower = absVal + attCoeff * (envelopeFollower - absVal);
                else
                    envelopeFollower = absVal + relCoeff * (envelopeFollower - absVal);

                if (envelopeFollower <= thresholdLinear)
                {
                    targetGain = 1.0f;
                }
                else
                {
                    const float envDb = (envelopeFollower > 1e-5f) ? (20.0f * std::log10(envelopeFollower)) : -100.0f;
                    const float overDb = envDb - thresholdDb;
                    // フル Depth に到達するのに必要な、しきい値を超えた量は 6 dB とする
                    //（overDb / 6.0f を [0, 1] に制限）。6 dB という値の選定理由は
                    // 記録されていないため、ここでは動作として定義する。
                    constexpr float kFullDepthOverDb = 6.0f;
                    const float rawRatio = juce::jlimit(0.0f, 1.0f, overDb / kFullDepthOverDb);
                    // Curve の向きはエンベロープのリリースと同じにする。
                    // リリースは applyCurve(relProgress, curve) で shaping するため、
                    // Follow も同じ符号で shaping する。
                    const float curvedRatio = applyCurve(rawRatio, curve);
                    targetGain = 1.0f - (depth * curvedRatio);
                }
            }
        }
        else if (mode == TriggerMode::MIDI)
        {
            targetGain = evaluateEnvelope(static_cast<float>(oneShotTimeSec), attackSec, holdSec, releaseSec, curve, activeDepth, triggerStartGain);
            oneShotTimeSec += samplePeriod;
        }

        // 事前計算済み smoothAlpha による高速ワンポールスムージング (1.0ms)
        currentGain = targetGain + smoothAlpha * (currentGain - targetGain);

        return currentGain;
    }

private:
    static float evaluateEnvelope(float t, float attackSec, float holdSec, float releaseSec, float curve, float depth, float startGain = 1.0f) noexcept
    {
        const float targetMin = 1.0f - depth;
        if (t < attackSec && attackSec > 1e-6f)
        {
            const float progress = t / attackSec;
            if (startGain > targetMin)
                return startGain - (startGain - targetMin) * progress;
            else
                return targetMin;
        }
        else if (t < (attackSec + holdSec))
        {
            return targetMin;
        }
        else if (t < (attackSec + holdSec + releaseSec) && releaseSec > 1e-6f)
        {
            const float relProgress = (t - (attackSec + holdSec)) / releaseSec;
            const float curvedProgress = applyCurve(relProgress, curve);
            return targetMin + (depth * curvedProgress);
        }
        else
        {
            return 1.0f;
        }
    }

    double currentSampleRate = 44100.0;
    float samplePeriod = 1.0f / 44100.0f;
    float smoothAlpha = 0.867f;

    float currentGain = 1.0f;
    float targetGain = 1.0f;
    float triggerStartGain = 1.0f;
    float activeDepth = 0.8f;

    double oneShotTimeSec = 100.0;
    bool isArmReady = true;
    float envelopeFollower = 0.0f;

    float lastHpf = -1.0f;
    float lastLpf = -1.0f;

    // SC フィルタは BiquadFilter（double 係数・状態）で、オーディオスレッドでの
    // ヒープ確保はない。チャンネルごとに 1 つずつ持つ。
    std::array<BiquadFilter, 2> scHpf;
    std::array<BiquadFilter, 2> scLpf;
};
