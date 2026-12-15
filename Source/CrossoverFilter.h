#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>
#include "BiquadFilter.h"

class CrossoverFilter
{
public:
    CrossoverFilter() = default;

    void prepare(double sampleRate, int samplesPerBlock)
    {
        currentSampleRate = sampleRate;

        lowBuffer.setSize(2, samplesPerBlock);
        highBuffer.setSize(2, samplesPerBlock);

        updateCoefficients(currentFreq);
        reset();
    }

    void reset()
    {
        for (auto& f : lowpassFilter1) f.reset();
        for (auto& f : lowpassFilter2) f.reset();
        for (auto& f : highpassFilter1) f.reset();
        for (auto& f : highpassFilter2) f.reset();
    }

    // Split の有効 / 無効。OFF から ON に切り替えたとき、OFF の間に止まっていた
    // フィルタの古い状態から再開しないよう、フィルタの状態をリセットし、
    // 平滑化中の周波数も目標値にそろえる。
    void setEnabled(bool enabled)
    {
        if (enabled && !splitEnabled)
        {
            reset();
            currentFreq = targetFreq;
            updateCoefficients(currentFreq);
        }
        splitEnabled = enabled;
    }

    bool isEnabled() const noexcept { return splitEnabled; }

    void setFrequency(float freqHz)
    {
        const float clamped = juce::jlimit(10.0f, static_cast<float>(currentSampleRate * 0.49), freqHz);
        if (std::abs(clamped - targetFreq) > 0.05f)
            targetFreq = clamped;
    }

    // 平滑化中の現在の周波数と目標周波数（テスト用）
    float getCurrentFrequency() const noexcept { return currentFreq; }
    float getTargetFrequency() const noexcept { return targetFreq; }

    // 入力バッファをLowとHighに分割する
    void split(const juce::AudioBuffer<float>& input, int numSamples)
    {
        split(input, 0, numSamples);
    }

    // チャンク分割用: input の startSample から numSamples 分を分割する。
    // lowBuffer / highBuffer は prepare() で確保した大きさのまま使い、
    // ここでは setSize しない（オーディオスレッドでの再確保を避ける）。
    // 呼び出し側は numSamples <= prepare 時のブロック長に制限すること。
    void split(const juce::AudioBuffer<float>& input, int startSample, int numSamples)
    {
        jassert(input.getNumChannels() >= 2);
        jassert(numSamples >= 0 && numSamples <= lowBuffer.getNumSamples());
        jassert(startSample >= 0 && startSample + numSamples <= input.getNumSamples());

        // 係数の平滑化（時定数 15 ms）: 目標周波数へ指数的に近づけ、
        // split_freq のオートメーションによる係数の急変（ジッパーノイズ）を抑える。
        // 係数はこのチャンクの先頭で 1 回だけ更新し、alpha はチャンク長から計算する。
        if (std::abs(targetFreq - currentFreq) > 0.05f)
        {
            const float blockSec = static_cast<float>(numSamples) / static_cast<float>(currentSampleRate);
            const float alpha = 1.0f - std::exp(-blockSec / 0.015f);
            currentFreq += (targetFreq - currentFreq) * alpha;
            if (std::abs(targetFreq - currentFreq) <= 0.05f)
                currentFreq = targetFreq;
            updateCoefficients(currentFreq);
        }

        // コピー
        for (int ch = 0; ch < 2; ++ch)
        {
            lowBuffer.copyFrom(ch, 0, input, ch, startSample, numSamples);
            highBuffer.copyFrom(ch, 0, input, ch, startSample, numSamples);
        }

        // LR4 Lowpass = 2段の2次Butterworth Lowpass (Q = 1 / sqrt(2) ≈ 0.70710678)
        // LR4 Highpass = 2段の2次Butterworth Highpass
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* lowData = lowBuffer.getWritePointer(ch);
            auto* highData = highBuffer.getWritePointer(ch);
            for (int i = 0; i < numSamples; ++i)
            {
                lowData[i] = lowpassFilter2[static_cast<size_t>(ch)].process(
                    lowpassFilter1[static_cast<size_t>(ch)].process(lowData[i]));
                highData[i] = highpassFilter2[static_cast<size_t>(ch)].process(
                    highpassFilter1[static_cast<size_t>(ch)].process(highData[i]));
            }
        }
    }

    juce::AudioBuffer<float>& getLowBuffer() noexcept { return lowBuffer; }
    const juce::AudioBuffer<float>& getLowBuffer() const noexcept { return lowBuffer; }
    const juce::AudioBuffer<float>& getHighBuffer() const noexcept { return highBuffer; }

    // Low（処理済み）とHigh（未処理原音）を再合成してoutputに書き込む
    void combine(juce::AudioBuffer<float>& output, int numSamples)
    {
        combine(output, 0, numSamples);
    }

    // チャンク分割用: output の startSample から numSamples 分へ再合成する
    void combine(juce::AudioBuffer<float>& output, int startSample, int numSamples)
    {
        jassert(output.getNumChannels() >= 2);
        jassert(numSamples >= 0 && numSamples <= lowBuffer.getNumSamples());
        jassert(startSample >= 0 && startSample + numSamples <= output.getNumSamples());
        for (int ch = 0; ch < 2; ++ch)
        {
            output.copyFrom(ch, startSample, lowBuffer, ch, 0, numSamples);
            output.addFrom(ch, startSample, highBuffer, ch, 0, numSamples);
        }
    }

    // Mid/Side 変換ヘルパー
    static void encodeMidSide(float leftIn, float rightIn, float& midOut, float& sideOut) noexcept
    {
        midOut = 0.5f * (leftIn + rightIn);
        sideOut = 0.5f * (leftIn - rightIn);
    }

    static void decodeMidSide(float midIn, float sideIn, float& leftOut, float& rightOut) noexcept
    {
        leftOut = midIn + sideIn;
        rightOut = midIn - sideIn;
    }

private:
    // 係数は BiquadFilter（double 係数・状態）で計算するため、オーディオスレッドでの
    // ヒープ確保はない。LP / HP の係数は 1 回だけ計算し、2 段 × 2 ch に配る。
    void updateCoefficients(float freqHz)
    {
        if (currentSampleRate <= 0.0)
            return;

        const float safeFreq = juce::jlimit(10.0f, static_cast<float>(currentSampleRate * 0.49), freqHz);

        const BiquadCoefficients lpCoeffs = BiquadFilter::makeLowPass(currentSampleRate, safeFreq);
        const BiquadCoefficients hpCoeffs = BiquadFilter::makeHighPass(currentSampleRate, safeFreq);

        // setCoefficients は係数だけを入れ替え、フィルタの状態は変えない
        for (auto& f : lowpassFilter1) f.setCoefficients(lpCoeffs);
        for (auto& f : lowpassFilter2) f.setCoefficients(lpCoeffs);
        for (auto& f : highpassFilter1) f.setCoefficients(hpCoeffs);
        for (auto& f : highpassFilter2) f.setCoefficients(hpCoeffs);
    }

    double currentSampleRate = 44100.0;
    float currentFreq = 120.0f;
    float targetFreq = 120.0f;
    bool splitEnabled = false;

    // 2chずつの BiquadFilter（LP 2段 / HP 2段）
    std::array<BiquadFilter, 2> lowpassFilter1;
    std::array<BiquadFilter, 2> lowpassFilter2;
    std::array<BiquadFilter, 2> highpassFilter1;
    std::array<BiquadFilter, 2> highpassFilter2;

    juce::AudioBuffer<float> lowBuffer;
    juce::AudioBuffer<float> highBuffer;
};
