#pragma once

#include <algorithm>
#include <cmath>

// 2nd-order Butterworth Biquad filter (allocation-free for audio thread).
// SD-Verb の BiquadFilter と同じ考え方: 係数を plain float で保持し、
// JUCE の IIR::Coefficients::makeLowPass / makeHighPass（ヒープ確保あり）を
// オーディオスレッドで呼ばない。伝達関数は RBJ の式で、JUCE のものと同一。
struct BiquadCoefficients
{
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
};

struct BiquadFilter
{
    void reset() noexcept
    {
        z1 = 0.0f;
        z2 = 0.0f;
    }

    static BiquadCoefficients makeLowPass(double sampleRate, float cutoffHz) noexcept
    {
        const double clampedFreq = std::clamp(static_cast<double>(cutoffHz), 10.0, sampleRate * 0.49);
        const double w0 = 2.0 * 3.14159265358979323846 * clampedFreq / sampleRate;
        const double cosW0 = std::cos(w0);
        const double sinW0 = std::sin(w0);
        constexpr double invSqrt2 = 0.70710678118654752440; // Butterworth Q = 1/sqrt(2)
        const double alpha = sinW0 * 0.5 / invSqrt2;
        const double a0Inv = 1.0 / (1.0 + alpha);

        BiquadCoefficients c;
        c.b0 = static_cast<float>(((1.0 - cosW0) * 0.5) * a0Inv);
        c.b1 = static_cast<float>((1.0 - cosW0) * a0Inv);
        c.b2 = c.b0;
        c.a1 = static_cast<float>((-2.0 * cosW0) * a0Inv);
        c.a2 = static_cast<float>((1.0 - alpha) * a0Inv);
        return c;
    }

    static BiquadCoefficients makeHighPass(double sampleRate, float cutoffHz) noexcept
    {
        const double clampedFreq = std::clamp(static_cast<double>(cutoffHz), 10.0, sampleRate * 0.49);
        const double w0 = 2.0 * 3.14159265358979323846 * clampedFreq / sampleRate;
        const double cosW0 = std::cos(w0);
        const double sinW0 = std::sin(w0);
        constexpr double invSqrt2 = 0.70710678118654752440;
        const double alpha = sinW0 * 0.5 / invSqrt2;
        const double a0Inv = 1.0 / (1.0 + alpha);

        BiquadCoefficients c;
        c.b0 = static_cast<float>(((1.0 + cosW0) * 0.5) * a0Inv);
        c.b1 = static_cast<float>(-(1.0 + cosW0) * a0Inv);
        c.b2 = c.b0;
        c.a1 = static_cast<float>((-2.0 * cosW0) * a0Inv);
        c.a2 = static_cast<float>((1.0 - alpha) * a0Inv);
        return c;
    }

    void setLowPass(double sampleRate, float cutoffHz) noexcept
    {
        setCoefficients(makeLowPass(sampleRate, cutoffHz));
    }

    void setHighPass(double sampleRate, float cutoffHz) noexcept
    {
        setCoefficients(makeHighPass(sampleRate, cutoffHz));
    }

    // 係数だけを入れ替える。フィルタの状態（z1 / z2）は変えないため、
    // 処理中の係数変更で出力が跳ばない。
    void setCoefficients(BiquadCoefficients c) noexcept
    {
        b0 = c.b0;
        b1 = c.b1;
        b2 = c.b2;
        a1 = c.a1;
        a2 = c.a2;
    }

    inline float process(float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    // テスト用: 現在の係数を返す
    float getB0() const noexcept { return b0; }
    float getB1() const noexcept { return b1; }
    float getB2() const noexcept { return b2; }
    float getA1() const noexcept { return a1; }
    float getA2() const noexcept { return a2; }

private:
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;
};
