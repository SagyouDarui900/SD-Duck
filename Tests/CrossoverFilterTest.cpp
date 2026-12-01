// SD-Duck CrossoverFilter tests (plain CHECK-macro executable + CTest).
// Covers: LR4 sum flatness and band separation, Mid/Side round trip,
// coefficient smoothing on frequency change, filter-state reset on Split enable.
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
} // namespace

int main()
{
    std::cout << "Running CrossoverFilterTest...\n";

    testLr4Flatness();
    testMidSideRoundTrip();
    testCoefficientSmoothing();
    testResetOnEnable();

    std::cout << "All CrossoverFilterTest checks PASSED.\n";
    return 0;
}
