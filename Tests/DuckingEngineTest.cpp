// SD-Duck DuckingEngine tests (plain CHECK-macro executable + CTest).
// Covers: envelope shape, Sync phase, One-Shot retrigger guard,
// sidechain filter band-inversion guard, applyCurve LUT accuracy.
// Cycle-boundary cases (period shorter than A+H+R) are NOT tested here:
// that behaviour (low7 in the review) is pending a user decision on intent.
#include <cmath>
#include <cstdlib>
#include <iostream>

#include "DuckingEngine.h"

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
constexpr float kThresholdDb = -18.0f;
constexpr float kThresholdLinear = 0.1258925f; // 10^(-18/20)
constexpr float kHysteresisLinear = 0.0891251f; // 10^(-21/20)
constexpr float kDepth = 0.8f;
constexpr float kAttackSec = 0.01f;
constexpr float kHoldSec = 0.02f;
constexpr float kReleaseSec = 0.1f;

// Reference implementation of applyCurve with std::pow (pre-LUT behaviour)
float refApplyCurve(float x, float curve)
{
    x = std::clamp(x, 0.0f, 1.0f);
    if (std::abs(curve) < 0.001f)
        return x;
    if (curve > 0.0f)
        return std::pow(x, 1.0f + 3.0f * curve);
    return 1.0f - std::pow(1.0f - x, 1.0f + 3.0f * (-curve));
}

void checkNear(float actual, float expected, float tol, const char* what)
{
    if (std::abs(actual - expected) > tol)
    {
        std::cerr << "FAILED: " << what << " actual=" << actual
                  << " expected=" << expected << " tol=" << tol << std::endl;
        std::exit(1);
    }
}

// Run processSample for numSamples, advancing ppq per sample. Returns the last gain.
float runMidi(DuckingEngine& eng, int numSamples, float curve = 0.0f)
{
    float gain = 1.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        gain = eng.processSample(DuckingEngine::TriggerMode::MIDI, DuckingEngine::DetectType::OneShot,
                                 kDepth, kAttackSec, kHoldSec, kReleaseSec, curve,
                                 0.0f, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                 0.966f, 0.9993f, 0.0, 120.0, 1.0, true);
    }
    return gain;
}

int msToSamples(float ms)
{
    return static_cast<int>(std::round(ms * 0.001 * kSampleRate));
}

void testEnvelopeShape()
{
    DuckingEngine eng;
    eng.prepare(kSampleRate, 512);

    // Attack: 5 ms into a 10 ms attack, gain is between 1.0 and the 0.2 minimum
    eng.triggerOneShot(kDepth);
    float g = runMidi(eng, msToSamples(5.0f));
    CHECK(g > 0.5f && g < 0.8f);

    // Hold: at 25 ms (attack 10 + hold 20) the gain has settled at 1 - depth = 0.2
    g = runMidi(eng, msToSamples(20.0f));
    checkNear(g, 0.2f, 0.02f, "hold gain");

    // Release: at 60 ms, relProgress = (60-30)/100 = 0.3, curve 0 -> target 0.44
    g = runMidi(eng, msToSamples(35.0f));
    CHECK(g > 0.35f && g < 0.55f);

    // After the release (ends at 130 ms) the gain returns to 1.0
    g = runMidi(eng, msToSamples(140.0f));
    CHECK(g > 0.99f);

    // Curve +1 (exponential release): at relProgress 0.3 the gain is still near the minimum
    eng.reset();
    eng.triggerOneShot(kDepth);
    g = runMidi(eng, msToSamples(60.0f), 1.0f);
    CHECK(g < 0.3f);

    // Curve -1 (logarithmic release): at relProgress 0.3 the gain is mostly recovered
    eng.reset();
    eng.triggerOneShot(kDepth);
    g = runMidi(eng, msToSamples(60.0f), -1.0f);
    CHECK(g > 0.7f);

    std::cout << "  [OK] envelope shape (attack / hold / release, curve +/-1)\n";
}

