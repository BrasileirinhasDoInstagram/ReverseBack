#include "DSPWorker.h"
#include <algorithm>
#include <cmath>

namespace
{
    constexpr int kPeakBins = 512;

    //--------------------------------------------------------------------------
    void applyBiquad (juce::AudioBuffer<float>& buf, juce::dsp::IIR::Coefficients<float>::Ptr coeffs)
    {
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            juce::dsp::IIR::Filter<float> filter (coeffs);   // estado limpo por canal
            float* data = buf.getWritePointer (ch);
            juce::dsp::AudioBlock<float> block (&data, 1, (size_t) buf.getNumSamples());
            filter.process (juce::dsp::ProcessContextReplacing<float> (block));
        }
    }

    //--------------------------------------------------------------------------
    /** All-pass de Schroeder: w[n] = x[n] + g*w[n-D];  y[n] = w[n-D] - g*w[n] */
    struct AllPass
    {
        std::vector<float> buf;
        int pos = 0;
        float g = 0.6f;

        void prepare (int delaySamples, float gain)
        {
            buf.assign ((size_t) juce::jmax (1, delaySamples), 0.0f);
            pos = 0;
            g = gain;
        }

        float process (float x) noexcept
        {
            const float d = buf[(size_t) pos];
            const float w = x + g * d;
            buf[(size_t) pos] = w;
            if (++pos >= (int) buf.size()) pos = 0;
            return d - g * w;
        }
    };

    /** Cadeia de all-pass em série (tempos ligeiramente diferentes em L/R = decorrelação). */
    void applyDiffusion (juce::AudioBuffer<float>& buf, double fs,
                         const std::vector<double>& msL, const std::vector<double>& msR, float gain)
    {
        const int n = buf.getNumSamples();
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            const auto& ms = (ch == 0) ? msL : msR;
            std::vector<AllPass> stages (ms.size());
            for (size_t s = 0; s < ms.size(); ++s)
                stages[s].prepare ((int) std::lround (ms[s] * 0.001 * fs), gain);

            float* d = buf.getWritePointer (ch);
            for (int i = 0; i < n; ++i)
            {
                float v = d[i];
                for (auto& st : stages)
                    v = st.process (v);
                d[i] = v;
            }
        }
    }
}

//==============================================================================
DSPWorker::DSPWorker (juce::AudioProcessorValueTreeState& a,
                      std::atomic<int>& s,
                      std::atomic<double>& b)
    : juce::Thread ("ReverseReverb DSP"), apvts (a), state (s), bpmRef (b)
{
    exportDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                    .getChildFile ("ReverseReverb_" + juce::Uuid().toString().substring (0, 8));
    exportDir.createDirectory();
}

DSPWorker::~DSPWorker()
{
    stopThread (4000);
    exportDir.deleteRecursively();
}

void DSPWorker::prepare (double sampleRate, int maxCaptureSamples)
{
    stopThread (4000);

    if (sampleRate != fs || slots[0].getNumSamples() < maxCaptureSamples)
    {
        fs = sampleRate;
        for (auto& s : slots)
        {
            s.setSize (2, maxCaptureSamples);
            s.clear();
        }
        slotLen[0].store (0);
        slotLen[1].store (0);
        writeIdx.store (0);
        readyIdx.store (0);
        hasCapture.store (false);
        jobPending.store (false);
    }

    startThread();
}

//==============================================================================
void DSPWorker::publishCapture (int numSamples) noexcept
{
    const int w = writeIdx.load();
    slotLen[w].store (numSamples);
    readyIdx.store (w);
    writeIdx.store (w ^ 1);
    captureGen.fetch_add (1);
    hasCapture.store (true);
    jobPending.store (true);       // o worker pega no próximo poll (15 ms)
}

int DSPWorker::readProcessed (juce::AudioBuffer<float>& dest, int srcPos) noexcept
{
    const juce::SpinLock::ScopedTryLockType lock (bufferLock);
    if (! lock.isLocked())
        return -1;

    const int total = processedBuffer.getNumSamples();
    const int n = juce::jmin (dest.getNumSamples(), total - srcPos);
    if (n <= 0)
        return 0;

    const int chans = juce::jmin (dest.getNumChannels(), processedBuffer.getNumChannels());
    for (int ch = 0; ch < chans; ++ch)
        dest.copyFrom (ch, 0, processedBuffer, ch, srcPos, n);

    return n;
}

