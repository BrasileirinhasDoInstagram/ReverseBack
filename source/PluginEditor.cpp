#include "PluginEditor.h"

namespace
{
    juce::String fmtPercent (double v)       { return juce::String ((int) std::lround (v)) + "%"; }

    juce::String fmtSignedPercent (double v)
    {
        const int i = (int) std::lround (v);
        return (i > 0 ? juce::String ("+") : juce::String()) + juce::String (i) + "%";
    }

    juce::String fmtDb (double v)
    {
        const double r = std::round (v * 10.0) / 10.0;
        return (r > 0.0 ? juce::String ("+") : juce::String()) + juce::String (r, 1) + " dB";
    }
}

//==============================================================================
// SegmentedControl
//==============================================================================
SegmentedControl::SegmentedControl (juce::RangedAudioParameter& param, juce::StringArray items, float fs)
    : labels (std::move (items)),
      fontSize (fs),
      attachment (param, [this] (float v) { selected = (int) std::lround (v); repaint(); })
{
    attachment.sendInitialUpdate();
}

void SegmentedControl::setLocked (int forcedIndex)
{
    if (forcedIndex != lockedIndex)
    {
        lockedIndex = forcedIndex;
        repaint();
    }
}

void SegmentedControl::mouseDown (const juce::MouseEvent& e)
{
    if (lockedIndex >= 0 || labels.isEmpty() || getWidth() <= 0)
        return;

    const int idx = juce::jlimit (0, labels.size() - 1, e.x * labels.size() / getWidth());
    attachment.setValueAsCompleteGesture ((float) idx);
}

void SegmentedControl::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Theme::card);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (Theme::border);
    g.drawRoundedRectangle (r, 8.0f, 1.0f);

    const int n = labels.size();
    if (n == 0)
        return;

    const bool locked = lockedIndex >= 0;
    const int shown = locked ? lockedIndex : selected;

    auto inner = r.reduced (3.0f);
    const float w = inner.getWidth() / (float) n;

    g.setFont (makeFont (fontSize, true).withExtraKerningFactor (0.04f));

    for (int i = 0; i < n; ++i)
    {
        juce::Rectangle<float> seg (inner.getX() + w * (float) i, inner.getY(), w, inner.getHeight());
        const bool on = (i == shown);

        if (on)
        {
            g.setColour (Theme::accent.withAlpha (locked ? 0.55f : 1.0f));
            g.fillRoundedRectangle (seg.reduced (0.5f), 6.0f);
        }

        g.setColour (on ? juce::Colours::white : (locked ? Theme::textDim.withAlpha (0.45f) : Theme::textDim));
        g.drawText (labels[i], seg, juce::Justification::centred, false);
    }
}

//==============================================================================
// KnobControl
//==============================================================================
KnobControl::KnobControl (juce::AudioProcessorValueTreeState& apvts, const char* paramId, juce::String titleText,
                          std::function<juce::String (double)> formatter, bool bipolar)
    : title (std::move (titleText)), format (std::move (formatter))
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                                juce::MathConstants<float>::pi * 2.75f, true);
    slider.getProperties().set ("bipolar", bipolar);
    slider.onValueChange = [this] { repaint (valueArea); };
    addAndMakeVisible (slider);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, paramId, slider);

    if (auto* p = apvts.getParameter (paramId))
        slider.setDoubleClickReturnValue (true, (double) p->convertFrom0to1 (p->getDefaultValue()));
}

void KnobControl::resized()
{
    constexpr int titleH = 14, gap = 3, knobH = 68, valueH = 16;
    auto r = getLocalBounds();
    auto c = r.withSizeKeepingCentre (r.getWidth(), juce::jmin (r.getHeight(), titleH + gap + knobH + gap + valueH));

    titleArea = c.removeFromTop (titleH);
    c.removeFromTop (gap);
    valueArea = c.removeFromBottom (valueH);
    c.removeFromBottom (gap);
    slider.setBounds (c.withSizeKeepingCentre (juce::jmin (c.getWidth(), c.getHeight()), c.getHeight()));
}

void KnobControl::paint (juce::Graphics& g)
{
    g.setFont (makeFont (11.0f, true).withExtraKerningFactor (0.10f));
    g.setColour (Theme::textDim);
    g.drawText (title, titleArea, juce::Justification::centred, false);

    g.setFont (makeFont (12.0f, true));
    g.setColour (Theme::text);
    g.drawText (format (slider.getValue()), valueArea, juce::Justification::centred, false);
}