float runSync(DuckingEngine& eng, int numSamples, double ppqStart, double bpm,
              double rateBeats, bool isPlaying, float& minGain, float attackSec = 0.002f)
{
    const double ppqAdvance = (bpm / 60.0) / kSampleRate;
    double ppq = ppqStart;
    float gain = 1.0f;
    minGain = 1.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        gain = eng.processSample(DuckingEngine::TriggerMode::Sync, DuckingEngine::DetectType::OneShot,
                                 kDepth, attackSec, kHoldSec, kReleaseSec, 0.0f,
                                 0.0f, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                 0.966f, 0.9993f, ppq, bpm, rateBeats, isPlaying);
        minGain = std::min(minGain, gain);
        ppq += ppqAdvance;
    }
    return gain;
}

void testSyncPhase()
{
    DuckingEngine eng;
    eng.prepare(kSampleRate, 512);

    // One full beat at 120 BPM (500 ms cycle, A+H+R = 122 ms < cycle):
    // the envelope dips to ~0.2 and returns to 1.0 by the end of the cycle
    float minGain = 1.0f;
    float g = runSync(eng, static_cast<int>(kSampleRate / 2), 0.0, 120.0, 1.0, true, minGain);
    CHECK(minGain < 0.25f);
    CHECK(g > 0.99f);

    // Negative ppq: -0.5 is phase 0.5 (t = 250 ms, release finished) -> gain stays 1.0
    eng.reset();
    g = runSync(eng, msToSamples(100.0f), -0.5, 120.0, 1.0, true, minGain);
    CHECK(g > 0.99f);
    CHECK(minGain > 0.99f);

    // Negative ppq: -0.99 is phase 0.01 (t = 5 ms, inside hold) -> the envelope engages
    eng.reset();
    g = runSync(eng, msToSamples(30.0f), -0.99, 120.0, 1.0, true, minGain);
    CHECK(minGain < 0.3f);

    // BPM change: same ppq (0.1) gives a different time-in-cycle at 240 vs 120 BPM.
    // At 240 BPM the cycle is 250 ms, so t = 25-45 ms (early release, gain ~0.39);
    // at 120 BPM the cycle is 500 ms, so t = 50-70 ms (later release, gain ~0.55).
    eng.reset();
    g = runSync(eng, msToSamples(20.0f), 0.1, 240.0, 1.0, true, minGain);
    CHECK(g > 0.3f && g < 0.48f);
    eng.reset();
    g = runSync(eng, msToSamples(20.0f), 0.1, 120.0, 1.0, true, minGain);
    CHECK(g > 0.45f && g < 0.65f);

    // Not playing: the gain returns to 1.0 and stays there
    eng.reset();
    g = runSync(eng, msToSamples(50.0f), 0.0, 120.0, 1.0, false, minGain);
    CHECK(g > 0.99f);
    CHECK(minGain > 0.99f);

    std::cout << "  [OK] sync phase (full cycle, negative ppq, BPM change, stopped)\n";
}

float runAudioOneShot(DuckingEngine& eng, int numSamples, float scSample,
                      float& minGain, float& maxGain)
{
    float gain = 1.0f;
    minGain = 1.0f;
    maxGain = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        gain = eng.processSample(DuckingEngine::TriggerMode::Audio, DuckingEngine::DetectType::OneShot,
                                 kDepth, 0.002f, kHoldSec, kReleaseSec, 0.0f,
                                 scSample, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                 0.966f, 0.9993f, 0.0, 120.0, 1.0, true);
        minGain = std::min(minGain, gain);
        maxGain = std::max(maxGain, gain);
    }
    return gain;
}

