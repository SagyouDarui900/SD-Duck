// SD-Duck processor end-to-end tests (JUCE console app + CTest).
// Covers: state save/restore (parameters), legacy theme properties in
// old session states (ignored on load), non-finite input guard in
// processBlock, chunked processing of oversized blocks without heap
// reallocation, Mix smoothing, sidechain bus handling.
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <string>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

#include "../Source/PluginProcessor.h"

// ---------------------------------------------------------------------------
// Allocation counting for the no-reallocation test.
// JUCE AudioBuffer allocates through malloc/realloc (HeapBlock), which the
// GNU linker wraps when SDUCK_WRAP_MALLOC_COUNT is defined (see CMakeLists).
// C++ operator new is counted by replacing it here. Counting is only active
// while g_countAllocs is true (around the measured processBlock call).
// ---------------------------------------------------------------------------
#if defined(SDUCK_WRAP_MALLOC_COUNT)
extern "C" void* __real_malloc(std::size_t size);
#endif

namespace
{
std::atomic<long long> g_newCount{0};
std::atomic<long long> g_mallocCount{0};
std::atomic<bool> g_countAllocs{false};

void noteNewAlloc() noexcept
{
    if (g_countAllocs.load(std::memory_order_relaxed))
        g_newCount.fetch_add(1, std::memory_order_relaxed);
}

void* countedMalloc(std::size_t size) noexcept
{
#if defined(SDUCK_WRAP_MALLOC_COUNT)
    return ::__real_malloc(size);
#else
    return std::malloc(size);
#endif
}
} // namespace

void* operator new(std::size_t size)
{
    noteNewAlloc();
    void* p = countedMalloc(size == 0 ? 1 : size);
    if (p == nullptr)
        throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size)
{
    return operator new(size);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    try
    {
        return operator new(size);
    }
    catch (...)
    {
        return nullptr;
    }
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return operator new(size, std::nothrow);
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    noteNewAlloc();
    std::size_t align = static_cast<std::size_t>(alignment);
    if (align < sizeof(void*))
        align = sizeof(void*);
    void* p = nullptr;
#if defined(_MSC_VER)
    p = _aligned_malloc(size == 0 ? 1 : size, align);
#else
    if (posix_memalign(&p, align, size == 0 ? 1 : size) != 0)
        p = nullptr;
#endif
    if (p == nullptr)
        throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return operator new(size, alignment);
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

void operator delete(void* p, std::align_val_t) noexcept
{
#if defined(_MSC_VER)
    _aligned_free(p);
#else
    std::free(p);
#endif
}

void operator delete[](void* p, std::align_val_t alignment) noexcept
{
    operator delete(p, alignment);
}

void operator delete(void* p, std::size_t, std::align_val_t alignment) noexcept
{
    operator delete(p, alignment);
}

void operator delete[](void* p, std::size_t, std::align_val_t alignment) noexcept
{
    operator delete(p, alignment);
}

#if defined(SDUCK_WRAP_MALLOC_COUNT)
extern "C"
{
void* __real_malloc(std::size_t size);
void* __real_calloc(std::size_t num, std::size_t size);
void* __real_realloc(void* ptr, std::size_t size);

void* __wrap_malloc(std::size_t size)
{
    if (g_countAllocs.load(std::memory_order_relaxed))
        g_mallocCount.fetch_add(1, std::memory_order_relaxed);
    return __real_malloc(size);
}

void* __wrap_calloc(std::size_t num, std::size_t size)
{
    if (g_countAllocs.load(std::memory_order_relaxed))
        g_mallocCount.fetch_add(1, std::memory_order_relaxed);
    return __real_calloc(num, size);
}

void* __wrap_realloc(void* ptr, std::size_t size)
{
    if (g_countAllocs.load(std::memory_order_relaxed))
        g_mallocCount.fetch_add(1, std::memory_order_relaxed);
    return __real_realloc(ptr, size);
}
} // extern "C"
#endif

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

void setParam(SDDuckAudioProcessor& proc, const char* id, float plainVal)
{
    auto* p = proc.getAPVTS().getParameter(id);
    CHECK(p != nullptr);
    p->setValueNotifyingHost(p->convertTo0to1(plainVal));
}

float getPlain(SDDuckAudioProcessor& proc, const char* id)
{
    auto* p = proc.getAPVTS().getParameter(id);
    CHECK(p != nullptr);
    return p->convertFrom0to1(p->getValue());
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

void testStateSaveRestore()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "depth", 50.0f);
    setParam(proc, "threshold", -24.0f);
    setParam(proc, "attack", 5.0f);
    setParam(proc, "split_enabled", 1.0f);
    setParam(proc, "split_freq", 200.0f);
    setParam(proc, "mix", 75.0f);

    juce::MemoryBlock state;
    proc.getStateInformation(state);
    CHECK(state.getSize() > 0);

    SDDuckAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    checkNear(getPlain(proc2, "mode"), 1.0f, 0.01f, "mode restore");
    checkNear(getPlain(proc2, "depth"), 50.0f, 0.1f, "depth restore");
    checkNear(getPlain(proc2, "threshold"), -24.0f, 0.1f, "threshold restore");
    checkNear(getPlain(proc2, "attack"), 5.0f, 0.1f, "attack restore");
    checkNear(getPlain(proc2, "split_enabled"), 1.0f, 0.01f, "split_enabled restore");
    checkNear(getPlain(proc2, "split_freq"), 200.0f, 0.5f, "split_freq restore");
    checkNear(getPlain(proc2, "mix"), 75.0f, 0.1f, "mix restore");

    // A/B slot state is reset on state load: after loading, the A/B button
    // must not switch back to the pre-load session state.
    proc2.toggleAB();
    CHECK(proc2.isSlotBActive());
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(!proc2.isSlotBActive());

    std::cout << "  [OK] state save/restore (parameters)\n";
}

void testLegacyThemeProperty()
{
    // Old sessions may carry a themeId or isLightTheme property (theme
    // selection was removed in the SD-EQ standard unification). Loading
    // such a state must still restore the parameters and must not fail;
    // the theme properties are simply ignored.
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "depth", 50.0f);

    // State carrying a themeId property (old format)
    auto state = proc.getAPVTS().copyState();
    state.setProperty("themeId", 3, nullptr);
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(*xml, block);

    SDDuckAudioProcessor proc2;
    proc2.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    checkNear(getPlain(proc2, "mode"), 1.0f, 0.01f, "mode restore with legacy themeId");
    checkNear(getPlain(proc2, "depth"), 50.0f, 0.1f, "depth restore with legacy themeId");

    // Even older format: no themeId, isLightTheme instead
    state.removeProperty("themeId", nullptr);
    state.setProperty("isLightTheme", false, nullptr);
    xml = std::unique_ptr<juce::XmlElement>(state.createXml());
    block.reset();
    juce::AudioProcessor::copyXmlToBinary(*xml, block);

    SDDuckAudioProcessor proc3;
    proc3.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    checkNear(getPlain(proc3, "mode"), 1.0f, 0.01f, "mode restore with legacy isLightTheme");
    checkNear(getPlain(proc3, "depth"), 50.0f, 0.1f, "depth restore with legacy isLightTheme");

    std::cout << "  [OK] legacy theme properties ignored on state load\n";
}