std::vector<float> DSPWorker::getPeaks() const
{
    const juce::ScopedLock sl (uiLock);
    return peaks;
}

juce::File DSPWorker::getExportedFile() const
{
    const juce::ScopedLock sl (uiLock);
    return exportedFile;
}

//==============================================================================
void DSPWorker::run()
{
    while (! threadShouldExit())
    {
        wait (15);   // poll com atomics: a audio thread nunca precisa de notify()
        if (threadShouldExit())
            break;

        if (jobPending.exchange (false))
            process();
    }
}

//==============================================================================
void DSPWorker::process()
{
    // ---- snapshot da captura (copiada logo no início; descartada se sobrescrita)
    const int gen0 = captureGen.load();
    const int idx  = readyIdx.load();
    const int N    = slotLen[idx].load();
    if (N <= 0 || fs <= 0.0)
        return;

    juce::AudioBuffer<float> work (2, N);
    for (int ch = 0; ch < 2; ++ch)
        work.copyFrom (ch, 0, slots[idx], ch, 0, N);

    if (captureGen.load() != gen0)
        return;   // nova captura chegou; ela já agendou outro job

    // ---- snapshot dos parâmetros
    auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };

    const int   mode      = (int) get (ID::mode);          // 0 Vocal, 1 Instrument
    int         lengthIdx = (int) get (ID::length);        // 0: 1/4  1: 1/2  2: 1
    const float size      = get (ID::size) * 0.01f;        // 0..1
    const float tone      = get (ID::tone) * 0.01f;        // -1..1
    const float width     = get (ID::width) * 0.01f;       // 0..1.5
    const int   tremIdx   = (int) get (ID::tremRate);      // 0 Off, 1 1/8, 2 1/16, 3 1/32
    const float tremDepth = get (ID::tremDepth) * 0.01f;   // 0..1
    const float outGain   = juce::Decibels::decibelsToGain (get (ID::output));

    double bpm = bpmRef.load();
    if (! (bpm > 0.0)) bpm = 120.0;
    bpm = juce::jlimit (20.0, 400.0, bpm);

    if (tremIdx != 0)
        lengthIdx = 1;                                     // regra: tremolo trava Length em 1/2 compasso

    static constexpr double lengthMult[] { 0.25, 0.5, 1.0 };
    static const char* const lengthTag[] { "1-4bar", "1-2bar", "1bar" };
    lengthIdx = juce::jlimit (0, 2, lengthIdx);
    const double mult = lengthMult[lengthIdx];

    // ---- 1) Auto-trim & windowing: Hann fade-out nos últimos 40 ms da captura
    {
        const int nWin = juce::jmin (N, (int) std::lround (0.040 * fs));
        if (nWin > 1)
            for (int ch = 0; ch < 2; ++ch)
            {
                float* d = work.getWritePointer (ch);
                for (int k = 0; k < nWin; ++k)
                {
                    const double x = (double) k / (double) (nWin - 1);
                    d[N - nWin + k] *= (float) (0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * x)));
                }
            }
    }

    // ---- 2) Inversão #1 + zero-padding
    for (int ch = 0; ch < 2; ++ch)
    {
        float* d = work.getWritePointer (ch);
        std::reverse (d, d + N);
    }

    // M = tamanho exato do arquivo final (grid do host).
    // Internamente trabalhamos com M + N: a captura invertida (N) vem primeiro e a cauda do
    // reverb ocupa os M samples seguintes. Após a inversão #2 essa cauda vira o swell, que
    // termina (pico) exatamente no sample M-1; os N samples finais (a captura "molhada")
    // são descartados no crop.
    const int M     = juce::jmax (64, (int) std::lround (((60.0 / bpm) * 4.0 * mult) * fs));
    const int total = M + N;

    juce::AudioBuffer<float> out (2, total);
    out.clear();
    for (int ch = 0; ch < 2; ++ch)
        out.copyFrom (ch, 0, work, ch, 0, N);

    // ---- 3) Pré-EQ por modo
    if (mode == 0)   // VOCAL: HPF 200 Hz (12 dB/oct) + bell -3.5 dB / Q 1.2 em 350 Hz
    {
        applyBiquad (out, juce::dsp::IIR::Coefficients<float>::makeHighPass (fs, 200.0f, 0.7071f));
        applyBiquad (out, juce::dsp::IIR::Coefficients<float>::makePeakFilter (
                              fs, 350.0f, 1.2f, juce::Decibels::decibelsToGain (-3.5f)));
    }
    else             // INSTRUMENT: HPF suave 90 Hz
    {
        applyBiquad (out, juce::dsp::IIR::Coefficients<float>::makeHighPass (fs, 90.0f, 0.7071f));
    }

    // ---- 4) Reverb denso 100% wet
    //   a) difusores all-pass em série antes do reverb
    applyDiffusion (out, fs, { 4.7, 7.3, 11.9, 17.3 }, { 5.3, 8.1, 12.7, 19.1 }, 0.65f);

    //   b) juce::dsp::Reverb (SIZE -> roomSize 0.55..0.98 e damping inverso)
    {
        juce::dsp::Reverb reverb;
        juce::dsp::Reverb::Parameters rp;
        rp.roomSize   = 0.55f + 0.43f * size;
        rp.damping    = juce::jmap (size, 0.70f, 0.20f);
        rp.width      = 1.0f;
        rp.wetLevel   = 1.0f;
        rp.dryLevel   = 0.0f;
        rp.freezeMode = 0.0f;
        reverb.setParameters (rp);                         // antes do prepare: evita rampa de dry
        reverb.prepare ({ fs, (juce::uint32) 512, (juce::uint32) 2 });

        juce::dsp::AudioBlock<float> full (out);
        for (size_t pos = 0; pos < (size_t) total; pos += 512)
        {
            auto sub = full.getSubBlock (pos, std::min<size_t> (512, (size_t) total - pos));
            reverb.process (juce::dsp::ProcessContextReplacing<float> (sub));
        }
    }

    //   c) difusão pós-reverb (suaviza o metálico da cauda invertida)
    applyDiffusion (out, fs, { 3.1, 6.7, 10.3 }, { 3.7, 7.1, 11.3 }, 0.5f);

    // ---- 5) Inversão #2
    for (int ch = 0; ch < 2; ++ch)
    {
        float* d = out.getWritePointer (ch);
        std::reverse (d, d + total);
    }

    // crop: os primeiros M samples = swell, com o pico em M-1
    juce::AudioBuffer<float> swell (2, M);
    for (int ch = 0; ch < 2; ++ch)
        swell.copyFrom (ch, 0, out, ch, 0, M);

    // normaliza (-3 dBFS) para que Size/Mode não alterem o nível percebido
    {
        const float pk = swell.getMagnitude (0, M);
        if (pk > 1.0e-6f)
            swell.applyGain (0.7f / pk);
    }

    // envelope exponencial suave: swell sobe de forma musical, sem "explodir" no final
    {
        constexpr double k = 2.0;
        const double norm = 1.0 / (std::exp (k) - 1.0);
        for (int ch = 0; ch < 2; ++ch)
        {
            float* d = swell.getWritePointer (ch);
            for (int i = 0; i < M; ++i)
            {
                const double x = (double) i / (double) (M - 1);
                d[i] *= (float) ((std::exp (k * x) - 1.0) * norm);
            }
        }
    }

    // ---- 6) Pós-processamento
    // TONE: -100% = low-pass suave (20 kHz -> 1.5 kHz) | +100% = high-shelf em 5 kHz (até +9 dB)
    if (tone < -0.01f)
    {
        const double fc = juce::jmin (0.45 * fs, 20000.0 * std::pow (1500.0 / 20000.0, (double) -tone));
        applyBiquad (swell, juce::dsp::IIR::Coefficients<float>::makeLowPass (fs, (float) fc, 0.7071f));
    }
    else if (tone > 0.01f)
    {
        applyBiquad (swell, juce::dsp::IIR::Coefficients<float>::makeHighShelf (
                                fs, 5000.0f, 0.7071f, juce::Decibels::decibelsToGain (tone * 9.0f)));
    }

    // WIDTH (M/S): 0 = mono ... 1.5 = super wide
    if (std::abs (width - 1.0f) > 0.001f)
    {
        float* l = swell.getWritePointer (0);
        float* r = swell.getWritePointer (1);
        for (int i = 0; i < M; ++i)
        {
            const float mid  = 0.5f * (l[i] + r[i]);
            const float side = 0.5f * (l[i] - r[i]) * width;
            l[i] = mid + side;
            r[i] = mid - side;
        }
    }

    // TREMOLO: LFO senoidal sincronizado ao BPM, fase travada (ganho = 1 no último sample)
    if (tremIdx != 0 && tremDepth > 0.0f)
    {
        static constexpr double divisions[] { 8.0, 16.0, 32.0 };
        const double periodSec = (60.0 / bpm) * 4.0 / divisions[tremIdx - 1];
        const double w = juce::MathConstants<double>::twoPi / periodSec;

        for (int ch = 0; ch < 2; ++ch)
        {
            float* d = swell.getWritePointer (ch);
            for (int i = 0; i < M; ++i)
            {
                const double t   = (double) (i - (M - 1)) / fs;
                const double lfo = 0.5 * (1.0 + std::cos (w * t));              // 0..1, =1 no fim
                d[i] *= (float) (1.0 - (double) tremDepth * (1.0 - lfo));
            }
        }
    }

    // OUTPUT + fade-out exponencial de 4 ms (zero no último sample)
    swell.applyGain (outGain);
    {
        const int nFade = juce::jmin (M, (int) std::lround (0.004 * fs));
        if (nFade > 1)
        {
            const double e6 = std::exp (-6.0);
            for (int ch = 0; ch < 2; ++ch)
            {
                float* d = swell.getWritePointer (ch);
                for (int k = 0; k < nFade; ++k)
                {
                    const double x = (double) k / (double) (nFade - 1);
                    d[M - nFade + k] *= (float) ((std::exp (-6.0 * x) - e6) / (1.0 - e6));
                }
            }
        }
    }

    // ---- publica o resultado (swap sob SpinLock; a audio thread usa try-lock)
    juce::AudioBuffer<float> forExport (swell);   // cópia para waveform/WAV

    {
        const juce::SpinLock::ScopedLockType sl (bufferLock);
        std::swap (processedBuffer, swell);
        processedLength.store (M);
    }
    processedBpm.store (bpm);

    int expected = Processing;
    state.compare_exchange_strong (expected, (int) Ready);   // Processing -> Ready

    // ---- peaks para a UI
    std::vector<float> newPeaks ((size_t) kPeakBins, 0.0f);
    for (int b = 0; b < kPeakBins; ++b)
    {
        const int s0 = (int) ((int64_t) b * M / kPeakBins);
        const int s1 = juce::jmin (M, juce::jmax (s0 + 1, (int) ((int64_t) (b + 1) * M / kPeakBins)));
        float m = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            m = juce::jmax (m, forExport.getMagnitude (ch, s0, s1 - s0));
        newPeaks[(size_t) b] = m;
    }

    exportWav (forExport, juce::String ((int) std::lround (bpm)) + "bpm_" + lengthTag[lengthIdx]);

    {
        const juce::ScopedLock sl (uiLock);
        peaks = std::move (newPeaks);
    }
    waveformVersion.fetch_add (1);
}

//==============================================================================
void DSPWorker::exportWav (const juce::AudioBuffer<float>& buf, const juce::String& tag)
{
    ++exportCounter;
    const auto file = exportDir.getChildFile ("ReverseReverb_" + tag + "_"
                                              + juce::String (exportCounter).paddedLeft ('0', 3) + ".wav");

    juce::WavAudioFormat wav;
    if (auto stream = file.createOutputStream())
    {
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), fs, 2u, 24, juce::StringPairArray(), 0));

        if (writer != nullptr)
        {
            stream.release();   // o writer assume a posse do stream
            writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
            writer.reset();     // flush/fecha antes de expor o arquivo
        }
    }

    if (! file.existsAsFile())
        return;

    juce::File toDelete;
    {
        const juce::ScopedLock sl (uiLock);
        toDelete     = previousFile;      // mantém só o atual e o anterior (arrasto em andamento)
        previousFile = exportedFile;
        exportedFile = file;
    }
    if (toDelete != juce::File())
        toDelete.deleteFile();
}