void testOneShotRetriggerGuard()
{
    DuckingEngine eng;
    eng.prepare(kSampleRate, 512);

    // A loud signal triggers the envelope: the gain drops within 10 ms
    float minGain = 1.0f, maxGain = 0.0f;
    float g = runAudioOneShot(eng, msToSamples(10.0f), 0.5f, minGain, maxGain);
    CHECK(g < 0.5f);

    // The signal stays loud for 250 ms: no retrigger (hysteresis + 30 ms refractory).
    // The envelope runs once and finishes at ~122 ms; after that the gain stays at 1.0.
    runAudioOneShot(eng, msToSamples(140.0f), 0.5f, minGain, maxGain); // to t = 150 ms, tail of first envelope
    g = runAudioOneShot(eng, msToSamples(100.0f), 0.5f, minGain, maxGain); // t = 150..250 ms
    CHECK(minGain > 0.95f);

    // The signal drops to silence for 50 ms (re-arms), then goes loud again: retriggers
    runAudioOneShot(eng, msToSamples(50.0f), 0.0f, minGain, maxGain);
    g = runAudioOneShot(eng, msToSamples(10.0f), 0.5f, minGain, maxGain);
    CHECK(g < 0.5f);

    // Hysteresis: after a trigger, a signal at 0.1 (above the -21 dB hysteresis
    // level 0.089, below the -18 dB threshold 0.126) does NOT re-arm.
    eng.reset();
    runAudioOneShot(eng, msToSamples(150.0f), 0.5f, minGain, maxGain);
    runAudioOneShot(eng, msToSamples(50.0f), 0.1f, minGain, maxGain);
    g = runAudioOneShot(eng, msToSamples(60.0f), 0.5f, minGain, maxGain);
    CHECK(minGain > 0.95f);

    std::cout << "  [OK] one-shot retrigger guard (hysteresis + 30 ms refractory)\n";
}

void testSyncPeriodBoundary()
{
    DuckingEngine eng;
    eng.prepare(kSampleRate, 512);

    // 1/16 period (125 ms at 120 BPM) with A=2 ms, H=20 ms, R=150 ms:
    // A+H+R = 172 ms > 125 ms, so the release is clamped to 103 ms and the
    // envelope returns to 1.0 by the end of the period. Without the clamp the
    // gain would still be ~0.75 at the period end and swell back to 1.0
    // after the boundary.
    constexpr double bpm = 120.0;
    constexpr double rateBeats = 0.25;
    const double ppqAdvance = (bpm / 60.0) / kSampleRate;

    double ppq = 0.0;
    double prevPhase = 0.0;
    float prevGain = 1.0f;
    int boundariesChecked = 0;

    for (int i = 0; i < static_cast<int>(kSampleRate * 0.3); ++i) // 300 ms = 2.4 periods
    {
        const float gain = eng.processSample(DuckingEngine::TriggerMode::Sync, DuckingEngine::DetectType::OneShot,
                                             kDepth, 0.002f, 0.02f, 0.15f, 0.0f,
                                             0.0f, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                             0.966f, 0.9993f, ppq, bpm, rateBeats, true);

        const double phase = std::fmod(ppq, rateBeats) / rateBeats; // [0, 1)
        if (phase < prevPhase && prevPhase > 0.9)
        {
            // A period boundary fell between the previous sample and this one.
            // The gain just before the boundary must already be back at ~1.0,
            // and the step across the boundary must be small.
            CHECK(prevGain > 0.97f);
            CHECK(std::abs(gain - prevGain) < 0.02f);
            ++boundariesChecked;
        }

        prevPhase = phase;
        prevGain = gain;
        ppq += ppqAdvance;
    }
    CHECK(boundariesChecked == 2);

    std::cout << "  [OK] sync period boundary (release clamped into the period)\n";
}

float runAudioFollow(DuckingEngine& eng, int numSamples, float scSample, float curve)
{
    float gain = 1.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        gain = eng.processSample(DuckingEngine::TriggerMode::Audio, DuckingEngine::DetectType::Follow,
                                 kDepth, 0.002f, 0.02f, 0.1f, curve,
                                 scSample, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                 0.966f, 0.9993f, 0.0, 120.0, 1.0, true);
    }
    return gain;
}