void testNonFiniteInputGuard()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer(4, 512);
    juce::MidiBuffer midi;

    // Sync mode (default): main input has NaN samples, sidechain has inf
    for (int i = 0; i < 512; ++i)
    {
        buffer.setSample(0, i, 0.5f);
        buffer.setSample(1, i, 0.5f);
        buffer.setSample(2, i, std::numeric_limits<float>::infinity());
        buffer.setSample(3, i, std::numeric_limits<float>::infinity());
    }
    buffer.setSample(0, 10, std::numeric_limits<float>::quiet_NaN());
    buffer.setSample(1, 100, std::numeric_limits<float>::quiet_NaN());
    buffer.setSample(0, 200, -std::numeric_limits<float>::infinity());

    proc.processBlock(buffer, midi);

    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < 512; ++i)
        {
            CHECK(std::isfinite(buffer.getSample(ch, i)));
        }
    }
    // Clean samples pass through at gain 1.0 (not playing -> target gain 1.0)
    checkNear(buffer.getSample(0, 0), 0.5f, 0.01f, "clean sample passes through");
    // NaN / inf inputs became silence, not NaN
    checkNear(buffer.getSample(0, 10), 0.0f, 0.001f, "NaN input silenced");
    checkNear(buffer.getSample(0, 200), 0.0f, 0.001f, "inf input silenced");

    // Audio / Follow mode: NaN in the sidechain used to poison the envelope
    // follower (it never recovers, since all comparisons with NaN are false).
    // With the guard the sidechain reads as silence and the gain stays at 1.0.
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "threshold", -18.0f);
    proc.prepareToPlay(kSampleRate, 512); // エンジンの状態をリセットする

    for (int i = 0; i < 512; ++i)
    {
        buffer.setSample(0, i, 0.5f);
        buffer.setSample(1, i, 0.5f);
        buffer.setSample(2, i, std::numeric_limits<float>::quiet_NaN());
        buffer.setSample(3, i, std::numeric_limits<float>::quiet_NaN());
    }
    proc.processBlock(buffer, midi);
    for (int ch = 0; ch < 2; ++ch)
    {
        for (int i = 0; i < 512; ++i)
        {
            CHECK(std::isfinite(buffer.getSample(ch, i)));
        }
    }
    checkNear(buffer.getSample(0, 0), 0.5f, 0.01f, "follow mode output finite after NaN sidechain");

    // A second block with a clean, loud sidechain still ducks (the follower
    // was not poisoned by the previous NaN block)
    for (int i = 0; i < 512; ++i)
    {
        buffer.setSample(0, i, 0.5f);
        buffer.setSample(1, i, 0.5f);
        buffer.setSample(2, i, 0.9f);
        buffer.setSample(3, i, 0.9f);
    }
    float minOut = 1.0f;
    for (int block = 0; block < 10; ++block)
    {
        proc.processBlock(buffer, midi);
        for (int i = 0; i < 512; ++i)
            minOut = std::min(minOut, std::abs(buffer.getSample(0, i)));
        for (int i = 0; i < 512; ++i)
        {
            buffer.setSample(0, i, 0.5f);
            buffer.setSample(1, i, 0.5f);
            buffer.setSample(2, i, 0.9f);
            buffer.setSample(3, i, 0.9f);
        }
    }
    CHECK(minOut < 0.2f); // depth 80% -> ducked toward 0.1

    std::cout << "  [OK] non-finite input guard (sync + audio/follow, no follower poisoning)\n";
}
void checkLayoutNoOverlap(juce::AudioProcessorEditor& editor, int w, int h)
{
    editor.setSize(w, h);
    const auto bounds = editor.getLocalBounds();
    const int n = editor.getNumChildComponents();
    CHECK(n > 0);
    for (int i = 0; i < n; ++i)
    {
        const auto* c = editor.getChildComponent(i);
        if (!c->isVisible())
            continue;
        const auto cb = c->getBounds();
        CHECK(bounds.contains(cb));
        if (dynamic_cast<const juce::ResizableCornerComponent*>(c) != nullptr)
            continue;
        // comboTimebase / Max GR label sit on top of the visualizer's
        // bottom strip by design (SD-Verb layout), so pairs involving
        // the visualizer are exempt from the overlap check.
        const bool cIsVisualizer = (c->getName() == "visualizer");
        for (int j = i + 1; j < n; ++j)
        {
            const auto* c2 = editor.getChildComponent(j);
            if (!c2->isVisible() || dynamic_cast<const juce::ResizableCornerComponent*>(c2) != nullptr)
                continue;
            if (cIsVisualizer || c2->getName() == "visualizer")
                continue;
            if (cb.intersects(c2->getBounds()))
            {
                std::cerr << "OVERLAP at " << w << "x" << h << ": child " << i << " "
                          << cb.toString() << " vs child " << j << " "
                          << c2->getBounds().toString() << std::endl;
                std::exit(1);
            }
        }
    }
}

juce::Component* findChildByText(juce::Component& parent, const juce::String& text)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i)
    {
        auto* c = parent.getChildComponent(i);
        if (auto* lbl = dynamic_cast<juce::Label*>(c))
        {
            if (lbl->getText() == text)
                return lbl;
        }
        if (auto* found = findChildByText(*c, text))
            return found;
    }
    return nullptr;
}

juce::Slider* findSliderById(juce::Component& parent, const juce::String& id)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i)
    {
        auto* c = parent.getChildComponent(i);
        if (auto* sl = dynamic_cast<juce::Slider*>(c))
        {
            if (sl->getComponentID() == id)
                return sl;
        }
        if (auto* found = findSliderById(*c, id))
            return found;
    }
    return nullptr;
}