//==============================================================================
// WaveformDisplay
//==============================================================================
void WaveformDisplay::setFile (const juce::File& f)
{
    file = f;
    setMouseCursor (file.existsAsFile() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void WaveformDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || ! file.existsAsFile() || e.getDistanceFromDragStart() < 6)
        return;

    dragging = true;
    juce::Component::SafePointer<WaveformDisplay> safe (this);

    // chamado dentro de mouseDrag, como exigido pelo JUCE
    juce::DragAndDropContainer::performExternalDragDropOfFiles (
        { file.getFullPathName() }, false, this,
        [safe] { if (safe != nullptr) safe->dragging = false; });
}

void WaveformDisplay::drawChip (juce::Graphics& g, juce::Rectangle<float> area) const
{
    juce::String text;
    juce::Colour c = Theme::textDim;

    switch (status)
    {
        case Status::NoCapture:  text = "NO CAPTURE";        c = Theme::textDim; break;
        case Status::Waiting:    text = "WAITING FOR SOUND"; c = Theme::red;     break;
        case Status::Processing: text = "PROCESSING";        c = Theme::accent;  break;
        case Status::Ready:      text = "READY";             c = juce::Colour (0xff34D399); break;
    }

    const auto font = makeFont (10.0f, true).withExtraKerningFactor (0.08f);
    const float tw = textWidth (font, text);
    juce::Rectangle<float> chip (area.getX(), area.getY(), tw + 42.0f, 22.0f);

    g.setColour (Theme::card);
    g.fillRoundedRectangle (chip, 11.0f);
    g.setColour (c.withAlpha (0.55f));
    g.drawRoundedRectangle (chip, 11.0f, 1.0f);

    const float dotAlpha = (status == Status::Waiting) ? 0.45f + 0.55f * pulse : 1.0f;
    g.setColour (c.withAlpha (dotAlpha));
    g.fillEllipse (chip.getX() + 10.0f, chip.getCentreY() - 4.0f, 8.0f, 8.0f);

    g.setFont (font);
    g.setColour (Theme::text);
    g.drawText (text, chip.withTrimmedLeft (24.0f).withTrimmedRight (8.0f), juce::Justification::centredLeft, false);
}

void WaveformDisplay::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool ready = file.existsAsFile();

    // painel OLED
    g.setColour (juce::Colour (0xff0B0C0F));
    g.fillRoundedRectangle (r, 10.0f);
    g.setGradientFill (juce::ColourGradient (Theme::accent.withAlpha (0.10f), r.getCentreX(), r.getBottom(),
                                             juce::Colours::transparentBlack, r.getCentreX(), r.getY() + r.getHeight() * 0.35f, false));
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (hovering && ready ? Theme::accent.withAlpha (0.75f) : Theme::border);
    g.drawRoundedRectangle (r, 10.0f, 1.2f);

    // áreas internas (margem de 14 px)
    auto inner = r.reduced (14.0f);
    auto top = inner.removeFromTop (22.0f);
    inner.removeFromTop (6.0f);
    auto bottom = inner.removeFromBottom (16.0f);
    inner.removeFromBottom (6.0f);
    const auto wave = inner;

    drawChip (g, top);

    if (info.isNotEmpty())
    {
        g.setFont (makeFont (10.0f, true).withExtraKerningFactor (0.08f));
        g.setColour (Theme::textDim);
        g.drawText (info, top.removeFromRight (240.0f), juce::Justification::centredRight, false);
    }

    // sem swell ainda
    if (peaks.empty())
    {
        g.setFont (makeFont (12.0f, true).withExtraKerningFactor (0.08f));
        g.setColour (Theme::textDim);
        const juce::String msg = (status == Status::Waiting)    ? "WAITING FOR SOUND - PLAY YOUR DAW"
                               : (status == Status::Processing) ? "PROCESSING..."
                                                                : "PRESS CAPTURE, THEN PLAY THE SOUND";
        g.drawText (msg, wave, juce::Justification::centred, false);
        return;
    }

    // waveform vetorial preenchida (envelope espelhado) com brilho sutil
    const float alpha  = (status == Status::Ready) ? 1.0f : 0.35f;
    const float midY   = wave.getCentreY();
    const float halfH  = wave.getHeight() * 0.5f;
    const int   w      = juce::jmax (1, (int) wave.getWidth());
    const int   bins   = (int) peaks.size();
    auto at = [&] (int x) { return juce::jmin (1.0f, peaks[(size_t) juce::jmin (bins - 1, x * bins / w)]); };

    juce::Path path;
    path.startNewSubPath (wave.getX(), midY);
    for (int x = 0; x < w; ++x)
        path.lineTo (wave.getX() + (float) x, midY - halfH * at (x));
    for (int x = w - 1; x >= 0; --x)
        path.lineTo (wave.getX() + (float) x, midY + halfH * at (x));
    path.closeSubPath();

    g.setColour (Theme::accent.withAlpha (0.10f * alpha));
    g.strokePath (path, juce::PathStrokeType (8.0f));
    g.setColour (Theme::accent.withAlpha (0.20f * alpha));
    g.strokePath (path, juce::PathStrokeType (4.0f));
    g.setColour (Theme::accent.withAlpha (0.85f * alpha));
    g.fillPath (path);
    g.setColour (Theme::accent.brighter (0.5f).withAlpha (0.9f * alpha));
    g.strokePath (path, juce::PathStrokeType (1.0f));

    // cursor do preview
    if (playhead > 0.0f)
    {
        const float px = wave.getX() + playhead * wave.getWidth();
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.fillRect (px - 1.0f, wave.getY(), 2.0f, wave.getHeight());
    }

    // etiqueta de drag
    if (ready)
    {
        g.setFont (makeFont (10.0f, true).withExtraKerningFactor (0.18f));
        g.setColour (hovering ? Theme::text : Theme::accent.brighter (0.4f));
        g.drawText ("DRAG WAVEFORM TO DAW", bottom, juce::Justification::centred, false);
    }
}