void testCurveDirectionConsistency()
{
    // Follow and the envelope release must shape with the same Curve direction:
    // curve +1 means "slow start" in both, curve -1 means "fast start" in both.
    // (Before the fix Follow used -curve, so the directions were opposite.)
    //
    // Follow: a constant sidechain at -15 dB (threshold -18 dB + 3 dB) gives
    // rawRatio 0.5. Release: MIDI trigger, measured at relProgress 0.5.
    // At the midpoint, curve +1 gives a small shaped value (0.0625) and
    // curve -1 gives a large one (0.9375).
    constexpr float scAtMinus15dB = 0.177828f; // 10^(-15/20)

    DuckingEngine eng;
    eng.prepare(kSampleRate, 512);

    // curve +1: Follow reduces little (gain ~0.95), release recovers slowly (gain ~0.25)
    float g = runAudioFollow(eng, msToSamples(100.0f), scAtMinus15dB, 1.0f);
    CHECK(g > 0.9f);
    eng.reset();
    eng.triggerOneShot(kDepth);
    g = runMidi(eng, msToSamples(80.0f), 1.0f);
    CHECK(g < 0.3f);

    // curve -1: Follow reduces fast (gain ~0.25), release recovers fast (gain ~0.95)
    eng.reset();
    g = runAudioFollow(eng, msToSamples(100.0f), scAtMinus15dB, -1.0f);
    CHECK(g < 0.3f);
    eng.reset();
    eng.triggerOneShot(kDepth);
    g = runMidi(eng, msToSamples(80.0f), -1.0f);
    CHECK(g > 0.9f);

    // curve 0: both are linear at the midpoint (gain ~0.6)
    eng.reset();
    g = runAudioFollow(eng, msToSamples(100.0f), scAtMinus15dB, 0.0f);
    CHECK(g > 0.55f && g < 0.65f);
    eng.reset();
    eng.triggerOneShot(kDepth);
    g = runMidi(eng, msToSamples(80.0f), 0.0f);
    CHECK(g > 0.55f && g < 0.65f);

    std::cout << "  [OK] curve direction consistent between Follow and release\n";
}

void testSidechainFilters()
{
    DuckingEngine eng;
    eng.prepare(kSampleRate, 512);

    // Band-inversion guard: hpf 1000 Hz with lpf 500 Hz clamps the effective
    // LPF to hpf + 10 Hz = 1010 Hz, so a 2000 Hz tone still passes (partly).
    eng.updateSidechainFilters(1000.0f, 500.0f);

    juce::AudioBuffer<float> buf(2, 512);
    auto measureRmsRatio = [&](float freqHz) {
        float sumSqIn = 0.0f, sumSqOut = 0.0f;
        double phase = 0.0;
        const double phaseStep = 2.0 * 3.14159265358979323846 * freqHz / kSampleRate;
        for (int block = 0; block < 44; ++block) // ~0.5 s
        {
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.5f * static_cast<float>(std::sin(phase));
                phase += phaseStep;
                buf.setSample(0, i, s);
                buf.setSample(1, i, s);
            }
            eng.filterSidechainBuffer(buf, 512);
            if (block >= 22) // steady state only
            {
                for (int i = 0; i < 512; ++i)
                {
                    sumSqIn += 0.25f;
                    const float o = buf.getSample(0, i);
                    sumSqOut += o * o;
                }
            }
        }
        return std::sqrt(sumSqOut / sumSqIn);
    };

    // 2000 Hz passes the clamped LPF (1010 Hz) with moderate attenuation
    const float ratio2k = measureRmsRatio(2000.0f);
    CHECK(ratio2k > 0.1f && ratio2k < 0.45f);

    // 100 Hz is removed by the 1000 Hz HPF; 10000 Hz is reduced by the LPF
    eng.reset();
    eng.updateSidechainFilters(1000.0f, 500.0f);
    CHECK(measureRmsRatio(100.0f) < 0.05f);
    eng.reset();
    eng.updateSidechainFilters(1000.0f, 500.0f);
    CHECK(measureRmsRatio(10000.0f) < 0.3f);

    std::cout << "  [OK] sidechain filters (band-inversion guard)\n";
}