void testEditorLayoutAndModeSwitch()
{
    // Slim-header editor: 800x600 base, fixed aspect, up to 1600x1200.
    const int sizes[3][2] = { { 800, 600 }, { 1600, 1200 }, { 600, 450 } };

    // Sync mode (default): Rate combo visible, Threshold knob disabled.
    {
        SDDuckAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc.createEditor());
        CHECK(editor != nullptr);
        CHECK(editor->getWidth() == 800 && editor->getHeight() == 600);

        for (int s = 0; s < 3; ++s)
            checkLayoutNoOverlap(*editor, sizes[s][0], sizes[s][1]);

        CHECK(findChildByText(*editor, "THRESHOLD") != nullptr);
        CHECK(findChildByText(*editor, "VEL SENS") == nullptr);
        auto* threshSlider = findSliderById(*editor, "threshold");
        CHECK(threshSlider != nullptr);
        CHECK(!threshSlider->isEnabled()); // Sync mode: Threshold disabled
        editor.reset();
    }

    // Audio mode: Detect combo visible, Threshold + SC filters enabled.
    {
        SDDuckAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setParam(proc, "mode", 1.0f); // Audio
        auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc.createEditor());
        CHECK(editor != nullptr);
        for (int s = 0; s < 3; ++s)
            checkLayoutNoOverlap(*editor, sizes[s][0], sizes[s][1]);

        CHECK(findChildByText(*editor, "THRESHOLD") != nullptr);
        auto* threshSlider = findSliderById(*editor, "threshold");
        CHECK(threshSlider != nullptr);
        CHECK(threshSlider->isEnabled());
        auto* hpfSlider = findSliderById(*editor, "sc_hpf");
        CHECK(hpfSlider != nullptr);
        CHECK(hpfSlider->isEnabled());
        editor.reset();
    }

    // MIDI mode: Note combo visible, shared knob becomes Vel Sens.
    {
        SDDuckAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        setParam(proc, "mode", 2.0f); // MIDI
        auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc.createEditor());
        CHECK(editor != nullptr);
        for (int s = 0; s < 3; ++s)
            checkLayoutNoOverlap(*editor, sizes[s][0], sizes[s][1]);

        CHECK(findChildByText(*editor, "VEL SENS") != nullptr);
        CHECK(findChildByText(*editor, "THRESHOLD") == nullptr);
        auto* velSlider = findSliderById(*editor, "midi_vel_sens");
        CHECK(velSlider != nullptr);
        CHECK(velSlider->isEnabled());
        editor.reset();
    }

    std::cout << "  [OK] editor layout (800x600 / 1600x1200 / 600x450) and mode switch (Sync/Audio/MIDI)\n";
}

void testEditorPaints()
{
    // §3.4: the new header paint path must run at base and minimum
    // size without crashing (paint() is not exercised by the layout
    // test, which only resizes). Rendering to an Image needs no window.
    // NOTE: the images use SoftwareImageType explicitly. The 4-arg
    // juce::Image ctor uses NativeImageType, which on Windows creates
    // a Direct2D-backed bitmap; in headless CI no Graphics write lands
    // in its readable buffer (every pixel stays at the cleared black,
    // including a red marker drawn directly with the Graphics), so the
    // pixel check below fails even though paint() itself is correct.
    // A software image keeps the rendering on the CPU on all platforms.
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc.createEditor());
    CHECK(editor != nullptr);
    {
        juce::Image image(juce::Image::RGB, 800, 600, true, juce::SoftwareImageType());
        juce::Graphics g(image);
        editor->paint(g);
    }
    editor->setSize(600, 450);
    {
        juce::Image image(juce::Image::RGB, 600, 450, true, juce::SoftwareImageType());
        juce::Graphics g(image);
        editor->paint(g);
    }
    // The header is orange (sidebarBg #FF9800): a pixel inside the
    // header, clear of the title/readouts/tag, must be that colour.
    // (630, 21) is between the SC box end (610) and the spec tag start
    // (660); the old (400, 21) was inside the DEPTH value box.
    juce::Image image(juce::Image::RGB, 800, 600, true, juce::SoftwareImageType());
    juce::Graphics g(image);
    editor->setSize(800, 600);
    editor->paint(g);
    CHECK(image.getPixelAt(630, 21) == juce::Colour(0xFFFF9800));

    std::cout << "  [OK] editor paint (800x600 / 600x450) runs and the header is drawn\n";
}

void testEditorStateRestore()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "depth", 50.0f);
    juce::MemoryBlock savedState;
    proc.getStateInformation(savedState);

    SDDuckAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc2.createEditor());
    CHECK(editor != nullptr);
    proc2.setStateInformation(savedState.getData(), static_cast<int>(savedState.getSize()));
    checkNear(getPlain(proc2, "mode"), 1.0f, 0.01f, "mode restore with open editor");
    checkNear(getPlain(proc2, "depth"), 50.0f, 0.1f, "depth restore with open editor");
    editor.reset();

    std::cout << "  [OK] state restore with open editor\n";
}
void fillSineBlock(juce::AudioBuffer<float>& buffer, double sampleRate, double startPhaseMain, double startPhaseSc)
{
    const int n = buffer.getNumSamples();
    for (int i = 0; i < n; ++i)
    {
        const float mainS = 0.5f * static_cast<float>(std::sin(startPhaseMain + 2.0 * 3.141592653589793 * 100.0 * i / sampleRate));
        const float scS = 0.9f * static_cast<float>(std::sin(startPhaseSc + 2.0 * 3.141592653589793 * 50.0 * i / sampleRate));
        buffer.setSample(0, i, mainS);
        buffer.setSample(1, i, 0.8f * mainS);
        if (buffer.getNumChannels() >= 4)
        {
            buffer.setSample(2, i, scS);
            buffer.setSample(3, i, scS);
        }
    }
}

void testLargeBlockNoReallocation()
{
    // prepareToPlay(48000, 512) records preparedBlockSize = 8192. A 16384
    // sample block with Split on and a 4-channel sidechain must be handled
    // in chunks without any heap allocation (operator new + malloc counts)
    // and without the internal buffers changing size or address.
    SDDuckAudioProcessor proc;
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "split_enabled", 1.0f);
    setParam(proc, "split_freq", 120.0f);
    setParam(proc, "mix", 50.0f);
    setParam(proc, "channel_mode", 1.0f); // Mid Only
    proc.prepareToPlay(48000.0, 512);
    CHECK(proc.getPreparedBlockSize() == 8192);
    CHECK(proc.getFilteredScNumSamplesForTest() == 8192);
    CHECK(proc.getCrossoverLowNumSamplesForTest() == 8192);

    juce::AudioBuffer<float> buffer(4, 16384);
    juce::MidiBuffer midi;

    // Warm-up block (settles filter state and any lazy initialisation)
    fillSineBlock(buffer, 48000.0, 0.0, 0.0);
    proc.processBlock(buffer, midi);

    const float* scPtrBefore = proc.getFilteredScDataForTest();
    const float* lowPtrBefore = proc.getCrossoverLowDataForTest();

    fillSineBlock(buffer, 48000.0, 1.0, 2.0);
    g_newCount.store(0, std::memory_order_relaxed);
    g_mallocCount.store(0, std::memory_order_relaxed);
    g_countAllocs.store(true, std::memory_order_relaxed);
    proc.processBlock(buffer, midi);
    g_countAllocs.store(false, std::memory_order_relaxed);

    const long long newAllocs = g_newCount.load(std::memory_order_relaxed);
    const long long mallocAllocs = g_mallocCount.load(std::memory_order_relaxed);
    if (newAllocs != 0 || mallocAllocs != 0)
    {
        std::cerr << "FAILED: allocations during 16384-sample processBlock: new=" << newAllocs
                  << " malloc=" << mallocAllocs << std::endl;
        std::exit(1);
    }
    CHECK(proc.getFilteredScDataForTest() == scPtrBefore);
    CHECK(proc.getCrossoverLowDataForTest() == lowPtrBefore);
    CHECK(proc.getFilteredScNumSamplesForTest() == 8192);
    CHECK(proc.getCrossoverLowNumSamplesForTest() == 8192);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 16384; ++i)
            CHECK(std::isfinite(buffer.getSample(ch, i)));

    // SC Listen path must not allocate either
    setParam(proc, "sc_listen", 1.0f);
    fillSineBlock(buffer, 48000.0, 3.0, 4.0);
    proc.processBlock(buffer, midi); // warm-up for the listen path
    fillSineBlock(buffer, 48000.0, 5.0, 6.0);
    g_newCount.store(0, std::memory_order_relaxed);
    g_mallocCount.store(0, std::memory_order_relaxed);
    g_countAllocs.store(true, std::memory_order_relaxed);
    proc.processBlock(buffer, midi);
    g_countAllocs.store(false, std::memory_order_relaxed);
    CHECK(g_newCount.load(std::memory_order_relaxed) == 0);
    CHECK(g_mallocCount.load(std::memory_order_relaxed) == 0);
    setParam(proc, "sc_listen", 0.0f);

    std::cout << "  [OK] 16384-sample block, Split on, 4ch: no heap allocation\n";
}

