// Messprogramm für FH Limiter 2 - läuft im Release-CI, Release nur wenn alles grün ist.
#include "PbTest.h"
#include "Limiter2Dsp.h"
#include <memory>

using namespace pbtest;

namespace
{
    constexpr double sr = 48000.0;

    /** Unabhängige True-Peak-Messung: 32-fach, gefensterte sinc (Blackman) mit 2x64 Stützstellen. */
    struct TruePeakMeter
    {
        static constexpr int P = 32, H = 64;
        std::vector<std::vector<double>> taps;

        TruePeakMeter() : taps (P, std::vector<double> (2 * H))
        {
            for (int j = 1; j < P; ++j)
            {
                const double t = (double) j / P;
                double sum = 0.0;
                for (int k = 0; k < 2 * H; ++k)
                {
                    const double o = (double) (k - H + 1) - t;
                    const double r = o / H;
                    const double w = 0.42 + 0.5 * std::cos (juce::MathConstants<double>::pi * r)
                                     + 0.08 * std::cos (2.0 * juce::MathConstants<double>::pi * r);
                    taps[(size_t) j][(size_t) k] = std::sin (juce::MathConstants<double>::pi * o) / (juce::MathConstants<double>::pi * o) * w;
                    sum += taps[(size_t) j][(size_t) k];
                }
                for (auto& v : taps[(size_t) j]) v /= sum;
            }
        }

        float operator() (const Buffer& b, int start = 0) const
        {
            float m = 0.0f;
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
            {
                const float* x = b.getReadPointer (ch);
                for (int n = juce::jmax (start, H); n < b.getNumSamples() - H; ++n)
                {
                    m = juce::jmax (m, std::abs (x[n]));
                    for (int j = 1; j < P; ++j)
                    {
                        double v = 0.0;
                        const auto& tp = taps[(size_t) j];
                        for (int k = 0; k < 2 * H; ++k)
                            v += tp[(size_t) k] * x[n + k - H + 1];
                        m = juce::jmax (m, (float) std::abs (v));
                    }
                }
            }
            return m;
        }
    };

    const TruePeakMeter& tpMeter() { static TruePeakMeter m; return m; }

    /** Feine Messung (32-fach, lange sinc) - für bandbegrenzte Signale. */
    float truePeak (const Buffer& b, int start = 0) { return tpMeter() (b, start); }

    /** True Peak nach ITU-R BS.1770-4 (4-fach mit dem Messfilter der Norm) - wie ein normgerechter Messer. */
    float normTruePeak (const Buffer& b, int start = 0)
    {
        float m = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            const float* x = b.getReadPointer (ch);
            for (int n = juce::jmax (start, 11); n < b.getNumSamples(); ++n)
                m = juce::jmax (m, PeakInterpolator::normPeak (x + n - 11));
        }
        return m;
    }

    /** Beides zusammen: was immer höher misst. */
    float bothTruePeak (const Buffer& b, int start = 0) { return juce::jmax (truePeak (b, start), normTruePeak (b, start)); }

    void run (Limiter2Dsp& dsp, Buffer& b, const Limiter2Dsp::Settings& s, int block = 480)
    {
        for (int pos = 0; pos < b.getNumSamples(); pos += block)
        {
            const int n = juce::jmin (block, b.getNumSamples() - pos);
            Buffer view (b.getArrayOfWritePointers(), b.getNumChannels(), pos, n);
            dsp.process (view, s);
        }
    }

    std::unique_ptr<Limiter2Dsp> make (const Limiter2Dsp::Settings& s, double rate = sr, int channels = 2)
    {
        auto d = std::make_unique<Limiter2Dsp>();
        d->prepare (rate, 480, channels);
        Buffer warm (channels, 16);
        warm.clear();
        d->process (warm, s);
        d->reset();
        return d;
    }

    /** Musikähnliches Prüfsignal: Schläge, Bass, Rauschen, ein hoher Ton bei fs/4 mit 45° (Zwischenwerte!). */
    Buffer program (double rate, double seconds, int seed, bool fullBand = true)
    {
        Buffer b (2, (int) (rate * seconds));
        juce::Random rng (seed);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / rate, beat = std::fmod (t, 0.375);
            const double kick = 0.9 * std::exp (-beat / 0.06) * std::sin (juce::MathConstants<double>::twoPi * 60.0 * beat);
            const double hatEnv = 0.3 * std::exp (-std::fmod (t, 0.1875) / 0.01);
            const double hat = fullBand ? hatEnv * (rng.nextFloat() * 2.0 - 1.0)   // Rauschen bis Nyquist
                                        : hatEnv * std::sin (juce::MathConstants<double>::twoPi * (9000.0 + 1000.0 * seed) * t);
            const double pad = 0.25 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t);
            const double high = 0.3 * std::sin (juce::MathConstants<double>::twoPi * rate * 0.25 * t + 0.785398);
            b.setSample (0, i, (float) (kick + hat + pad + high));
            b.setSample (1, i, (float) (kick * 0.8 + hat + pad - high * 0.5));
        }
        return b;
    }

    Buffer squareBurst (double rate, double seconds)
    {
        Buffer b (2, (int) (rate * seconds));
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / rate;
            const float v = (std::fmod (t * 997.0, 1.0) < 0.5 ? 0.8f : -0.8f) * (std::fmod (t, 0.5) < 0.25 ? 1.0f : 0.1f);
            b.setSample (0, i, v);
            b.setSample (1, i, -v);
        }
        return b;
    }

    Buffer fsQuarter (double rate, double seconds, int channels = 2)
    {
        Buffer x (channels, (int) (rate * seconds));
        for (int i = 0; i < x.getNumSamples(); ++i)
            for (int ch = 0; ch < channels; ++ch)
                x.setSample (ch, i, (float) std::sin (juce::MathConstants<double>::halfPi * i + 0.785398));
        return x;
    }
}