void testApplyCurveLut()
{
    // LUT must match the std::pow reference within 0.002 across the full range
    for (float curve = -1.0f; curve <= 1.001f; curve += 0.05f)
    {
        for (float x = 0.0f; x <= 1.001f; x += 0.01f)
        {
            const float actual = DuckingEngine::applyCurve(x, curve);
            const float expected = refApplyCurve(x, curve);
            if (std::abs(actual - expected) > 0.002f)
            {
                std::cerr << "FAILED: applyCurve LUT mismatch x=" << x << " curve=" << curve
                          << " actual=" << actual << " expected=" << expected << std::endl;
                std::exit(1);
            }
        }
    }

    // Endpoints are exact
    for (float curve : { -1.0f, 0.0f, 1.0f })
    {
        checkNear(DuckingEngine::applyCurve(0.0f, curve), 0.0f, 1e-6f, "applyCurve(0)");
        checkNear(DuckingEngine::applyCurve(1.0f, curve), 1.0f, 1e-6f, "applyCurve(1)");
    }

    // Monotonicity
    float prev = -1.0f;
    for (float x = 0.0f; x <= 1.001f; x += 0.05f)
    {
        const float v = DuckingEngine::applyCurve(x, 0.7f);
        CHECK(v >= prev);
        prev = v;
    }

    std::cout << "  [OK] applyCurve LUT matches std::pow (tol 0.002)\n";
}

void testSyncTimeEquivalence()
{
    // processSampleWithSyncTime (phase advanced by addition and subtraction
    // wrap, as in PluginProcessor) must match processSample (std::fmod on
    // the absolute ppq) across cycle boundaries, including negative ppq.
    constexpr double bpm = 120.0;
    constexpr double rateBeats = 0.25; // 1/16: 125 ms cycle
    const double ppqAdvance = (bpm / 60.0) / kSampleRate;
    const double secondsPerBeat = 60.0 / bpm;
    const double cycleDurationSec = rateBeats * secondsPerBeat;

    for (double ppqStart : { 0.0, 0.37, -0.99, 123.456 })
    {
        DuckingEngine engRef;
        engRef.prepare(kSampleRate, 512);
        DuckingEngine engNew;
        engNew.prepare(kSampleRate, 512);

        double ppq = ppqStart;
        double phaseInBeats = DuckingEngine::wrapPhaseInBeats(ppqStart, rateBeats);
        float maxDiff = 0.0f;

        for (int i = 0; i < static_cast<int>(kSampleRate * 2.0); ++i) // 2 s = 16 cycles
        {
            const float gRef = engRef.processSample(DuckingEngine::TriggerMode::Sync, DuckingEngine::DetectType::OneShot,
                                                    kDepth, 0.002f, kHoldSec, 0.15f, 0.3f,
                                                    0.0f, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                                    0.966f, 0.9993f, ppq, bpm, rateBeats, true);
            const float gNew = engNew.processSampleWithSyncTime(DuckingEngine::TriggerMode::Sync, DuckingEngine::DetectType::OneShot,
                                                                 kDepth, 0.002f, kHoldSec, 0.15f, 0.3f,
                                                                 0.0f, kThresholdLinear, kHysteresisLinear, kThresholdDb,
                                                                 0.966f, 0.9993f,
                                                                 phaseInBeats * secondsPerBeat, cycleDurationSec, true);
            maxDiff = std::max(maxDiff, std::abs(gRef - gNew));

            ppq += ppqAdvance;
            phaseInBeats += ppqAdvance;
            if (phaseInBeats >= rateBeats)
                phaseInBeats -= rateBeats;
        }

        if (maxDiff > 1e-3f)
        {
            std::cerr << "FAILED: sync time equivalence ppqStart=" << ppqStart
                      << " maxDiff=" << maxDiff << std::endl;
            std::exit(1);
        }
    }

    std::cout << "  [OK] sync time equivalence (fmod vs phase wrap, incl. negative ppq)\n";
}

