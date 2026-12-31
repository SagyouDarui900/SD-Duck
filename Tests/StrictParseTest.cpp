// SD-Duck StrictParse tests (plain CHECK-macro executable + CTest).
// Covers §3.2: unit-less input is plain Hz (no x1000 bug), exact
// suffixes "kHz"/"k"/"Hz" multiply as expected, invalid input returns
// the fallback (the editor passes the slider's current value), and a
// bare "k" inside another word does not multiply.
#include <cmath>
#include <cstdlib>
#include <iostream>

#include "StrictParse.h"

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
constexpr double kFallback = -1234.5;

void checkNear(double actual, double expected, const char* what)
{
    if (std::abs(actual - expected) > 1e-9)
    {
        std::cerr << "FAILED: " << what << " actual=" << actual
                  << " expected=" << expected << std::endl;
        std::exit(1);
    }
}
} // namespace

int main()
{
    std::cout << "Running StrictParseTest...\n";

    using namespace sdduck;

    // parseFreqValue: unit-less input is plain Hz.
    checkNear(parseFreqValue("500", kFallback), 500.0, "freq 500");
    checkNear(parseFreqValue("80", kFallback), 80.0, "freq 80");
    checkNear(parseFreqValue(" 500 ", kFallback), 500.0, "freq padded 500");
    checkNear(parseFreqValue("0", kFallback), 0.0, "freq 0");
    // Exact suffixes.
    checkNear(parseFreqValue("1.5 kHz", kFallback), 1500.0, "freq 1.5 kHz");
    checkNear(parseFreqValue("2k", kFallback), 2000.0, "freq 2k");
    checkNear(parseFreqValue("2K", kFallback), 2000.0, "freq 2K");
    checkNear(parseFreqValue("250Hz", kFallback), 250.0, "freq 250Hz");
    checkNear(parseFreqValue("250 Hz", kFallback), 250.0, "freq 250 Hz");
    checkNear(parseFreqValue("1.5KHz", kFallback), 1500.0, "freq 1.5KHz");
    // Invalid input returns the fallback (editor: current value).
    checkNear(parseFreqValue("abc", kFallback), kFallback, "freq abc");
    checkNear(parseFreqValue("", kFallback), kFallback, "freq empty");
    checkNear(parseFreqValue("1kilo", kFallback), kFallback, "freq 1kilo");
    checkNear(parseFreqValue("k", kFallback), kFallback, "freq k");
    checkNear(parseFreqValue("1.2.3", kFallback), kFallback, "freq 1.2.3");
    checkNear(parseFreqValue("12x", kFallback), kFallback, "freq 12x");

    // parseStandardValue with the units the editor formatters display.
    checkNear(parseStandardValue("80", "%", kFallback), 80.0, "std 80");
    checkNear(parseStandardValue("80 %", "%", kFallback), 80.0, "std 80 %");
    checkNear(parseStandardValue("12.5 ms", "ms", kFallback), 12.5, "std 12.5 ms");
    checkNear(parseStandardValue("-18 dB", "dB", kFallback), -18.0, "std -18 dB");
    checkNear(parseStandardValue("abc", "%", kFallback), kFallback, "std abc");
    checkNear(parseStandardValue("80 xyz", "%", kFallback), kFallback, "std 80 xyz");

    // Building blocks the editor's parseStandardUnitValue uses.
    CHECK(tryParseDouble("90").value_or(kFallback) == 90.0);
    CHECK(tryParseDoubleWithSuffix("90 %", "%").value_or(kFallback) == 90.0);
    CHECK(tryParseDoubleWithSuffix("90 ms", "ms").value_or(kFallback) == 90.0);
    CHECK(tryParseDoubleWithSuffix("90 dB", "dB").value_or(kFallback) == 90.0);
    CHECK(! tryParseDouble("90 %").has_value());
    CHECK(! tryParseDouble("abc").has_value());

    std::cout << "All StrictParseTest checks PASSED.\n";
    return 0;
}