void configureChunkTestProcessor(SDDuckAudioProcessor& proc, double sampleRate)
{
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "split_enabled", 1.0f);
    setParam(proc, "split_freq", 120.0f);
    setParam(proc, "mix", 60.0f);
    setParam(proc, "channel_mode", 1.0f); // Mid Only
    setParam(proc, "threshold", -18.0f);
    setParam(proc, "depth", 80.0f);
    proc.prepareToPlay(sampleRate, 512);
}

void testChunkedEqualsBlocked()
{
    // One 16384-sample block (2 chunks of 8192) must produce the same
    // output as 32 blocks of 512 samples with identical input and state.
    constexpr double sr = 48000.0;
    SDDuckAudioProcessor procChunked;
    SDDuckAudioProcessor procBlocked;
    configureChunkTestProcessor(procChunked, sr);
    configureChunkTestProcessor(procBlocked, sr);

    juce::MidiBuffer midi;

    // Identical warm-up so filter state, crossover smoothing and the Mix
    // smoother are in the same state for both processors
    for (int block = 0; block < 40; ++block)
    {
        juce::AudioBuffer<float> warmA(4, 512);
        juce::AudioBuffer<float> warmB(4, 512);
        fillSineBlock(warmA, sr, block * 0.7, block * 1.3);
        fillSineBlock(warmB, sr, block * 0.7, block * 1.3);
        procChunked.processBlock(warmA, midi);
        procBlocked.processBlock(warmB, midi);
    }

    juce::AudioBuffer<float> big(4, 16384);
    fillSineBlock(big, sr, 10.0, 20.0);
    procChunked.processBlock(big, midi);

    juce::AudioBuffer<float> blockedOut(2, 16384);
    for (int block = 0; block < 32; ++block)
    {
        juce::AudioBuffer<float> small(4, 512);
        // Same samples as the big block: fill with the matching phase offset
        const double phaseMain = 10.0 + 2.0 * 3.141592653589793 * 100.0 * (block * 512) / sr;
        const double phaseSc = 20.0 + 2.0 * 3.141592653589793 * 50.0 * (block * 512) / sr;
        fillSineBlock(small, sr, phaseMain, phaseSc);
        procBlocked.processBlock(small, midi);
        blockedOut.copyFrom(0, block * 512, small, 0, 0, 512);
        blockedOut.copyFrom(1, block * 512, small, 1, 0, 512);
    }

    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 16384; ++i)
            maxDiff = std::max(maxDiff, std::abs(big.getSample(ch, i) - blockedOut.getSample(ch, i)));

    if (maxDiff > 1e-4f)
    {
        std::cerr << "FAILED: chunked vs blocked output maxDiff=" << maxDiff << std::endl;
        std::exit(1);
    }

    std::cout << "  [OK] chunked 16384 block equals 32 x 512 blocks (maxDiff=" << maxDiff << ")\n";
}

class FakePlayHead : public juce::AudioPlayHead
{
public:
    double bpm = 120.0;
    double ppq = 0.0;
    bool playing = true;

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        info.setPpqPosition(ppq);
        info.setIsPlaying(playing);
        return info;
    }
};

void testSyncChunkedEqualsBlocked()
{
    // Sync mode: the PPQ position and the cycle phase must be handled in
    // absolute sample positions across chunk boundaries. One 16384 block
    // starting mid-cycle (ppq 0.37, 1/16 rate = 0.25 beats per cycle)
    // must match 32 blocks of 512 with the playhead advanced per block.
    constexpr double sr = 48000.0;
    constexpr double bpm = 120.0;
    const double ppqPerBlock = (bpm / 60.0) * (512.0 / sr);

    auto configure = [](SDDuckAudioProcessor& proc, FakePlayHead& head) {
        setParam(proc, "mode", 0.0f); // Sync
        setParam(proc, "sync_rate", 4.0f); // 1/16
        setParam(proc, "split_enabled", 1.0f);
        setParam(proc, "split_freq", 120.0f);
        setParam(proc, "mix", 100.0f);
        setParam(proc, "depth", 80.0f);
        setParam(proc, "attack", 2.0f);
        setParam(proc, "hold", 20.0f);
        setParam(proc, "release", 150.0f);
        proc.setPlayHead(&head);
        proc.prepareToPlay(sr, 512);
    };

    FakePlayHead headChunked;
    FakePlayHead headBlocked;
    SDDuckAudioProcessor procChunked;
    SDDuckAudioProcessor procBlocked;
    configure(procChunked, headChunked);
    configure(procBlocked, headBlocked);

    juce::MidiBuffer midi;

    // Warm-up with the playhead advancing identically for both
    for (int block = 0; block < 20; ++block)
    {
        juce::AudioBuffer<float> warmA(4, 512);
        juce::AudioBuffer<float> warmB(4, 512);
        fillSineBlock(warmA, sr, block * 0.7, block * 1.3);
        fillSineBlock(warmB, sr, block * 0.7, block * 1.3);
        headChunked.ppq = block * ppqPerBlock;
        headBlocked.ppq = block * ppqPerBlock;
        procChunked.processBlock(warmA, midi);
        procBlocked.processBlock(warmB, midi);
    }

    const double ppqStart = 20.0 * ppqPerBlock + 0.37;
    juce::AudioBuffer<float> big(4, 16384);
    fillSineBlock(big, sr, 10.0, 20.0);
    headChunked.ppq = ppqStart;
    procChunked.processBlock(big, midi);

    juce::AudioBuffer<float> blockedOut(2, 16384);
    for (int block = 0; block < 32; ++block)
    {
        juce::AudioBuffer<float> small(4, 512);
        const double phaseMain = 10.0 + 2.0 * 3.141592653589793 * 100.0 * (block * 512) / sr;
        const double phaseSc = 20.0 + 2.0 * 3.141592653589793 * 50.0 * (block * 512) / sr;
        fillSineBlock(small, sr, phaseMain, phaseSc);
        headBlocked.ppq = ppqStart + block * ppqPerBlock;
        procBlocked.processBlock(small, midi);
        blockedOut.copyFrom(0, block * 512, small, 0, 0, 512);
        blockedOut.copyFrom(1, block * 512, small, 1, 0, 512);
    }

    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 16384; ++i)
            maxDiff = std::max(maxDiff, std::abs(big.getSample(ch, i) - blockedOut.getSample(ch, i)));

    if (maxDiff > 1e-3f)
    {
        std::cerr << "FAILED: sync chunked vs blocked maxDiff=" << maxDiff << std::endl;
        std::exit(1);
    }

    // The ducking envelope must actually engage (output dips well below input)
    float minOut = 1.0f;
    for (int i = 0; i < 16384; ++i)
        minOut = std::min(minOut, std::abs(big.getSample(0, i)));
    CHECK(minOut < 0.2f);

    std::cout << "  [OK] sync chunked equals blocked across cycle boundaries (maxDiff=" << maxDiff << ")\n";
}

