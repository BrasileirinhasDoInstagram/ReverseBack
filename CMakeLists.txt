cmake_minimum_required(VERSION 3.22)
project(ReverseReverb VERSION 0.1.0)

# Coloque o JUCE (7.x ou 8.x) em ./JUCE  (git submodule ou cópia)
add_subdirectory(JUCE)

juce_add_plugin(ReverseReverb
    COMPANY_NAME "YourCompany"
    PLUGIN_MANUFACTURER_CODE Yrco
    PLUGIN_CODE Rvrv
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "Reverse Reverb"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_generate_juce_header(ReverseReverb)

target_sources(ReverseReverb PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/DSPWorker.cpp)

target_compile_definitions(ReverseReverb PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(ReverseReverb
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