//==============================================================================
// Editor  (janela fixa 640 x 440)
//==============================================================================
ReverseReverbEditor::ReverseReverbEditor (ReverseReverbProcessor& p)
    : AudioProcessorEditor (&p), processor (p),
      sourceSeg (*p.apvts.getParameter (ID::mode),     { "VOCAL", "INSTRUMENT" }),
      lengthSeg (*p.apvts.getParameter (ID::length),   { "1/4", "1/2", "1 BAR" }),
      tremSeg   (*p.apvts.getParameter (ID::tremRate), { "OFF", "1/8", "1/16", "1/32" }, 10.0f),
      sizeKnob   (p.apvts, ID::size,      "SIZE",   fmtPercent),
      toneKnob   (p.apvts, ID::tone,      "TONE",   fmtSignedPercent, true),
      widthKnob  (p.apvts, ID::width,     "WIDTH",  fmtPercent),
      depthKnob  (p.apvts, ID::tremDepth, "DEPTH",  fmtPercent),
      outputKnob (p.apvts, ID::output,    "OUTPUT", fmtDb)
{
    setLookAndFeel (&laf);

    addAndMakeVisible (sourceSeg);
    addAndMakeVisible (lengthSeg);
    addAndMakeVisible (tremSeg);
    addAndMakeVisible (sizeKnob);
    addAndMakeVisible (toneKnob);
    addAndMakeVisible (widthKnob);
    addAndMakeVisible (depthKnob);
    addAndMakeVisible (outputKnob);
    addAndMakeVisible (display);
    addAndMakeVisible (captureButton);
    addAndMakeVisible (previewButton);

    captureButton.getProperties().set ("kind", "capture");
    previewButton.getProperties().set ("kind", "preview");
    previewButton.setEnabled (false);

    captureButton.onClick = [this] { processor.requestCapture(); };
    previewButton.onClick = [this]
    {
        if (processor.isPreviewing()) processor.stopPreview();
        else                          processor.requestPreview();
    };

    setResizable (false, false);
    setSize (640, 440);
    startTimerHz (30);
}

ReverseReverbEditor::~ReverseReverbEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

//==============================================================================
void ReverseReverbEditor::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg);

    // --- header
    g.setColour (Theme::text);
    g.setFont (makeFont (22.0f, true).withExtraKerningFactor (0.20f));
    g.drawText ("BACKVERB", juce::Rectangle<int> (14, 8, 200, 28), juce::Justification::centredLeft, false);

    g.setColour (Theme::textDim);
    g.setFont (makeFont (9.0f, true).withExtraKerningFactor (0.30f));
    g.drawText ("REVERSE REVERB", juce::Rectangle<int> (16, 37, 200, 12), juce::Justification::centredLeft, false);

    if (lengthLocked)
    {
        g.setColour (Theme::accent.brighter (0.3f));
        g.setFont (makeFont (9.0f, true).withExtraKerningFactor (0.10f));
        g.drawText ("LOCKED TO 1/2 BAR BY TREMOLO", lockNoteArea, juce::Justification::centredRight, false);
    }

    // --- card dos knobs
    g.setColour (Theme::card);
    g.fillRoundedRectangle (knobCard.toFloat(), 10.0f);
    g.setColour (Theme::border);
    g.drawRoundedRectangle (knobCard.toFloat().reduced (0.5f), 10.0f, 1.0f);

    // divisores verticais entre os módulos
    const auto inner = knobCard.reduced (14);
    for (int x : { inner.getX() + 85, inner.getX() + 170, inner.getX() + 255, inner.getX() + 387 })
        g.fillRect (x, inner.getY() + 12, 1, inner.getHeight() - 24);

    // título do módulo TREMOLO
    g.setColour (Theme::textDim);
    g.setFont (makeFont (11.0f, true).withExtraKerningFactor (0.10f));
    g.drawText ("TREMOLO", tremTitleArea, juce::Justification::centred, false);
}

