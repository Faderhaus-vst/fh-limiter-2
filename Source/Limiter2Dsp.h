#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>
#include "TruePeak.h"
#include "Loudness.h"

/**
    DSP von FH Limiter 2 - ohne JUCE-Processor, damit der Test ihn direkt messen kann.

    Kette (pro Block, in Stücken von höchstens 512 Samples):
      DC-Filter -> Gain -> Upward-Kompression -> Transienten -> [Hochtasten] -> Stil-Sättigung -> Soft Clip
      -> Limiter-Kern -> [Heruntertasten]
      -> Ceiling-Wächter -> Unity-Abhören -> Dither -> Messung (Pegel, True Peak, Lautheit, Verlauf)

    Limiter-Kern (bei Oversampling auf der hohen Rate), alles in dB Absenkung je Kanal:
      req   = wie weit die Spitze über dem Ziel liegt (>= 0)
      R     = req, mit Channel-Link (Transienten) zum lautesten Kanal gezogen
      T     = gleitendes Maximum von R über das Lookahead-Fenster
      F     = schneller Teil: springt sofort auf T, geht mit kurzer (Stil-)Release zurück
      S     = langsamer Teil: folgt F (mit Channel-Link Release) mit Attack und Release, je nach Stil programmabhängig
      E     = max (F, S);  Absenkung = Mittelwert von E über das Lookahead-Fenster (weicher Einsatz)
    Weil E >= T und der Mittelwert genau über das Fenster läuft, in dem die Spitze liegt, ist das Ziel an jeder
    erfassten Spitze erreicht (gleiche Herleitung wie beim einfachen PB Limiter).

    Ceiling-Wächter (immer auf der Grundrate): erfasst die Spitzen des fertigen Signals - mit True Peak
    zwischen den Samples (16 Teilpunkte, Parabel-Verfeinerung) - und hält die Absenkung über die ganze
    Breite des Interpolationsfensters flach. Er fängt ab, was Kern, Hoch-/Heruntertasten und Zwischenwerte
    übrig lassen.

    Latenz (ganze Samples der Grundrate) = Oversampling-Filter + Lookahead (+ True-Peak-Fenster des Kerns ohne
    Oversampling) + Ceiling-Wächter. Ändern von Lookahead, Oversampling oder True Peak setzt den Zustand zurück.
*/
class Limiter2Dsp
{
public:
    enum class Style { transparent, punchy, dynamic, aggressive, safe, modern };
    static juce::StringArray styleNames() { return { "Transparent", "Punchy", "Dynamic", "Aggressive", "Safe", "Modern" }; }
    static juce::StringArray oversamplingNames() { return { "choice.oversampling.off", "2x", "4x", "8x" }; }
    static juce::StringArray ditherNames() { return { "choice.dither.off", "24 Bit", "20 Bit", "16 Bit", "12 Bit", "8 Bit" }; }
    static juce::StringArray shapingNames() { return { "choice.shaping.flat", "choice.shaping.light", "choice.shaping.optimized" }; }

    struct Settings
    {
        float gainDb = 0.0f;
        float ceilingDb = -1.0f;
        int style = (int) Style::modern;
        float lookaheadMs = 2.0f;
        float attackMs = 50.0f;
        float releaseMs = 250.0f;
        float linkTransients = 0.75f;   // 0..1
        float linkRelease = 1.0f;       // 0..1
        int oversampling = 0;           // 0 = aus, 1 = 2x, 2 = 4x, 3 = 8x
        bool truePeak = true;
        bool unityGain = false;
        int dither = 0;                 // Index in ditherNames()
        int shaping = 2;                // Index in shapingNames()
        bool dcFilter = false;

        // Vorstufen (alle 0/aus = Kette unverändert, Bit für Bit)
        float upwardDb = 0.0f;          // Upward-Kompression: leise Passagen bis zu so viel anheben (0..10 dB)
        float transient = 0.0f;         // Transienten betonen: 0..2 (0..200 %), Stereo-Link = linkTransients
        bool softClip = false;          // Soft Clip vor dem Limiter-Kern
        float clipMix = 1.0f;           // 0..1
        int clipMode = 0;               // Index in clipModeNames()
    };
    static juce::StringArray clipModeNames() { return { "choice.clipmode.round", "choice.clipmode.warm", "choice.clipmode.crisp" }; }

