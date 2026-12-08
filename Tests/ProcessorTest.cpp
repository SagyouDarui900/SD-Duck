// SD-Duck processor end-to-end tests (JUCE console app + CTest).
// Covers: state save/restore (parameters + theme), legacy isLightTheme
// state compatibility, non-finite input guard in processBlock.
#include <juce_audio_utils/juce_audio_utils.h>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

#include "../Source/PluginProcessor.h"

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
    proc.setSavedThemeId(3); // DarkCyan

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
    CHECK(proc2.getSavedThemeId() == 3);

    // A fresh processor has the default theme (LightOrange = 0, v0.4.0)
    SDDuckAudioProcessor proc3;
    CHECK(proc3.getSavedThemeId() == 0);

    std::cout << "  [OK] state save/restore (parameters + theme)\n";
}

void testLegacyThemeProperty()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);

    // Build a state in the old format: no themeId, isLightTheme instead
    auto state = proc.getAPVTS().copyState();
    state.removeProperty("themeId", nullptr);
    state.setProperty("isLightTheme", true, nullptr);
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary(*xml, block);

    SDDuckAudioProcessor proc2;
    proc2.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    CHECK(proc2.getSavedThemeId() == 0); // LightOrange

    state.setProperty("isLightTheme", false, nullptr);
    xml = std::unique_ptr<juce::XmlElement>(state.createXml());
    block.reset();
    juce::AudioProcessor::copyXmlToBinary(*xml, block);

    SDDuckAudioProcessor proc3;
    proc3.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
    CHECK(proc3.getSavedThemeId() == 1); // DarkOrange

    std::cout << "  [OK] legacy isLightTheme state compatibility\n";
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
    // SD-Verb-style editor: 720x560 base, fixed aspect, up to 1440x1120.
    const int sizes[2][2] = { { 720, 560 }, { 1440, 1120 } };

    // Sync mode (default): Rate combo visible, Threshold knob disabled.
    {
        SDDuckAudioProcessor proc;
        proc.prepareToPlay(kSampleRate, 512);
        auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc.createEditor());
        CHECK(editor != nullptr);
        CHECK(editor->getWidth() == 720 && editor->getHeight() == 560);

        for (int s = 0; s < 2; ++s)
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
        for (int s = 0; s < 2; ++s)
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
        for (int s = 0; s < 2; ++s)
            checkLayoutNoOverlap(*editor, sizes[s][0], sizes[s][1]);

        CHECK(findChildByText(*editor, "VEL SENS") != nullptr);
        CHECK(findChildByText(*editor, "THRESHOLD") == nullptr);
        auto* velSlider = findSliderById(*editor, "midi_vel_sens");
        CHECK(velSlider != nullptr);
        CHECK(velSlider->isEnabled());
        editor.reset();
    }

    std::cout << "  [OK] editor layout (720x560 / 1440x1120) and mode switch (Sync/Audio/MIDI)\n";
}

void testEditorStateRestore()
{
    SDDuckAudioProcessor proc;
    proc.prepareToPlay(kSampleRate, 512);
    setParam(proc, "mode", 1.0f); // Audio
    setParam(proc, "depth", 50.0f);
    proc.setSavedThemeId(3); // DarkCyan
    juce::MemoryBlock savedState;
    proc.getStateInformation(savedState);

    SDDuckAudioProcessor proc2;
    proc2.prepareToPlay(kSampleRate, 512);
    auto editor = std::unique_ptr<juce::AudioProcessorEditor>(proc2.createEditor());
    CHECK(editor != nullptr);
    proc2.setStateInformation(savedState.getData(), static_cast<int>(savedState.getSize()));
    CHECK(proc2.getSavedThemeId() == 3);
    checkNear(getPlain(proc2, "mode"), 1.0f, 0.01f, "mode restore with open editor");
    checkNear(getPlain(proc2, "depth"), 50.0f, 0.1f, "depth restore with open editor");
    editor.reset();

    std::cout << "  [OK] state restore with open editor\n";
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    std::cout << "Running ProcessorTest...\n";

    testStateSaveRestore();
    testLegacyThemeProperty();
    testNonFiniteInputGuard();
    testEditorLayoutAndModeSwitch();
    testEditorStateRestore();

    std::cout << "All ProcessorTest checks PASSED.\n";
    return 0;
}
