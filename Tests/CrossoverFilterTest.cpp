// SD-Duck CrossoverFilter tests (plain CHECK-macro executable + CTest).
// Covers: LR4 sum flatness and band separation, Mid/Side round trip,
// coefficient smoothing on frequency change, filter-state reset on Split enable,
// BiquadFilter double-precision accuracy at 192 kHz, chunk-offset split/combine.
#include <cmath>
#include <cstdlib>
#include <iostream>

#include "CrossoverFilter.h"

#define CHECK(cond)                                                                         \
    do                                                                                      \
    {                                                                                       \
        if (!(cond))                                                                        \
        {                                                                                   \
            std::cerr << "FAILED: " << #cond << " at line " << __LINE__ << std::endl;       \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (false)

namespace
{
constexpr double kSampleRate = 44100.0;
constexpr int kBlockSize = 512;

// Run split+combine on a sine at freqHz and return the steady-state RMS ratio
// (combined output vs input). Also returns the low/high RMS ratios when asked.
struct SplitResult
{
    double combined = 0.0;
    double low = 0.0;
    double high = 0.0;
};

SplitResult measureSine(CrossoverFilter& xf, float freqHz, float freqSetHz)
{
    xf.setFrequency(freqSetHz);

    juce::AudioBuffer<float> input(2, kBlockSize);
    juce::AudioBuffer<float> output(2, kBlockSize);

    double sumSqIn = 0.0, sumSqCombined = 0.0, sumSqLow = 0.0, sumSqHigh = 0.0;
    long count = 0;
    double phase = 0.0;
    const double phaseStep = 2.0 * 3.14159265358979323846 * freqHz / kSampleRate;

    // 1.0 s total; measure only the second half (steady state)
    const int totalBlocks = static_cast<int>(kSampleRate / kBlockSize);
    for (int block = 0; block < totalBlocks; ++block)
    {
        for (int i = 0; i < kBlockSize; ++i)
        {
            const float s = 0.5f * static_cast<float>(std::sin(phase));
            phase += phaseStep;
            input.setSample(0, i, s);
            input.setSample(1, i, s);
        }
        xf.split(input, kBlockSize);
        output.clear();
        xf.combine(output, kBlockSize);

        if (block >= totalBlocks / 2)
        {
            for (int i = 0; i < kBlockSize; ++i)
            {
                const float in = input.getSample(0, i);
                const float co = output.getSample(0, i);
                const float lo = xf.getLowBuffer().getSample(0, i);
                const float hi = xf.getHighBuffer().getSample(0, i);
                sumSqIn += in * in;
                sumSqCombined += co * co;
                sumSqLow += lo * lo;
                sumSqHigh += hi * hi;
                ++count;
            }
        }
    }

    SplitResult r;
    r.combined = std::sqrt(sumSqCombined / sumSqIn);
    r.low = std::sqrt(sumSqLow / sumSqIn);
    r.high = std::sqrt(sumSqHigh / sumSqIn);
    (void) count;
    return r;
}

void testLr4Flatness()
{
    CrossoverFilter xf;
    xf.prepare(kSampleRate, kBlockSize);
    xf.setEnabled(true);

    // LR4 low + high sums to a flat amplitude response at every frequency
    for (float freqHz : { 30.0f, 60.0f, 120.0f, 240.0f, 500.0f, 1000.0f, 5000.0f, 10000.0f })
    {
        const auto r = measureSine(xf, freqHz, 120.0f);
        if (r.combined < 0.97 || r.combined > 1.03)
        {
            std::cerr << "FAILED: LR4 sum not flat at " << freqHz << " Hz: ratio=" << r.combined << std::endl;
            std::exit(1);
        }
    }

    // Band separation: well below the crossover the low band carries the signal,
    // well above it the high band does
    const auto lowFreq = measureSine(xf, 30.0f, 120.0f);
    CHECK(lowFreq.low > 0.9);
    CHECK(lowFreq.high < 0.1);

    const auto highFreq = measureSine(xf, 5000.0f, 120.0f);
    CHECK(highFreq.high > 0.9);
    CHECK(highFreq.low < 0.1);

    std::cout << "  [OK] LR4 sum flatness (+/-0.25 dB) and band separation\n";
}

void testMidSideRoundTrip()
{
    const float pairs[][2] = {
        { 0.5f, 0.25f }, { -0.8f, 0.3f }, { 0.0f, 0.0f }, { 1.0f, -1.0f }, { 0.123f, -0.456f }
    };
    for (const auto& p : pairs)
    {
        float mid = 0.0f, side = 0.0f;
        CrossoverFilter::encodeMidSide(p[0], p[1], mid, side);
        float left = 0.0f, right = 0.0f;
        CrossoverFilter::decodeMidSide(mid, side, left, right);
        CHECK(std::abs(left - p[0]) < 1e-6f);
        CHECK(std::abs(right - p[1]) < 1e-6f);
    }

    // Known values: L=0.5, R=0.25 -> M=0.375, S=0.125
    float mid = 0.0f, side = 0.0f;
    CrossoverFilter::encodeMidSide(0.5f, 0.25f, mid, side);
    CHECK(std::abs(mid - 0.375f) < 1e-6f);
    CHECK(std::abs(side - 0.125f) < 1e-6f);

    std::cout << "  [OK] Mid/Side round trip\n";
}

void testCoefficientSmoothing()
{
    CrossoverFilter xf;
    xf.prepare(kSampleRate, kBlockSize);
    xf.setEnabled(true);

    CHECK(std::abs(xf.getCurrentFrequency() - 120.0f) < 0.01f);

    xf.setFrequency(400.0f);
    CHECK(std::abs(xf.getTargetFrequency() - 400.0f) < 0.01f);
    // The current frequency does not jump to the target immediately
    CHECK(std::abs(xf.getCurrentFrequency() - 120.0f) < 0.01f);

    juce::AudioBuffer<float> input(2, kBlockSize);
    input.clear();
    xf.split(input, kBlockSize);
    const float afterOneBlock = xf.getCurrentFrequency();
    CHECK(afterOneBlock > 150.0f && afterOneBlock < 350.0f);

    // ...but it converges to the target after enough blocks
    for (int i = 0; i < 20; ++i)
        xf.split(input, kBlockSize);
    CHECK(std::abs(xf.getCurrentFrequency() - 400.0f) < 1.0f);

    // A change smaller than the 0.05 Hz deadband does not move the target
    xf.setFrequency(400.02f);
    CHECK(std::abs(xf.getTargetFrequency() - 400.0f) < 0.01f);

    std::cout << "  [OK] coefficient smoothing (gradual move, converges to target)\n";
}

void testResetOnEnable()
{
    CrossoverFilter xf;
    xf.prepare(kSampleRate, kBlockSize);
    xf.setEnabled(true);

    juce::AudioBuffer<float> input(2, kBlockSize);

    // Drive the lowpass with DC 1.0 until it settles near 1.0
    for (int i = 0; i < kBlockSize; ++i)
    {
        input.setSample(0, i, 1.0f);
        input.setSample(1, i, 1.0f);
    }
    for (int block = 0; block < 20; ++block)
        xf.split(input, kBlockSize);
    CHECK(xf.getLowBuffer().getSample(0, 0) > 0.9f);

    // Disable (state freezes), then re-enable: the state must be reset,
    // so silence in gives silence out instead of the stale DC tail
    xf.setEnabled(false);
    xf.setEnabled(true);

    input.clear();
    xf.split(input, kBlockSize);
    float maxLow = 0.0f;
    for (int i = 0; i < kBlockSize; ++i)
        maxLow = std::max(maxLow, std::abs(xf.getLowBuffer().getSample(0, i)));
    CHECK(maxLow < 1e-6f);

    // Re-enabling also snaps the smoothed frequency to the target
    xf.setEnabled(false);
    xf.setFrequency(300.0f);
    xf.setEnabled(true);
    CHECK(std::abs(xf.getCurrentFrequency() - 300.0f) < 0.01f);

    std::cout << "  [OK] filter-state reset on Split enable\n";
}

void checkNearD(double actual, double expected, double tol, const char* what)
{
    if (std::abs(actual - expected) > tol)
    {
        std::cerr << "FAILED: " << what << " actual=" << actual
                  << " expected=" << expected << " tol=" << tol << std::endl;
        std::exit(1);
    }
}

// Pole frequency from raw coefficients (same formula as BiquadFilter)
double poleFreqFromCoeffs(double a1, double a2, double sampleRate)
{
    const double r = std::sqrt(a2);
    const double cosTheta = std::clamp(-a1 / (2.0 * r), -1.0, 1.0);
    return std::acos(cosTheta) * sampleRate / (2.0 * 3.14159265358979323846);
}

void testBiquadDoublePrecision()
{
    constexpr double sr = 192000.0;
    const double sqrt2 = std::sqrt(2.0);

    // Lowpass 30 Hz at 192 kHz: with float coefficients the pole frequency
    // was 22.29 Hz (ideal 21.21 Hz) and the DC gain 0.951. Double
    // coefficients and state must return both to the ideal values.
    BiquadFilter lp;
    lp.setLowPass(sr, 30.0);
    checkNearD(lp.getPoleFrequencyHz(sr), 30.0 / sqrt2, 0.001, "LP 30Hz/192k pole frequency");
    checkNearD(lp.getDcGain(), 1.0, 1e-6, "LP 30Hz/192k DC gain");

    // The same coefficients quantized to float must be visibly off,
    // which shows this test catches a float regression.
    const double floatPole = poleFreqFromCoeffs(static_cast<float>(lp.getA1()),
                                                static_cast<float>(lp.getA2()), sr);
    CHECK(std::abs(floatPole - 30.0 / sqrt2) > 0.5);

    // Highpass 20 Hz at 192 kHz (SC HPF lower limit): ideal pole 14.14 Hz,
    // float coefficients gave 15.67 Hz.
    BiquadFilter hp;
    hp.setHighPass(sr, 20.0);
    checkNearD(hp.getPoleFrequencyHz(sr), 20.0 / sqrt2, 0.001, "HP 20Hz/192k pole frequency");
    checkNearD(hp.getDcGain(), 0.0, 1e-9, "HP 20Hz/192k DC gain");

    // Steady-state DC through the 30 Hz lowpass settles at 1.0, not 0.951
    lp.reset();
    float y = 0.0f;
    for (int i = 0; i < static_cast<int>(sr); ++i)
        y = lp.process(1.0f);
    checkNearD(y, 1.0, 1e-3, "LP 30Hz/192k DC steady state");

    // Highpass blocks DC completely at 192 kHz (no drift or oscillation)
    hp.reset();
    for (int i = 0; i < static_cast<int>(sr); ++i)
        y = hp.process(1.0f);
    CHECK(std::abs(y) < 1e-4f);
    CHECK(std::isfinite(y));

    std::cout << "  [OK] Biquad double precision (30 Hz LP / 20 Hz HP at 192 kHz)\n";
}

void testSplitCombineWithOffset()
{
    // Chunk processing splits a sub-range of a larger input buffer.
    // The result must match splitting the same samples as a standalone block.
    CrossoverFilter xfA;
    xfA.prepare(kSampleRate, kBlockSize);
    xfA.setEnabled(true);
    CrossoverFilter xfB;
    xfB.prepare(kSampleRate, kBlockSize);
    xfB.setEnabled(true);

    juce::AudioBuffer<float> bigInput(2, kBlockSize * 2);
    juce::AudioBuffer<float> chunkInput(2, kBlockSize);
    for (int i = 0; i < kBlockSize * 2; ++i)
    {
        const float s = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 200.0 * i / kSampleRate));
        bigInput.setSample(0, i, s);
        bigInput.setSample(1, i, -s);
        if (i >= kBlockSize)
        {
            chunkInput.setSample(0, i - kBlockSize, s);
            chunkInput.setSample(1, i - kBlockSize, -s);
        }
    }

    // Prime both filters with the first half so their states match
    xfA.split(bigInput, 0, kBlockSize);
    xfB.split(bigInput, 0, kBlockSize);

    xfA.split(bigInput, kBlockSize, kBlockSize);
    xfB.split(chunkInput, kBlockSize);

    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < kBlockSize; ++i)
        {
            CHECK(xfA.getLowBuffer().getSample(ch, i) == xfB.getLowBuffer().getSample(ch, i));
            CHECK(xfA.getHighBuffer().getSample(ch, i) == xfB.getHighBuffer().getSample(ch, i));
        }
    }

    // combine with offset writes only the target range
    juce::AudioBuffer<float> output(2, kBlockSize * 2);
    output.clear();
    xfA.combine(output, kBlockSize, kBlockSize);
    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < kBlockSize; ++i)
        {
            CHECK(output.getSample(ch, i) == 0.0f);
            const float expected = xfA.getLowBuffer().getSample(ch, i) + xfA.getHighBuffer().getSample(ch, i);
            CHECK(std::abs(output.getSample(ch, kBlockSize + i) - expected) < 1e-6f);
        }
    }

    std::cout << "  [OK] split/combine with chunk offset\n";
}
} // namespace

int main()
{
    std::cout << "Running CrossoverFilterTest...\n";

    testLr4Flatness();
    testMidSideRoundTrip();
    testCoefficientSmoothing();
    testResetOnEnable();
    testBiquadDoublePrecision();
    testSplitCombineWithOffset();

    std::cout << "All CrossoverFilterTest checks PASSED.\n";
    return 0;
}