    /** Soft-Clip-Kennlinie (Betrag nie über 'ceiling'): Rund = tanh-Knie ab halber Ceiling (symmetrisch),
        Warm = unsymmetrisch (negative Halbwelle früher, gerade Obertöne), Knackig = linear bis 80 %, dann kubisch. */
    static float softClipCurve (float x, float ceiling, int mode) noexcept;

    //--- Eingangspegel lernen -----------------------------------------------------------
    enum LearnState { learnIdle, learnMeasuring, learnDone, learnFailed };
    /** Einige Sekunden (nur Abschnitte mit Signal) die integrierte Lautheit am Eingang (vor Gain) messen. */
    void startLearning (double seconds = 5.0) noexcept { learnRequest.store ((float) seconds); }
    std::atomic<int> learnState { learnIdle };
    std::atomic<float> learnedLufs { LoudnessMeter::silentLufs };
    std::atomic<float> learnProgress { 0.0f };   // 0..1
    /** Gain (dB), mit dem der gelernte Eingang die Ziel-Lautheit erreicht (0..30 dB). */
    static float gainForTarget (float inputLufs, float targetLufs) noexcept
    {
        return juce::jlimit (0.0f, 30.0f, targetLufs - inputLufs);
    }

    static constexpr double maxLookaheadMs = 5.0;
    static constexpr int chunk = 512;

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();
    void process (juce::AudioBuffer<float>&, const Settings&);

    /** Latenz in Samples für diese Einstellungen (so wie process() sie anwendet). */
    int latencyFor (const Settings&) const noexcept;
    int getLatencySamples() const noexcept { return latency; }

    /** Wie viele Samples der Wächter mehr als 0,1 dB absenken musste - für Test und Feinabstimmung. */
    juce::int64 getGuardActivity() const noexcept { return guardActive; }

    //--- Anzeige -----------------------------------------------------------------------
    struct Column { float inDb = -120.0f, outDb = -120.0f, grDb = 0.0f; };
    static constexpr int columnsPerSecond = 100;

    /** Neue Verlaufsspalten abholen (Editor-Thread). Rückgabe: Anzahl geschrieben. */
    int readColumns (Column* dest, int maxColumns) noexcept;

    LoudnessMeter loudness;
    std::atomic<float> truePeakHold { 0.0f };   // größter True Peak am Ausgang seit Reset (linear)
    std::atomic<float> reductionNow { 0.0f };   // größte Absenkung seit dem letzten Abholen (dB)
    void resetMeters() noexcept { loudness.requestReset(); truePeakResetRequested.store (true); }

private:
    //==============================================================================
    struct SlidingMax
    {
        void prepare (int maxWindow);
        void setWindow (int w) noexcept { window = juce::jlimit (1, (int) value.size() - 1, w); reset(); }
        void reset() noexcept { head = size = 0; n = 0; }
        float push (float x) noexcept;

        int window = 1, head = 0, size = 0;
        juce::int64 n = 0;
        std::vector<float> value;
        std::vector<juce::int64> index;
    };

    struct Box
    {
        void prepare (int maxWindow) { ring.assign ((size_t) juce::jmax (1, maxWindow), 0.0f); }
        void setWindow (int w) noexcept { window = juce::jlimit (1, (int) ring.size(), w); reset(); }
        void reset() noexcept { std::fill (ring.begin(), ring.end(), 0.0f); sum = 0.0; pos = 0; count = 0; }
        float push (float x) noexcept
        {
            sum += (double) x - (double) ring[(size_t) pos];
            ring[(size_t) pos] = x;
            pos = (pos + 1) % window;
            if (++count >= 65536)   // Rundungsdrift der laufenden Summe bereinigen
            {
                count = 0;
                sum = 0.0;
                for (int k = 0; k < window; ++k)
                    sum += ring[(size_t) k];
            }
            return (float) juce::jmax (0.0, sum / (double) window);
        }

        std::vector<float> ring;
        double sum = 0.0;
        int window = 1, pos = 0, count = 0;
    };