void testMidiAbsolutePositionInLargeBlock()
{
    // A MIDI note-on at absolute sample 10000 of a 16384 block must trigger
    // the envelope at that position, not at a chunk-relative position.
    SDDuckAudioProcessor proc;
    setParam(proc, "mode", 2.0f); // MIDI
    setParam(proc, "depth", 80.0f);
    setParam(proc, "attack", 2.0f);
    setParam(proc, "hold", 20.0f);
    setParam(proc, "release", 150.0f);
    setParam(proc, "mix", 100.0f);
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer(4, 16384);
    for (int i = 0; i < 16384; ++i)
    {
        buffer.setSample(0, i, 0.5f);
        buffer.setSample(1, i, 0.5f);
        buffer.setSample(2, i, 0.0f);
        buffer.setSample(3, i, 0.0f);
    }

    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(127)), 10000);
    proc.processBlock(buffer, midi);

    // No ducking before the note (in particular not at the 8192 chunk edge)
    checkNear(buffer.getSample(0, 9000), 0.5f, 0.01f, "no duck before MIDI note");
    checkNear(buffer.getSample(0, 9999), 0.5f, 0.01f, "no duck just before MIDI note");

    // The gain starts falling shortly after sample 10000 (2 ms attack +
    // 1 ms output smoothing) and reaches the ducked level during hold
    int firstDip = -1;
    for (int i = 0; i < 16384; ++i)
    {
        if (buffer.getSample(0, i) < 0.45f)
        {
            firstDip = i;
            break;
        }
    }
    CHECK(firstDip >= 10000 && firstDip <= 10200);
    checkNear(buffer.getSample(0, 10500), 0.1f, 0.03f, "ducked during hold after MIDI note");

    std::cout << "  [OK] MIDI note at absolute position 10000 in 16384 block (firstDip=" << firstDip << ")\n";
}

void testMixSmoothing()
{
    // Changing Mix from 100% to 0% must ramp over ~10 ms instead of
    // jumping in one sample (zipper noise).
    SDDuckAudioProcessor proc;
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "threshold", -18.0f);
    setParam(proc, "depth", 80.0f);
    setParam(proc, "mix", 100.0f);
    // Long follower time constants keep the wet level steady (a constant
    // DC sidechain would be removed by the SC HPF, so use a 200 Hz tone)
    setParam(proc, "attack", 50.0f);
    setParam(proc, "release", 1000.0f);
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer(4, 512);
    juce::MidiBuffer midi;
    double scPhase = 0.0;
    auto fillConstant = [&] {
        for (int i = 0; i < 512; ++i)
        {
            const float scS = 0.9f * static_cast<float>(std::sin(scPhase));
            scPhase += 2.0 * 3.141592653589793 * 200.0 / kSampleRate;
            buffer.setSample(0, i, 0.5f);
            buffer.setSample(1, i, 0.5f);
            buffer.setSample(2, i, scS);
            buffer.setSample(3, i, scS);
        }
    };

    // Settle at the ducked wet level (0.5 * 0.2 = 0.1)
    for (int block = 0; block < 40; ++block)
    {
        fillConstant();
        proc.processBlock(buffer, midi);
    }
    checkNear(buffer.getSample(0, 511), 0.1f, 0.03f, "settled wet level at Mix 100%");

    // Switch to Mix 0%: the output must ramp from wet (0.1) to dry (0.5)
    setParam(proc, "mix", 0.0f);
    fillConstant();
    proc.processBlock(buffer, midi);

    CHECK(buffer.getSample(0, 10) < 0.2f); // still near wet, no instant jump
    CHECK(buffer.getSample(0, 500) > 0.45f); // reached dry after ~10 ms (441 samples)

    float maxStep = 0.0f;
    for (int i = 1; i < 512; ++i)
    {
        const float step = std::abs(buffer.getSample(0, i) - buffer.getSample(0, i - 1));
        maxStep = std::max(maxStep, step);
        // Monotonic ramp (small epsilon for the envelope follower ripple)
        CHECK(buffer.getSample(0, i) >= buffer.getSample(0, i - 1) - 0.002f);
    }
    CHECK(maxStep < 0.01f);

    std::cout << "  [OK] Mix smoothing (10 ms ramp, maxStep=" << maxStep << ")\n";
}

