#pragma once
#include <JuceHeader.h>
#include "DSPWorker.h"

class ReverseReverbProcessor : public juce::AudioProcessor,
                               private juce::AudioProcessorValueTreeState::Listener,
                               private juce::AsyncUpdater
{
public:
    ReverseReverbProcessor();
    ~ReverseReverbProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Reverse Reverb"; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==================== API para a UI (message thread)
    void requestCapture();
    void requestPreview();
    void stopPreview();

    int    getState() const noexcept     { return state.load(); }
    bool   isPreviewing() const noexcept { return previewing.load(); }
    double getBpm() const noexcept       { return bpm.load(); }
    float  getPreviewFraction() const noexcept;
    DSPWorker& getWorker() noexcept      { return worker; }

private:
    // ATENÇÃO à ordem: state/bpm antes de apvts e worker
    std::atomic<int>    state { DSPWorker::Idle };
    std::atomic<double> bpm   { 120.0 };

public:
    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;       // aplica o lock de Length quando Tremolo != Off
    void captureBlock (juce::AudioBuffer<float>& buffer);

    DSPWorker worker;

    // estado da captura (somente audio thread)
    int    writePos  = -1;      // -1 = aguardando transiente
    int    targetLen = 0;
    float  threshold = 0.0158f; // -36 dBFS
    double fs        = 44100.0;

    // sinais UI -> audio thread
    std::atomic<bool> captureRequested { false };
    std::atomic<bool> previewing { false };
    std::atomic<int>  previewPos { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverseReverbProcessor)
};
