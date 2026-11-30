#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <vector>

//==============================================================================
// IDs dos parâmetros (APVTS)
namespace ID
{
    inline constexpr const char* mode       = "mode";        // 0 Vocal, 1 Instrument
    inline constexpr const char* length     = "length";      // 0: 1/4  1: 1/2  2: 1 bar
    inline constexpr const char* size       = "size";        // 0..100 %
    inline constexpr const char* tone       = "tone";        // -100..+100 %
    inline constexpr const char* width      = "width";       // 0..150 %
    inline constexpr const char* tremRate   = "tremRate";    // 0 Off, 1 1/8, 2 1/16, 3 1/32
    inline constexpr const char* tremDepth  = "tremDepth";   // 0..100 %
    inline constexpr const char* output     = "output";      // -12..+6 dB
}

//==============================================================================
/** Executa TODO o pipeline de DSP fora da audio thread.

    Comunicação com a audio thread somente via atomics, buffers duplos e um
    SpinLock com try-lock (a audio thread nunca bloqueia nem aloca).
*/
class DSPWorker : public juce::Thread
{
public:
    enum State : int { Idle = 0, Capturing, Processing, Ready };

    DSPWorker (juce::AudioProcessorValueTreeState& apvtsRef,
               std::atomic<int>& stateRef,
               std::atomic<double>& bpmRef);
    ~DSPWorker() override;

    /** Message thread (prepareToPlay). Aloca os slots de captura. */
    void prepare (double sampleRate, int maxCaptureSamples);

    void run() override;

    //==================== Audio thread
    juce::AudioBuffer<float>& getWriteSlot() noexcept { return slots[writeIdx.load()]; }
    void publishCapture (int numSamples) noexcept;

    /** Copia até dest.getNumSamples() samples do swell a partir de srcPos.
        Retorna nº de samples copiados, 0 se chegou ao fim, -1 se ocupado. */
    int readProcessed (juce::AudioBuffer<float>& dest, int srcPos) noexcept;

    //==================== Qualquer thread
    void requestReprocess() noexcept         { if (hasCapture.load()) jobPending.store (true); }
    bool hasCaptureData() const noexcept     { return hasCapture.load(); }
    int  getProcessedLength() const noexcept { return processedLength.load(); }
    double getProcessedBpm() const noexcept  { return processedBpm.load(); }

    //==================== Message thread (UI)
    std::vector<float> getPeaks() const;
    juce::File getExportedFile() const;
    int getWaveformVersion() const noexcept  { return waveformVersion.load(); }

private:
    void process();
    void exportWav (const juce::AudioBuffer<float>& buf, const juce::String& tag);

    juce::AudioProcessorValueTreeState& apvts;
    std::atomic<int>&    state;
    std::atomic<double>& bpmRef;

    double fs = 0.0;

    // captura (buffer duplo: a audio thread escreve num, o worker lê o outro)
    juce::AudioBuffer<float> slots[2];
    std::atomic<int> slotLen[2] { { 0 }, { 0 } };
    std::atomic<int> writeIdx { 0 }, readyIdx { 0 }, captureGen { 0 };
    std::atomic<bool> hasCapture { false }, jobPending { false };

    // resultado
    juce::AudioBuffer<float> processedBuffer;
    juce::SpinLock bufferLock;
    std::atomic<int>    processedLength { 0 };
    std::atomic<double> processedBpm { 0.0 };

    // UI / export
    mutable juce::CriticalSection uiLock;
    std::vector<float> peaks;
    juce::File exportDir, exportedFile, previousFile;
    int exportCounter = 0;
    std::atomic<int> waveformVersion { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DSPWorker)
};