void testSidechainBusDisabled()
{
    // With the sidechain bus disabled, getBusBuffer returns an empty bus
    // and the main signal must pass unducked; re-enabling the bus restores
    // sidechain ducking.
    SDDuckAudioProcessor proc;
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "threshold", -18.0f);
    setParam(proc, "depth", 80.0f);

    auto layout = proc.getBusesLayout();
    layout.inputBuses.set(1, juce::AudioChannelSet::disabled());
    CHECK(proc.setBusesLayout(layout));
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer2(2, 512);
    juce::MidiBuffer midi;
    for (int block = 0; block < 10; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            buffer2.setSample(0, i, 0.5f);
            buffer2.setSample(1, i, 0.5f);
        }
        proc.processBlock(buffer2, midi);
    }
    checkNear(buffer2.getSample(0, 511), 0.5f, 0.01f, "no ducking with sidechain bus disabled");

    // Re-enable the sidechain bus: a loud sidechain ducks again
    layout.inputBuses.set(1, juce::AudioChannelSet::stereo());
    CHECK(proc.setBusesLayout(layout));
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer4(4, 512);
    float minOut = 1.0f;
    for (int block = 0; block < 20; ++block)
    {
        for (int i = 0; i < 512; ++i)
        {
            buffer4.setSample(0, i, 0.5f);
            buffer4.setSample(1, i, 0.5f);
            buffer4.setSample(2, i, 0.9f);
            buffer4.setSample(3, i, 0.9f);
        }
        proc.processBlock(buffer4, midi);
        for (int i = 0; i < 512; ++i)
            minOut = std::min(minOut, std::abs(buffer4.getSample(0, i)));
    }
    CHECK(minOut < 0.2f);

    std::cout << "  [OK] sidechain bus disabled/enabled via getBusBuffer\n";
}

void testFactoryPresets()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    // 12 factory programs, all named, all distinct.
    CHECK(proc.getNumPrograms() == 12);
    for (int i = 0; i < proc.getNumPrograms(); ++i)
    {
        const auto name = proc.getProgramName(i);
        CHECK(!name.isEmpty());
        for (int j = 0; j < i; ++j)
            CHECK(proc.getProgramName(j) != name);
    }
    CHECK(proc.getProgramName(0) == "Default");

    // Program 1: Four-on-the-Floor (Sync 1/4, Depth 85%).
    proc.setCurrentProgram(1);
    CHECK(proc.getCurrentProgram() == 1);
    checkNear(getPlain(proc, "mode"), 0.0f, 0.01f, "preset 1 mode Sync");
    checkNear(getPlain(proc, "sync_rate"), 2.0f, 0.01f, "preset 1 rate 1/4");
    checkNear(getPlain(proc, "depth"), 85.0f, 0.1f, "preset 1 depth");

    // Program 2: Short Kick (Attack 1 ms, Hold 5 ms, Release 80 ms).
    proc.setCurrentProgram(2);
    CHECK(proc.getCurrentProgram() == 2);
    checkNear(getPlain(proc, "attack"), 1.0f, 0.1f, "preset 2 attack");
    checkNear(getPlain(proc, "hold"), 5.0f, 0.1f, "preset 2 hold");
    checkNear(getPlain(proc, "release"), 80.0f, 0.1f, "preset 2 release");

    // Out-of-range program numbers are ignored, program unchanged.
    proc.setCurrentProgram(99);
    CHECK(proc.getCurrentProgram() == 2);
    proc.setCurrentProgram(-1);
    CHECK(proc.getCurrentProgram() == 2);

    // A manual edit after applying a preset marks the state Custom
    // (getCurrentProgram() reports 0, same convention as SD-Voice).
    setParam(proc, "depth", 33.0f);
    CHECK(proc.getCurrentProgram() == 0);

    std::cout << "  [OK] factory presets (12 programs, names, apply, range guard, custom)\n";
}

void testBypassResetsAnalysisState()
{
    // One-Shot mode: trigger the envelope, bypass for ~1 s, then
    // un-bypass with a silent sidechain. The gain must be 1.0 on the
    // first sample after bypass: the pre-fix code kept the One-Shot
    // timer, envelope follower and gain from before the bypass, so
    // the output stayed ducked after un-bypass.
    SDDuckAudioProcessor proc;
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 1.0f); // One-Shot
    setParam(proc, "depth", 80.0f);
    setParam(proc, "attack", 2.0f);
    setParam(proc, "hold", 20.0f);
    setParam(proc, "release", 150.0f);
    setParam(proc, "mix", 100.0f);
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer(4, 512);
    juce::MidiBuffer midi;
    auto fill = [&](float mainV, float scV) {
        for (int i = 0; i < 512; ++i)
        {
            buffer.setSample(0, i, mainV);
            buffer.setSample(1, i, mainV);
            buffer.setSample(2, i, scV);
            buffer.setSample(3, i, scV);
        }
    };

    // Trigger the one-shot with a loud sidechain; ~10 ms in, the
    // envelope is in Hold and the output is ducked.
    fill(0.5f, 0.9f);
    proc.processBlock(buffer, midi);
    CHECK(buffer.getSample(0, 511) < 0.3f);

    // Bypass for ~1 s: the output must pass through unprocessed.
    for (int b = 0; b < 86; ++b)
    {
        fill(0.5f, 0.9f);
        proc.processBlockBypassed(buffer, midi);
        checkNear(buffer.getSample(0, 0), 0.5f, 0.001f, "bypass passes through");
        checkNear(buffer.getSample(0, 511), 0.5f, 0.001f, "bypass passes through (end)");
    }

    // Un-bypass with a silent sidechain: full gain immediately.
    fill(0.5f, 0.0f);
    proc.processBlock(buffer, midi);
    checkNear(buffer.getSample(0, 0), 0.5f, 0.02f, "gain restored right after bypass");

    std::cout << "  [OK] processBlockBypassed passes through and resets analysis state\n";
}