    struct Delay
    {
        void prepare (int maxDelay) { ring.assign ((size_t) maxDelay + 1, 0.0f); }
        void setDelay (int d) noexcept { delay = juce::jlimit (0, (int) ring.size() - 1, d); reset(); }
        void reset() noexcept { std::fill (ring.begin(), ring.end(), 0.0f); pos = 0; }
        float push (float x) noexcept
        {
            if (delay == 0)
                return x;
            const int size = (int) ring.size();
            ring[(size_t) pos] = x;
            const float y = ring[(size_t) ((pos - delay + size) % size)];
            pos = (pos + 1) % size;
            return y;
        }

        std::vector<float> ring;
        int delay = 0, pos = 0;
    };

    /** Spitzen-Stufe: Kern (mit langsamem Teil) oder Wächter (flache Absenkung über das TP-Fenster). */
    struct Stage
    {
        struct Params
        {
            float targetDb = 0.0f;
            float linkTransients = 1.0f, linkRelease = 1.0f;
            float fastReleaseCoef = 0.0f;
            bool useSlow = false;
            float slowAttackCoef = 0.0f, slowReleaseLogCoef = -0.001f, programDependency = 0.0f;
        };

        void prepare (int maxWindow, int phases, int halfTaps);
        /** window W, plateau: Absenkung über das ganze Interpolationsfenster flach halten (Wächter). */
        void configure (int window, bool plateau, bool estimate);
        void reset();
        int getDelay() const noexcept { return delay; }

        void process (float* const* ch, int numCh, int n, const Params&, float* grOut) noexcept;

        std::array<PeakInterpolator, 2> estimator;
        std::array<SlidingMax, 2> hold;
        std::array<Box, 2> box;
        std::array<Delay, 2> audio;
        std::array<float, 2> fast {}, slow {};
        int estimatorHalf = 1;
        bool useEstimator = false;
        int delay = 0;
    };

    //==============================================================================
    struct StyleShape { float fastReleaseMs, attackScale, releaseScale, programDependency, saturation; };
    static StyleShape shapeOf (int style) noexcept;

    struct Structure { int oversampling, lookahead; bool truePeak; };
    Structure structureFor (const Settings&) const noexcept;
    void configure (const Settings&);
    void processChunk (float* const* ch, int numCh, int n, const Settings&);
    void applyDither (float* const* ch, int numCh, int n, const Settings&, float ceilingLin) noexcept;
    static float ditherHeadroom (const Settings&) noexcept;
    void pushColumns (int numCh, float* const* ch, int n) noexcept;

    double sampleRate = 44100.0;
    int channels = 2;
    int latency = 0;

    Structure current { -1, -1, false };
    int factor = 1;

    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 4> oversamplers;   // [0] ungenutzt
    Stage core, guard;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inputGain { 1.0f }, unityGain { 1.0f };
    juce::SmoothedValue<float> ceilingDb { -1.0f }, dcMix { 0.0f }, saturation { 0.0f };
    juce::SmoothedValue<float> upwardAmount { 0.0f }, transientAmount { 0.0f }, clipAmount { 0.0f };
    bool first = true;

    // Vorstufen
    float upEnv = 0.0f, upAttackCoef = 0.0f, upReleaseCoef = 0.0f;
    std::array<float, 2> trFast {}, trSlow {};
    float trReleaseCoef = 0.0f, trSlowAttackCoef = 0.0f;

    // Lernen
    LoudnessMeter learnMeter;
    std::atomic<float> learnRequest { 0.0f };
    juce::int64 learnLeft = 0, learnTotal = 1;
    std::vector<float> learnBuf;

    float dcCoef = 0.999f;
    std::array<float, 2> dcX {}, dcY {};

    std::array<std::array<float, 4>, 2> ditherError {};
    juce::uint32 rng = 0x12345678u;

    std::array<PeakInterpolator, 2> meterTp;
    std::atomic<bool> truePeakResetRequested { false };
    float truePeakMax = 0.0f;
    juce::int64 guardActive = 0;

    std::vector<float> coreGrOs, coreGr, guardGr, inPeak;

    static constexpr int fifoSize = 4096;
    std::array<Column, fifoSize> fifo;
    juce::AbstractFifo columnFifo { fifoSize };
    int columnLength = 480, columnPos = 0;
    float colIn = 0.0f, colOut = 0.0f, colGr = 0.0f;
    std::array<float, 64> inHistory {};
    int inHistoryPos = 0;
};
