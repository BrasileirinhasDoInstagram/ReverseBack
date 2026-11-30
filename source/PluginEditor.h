#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "CustomLookAndFeel.h"

//==============================================================================
/** Seletor segmentado ligado a um parâmetro Choice. Pode ser "travado" num índice. */
class SegmentedControl : public juce::Component
{
public:
    SegmentedControl (juce::RangedAudioParameter& param, juce::StringArray items, float fontSize = 11.0f);

    void setLocked (int forcedIndex);   // -1 = livre
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::StringArray labels;
    float fontSize;
    int selected = 0;
    int lockedIndex = -1;
    juce::ParameterAttachment attachment;   // por último (usa os membros acima)
};

//==============================================================================
/** Título em caixa alta + knob vetorial + valor formatado. */
class KnobControl : public juce::Component
{
public:
    KnobControl (juce::AudioProcessorValueTreeState& apvts, const char* paramId, juce::String titleText,
                 std::function<juce::String (double)> formatter, bool bipolar = false);

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    juce::String title;
    std::function<juce::String (double)> format;
    juce::Slider slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    juce::Rectangle<int> titleArea, valueArea;
};

//==============================================================================
/** Visor OLED: swell, cursor do preview, status, e origem do drag para a DAW. */
class WaveformDisplay : public juce::Component
{
public:
    enum class Status { NoCapture, Waiting, Processing, Ready };

    WaveformDisplay() = default;

    void setPeaks (std::vector<float> p) { peaks = std::move (p); repaint(); }
    void setPlayhead (float f)           { if (f != playhead) { playhead = f; repaint(); } }
    void setStatus (Status s)            { if (s != status) { status = s; repaint(); } }
    void setPulse (float p)              { pulse = p; if (status == Status::Waiting) repaint(); }
    void setInfoText (const juce::String& t) { if (t != info) { info = t; repaint(); } }
    void setFile (const juce::File& f);

    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override   { dragging = false; }
    void mouseEnter (const juce::MouseEvent&) override { hovering = true;  repaint(); }
    void mouseExit  (const juce::MouseEvent&) override { hovering = false; repaint(); }

private:
    void drawChip (juce::Graphics&, juce::Rectangle<float> area) const;

    std::vector<float> peaks;
    float playhead = 0.0f, pulse = 0.0f;
    Status status = Status::NoCapture;
    juce::String info;
    juce::File file;
    bool dragging = false, hovering = false;
};

//==============================================================================
class ReverseReverbEditor : public juce::AudioProcessorEditor,
                            public juce::DragAndDropContainer,
                            private juce::Timer
{
public:
    explicit ReverseReverbEditor (ReverseReverbProcessor&);
    ~ReverseReverbEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    CustomLookAndFeel laf;
    ReverseReverbProcessor& processor;

    SegmentedControl sourceSeg, lengthSeg, tremSeg;
    KnobControl sizeKnob, toneKnob, widthKnob, depthKnob, outputKnob;
    WaveformDisplay display;
    juce::TextButton captureButton { "CAPTURE" }, previewButton { "PREVIEW" };

    juce::Rectangle<int> knobCard, tremTitleArea, lockNoteArea;
    bool lengthLocked = false;
    float phase = 0.0f;
    int lastWaveformVersion = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverseReverbEditor)
};