void ReverseReverbEditor::resized()
{
    // Zona 1: header
    sourceSeg.setBounds ((640 - 190) / 2, 12, 190, 26);
    lengthSeg.setBounds (640 - 14 - 170, 12, 170, 26);
    lockNoteArea = { 640 - 14 - 220, 41, 220, 12 };

    // Zona 2: display + drag
    display.setBounds (14, 62, 612, 170);

    // Zona 3: transporte + knobs
    constexpr int baseY = 240, baseH = 188;
    captureButton.setBounds (14, baseY + 30, 100, 56);
    previewButton.setBounds (14, baseY + 30 + 56 + 10, 100, 56);

    knobCard = { 126, baseY, 500, baseH };
    auto inner = knobCard.reduced (14);                  // 472 x 160

    sizeKnob.setBounds  (inner.removeFromLeft (85));
    toneKnob.setBounds  (inner.removeFromLeft (85));
    widthKnob.setBounds (inner.removeFromLeft (85));

    auto trem = inner.removeFromLeft (132);
    tremTitleArea = trem.removeFromTop (16);
    trem.removeFromTop (2);
    tremSeg.setBounds (trem.removeFromTop (24).reduced (2, 0));
    depthKnob.setBounds (trem);

    outputKnob.setBounds (inner);                        // 85
}

//==============================================================================
void ReverseReverbEditor::timerCallback()
{
    const auto st = (DSPWorker::State) processor.getState();

    WaveformDisplay::Status ds = WaveformDisplay::Status::NoCapture;
    switch (st)
    {
        case DSPWorker::Idle:       ds = WaveformDisplay::Status::NoCapture;  break;
        case DSPWorker::Capturing:  ds = WaveformDisplay::Status::Waiting;    break;
        case DSPWorker::Processing: ds = WaveformDisplay::Status::Processing; break;
        case DSPWorker::Ready:      ds = WaveformDisplay::Status::Ready;      break;
    }
    display.setStatus (ds);

    phase += 0.22f;
    const float pulse = 0.5f + 0.5f * std::sin (phase);
    display.setPulse (pulse);

    // botões
    captureButton.getProperties().set ("active", st == DSPWorker::Capturing);
    captureButton.getProperties().set ("pulse", (double) pulse);
    previewButton.getProperties().set ("active", processor.isPreviewing());
    previewButton.getProperties().set ("pulse", 0.4);
    captureButton.setEnabled (st != DSPWorker::Processing);
    previewButton.setEnabled (st == DSPWorker::Ready);
    previewButton.setButtonText (processor.isPreviewing() ? "STOP" : "PREVIEW");
    captureButton.repaint();
    previewButton.repaint();

    // regra de negócio: Tremolo != Off trava Length em 1/2 e indica isso na UI
    const bool locked = processor.apvts.getRawParameterValue (ID::tremRate)->load() > 0.5f;
    lengthSeg.setLocked (locked ? 1 : -1);
    if (locked != lengthLocked)
    {
        lengthLocked = locked;
        repaint (lockNoteArea);
    }

    // info (BPM + comprimento efetivo)
    static const char* const lenNames[] { "1/4 BAR", "1/2 BAR", "1 BAR" };
    const int lenIdx = locked ? 1 : juce::jlimit (0, 2, (int) processor.apvts.getRawParameterValue (ID::length)->load());
    display.setInfoText (juce::String (processor.getBpm(), 1) + " BPM  |  " + lenNames[lenIdx]);

    display.setPlayhead (processor.getPreviewFraction());

    const int v = processor.getWorker().getWaveformVersion();
    if (v != lastWaveformVersion)
    {
        lastWaveformVersion = v;
        display.setPeaks (processor.getWorker().getPeaks());
        display.setFile (processor.getWorker().getExportedFile());
    }
}