void testSidechainFilters192k()
{
    // SC HPF at its 20 Hz lower limit and 192 kHz: the double-precision
    // biquad must block DC without drift and pass 100 Hz.
    constexpr double sr = 192000.0;
    DuckingEngine eng;
    eng.prepare(sr, 512);
    eng.updateSidechainFilters(20.0f, 20000.0f);

    juce::AudioBuffer<float> buf(2, 512);

    // DC input for 1 s: output decays to ~0 and stays finite
    float lastOut = 1.0f;
    for (int block = 0; block < 375; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            buf.setSample(0, i, 1.0f);
            buf.setSample(1, i, 1.0f);
        }
        eng.filterSidechainBuffer(buf, 512);
        lastOut = buf.getSample(0, 511);
        CHECK(std::isfinite(lastOut));
    }
    CHECK(std::abs(lastOut) < 1e-3f);

    // 100 Hz passes the 20 Hz HPF; 5 Hz is strongly attenuated
    auto measureRmsRatio = [&](float freqHz) {
        eng.reset();
        eng.updateSidechainFilters(20.0f, 20000.0f);
        double sumSqOut = 0.0;
        long count = 0;
        double phase = 0.0;
        const double phaseStep = 2.0 * 3.14159265358979323846 * freqHz / sr;
        for (int block = 0; block < 375; ++block) // 1 s
        {
            for (int i = 0; i < 512; ++i)
            {
                const float s = 0.5f * static_cast<float>(std::sin(phase));
                phase += phaseStep;
                buf.setSample(0, i, s);
                buf.setSample(1, i, s);
            }
            eng.filterSidechainBuffer(buf, 512);
            if (block >= 188) // steady state only
            {
                for (int i = 0; i < 512; ++i)
                {
                    const float o = buf.getSample(0, i);
                    CHECK(std::isfinite(o));
                    sumSqOut += o * o;
                    ++count;
                }
            }
        }
        const double inRms = 0.5 / std::sqrt(2.0);
        return std::sqrt(sumSqOut / static_cast<double>(count)) / inRms;
    };

    CHECK(measureRmsRatio(100.0f) > 0.95);
    CHECK(measureRmsRatio(5.0f) < 0.1);

    std::cout << "  [OK] sidechain filters at 192 kHz (20 Hz HPF: DC blocked, 100 Hz passes)\n";
}
} // namespace

void testCurveLutClamp()
{
    // §3.3: out-of-range direct calls must clamp instead of reading
    // outside the 64x256 table. Clamped calls equal the boundary calls.
    checkNear(DuckingEngine::curveLut(2.0f, 5.0f), DuckingEngine::curveLut(1.0f, 4.0f), 1e-6f, "curveLut high clamp");
    checkNear(DuckingEngine::curveLut(-0.5f, 0.0f), DuckingEngine::curveLut(0.0f, 1.0f), 1e-6f, "curveLut low clamp");
    checkNear(DuckingEngine::curveLut(0.5f, 9.0f), DuckingEngine::curveLut(0.5f, 4.0f), 1e-6f, "curveLut power clamp");
    checkNear(DuckingEngine::curveLut(-2.0f, 2.0f), DuckingEngine::curveLut(0.0f, 2.0f), 1e-6f, "curveLut x clamp");
    // In-range calls are unchanged: x^power at the grid points.
    checkNear(DuckingEngine::curveLut(1.0f, 1.0f), 1.0f, 1e-4f, "curveLut(1,1)");
    checkNear(DuckingEngine::curveLut(0.0f, 4.0f), 0.0f, 1e-4f, "curveLut(0,4)");
    CHECK(std::isfinite(DuckingEngine::curveLut(100.0f, -100.0f)));
}

int main()
{
    std::cout << "Running DuckingEngineTest...\n";

    testEnvelopeShape();
    testSyncPhase();
    testSyncPeriodBoundary();
    testCurveDirectionConsistency();
    testOneShotRetriggerGuard();
    testSidechainFilters();
    testApplyCurveLut();
    testSyncTimeEquivalence();
    testSidechainFilters192k();
    testCurveLutClamp();

    std::cout << "All DuckingEngineTest checks PASSED.\n";
    return 0;
}