int main()
{
    Report r ("FH Limiter 2");
    const auto names = Limiter2Dsp::styleNames();

    //--- Ceiling (Sample-Spitzen) ---------------------------------------------------------
    {
        float worstOver = -100.0f;
        int cases = 0;
        bool finite = true;
        for (int os = 0; os <= 3; ++os)
            for (float la : { 0.0f, 1.0f, 5.0f })
                for (int style = 0; style < 6; ++style)
                {
                    Limiter2Dsp::Settings s;
                    s.truePeak = false;
                    s.oversampling = os;
                    s.lookaheadMs = la;
                    s.style = style;
                    s.gainDb = 12.0f;
                    s.ceilingDb = -1.0f;
                    s.attackMs = style == 3 ? 0.0f : 50.0f;
                    auto d = make (s);
                    auto x = (style % 2 == 0) ? program (sr, 1.5, style + 7 * os) : squareBurst (sr, 1.5);
                    run (*d, x, s);
                    finite = finite && allFinite (x);
                    worstOver = juce::jmax (worstOver, toDb (peak (x)) - s.ceilingDb);
                    ++cases;
                }
        r.check (worstOver <= 0.0001f, "Sample-Spitzen nie über der Ceiling (" + juce::String (cases)
                                           + " Fälle: alle Stile, Oversampling Aus-8x, Lookahead 0/1/5 ms; größter Abstand "
                                           + fmt (worstOver, 4) + " dB)");
        r.check (finite, "keine NaN/Inf bei +12 dB in den Limiter");
    }

    //--- Ceiling mit True Peak -----------------------------------------------------------
    {
        // Breitbandiges Rauschen hat ohne festgelegtes Filter keinen eindeutigen True Peak: je länger die sinc,
        // desto höher. Deshalb zählt für Rauschen das Messfilter der Norm, für bandbegrenzte Signale die feine Messung.
        auto n = noise (0.6, 44100.0, 0.5f, 1, 4);
        juce::String line;
        for (int h : { 16, 32, 64, 128 })
        {
            PeakInterpolator pi;
            pi.prepare (16, h, true);
            float m = 0.0f;
            for (int i = 0; i < n.getNumSamples(); ++i)
                m = juce::jmax (m, pi.push (n.getSample (0, i)));
            line << " " << (2 * h) << " Stützstellen " << fmt (toDb (m), 2) << " dB;";
        }
        std::printf ("        Info - Rauschen, Spitze je nach Filterlänge:%s Norm BS.1770-4 %.2f dBTP\n",
                     line.toRawUTF8(), toDb (normTruePeak (n)));
    }
    for (bool fullBand : { true, false })
    {
        float worstOver = -100.0f, worstNorm = -100.0f;
        juce::int64 guard = 0, samples = 0;
        juce::String detail;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (int os = 0; os <= 3; ++os)
                for (float la : { 0.0f, 2.0f })
                    for (float ceil : { -1.0f, -0.1f })
                    {
                        Limiter2Dsp::Settings s;
                        s.truePeak = true;
                        s.oversampling = os;
                        s.lookaheadMs = la;
                        s.ceilingDb = ceil;
                        s.gainDb = 9.0f;
                        s.style = (os + (int) la) % 6;
                        auto d = make (s, rate);
                        auto x = program (rate, 0.6, os * 3 + (int) la, fullBand);
                        run (*d, x, s);
                        const int start = (int) (0.02 * rate);
                        const float normOver = toDb (normTruePeak (x, start)) - ceil;
                        worstNorm = juce::jmax (worstNorm, normOver);
                        const float over = fullBand ? normOver : toDb (truePeak (x, start)) - ceil;
                        if (over > worstOver)
                        {
                            worstOver = over;
                            detail = juce::String (rate / 1000.0, 1) + " kHz, OS " + Limiter2Dsp::oversamplingNames()[os]
                                     + ", Lookahead " + juce::String (la, 0) + " ms";
                        }
                        guard += d->getGuardActivity();
                        samples += x.getNumSamples();
                    }
        const juce::String cases = " in 48 Fällen (44,1/48/96 kHz, OS Aus-8x, Lookahead 0/2 ms, Ceiling -1/-0,1, +9 dB, verschiedene Stile)";
        if (fullBand)
            r.check (worstNorm <= 0.0f, "True Peak nach BS.1770-4 nie über der Ceiling, Signal mit Rauschen bis Nyquist" + cases
                                            + " - größter Abstand " + fmt (worstNorm, 4) + " dB");
        else
        {
            r.check (worstNorm <= 0.0f, "True Peak nach BS.1770-4 nie über der Ceiling, Signal ohne Rauschen" + cases
                                            + " - größter Abstand " + fmt (worstNorm, 4) + " dB");
            // feine Messung (32-fach, lange sinc bis Nyquist): Anteile direkt unter Nyquist, die das Limiting selbst erzeugt,
            // rekonstruiert jedes Filter etwas anders - hier ist eine kleine Toleranz ehrlich
            r.check (worstOver <= 0.06f, "True Peak fein gemessen (32-fach, 128 Stützstellen): höchstens "
                                             + fmt (worstOver, 4) + " dB über der Ceiling (Toleranz 0,06 dB; " + detail + ")");
        }
        std::printf ("        Wächter griff bei %.1f %% der Samples ein (mehr als 0,1 dB, inkl. 20 ms Rückkehr)\n", 100.0 * (double) guard / (double) samples);
    }
    {

        // klassischer Zwischenwert-Fall: fs/4 mit 45° Phase, Samples bei 0,707 der Spitze
        Limiter2Dsp::Settings s;
        s.truePeak = true;
        s.ceilingDb = -1.0f;
        auto d = make (s);
        auto x = fsQuarter (sr, 1.0);
        const float inSample = toDb (peak (x)), inTrue = toDb (truePeak (x));
        run (*d, x, s);
        const float outTrue = toDb (truePeak (x, (int) (0.05 * sr))), outSample = toDb (peak (x, (int) (0.05 * sr)));
        r.check (outTrue <= -1.0f && outTrue > -1.5f,
                 "fs/4-Ton (Samples " + fmt (inSample, 1) + " dBFS, wahre Spitze " + fmt (inTrue, 1) + " dBTP): Ausgang "
                     + fmt (outTrue, 3) + " dBTP (Samples " + fmt (outSample, 2) + " dBFS), Ceiling -1");

        Limiter2Dsp::Settings off = s;
        off.truePeak = false;
        auto d2 = make (off);
        auto y = fsQuarter (sr, 1.0);
        run (*d2, y, off);
        const float yTrue = toDb (truePeak (y, (int) (0.05 * sr)));
        r.check (yTrue > -0.5f, "zum Vergleich ohne True Peak: Zwischenwert bleibt bei " + fmt (yTrue, 2) + " dBTP");
    }

    //--- Gain -------------------------------------------------------------------------------
    for (float gain : { 0.0f, 6.0f, 12.0f, 24.0f })
    {
        Limiter2Dsp::Settings s;
        s.gainDb = gain;
        s.ceilingDb = 0.0f;
        auto d = make (s);
        auto x = sine (1000.0, 1.0, sr, juce::Decibels::decibelsToGain (-36.0f));
        run (*d, x, s);
        const float out = toDb (peak (x, (int) (0.5 * sr)));
        r.check (near (out, -36.0f + gain, 0.05f), "Gain " + fmt (gain, 0) + " dB: -36 dBFS -> " + fmt (out, 2) + " dBFS");
    }
    {
        Limiter2Dsp::Settings s;
        s.gainDb = 12.0f;
        s.unityGain = true;
        auto d = make (s);
        auto x = sine (1000.0, 1.0, sr, juce::Decibels::decibelsToGain (-36.0f));
        run (*d, x, s);
        const float out = toDb (peak (x, (int) (0.5 * sr)));
        r.check (near (out, -36.0f, 0.05f), "Unity-Abhören: +12 dB Gain, Ausgang " + fmt (out, 2) + " dBFS (wie Eingang)");

        s.gainDb = 18.0f;
        auto d2 = make (s);
        auto y = sine (1000.0, 1.0, sr, juce::Decibels::decibelsToGain (-6.0f));
        run (*d2, y, s);
        const float outLoud = toDb (peak (y, (int) (0.5 * sr)));
        r.check (outLoud < -16.0f, "Unity-Abhören: laut (+18 dB, -6 dBFS rein) -> " + fmt (outLoud, 1)
                                       + " dBFS, man hört nur die Absenkung");
    }
    {
        Limiter2Dsp::Settings s;
        s.gainDb = 12.0f;
        s.ceilingDb = -3.0f;
        auto d = make (s);
        auto x = sine (100.0, 2.0, sr, 0.5f);
        run (*d, x, s);
        const float out = toDb (peak (x, (int) sr));
        r.check (out <= -3.0f && out > -3.3f, "Dauerton +12 dB über der Ceiling: Ausgang " + fmt (out, 2) + " dBFS (Ceiling -3)");
    }

    //--- Lautheit (BS.1770 / EBU Tech 3341) -----------------------------------------------
    for (double rate : { 44100.0, 48000.0 })
        for (float level : { -23.0f, -18.0f, -33.0f })
        {
            Limiter2Dsp::Settings s;
            s.ceilingDb = 0.0f;
            s.truePeak = false;
            auto d = make (s, rate);
            auto x = sine (1000.0, 20.0, rate, juce::Decibels::decibelsToGain (level));
            run (*d, x, s);
            const float m = d->loudness.momentary.load(), st = d->loudness.shortTerm.load(), in = d->loudness.integrated.load();
            r.check (near (m, level, 0.1f) && near (st, level, 0.1f) && near (in, level, 0.1f),
                     "1 kHz " + fmt (level, 0) + " dBFS stereo, " + fmt ((float) rate / 1000.0f, 1) + " kHz: M " + fmt (m) + ", S "
                         + fmt (st) + ", I " + fmt (in) + " LUFS (Soll " + fmt (level, 1) + ")");
        }
    {
        // Gating: zweiter Teil liegt 13 LU tiefer, also unter dem relativen Gate (-10 LU), und zählt nicht
        Limiter2Dsp::Settings s;
        s.ceilingDb = 0.0f;
        s.truePeak = false;
        auto d = make (s);
        auto a = sine (1000.0, 10.0, sr, juce::Decibels::decibelsToGain (-23.0f));
        auto b = sine (1000.0, 10.0, sr, juce::Decibels::decibelsToGain (-36.0f));
        run (*d, a, s);
        run (*d, b, s);
        const float in = d->loudness.integrated.load();
        r.check (near (in, -23.0f, 0.1f), "Gating: 10 s -23 dBFS + 10 s -36 dBFS -> integriert " + fmt (in) + " LUFS (Soll -23,0)");

        auto quiet = silence (5.0, sr);
        run (*d, quiet, s);
        r.check (near (d->loudness.integrated.load(), -23.0f, 0.1f), "Stille (unter -70 LUFS) ändert den integrierten Wert nicht");
        r.check (d->loudness.shortTerm.load() < -90.0f, "Short-Term fällt in der Stille ab");
    }
    {
        Limiter2Dsp::Settings s;
        s.ceilingDb = 0.0f;
        s.truePeak = false;
        auto d = make (s, sr, 1);
        auto x = sine (1000.0, 10.0, sr, juce::Decibels::decibelsToGain (-23.0f), 1);
        run (*d, x, s);
        const float in = d->loudness.integrated.load();
        r.check (near (in, -26.01f, 0.1f), "Mono: 1 kHz -23 dBFS ein Kanal -> " + fmt (in) + " LUFS (Soll -26,0: halbe Leistung)");
    }

    //--- Latenz ---------------------------------------------------------------------------
    {
        bool allOk = true;
        juce::String list;
        for (int os = 0; os <= 3; ++os)
            for (bool tp : { false, true })
                for (float la : { 0.0f, 1.0f, 5.0f })
                {
                    Limiter2Dsp::Settings s;
                    s.oversampling = os;
                    s.truePeak = tp;
                    s.lookaheadMs = la;
                    s.ceilingDb = 0.0f;
                    auto d = make (s);
                    // bandbegrenzter Klick (Hann-Fenster, 33 Samples) - Oversampling-Filter verändern ihn kaum
                    Buffer x (2, 4096), ref (1, 4096);
                    x.clear();
                    ref.clear();
                    for (int k = 0; k <= 32; ++k)
                    {
                        const float v = 0.25f * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * k / 32.0f));
                        x.setSample (0, 100 + k, v);
                        x.setSample (1, 100 + k, v);
                        ref.setSample (0, 100 + k, v);
                    }
                    run (*d, x, s, 256);
                    // Verzögerung = Lage des Maximums der Kreuzkorrelation
                    int measured = -1;
                    double best = -1.0;
                    for (int lag = 0; lag < 1000; ++lag)
                    {
                        double c = 0.0;
                        for (int k = 100; k <= 132; ++k)
                            c += (double) ref.getSample (0, k) * x.getSample (0, k + lag);
                        if (c > best) { best = c; measured = lag; }
                    }
                    const int reported = d->getLatencySamples();
                    const bool ok = measured == reported && reported == d->latencyFor (s)
                                    && near (x.getSample (0, 116 + reported), 0.25f, 0.005f);
                    allOk = allOk && ok;
                    if (! ok || la == 1.0f)
                        list << "\n        OS " << Limiter2Dsp::oversamplingNames()[os] << (tp ? " TP" : "   ") << " LA "
                             << juce::String (la, 0) << " ms: gemeldet " << reported << ", gemessen " << measured
                             << (ok ? "" : "  <-- FALSCH");
                }
        r.check (allOk, "Latenz = gemessene Verzögerung (Kreuzkorrelation, alle 24 Kombinationen), Klick unverändert" + list);
    }

    //--- Stabilität, Stille, Mono, Channel-Link ------------------------------------------------
    {
        Limiter2Dsp::Settings s;
        s.gainDb = 30.0f;
        s.oversampling = 2;
        s.style = 3;
        auto d = make (s);
        Buffer x (2, (int) sr);
        juce::Random rng (3);
        for (int i = 0; i < x.getNumSamples(); ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                const int k = i % 4000;
                float v = rng.nextFloat() * 40.0f - 20.0f;           // weit über 0 dBFS
                if (k < 300) v = 1.0e-38f;                           // Denormale
                if (k >= 300 && k < 400) v = (i & 1) ? 1.0f : -1.0f; // Nyquist
                x.setSample (ch, i, v);
            }
        run (*d, x, s);
        r.check (allFinite (x) && peak (x) <= juce::Decibels::decibelsToGain (-1.0f) * 1.00001f,
                 "Extremsignal (+30 dB Gain, +26 dBFS Rauschen, Denormale, Nyquist): endlich, unter der Ceiling");

        auto st = make (s);
        auto z = silence (1.0, sr);
        run (*st, z, s);
        r.check (peak (z) == 0.0f, "Stille bleibt Stille");
    }
    {
        Limiter2Dsp::Settings s;
        s.gainDb = 12.0f;
        s.truePeak = true;
        s.oversampling = 1;
        auto d = make (s, sr, 1);
        auto x = program (sr, 1.0, 5);
        Buffer mono (1, x.getNumSamples());
        mono.copyFrom (0, 0, x, 0, 0, x.getNumSamples());
        run (*d, mono, s);
        const float tp = toDb (normTruePeak (mono, 2400));
        r.check (allFinite (mono) && tp <= -1.0f, "Mono: True Peak nach Norm " + fmt (tp, 3) + " dBTP (Ceiling -1)");
    }
    {
        // Link: nur links laut. 0 % -> rechts unverändert, 100 % -> rechts bekommt dieselbe Absenkung wie links
        float rightDb[2], leftGr[2], rightGr[2];
        for (int k = 0; k < 2; ++k)
        {
            Limiter2Dsp::Settings s;
            s.linkTransients = s.linkRelease = (float) k;
            s.ceilingDb = -6.0f;
            s.truePeak = false;
            auto d = make (s);
            Buffer x (2, (int) sr);
            for (int i = 0; i < x.getNumSamples(); ++i)
            {
                x.setSample (0, i, 0.9f * (float) std::sin (juce::MathConstants<double>::twoPi * 200.0 * i / sr));
                x.setSample (1, i, 0.1f * (float) std::sin (juce::MathConstants<double>::twoPi * 300.0 * i / sr));
            }
            Buffer in;
            in.makeCopyOf (x);
            run (*d, x, s);
            const int lat = d->getLatencySamples(), start = (int) (0.5 * sr), len = (int) (0.4 * sr);
            leftGr[k] = toDb (x.getRMSLevel (0, start + lat, len) / in.getRMSLevel (0, start, len));
            rightGr[k] = toDb (x.getRMSLevel (1, start + lat, len) / in.getRMSLevel (1, start, len));
            Buffer right (1, x.getNumSamples());
            right.copyFrom (0, 0, x, 1, 0, x.getNumSamples());
            rightDb[k] = toDb (peak (right, start));
        }
        r.check (near (rightDb[0], -20.0f, 0.1f) && near (rightGr[1], leftGr[1], 1.0f) && rightGr[1] < -3.0f,
                 "Channel-Link: rechts (leise) bei 0 % unverändert (" + fmt (rightDb[0], 2) + " dBFS); bei 100 % Absenkung rechts "
                     + fmt (rightGr[1], 2) + " dB, links " + fmt (leftGr[1], 2) + " dB");
    }

    //--- Release, Attack, Stile ----------------------------------------------------------------
    {
        float after[2];
        int k = 0;
        for (float rel : { 50.0f, 1000.0f })
        {
            Limiter2Dsp::Settings s;
            s.releaseMs = rel;
            s.attackMs = 0.0f;
            s.style = 4;
            s.truePeak = false;
            s.ceilingDb = -12.0f;
            auto d = make (s);
            auto loud = sine (500.0, 1.0, sr, 1.0f);
            auto quiet = sine (500.0, 0.3, sr, 0.1f);
            run (*d, loud, s);
            run (*d, quiet, s);
            after[k++] = toDb (peak (quiet, (int) (0.2 * sr), (int) (0.05 * sr)));
        }
        r.check (after[0] > after[1] + 3.0f, "Release wirkt: 200 ms nach dem Pegelsprung bei Release 50 ms "
                                                 + fmt (after[0], 1) + " dBFS, bei 1000 ms " + fmt (after[1], 1) + " dBFS");
    }
    {
        // Attack: kurz -> langsamer Teil baut sich sofort auf, Schläge erholen sich langsam (leiser zwischen den Schlägen)
        float between[2];
        int k = 0;
        for (float att : { 0.0f, 1000.0f })
        {
            Limiter2Dsp::Settings s;
            s.attackMs = att;
            s.releaseMs = 1000.0f;
            s.style = 0;
            s.truePeak = false;
            s.ceilingDb = -12.0f;
            auto d = make (s);
            Buffer x (2, (int) (2.0 * sr));
            for (int i = 0; i < x.getNumSamples(); ++i)
            {
                const double t = i / sr;
                const float v = (float) ((std::fmod (t, 0.25) < 0.01 ? 0.9 : 0.05) * std::sin (juce::MathConstants<double>::twoPi * 400.0 * t));
                x.setSample (0, i, v);
                x.setSample (1, i, v);
            }
            run (*d, x, s);
            between[k++] = toDb (peak (x, (int) (1.5 * sr + 0.15 * sr), (int) (0.05 * sr)));
        }
        r.check (between[1] > between[0] + 2.0f, "Attack wirkt: zwischen kurzen Schlägen bei Attack 0 ms " + fmt (between[0], 1)
                                                     + " dBFS, bei 1000 ms " + fmt (between[1], 1) + " dBFS (erholt sich schneller)");
    }
    {
        juce::String line;
        for (int style = 0; style < 6; ++style)
        {
            Limiter2Dsp::Settings s;
            s.style = style;
            s.gainDb = 10.0f;
            s.truePeak = false;
            auto d = make (s);
            auto x = program (sr, 3.0, 11);
            run (*d, x, s);
            const float rmsOut = toDb (x.getRMSLevel (0, (int) sr, (int) (1.9 * sr)));
            line << "\n        " << names[style] << ": RMS " << fmt (rmsOut, 2) << " dBFS, Spitze " << fmt (toDb (peak (x)), 2) << " dBFS";
        }
        r.check (true, "Stile (gleiches Signal, +10 dB):" + line);
    }

    //--- Dither, DC --------------------------------------------------------------------------
    {
        Limiter2Dsp::Settings s;
        s.dither = 3;   // 16 Bit
        s.shaping = 2;
        s.gainDb = 6.0f;
        auto d = make (s);
        auto x = program (sr, 1.0, 9);
        run (*d, x, s);
        const float q = std::ldexp (1.0f, -15);
        bool onGrid = true;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < x.getNumSamples(); ++i)
            {
                const float v = x.getSample (ch, i) / q;
                onGrid = onGrid && std::abs (v - std::round (v)) < 1.0e-3f;
            }
        r.check (onGrid, "Dither 16 Bit: alle Samples auf dem 16-Bit-Raster");
        const float tp = toDb (normTruePeak (x, 2400));
        r.check (tp <= -1.0f, "Dither 16 Bit: True Peak " + fmt (tp, 3) + " dBTP (Ceiling -1)");

        float lowNoise[3] = {};
        for (int shaping = 0; shaping < 3; ++shaping)
        {
            Limiter2Dsp::Settings t;
            t.dither = 3;
            t.shaping = shaping;
            auto e = make (t);
            auto z = silence (2.0, sr);
            run (*e, z, t);
            const float total = toDb (z.getRMSLevel (0, 4800, 4800 * 18));
            float low = 0.0f;
            for (double f : { 200.0, 500.0, 1000.0, 2000.0, 3000.0 })
                low += magnitudeAt (z, f, sr, 0, 4800, 4800 * 18);
            lowNoise[shaping] = toDb (low / 5.0f);
            std::printf ("        Dither %s: Rauschen gesamt %.1f dBFS, Mittel 0,2-3 kHz %.1f dB\n",
                         Limiter2Dsp::shapingNames()[shaping].toRawUTF8(), total, lowNoise[shaping]);
        }
        r.check (lowNoise[2] < lowNoise[0] - 3.0f, "Noise-Shaping schiebt Rauschen aus dem Bereich 0,2-3 kHz ("
                                                       + fmt (lowNoise[0] - lowNoise[2], 1) + " dB weniger als flach)");
    }
    {
        Limiter2Dsp::Settings s;
        s.dcFilter = true;
        s.ceilingDb = 0.0f;
        auto d = make (s);
        auto x = sine (1000.0, 3.0, sr, 0.2f);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < x.getNumSamples(); ++i)
                x.setSample (ch, i, x.getSample (ch, i) + 0.3f);
        run (*d, x, s);
        double mean = 0.0;
        const int start = 2 * (int) sr;
        for (int i = start; i < x.getNumSamples(); ++i)
            mean += x.getSample (0, i);
        mean /= (x.getNumSamples() - start);
        const float tone = magnitudeAt (x, 1000.0, sr, 0, start, (int) sr);
        r.check (std::abs (mean) < 0.002 && near (toDb (tone), toDb (0.2f), 0.05f),
                 "DC-Filter: Gleichanteil 0,3 -> " + fmt ((float) mean, 4) + ", 1-kHz-Ton unverändert (" + fmt (toDb (tone), 2) + " dB)");
    }

    //--- Parameterwechsel ohne Knackser ----------------------------------------------------------
    {
        Limiter2Dsp::Settings s;
        s.truePeak = false;
        s.ceilingDb = 0.0f;
        auto d = make (s);
        auto x = sine (200.0, 2.0, sr, 0.1f);
        for (int pos = 0; pos < x.getNumSamples(); pos += 480)
        {
            s.gainDb = (pos / 480) % 20 < 10 ? 0.0f : 12.0f;
            s.ceilingDb = (pos / 480) % 14 < 7 ? 0.0f : -6.0f;
            Buffer view (x.getArrayOfWritePointers(), 2, pos, 480);
            d->process (view, s);
        }
        const float sineStep = 0.1f * 3.98f * (float) (juce::MathConstants<double>::twoPi * 200.0 / sr);
        const float step = maxStep (x) / sineStep;
        r.check (step < 1.5f, "Gain/Ceiling springen alle 10 ms: größter Sample-Sprung " + fmt (step, 2) + "x des Sinus-Schritts (bei 4-facher Lautstärke)");
    }

    //=== Vorstufen: Upward, Transienten, Soft Clip; Eingangspegel lernen ================================
    // Pegeländerung bei 1 kHz im eingeschwungenen Teil (ab 1 s) gegenüber dem Eingang
    const auto toneChange = [] (const Limiter2Dsp::Settings& s, float dbfs, double hz = 1000.0)
    {
        auto d = make (s);
        auto in = sine (hz, 2.0, sr, juce::Decibels::decibelsToGain (dbfs));
        auto out = in;
        run (*d, out, s);
        const int lat = d->getLatencySamples(), start = (int) sr, len = (int) (0.8 * sr);
        return toDb (magnitudeAt (out, hz, sr, 0, start + lat, len)) - toDb (magnitudeAt (in, hz, sr, 0, start, len));
    };

    //--- alles 0/aus: Bit für Bit wie ohne die Vorstufen ----------------------------------------------------
    {
        Limiter2Dsp::Settings plain;
        plain.gainDb = 9.0f;
        auto changed = plain;
        changed.clipMix = 0.3f;     // ohne Soft Clip ohne Wirkung
        changed.clipMode = 2;
        auto a = program (sr, 3.0, 11), b = a;
        auto da = make (plain), db = make (changed);
        run (*da, a, plain);
        run (*db, b, changed);
        bool identical = true;
        for (int ch = 0; ch < 2; ++ch)
            identical = identical && std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch), sizeof (float) * (size_t) a.getNumSamples()) == 0;
        r.check (identical, "Upward 0, Transienten 0, Soft Clip aus (Mix/Charakter verstellt): Ausgang Bit für Bit gleich");
    }

    //--- Upward-Kompression -------------------------------------------------------------------------------
    {
        Limiter2Dsp::Settings s;
        s.style = (int) Limiter2Dsp::Style::transparent;
        s.upwardDb = 6.0f;
        const float quiet6 = toneChange (s, -40.0f), loud6 = toneChange (s, -8.0f), floor6 = toneChange (s, -85.0f);
        s.upwardDb = 10.0f;
        const float quiet10 = toneChange (s, -40.0f);
        r.check (near (quiet6, 6.0f, 0.3f) && quiet10 > 6.8f && quiet10 < 8.6f,
                 "Upward: -40 dBFS mit 6 dB -> " + fmt (quiet6) + " dB, mit 10 dB -> " + fmt (quiet10) + " dB (2:1 unter Ceiling - 24 dB)");
        r.check (std::abs (loud6) < 0.1f && std::abs (floor6) < 0.1f,
                 "Upward: laut (-8 dBFS) " + fmt (loud6, 3) + " dB, unter -70 dBFS (-85) " + fmt (floor6, 3) + " dB - unverändert");
        auto d = make (s);
        auto x = silence (1.0, sr);
        run (*d, x, s);
        r.check (peak (x) == 0.0f, "Upward 10 dB: Stille bleibt still");
    }

    //--- Transienten betonen ------------------------------------------------------------------------------
    {
        Limiter2Dsp::Settings s;
        s.style = (int) Limiter2Dsp::Style::transparent;
        s.ceilingDb = 0.0f;
        // Schläge: 200-Hz-Ton, sofort da und abklingend (Spitze -24 dBFS), alle 250 ms
        Buffer hits (2, (int) (2.0 * sr));
        for (int i = 0; i < hits.getNumSamples(); ++i)
        {
            const double t = i / sr, local = std::fmod (t, 0.25);
            const float v = (float) (0.063 * std::exp (-local / 0.05) * std::sin (juce::MathConstants<double>::twoPi * 200.0 * local));
            hits.setSample (0, i, v);
            hits.setSample (1, i, v);
        }
        const auto peakWith = [&] (float amount)
        {
            auto x = hits;
            s.transient = amount;
            auto d = make (s);
            run (*d, x, s);
            return peakDb (x, (int) (0.5 * sr));
        };
        const float p0 = peakWith (0.0f), p100 = peakWith (1.0f), p200 = peakWith (2.0f);
        s.transient = 2.0f;
        const float steady = toneChange (s, -20.0f);
        r.check (p100 - p0 > 2.0f && p200 - p100 > 2.0f && std::abs (steady) < 0.2f,
                 "Transienten: Spitzen der Schläge +" + fmt (p100 - p0) + " dB (100 %), +" + fmt (p200 - p0)
                     + " dB (200 %); gleichmäßiger Ton " + fmt (steady, 3) + " dB");
    }

    //--- Soft Clip ----------------------------------------------------------------------------------------
    {
        Limiter2Dsp::Settings s;
        s.style = (int) Limiter2Dsp::Style::transparent;
        s.truePeak = false;
        s.ceilingDb = 0.0f;
        const auto harmonics = [&] (bool on, int mode, float mix)
        {
            s.softClip = on;
            s.clipMode = mode;
            s.clipMix = mix;
            auto d = make (s);
            auto x = sine (1000.0, 1.5, sr, 0.9f);
            run (*d, x, s);
            const int start = (int) (0.5 * sr), len = (int) sr;
            const float f = magnitudeAt (x, 1000.0, sr, 0, start, len);
            return std::pair<float, float> { toDb (magnitudeAt (x, 2000.0, sr, 0, start, len) / f),
                                             toDb (magnitudeAt (x, 3000.0, sr, 0, start, len) / f) };
        };
        const auto off = harmonics (false, 0, 1.0f), round = harmonics (true, 0, 1.0f), warm = harmonics (true, 1, 1.0f);
        const auto crisp = harmonics (true, 2, 1.0f), half = harmonics (true, 0, 0.5f);
        r.check (off.second < -80.0f && round.second > -45.0f && round.first < -80.0f,
                 "Soft Clip Rund: 3. Oberton " + fmt (round.second, 1) + " dB (aus: " + fmt (off.second, 1) + " dB), symmetrisch (2.: "
                     + fmt (round.first, 1) + " dB)");
        r.check (warm.first > -45.0f, "Soft Clip Warm: unsymmetrisch, 2. Oberton " + fmt (warm.first, 1) + " dB");
        r.check (crisp.second < round.second - 6.0f && crisp.second > -80.0f,
                 "Soft Clip Knackig: setzt später ein, 3. Oberton " + fmt (crisp.second, 1) + " dB");
        r.check (half.second < round.second - 3.0f && half.second > off.second + 20.0f,
                 "Soft Clip Mix 50 %: 3. Oberton " + fmt (half.second, 1) + " dB, zwischen aus und 100 %");
    }

    //--- Ceiling hält mit allen Vorstufen am Anschlag ------------------------------------------------------
    {
        float worst = -100.0f;
        for (int mode = 0; mode < 3; ++mode)
            for (int os : { 0, 2 })
            {
                Limiter2Dsp::Settings s;
                s.gainDb = 12.0f;
                s.ceilingDb = -1.0f;
                s.oversampling = os;
                s.upwardDb = 10.0f;
                s.transient = 2.0f;
                s.softClip = true;
                s.clipMode = mode;
                s.linkTransients = 0.0f;
                auto d = make (s);
                auto x = program (sr, 3.0, 20 + mode);
                run (*d, x, s);
                worst = juce::jmax (worst, toDb (normTruePeak (x, d->getLatencySamples() + 4800)) - s.ceilingDb);
            }
        r.check (worst <= 0.0f, "Gain +12, Upward 10, Transienten 200 %, Soft Clip (alle Charaktere, OS aus/4x): True Peak "
                                    + fmt (worst, 3) + " dB zur Ceiling (nie darüber)");
    }

    //--- Eingangspegel lernen ------------------------------------------------------------------------------
    {
        auto source = program (sr, 8.0, 5);
        source.applyGain (0.08f);
        LoudnessMeter reference;
        reference.prepare (sr);
        {
            const float* p[2] = { source.getReadPointer (0), source.getReadPointer (1) };
            reference.process (p, 2, source.getNumSamples());
        }

        Limiter2Dsp::Settings s;
        s.gainDb = 4.0f;   // gelernt wird vor dem Gain
        auto d = make (s);
        auto quiet = silence (2.0, sr);
        d->startLearning (5.0);
        run (*d, quiet, s);
        const bool waitsForSignal = d->learnState.load() == Limiter2Dsp::learnMeasuring;
        auto x = source;
        run (*d, x, s);
        const float learned = d->learnedLufs.load(), ref = reference.integrated.load();
        r.check (waitsForSignal && d->learnState.load() == Limiter2Dsp::learnDone && near (learned, ref, 0.5f),
                 "Lernen: wartet bei Stille, misst dann " + fmt (learned, 1) + " LUFS (Referenz " + fmt (ref, 1) + ")");

        s.gainDb = Limiter2Dsp::gainForTarget (learned, -14.0f);
        auto d2 = make (s);
        auto y = source;
        run (*d2, y, s);
        const float reached = d2->loudness.integrated.load();
        r.check (near (reached, -14.0f, 1.0f), "Lernen -> Gain " + fmt (s.gainDb, 1) + " dB: Ausgang " + fmt (reached, 1) + " LUFS (Ziel -14)");
    }

    return r.finish();
}
