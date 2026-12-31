cmake_minimum_required(VERSION 3.22)
project(SD-Duck VERSION 0.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

enable_testing()

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.6
)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(SD-Duck
    COMPANY_NAME "SD-Audio"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD TRUE
    PLUGIN_MANUFACTURER_CODE SgDr
    PLUGIN_CODE Sddk
    FORMATS VST3
    PRODUCT_NAME "SD-Duck"
)

juce_add_binary_data(SDDuck_Assets
    SOURCES
        Resources/Fonts/Audiowide-Regular.ttf
        Resources/Fonts/ShareTechMono-Regular.ttf
)

target_sources(SD-Duck PRIVATE
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/ui/RetroLookAndFeel.h
    Source/ui/SDCommonUI.h
    Source/DuckingEngine.h
    Source/CrossoverFilter.h
    Source/BiquadFilter.h
    Source/StrictParse.h
)

target_compile_definitions(SD-Duck PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

if (MSVC)
    target_compile_options(SD-Duck PRIVATE /utf-8)
endif()

target_link_libraries(SD-Duck PRIVATE
    SDDuck_Assets
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_lto_flags
)

# ------------------------------------------------------------------------------
# Unit Tests (same pattern as SD-Verb: plain CHECK-macro executables + CTest)
# ------------------------------------------------------------------------------
function(sdduck_add_dsp_test target_name source_file)
    add_executable(${target_name} ${source_file})
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source)
    target_compile_features(${target_name} PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra)
    endif()
    target_link_libraries(${target_name} PRIVATE
        juce::juce_audio_basics
        juce::juce_dsp
    )
    # JUCE_USE_CURL=0 がないと juce_core が libcurl を参照し、リンクに失敗する
    #（プラグイン本体と同じ定義。SD-Verb の ProcessorTest も同じ定義を使う）
    target_compile_definitions(${target_name} PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
    )
    add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

sdduck_add_dsp_test(DuckingEngineTest Tests/DuckingEngineTest.cpp)
sdduck_add_dsp_test(CrossoverFilterTest Tests/CrossoverFilterTest.cpp)
sdduck_add_dsp_test(StrictParseTest Tests/StrictParseTest.cpp)

# ------------------------------------------------------------------------------
# Processor Test (full SDDuckAudioProcessor end-to-end verification)
# ------------------------------------------------------------------------------
juce_add_console_app(ProcessorTest PRODUCT_NAME "SDDuck_ProcessorTest")

target_sources(ProcessorTest PRIVATE
    Tests/ProcessorTest.cpp
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
)

target_include_directories(ProcessorTest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(ProcessorTest PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JucePlugin_Name="SD-Duck"
)

target_link_libraries(ProcessorTest
    PRIVATE
        SDDuck_Assets
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# Allocation counting for the no-reallocation test in ProcessorTest:
# JUCE AudioBuffer allocates through malloc/realloc (HeapBlock), so on
# GNU linkers wrap those symbols to count allocations during processBlock.
# C++ operator new is counted separately in the test source. Other
# platforms fall back to the operator-new count plus internal-buffer
# pointer/size stability checks.
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_options(ProcessorTest PRIVATE
        -Wl,--wrap,malloc -Wl,--wrap,calloc -Wl,--wrap,realloc)
    target_compile_definitions(ProcessorTest PRIVATE SDUCK_WRAP_MALLOC_COUNT=1)
endif()

add_test(NAME ProcessorTest COMMAND ProcessorTest)