void testLookahead()
{
    SDDuckAudioProcessor proc;
    auto* p = proc.getAPVTS().getParameter("lookahead");
    CHECK(p != nullptr);

    // Lookahead applies in Audio mode only (Sync / MIDI envelopes
    // are tied to PPQ / MIDI time, so delaying the main signal
    // there would misalign them).
    setParam(proc, "mode", 1.0f); // Audio
    proc.prepareToPlay(48000.0, 512);
    CHECK(proc.getLatencySamples() == 0); // Off by default

    juce::AudioBuffer<float> buffer(4, 512);
    juce::MidiBuffer midi;
    auto fill = [&](float mainV, float scV) {
        for (int i = 0; i < 512; ++i)
        {
            buffer.setSample(0, i, mainV);
            buffer.setSample(1, i, mainV);
            buffer.setSample(2, i, scV);
            buffer.setSample(3, i, scV);
        }
    };

    // 5 ms at 48 kHz = 240 samples of reported latency.
    // §3.1: setLatencySamples() is deferred to the message thread,
    // so the latency must NOT change synchronously in processBlock().
    p->setValueNotifyingHost(p->convertTo0to1(2.0f));
    fill(0.0f, 0.0f);
    proc.processBlock(buffer, midi);
    CHECK(proc.getLatencySamples() == 0); // still 0: deferred, not applied yet
    proc.flushPendingAsyncUpdates();
    CHECK(proc.getLatencySamples() == 240);

    // Main step with no sidechain (gain 1.0): the output is the
    // input delayed by 240 samples.
    setParam(proc, "mix", 100.0f);
    proc.prepareToPlay(48000.0, 512);
    fill(0.5f, 0.0f);
    proc.processBlock(buffer, midi);
    checkNear(buffer.getSample(0, 0), 0.0f, 0.001f, "lookahead output delayed at start");
    checkNear(buffer.getSample(0, 239), 0.0f, 0.001f, "lookahead output delayed at 239");
    checkNear(buffer.getSample(0, 240), 0.5f, 0.01f, "lookahead output arrives at 240");
    checkNear(buffer.getSample(0, 511), 0.5f, 0.01f, "lookahead output steady");

    // 2 ms at 48 kHz = 96 samples.
    p->setValueNotifyingHost(p->convertTo0to1(1.0f));
    fill(0.0f, 0.0f);
    proc.processBlock(buffer, midi);
    proc.flushPendingAsyncUpdates();
    CHECK(proc.getLatencySamples() == 96);

    // Latency scales with the sample rate: 5 ms at 96 kHz = 480.
    proc.prepareToPlay(96000.0, 512);
    p->setValueNotifyingHost(p->convertTo0to1(2.0f));
    fill(0.0f, 0.0f);
    proc.processBlock(buffer, midi);
    proc.flushPendingAsyncUpdates();
    CHECK(proc.getLatencySamples() == 480);

    // Off again: latency back to 0, no delay.
    p->setValueNotifyingHost(p->convertTo0to1(0.0f));
    fill(0.5f, 0.0f);
    proc.processBlock(buffer, midi);
    proc.flushPendingAsyncUpdates();
    CHECK(proc.getLatencySamples() == 0);
    checkNear(buffer.getSample(0, 0), 0.5f, 0.01f, "lookahead Off passes through immediately");

    // Sync mode never delays, even with lookahead set to 5 ms.
    setParam(proc, "mode", 0.0f); // Sync
    p->setValueNotifyingHost(p->convertTo0to1(2.0f));
    fill(0.5f, 0.0f);
    proc.processBlock(buffer, midi);
    CHECK(proc.getLatencySamples() == 0);
    checkNear(buffer.getSample(0, 0), 0.5f, 0.01f, "sync mode ignores lookahead");

    std::cout << "  [OK] lookahead Off/2ms/5ms with PDC (48k/96k latency, delayed output)\n";
}

void testLookaheadChunkedEqualsBlocked()
{
    // With lookahead on, one 1024-sample block must equal two
    // 512-sample blocks: the delay line state carries across blocks.
    constexpr double sr = 48000.0;
    SDDuckAudioProcessor procA;
    SDDuckAudioProcessor procB;
    auto configure = [](SDDuckAudioProcessor& proc) {
        setParam(proc, "mode", 1.0f); // Audio
        setParam(proc, "sc_detect", 0.0f); // Follow
        setParam(proc, "threshold", -18.0f);
        setParam(proc, "depth", 80.0f);
        setParam(proc, "mix", 100.0f);
        setParam(proc, "lookahead", 2.0f); // 5 ms
        proc.prepareToPlay(sr, 512);
    };
    configure(procA);
    configure(procB);

    juce::MidiBuffer midi;
    juce::AudioBuffer<float> big(4, 1024);
    fillSineBlock(big, sr, 10.0, 20.0);
    procA.processBlock(big, midi);

    juce::AudioBuffer<float> blockedOut(2, 1024);
    for (int block = 0; block < 2; ++block)
    {
        juce::AudioBuffer<float> small(4, 512);
        const double phaseMain = 10.0 + 2.0 * 3.141592653589793 * 100.0 * (block * 512) / sr;
        const double phaseSc = 20.0 + 2.0 * 3.141592653589793 * 50.0 * (block * 512) / sr;
        fillSineBlock(small, sr, phaseMain, phaseSc);
        procB.processBlock(small, midi);
        blockedOut.copyFrom(0, block * 512, small, 0, 0, 512);
        blockedOut.copyFrom(1, block * 512, small, 1, 0, 512);
    }

    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < 1024; ++i)
            maxDiff = std::max(maxDiff, std::abs(big.getSample(ch, i) - blockedOut.getSample(ch, i)));
    if (maxDiff > 1e-4f)
    {
        std::cerr << "FAILED: lookahead chunked vs blocked maxDiff=" << maxDiff << std::endl;
        std::exit(1);
    }

    std::cout << "  [OK] lookahead chunked 1024 equals 2 x 512 blocks (maxDiff=" << maxDiff << ")\n";
}

void testABPersistence()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    setParam(proc, "depth", 50.0f);
    proc.toggleAB(); // slot B active, other slot holds the Depth 50 state
    CHECK(proc.isSlotBActive());
    setParam(proc, "depth", 30.0f); // slot B is now Depth 30

    juce::MemoryBlock state;
    proc.getStateInformation(state);
    CHECK(state.getSize() > 0);

    SDDuckAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    // v2 state restores the other slot and the active slot.
    CHECK(proc2.isSlotBActive());
    checkNear(getPlain(proc2, "depth"), 30.0f, 0.1f, "B depth restore");
    proc2.toggleAB();
    CHECK(!proc2.isSlotBActive());
    checkNear(getPlain(proc2, "depth"), 50.0f, 0.1f, "A depth after toggle back");

    // Legacy state (no schemaVersion, plain APVTS XML): the slots
    // reset exactly as before, so old sessions cannot switch back
    // to a stale slot.
    auto legacy = proc.getAPVTS().copyState();
    std::unique_ptr<juce::XmlElement> xml(legacy.createXml());
    juce::MemoryBlock legacyBlock;
    juce::AudioProcessor::copyXmlToBinary(*xml, legacyBlock);

    SDDuckAudioProcessor proc3;
    proc3.prepareToPlay(kSampleRate, 512);
    proc3.toggleAB();
    CHECK(proc3.isSlotBActive());
    proc3.setStateInformation(legacyBlock.getData(), static_cast<int>(legacyBlock.getSize()));
    CHECK(!proc3.isSlotBActive());

    std::cout << "  [OK] A/B slot persistence (schemaVersion 2) with legacy reset\n";
}

