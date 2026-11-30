#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr double kCaptureSeconds = 0.350;     // janela da primeira sílaba/ataque
    constexpr float  kThresholdDb    = -36.0f;    // gatilho de captura

    const char* const kAllParams[] = { ID::mode, ID::length, ID::size, ID::tone, ID::width,
                                       ID::tremRate, ID::tremDepth, ID::output };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout ReverseReverbProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ID::mode, 1 }, "Source",
                     StringArray { "Vocal", "Instrument" }, 0));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ID::length, 1 }, "Length",
                     StringArray { "1/4 Bar", "1/2 Bar", "1 Bar" }, 1));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { ID::size, 1 }, "Size",
                     NormalisableRange<float> (0.0f, 100.0f, 1.0f), 60.0f));            // %
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { ID::tone, 1 }, "Tone",
                     NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f));          // %
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { ID::width, 1 }, "Width",
                     NormalisableRange<float> (0.0f, 150.0f, 1.0f), 100.0f));           // %
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { ID::tremRate, 1 }, "Tremolo Rate",
                     StringArray { "Off", "1/8", "1/16", "1/32" }, 0));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { ID::tremDepth, 1 }, "Tremolo Depth",
                     NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f));            // %
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { ID::output, 1 }, "Output",
                     NormalisableRange<float> (-12.0f, 6.0f, 0.1f), 0.0f));             // dB

    return { p.begin(), p.end() };
}

//==============================================================================
ReverseReverbProcessor::ReverseReverbProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout()),
      worker (apvts, state, bpm)
{
    threshold = juce::Decibels::decibelsToGain (kThresholdDb);
    for (auto* id : kAllParams)
        apvts.addParameterListener (id, this);
}

ReverseReverbProcessor::~ReverseReverbProcessor()
{
    cancelPendingUpdate();
    for (auto* id : kAllParams)
        apvts.removeParameterListener (id, this);
}

bool ReverseReverbProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    return l.getMainInputChannelSet()  == juce::AudioChannelSet::stereo()
        && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

//==============================================================================
void ReverseReverbProcessor::prepareToPlay (double sampleRate, int)
{
    fs = sampleRate;
    writePos = -1;
    previewing.store (false);
    captureRequested.store (false);

    // buffer de captura alocado aqui, nunca no processBlock
    worker.prepare (sampleRate, (int) std::ceil (sampleRate * kCaptureSeconds) + 16);
    state.store (worker.hasCaptureData() ? (int) DSPWorker::Ready : (int) DSPWorker::Idle);
}

//==============================================================================
void ReverseReverbProcessor::requestCapture()
{
    if (state.load() == DSPWorker::Processing)
        return;                                   // aguarda o job atual terminar

    previewing.store (false);
    state.store (DSPWorker::Capturing);
    captureRequested.store (true);                // audio thread reinicia writePos
}

void ReverseReverbProcessor::requestPreview()
{
    if (state.load() == DSPWorker::Ready && worker.getProcessedLength() > 0)
    {
        previewPos.store (0);
        previewing.store (true);
    }
}

void ReverseReverbProcessor::stopPreview()
{
    previewing.store (false);
}

float ReverseReverbProcessor::getPreviewFraction() const noexcept
{
    const int len = worker.getProcessedLength();
    return (previewing.load() && len > 0) ? (float) previewPos.load() / (float) len : 0.0f;
}

//==============================================================================
void ReverseReverbProcessor::parameterChanged (const juce::String& id, float)
{
    if (id == ID::tremRate || id == ID::length)
        triggerAsyncUpdate();                     // regra: Tremolo != Off => Length = 1/2 Bar

    worker.requestReprocess();                    // só seta um atomic
}

void ReverseReverbProcessor::handleAsyncUpdate()
{
    const bool tremOn = apvts.getRawParameterValue (ID::tremRate)->load() > 0.5f;
    const int  lenIdx = (int) apvts.getRawParameterValue (ID::length)->load();

    if (tremOn && lenIdx != 1)
        if (auto* p = apvts.getParameter (ID::length))
            p->setValueNotifyingHost (p->convertTo0to1 (1.0f));   // índice 1 = 1/2 Bar
}

//==============================================================================
void ReverseReverbProcessor::captureBlock (juce::AudioBuffer<float>& buffer)
{
    const int n = buffer.getNumSamples();
    auto& slot = worker.getWriteSlot();
    int start = 0;

    if (writePos < 0)   // aguarda o primeiro sample acima do threshold (-36 dBFS)
    {
        const float* l = buffer.getReadPointer (0);
        const float* r = buffer.getReadPointer (1);
        int onset = -1;
        for (int i = 0; i < n; ++i)
            if (juce::jmax (std::abs (l[i]), std::abs (r[i])) > threshold) { onset = i; break; }

        if (onset < 0)
            return;

        start     = onset;
        writePos  = 0;
        targetLen = juce::jlimit (1, slot.getNumSamples(), (int) std::lround (kCaptureSeconds * fs));
    }

    const int toCopy = juce::jmin (n - start, targetLen - writePos);
    for (int ch = 0; ch < 2; ++ch)
        slot.copyFrom (ch, writePos, buffer, ch, start, toCopy);
    writePos += toCopy;

    if (writePos >= targetLen)
    {
        writePos = -1;
        state.store (DSPWorker::Processing);      // ANTES de publicar (o worker pode terminar rápido)
        worker.publishCapture (targetLen);        // só atomics -> READY assim que o worker terminar
    }
}

void ReverseReverbProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    if (n == 0 || buffer.getNumChannels() < 2)
        return;

    // ---- BPM do host (fallback 120)
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto b = pos->getBpm())
                if (*b > 0.0)
                {
                    bpm.store (*b);
                    if (worker.hasCaptureData() && std::abs (*b - worker.getProcessedBpm()) > 0.5)
                        worker.requestReprocess();
                }

    if (captureRequested.exchange (false))
    {
        writePos = -1;
        targetLen = 0;
    }

    switch (state.load())
    {
        case DSPWorker::Idle:
        case DSPWorker::Processing:
            break;                                // pass-through (dry)

        case DSPWorker::Capturing:
            captureBlock (buffer);                // grava; dry continua passando
            break;

        case DSPWorker::Ready:
            if (previewing.load())
            {
                const int pos = previewPos.load();
                buffer.clear();                   // preview = swell 100% wet
                const int copied = worker.readProcessed (buffer, pos);

                if (copied < 0)       previewPos.store (pos + n);       // swap em andamento: pula o bloco
                else if (copied == 0) previewing.store (false);
                else
                {
                    previewPos.store (pos + copied);
                    if (copied < n) previewing.store (false);
                }
            }
            break;
    }
}

//==============================================================================
juce::AudioProcessorEditor* ReverseReverbProcessor::createEditor()
{
    return new ReverseReverbEditor (*this);
}

void ReverseReverbProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void ReverseReverbProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ReverseReverbProcessor();
}
