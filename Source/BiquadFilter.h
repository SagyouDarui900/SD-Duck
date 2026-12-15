#pragma once

#include <algorithm>
#include <cmath>

// 2nd-order Butterworth Biquad filter (allocation-free for audio thread).
// SD-Verb の BiquadFilter と同じ考え方: 係数を plain な数値で保持し、
// JUCE の IIR::Coefficients::makeLowPass / makeHighPass（ヒープ確保あり）を
// オーディオスレッドで呼ばない。伝達関数は RBJ の式で、JUCE のものと同一。
//
// 係数と内部状態は double で保持する。float 保存では 30 Hz / 192 kHz の
// ローパスで DC ゲインが 0.951、ポール周波数が 22.29 Hz（理想 21.21 Hz）に
// ずれる。double 化でポール周波数と DC ゲインが理想値に戻る
// （CrossoverFilterTest の Biquad 精度テストで確認）。
struct BiquadCoefficients
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
};

struct BiquadFilter
{
    void reset() noexcept
    {
        z1 = 0.0;
        z2 = 0.0;
    }

    static BiquadCoefficients makeLowPass(double sampleRate, double cutoffHz) noexcept
    {
        const double clampedFreq = std::clamp(cutoffHz, 10.0, sampleRate * 0.49);
        const double w0 = 2.0 * 3.14159265358979323846 * clampedFreq / sampleRate;
        const double cosW0 = std::cos(w0);
        const double sinW0 = std::sin(w0);
        constexpr double invSqrt2 = 0.70710678118654752440; // Butterworth Q = 1/sqrt(2)
        const double alpha = sinW0 * 0.5 / invSqrt2;
        const double a0Inv = 1.0 / (1.0 + alpha);

        BiquadCoefficients c;
        c.b0 = ((1.0 - cosW0) * 0.5) * a0Inv;
        c.b1 = (1.0 - cosW0) * a0Inv;
        c.b2 = c.b0;
        c.a1 = (-2.0 * cosW0) * a0Inv;
        c.a2 = (1.0 - alpha) * a0Inv;
        return c;
    }

    static BiquadCoefficients makeHighPass(double sampleRate, double cutoffHz) noexcept
    {
        const double clampedFreq = std::clamp(cutoffHz, 10.0, sampleRate * 0.49);
        const double w0 = 2.0 * 3.14159265358979323846 * clampedFreq / sampleRate;
        const double cosW0 = std::cos(w0);
        const double sinW0 = std::sin(w0);
        constexpr double invSqrt2 = 0.70710678118654752440;
        const double alpha = sinW0 * 0.5 / invSqrt2;
        const double a0Inv = 1.0 / (1.0 + alpha);

        BiquadCoefficients c;
        c.b0 = ((1.0 + cosW0) * 0.5) * a0Inv;
        c.b1 = -(1.0 + cosW0) * a0Inv;
        c.b2 = c.b0;
        c.a1 = (-2.0 * cosW0) * a0Inv;
        c.a2 = (1.0 - alpha) * a0Inv;
        return c;
    }

    void setLowPass(double sampleRate, double cutoffHz) noexcept
    {
        setCoefficients(makeLowPass(sampleRate, cutoffHz));
    }

    void setHighPass(double sampleRate, double cutoffHz) noexcept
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
        const double xd = static_cast<double>(x);
        const double y = b0 * xd + z1;
        z1 = b1 * xd - a1 * y + z2;
        z2 = b2 * xd - a2 * y;
        return static_cast<float>(y);
    }

    // テスト用: 現在の係数を返す
    double getB0() const noexcept { return b0; }
    double getB1() const noexcept { return b1; }
    double getB2() const noexcept { return b2; }
    double getA1() const noexcept { return a1; }
    double getA2() const noexcept { return a2; }

    // テスト用: 係数から求めたポール周波数（Hz）。
    // ポールは z^2 + a1 z + a2 = 0 の根 r * exp(+-j theta) で、
    // r = sqrt(a2), cos(theta) = -a1 / (2 r)。Q = 1/sqrt(2) の
    // Butterworth では理想値は cutoff / sqrt(2) になる。
    double getPoleFrequencyHz(double sampleRate) const noexcept
    {
        if (a2 <= 0.0 || sampleRate <= 0.0)
            return 0.0;
        const double r = std::sqrt(a2);
        const double cosTheta = std::clamp(-a1 / (2.0 * r), -1.0, 1.0);
        return std::acos(cosTheta) * sampleRate / (2.0 * 3.14159265358979323846);
    }

    // テスト用: DC ゲイン (b0 + b1 + b2) / (1 + a1 + a2)
    double getDcGain() const noexcept
    {
        const double denom = 1.0 + a1 + a2;
        if (denom == 0.0)
            return 0.0;
        return (b0 + b1 + b2) / denom;
    }

private:
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;
};