void testSyncPhaseShift()
{
    // Sync 1/4 at 120 BPM: one cycle is 0.5 s = 22050 samples at
    // 44.1 kHz. A positive phase shift moves the envelope earlier
    // relative to the beat grid: with +50% the duck that would
    // start on the beat starts half a cycle early, so at ppq 0 the
    // envelope is mid-cycle and the next onset is 0.25 s later
    // (11025 samples). With +25% the envelope is already in its
    // release at ppq 0, and the next onset is 0.375 s later
    // (16537 samples).
    auto firstDipFrom = [](float phasePct, int startSample) {
        SDDuckAudioProcessor proc;
        FakePlayHead head;
        head.bpm = 120.0;
        head.ppq = 0.0;
        head.playing = true;
        setParam(proc, "mode", 0.0f); // Sync
        setParam(proc, "sync_rate", 2.0f); // 1/4
        setParam(proc, "depth", 80.0f);
        setParam(proc, "attack", 2.0f);
        setParam(proc, "hold", 20.0f);
        setParam(proc, "release", 150.0f);
        setParam(proc, "mix", 100.0f);
        setParam(proc, "sync_phase", phasePct);
        proc.setPlayHead(&head);
        proc.prepareToPlay(kSampleRate, 512);

        juce::MidiBuffer midi;
        const double ppqPerBlock = (120.0 / 60.0) * (512.0 / kSampleRate);
        int globalSample = 0;
        for (int block = 0; block < 60; ++block)
        {
            juce::AudioBuffer<float> buffer(4, 512);
            for (int i = 0; i < 512; ++i)
            {
                buffer.setSample(0, i, 0.5f);
                buffer.setSample(1, i, 0.5f);
                buffer.setSample(2, i, 0.0f);
                buffer.setSample(3, i, 0.0f);
            }
            head.ppq = block * ppqPerBlock;
            proc.processBlock(buffer, midi);
            for (int i = 0; i < 512; ++i)
            {
                if (globalSample + i >= startSample && buffer.getSample(0, i) < 0.45f)
                    return globalSample + i;
            }
            globalSample += 512;
        }
        return -1;
    };

    const int dip0 = firstDipFrom(0.0f, 0);
    CHECK(dip0 >= 0 && dip0 <= 200);
    const int dip50 = firstDipFrom(50.0f, 0);
    CHECK(dip50 >= 11025 && dip50 <= 11300);
    // +25%: the envelope is mid-release at ppq 0 (already ducked),
    // so skip the initial ducked region and find the next onset.
    const int dip25first = firstDipFrom(25.0f, 0);
    CHECK(dip25first >= 0 && dip25first <= 200);
    const int dip25 = firstDipFrom(25.0f, 3000);
    CHECK(dip25 >= 16537 && dip25 <= 16800);

    std::cout << "  [OK] sync phase shift (dip at 0 / +25% / +50%: "
              << dip0 << " / " << dip25 << " / " << dip50 << ")\n";
}

void testKickViewPacket()
{
    // Kick View: the visualizer packets must carry the filtered
    // sidechain peak, so the editor can overlay the SC waveform.
    // With a loud sidechain, at least one packet in the FIFO must
    // show scPeak above 0.4; with a silent sidechain, all packets
    // must show ~0.
    SDDuckAudioProcessor proc;
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "threshold", -18.0f);
    setParam(proc, "depth", 80.0f);
    proc.prepareToPlay(kSampleRate, 512);

    juce::AudioBuffer<float> buffer(4, 512);
    juce::MidiBuffer midi;
    auto fill = [&](float mainV, float scV) {
        for (int i = 0; i < 512; ++i)
        {
            buffer.setSample(0, i, mainV);
            buffer.setSample(1, i, mainV);
            buffer.setSample(2, i, scV);
            buffer.setSample(3, i, scV);
        }
    };

    fill(0.5f, 0.9f);
    for (int block = 0; block < 4; ++block)
        proc.processBlock(buffer, midi);

    float maxScPeak = 0.0f;
    VisualPacket packet;
    while (proc.getVisualFifo().pop(packet))
        maxScPeak = std::max(maxScPeak, packet.scPeak);
    CHECK(maxScPeak > 0.4f);

    fill(0.5f, 0.0f);
    for (int block = 0; block < 4; ++block)
        proc.processBlock(buffer, midi);

    // The SC HPF rings briefly after the DC step-off, so discard
    // the settling packets and check the steady silent state.
    while (proc.getVisualFifo().pop(packet))
    {
    }
    for (int block = 0; block < 4; ++block)
        proc.processBlock(buffer, midi);

    maxScPeak = 0.0f;
    while (proc.getVisualFifo().pop(packet))
        maxScPeak = std::max(maxScPeak, packet.scPeak);
    CHECK(maxScPeak < 0.01f);

    std::cout << "  [OK] Kick View packets carry the sidechain peak\n";
}

// CPU bench (not run by CTest): ProcessorTest bench
// Audio mode + Split on + Mix 50%, 48 kHz / 512 samples. Only the
// processBlock() calls are timed (input refill is excluded).
int runBench()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(48000.0, 512);
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "sc_detect", 0.0f); // Follow
    setParam(proc, "split_enabled", 1.0f);
    setParam(proc, "split_freq", 120.0f);
    setParam(proc, "mix", 50.0f);
    setParam(proc, "threshold", -18.0f);
    setParam(proc, "depth", 80.0f);

    juce::AudioBuffer<float> tmpl(4, 512);
    juce::AudioBuffer<float> buf(4, 512);
    for (int i = 0; i < 512; ++i)
    {
        const float mainS = 0.5f * static_cast<float>(std::sin(2.0 * 3.141592653589793 * 100.0 * i / 48000.0));
        const float scS = 0.9f * static_cast<float>(std::sin(2.0 * 3.141592653589793 * 50.0 * i / 48000.0));
        tmpl.setSample(0, i, mainS);
        tmpl.setSample(1, i, mainS);
        tmpl.setSample(2, i, scS);
        tmpl.setSample(3, i, scS);
    }
    juce::MidiBuffer midi;
    auto refill = [&] {
        for (int ch = 0; ch < 4; ++ch)
            buf.copyFrom(ch, 0, tmpl, ch, 0, 512);
    };

    refill();
    proc.processBlock(buf, midi); // warm-up

    constexpr int blocks = 20000;
    long long totalNs = 0;
    double checksum = 0.0;
    for (int b = 0; b < blocks; ++b)
    {
        refill();
        const auto t0 = std::chrono::steady_clock::now();
        proc.processBlock(buf, midi);
        const auto t1 = std::chrono::steady_clock::now();
        totalNs += std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
        checksum += buf.getSample(0, 0);
    }

    std::cout << "BENCH ns/sample=" << (static_cast<double>(totalNs) / (blocks * 512.0))
              << " total_ms=" << (static_cast<double>(totalNs) / 1.0e6)
              << " checksum=" << checksum << "\n";
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    if (argc > 1 && std::string(argv[1]) == "bench")
        return runBench();

    std::cout << "Running ProcessorTest...\n";

    testStateSaveRestore();
    testLegacyThemeProperty();
    testNonFiniteInputGuard();
    testLargeBlockNoReallocation();
    testChunkedEqualsBlocked();
    testSyncChunkedEqualsBlocked();
    testMidiAbsolutePositionInLargeBlock();
    testMixSmoothing();
    testSidechainBusDisabled();
    testFactoryPresets();
    testBypassResetsAnalysisState();
    testLookahead();
    testLookaheadChunkedEqualsBlocked();
    testABPersistence();
    testSyncPhaseShift();
    testKickViewPacket();
    testEditorLayoutAndModeSwitch();
    testEditorPaints();
    testEditorStateRestore();

    std::cout << "All ProcessorTest checks PASSED.\n";
    return 0;
}
