#include "PbPlugin.h"
#include "Limiter2Dsp.h"
#include "ProEditor.h"

using namespace juce;

namespace
{
    /** Editor-Bild (EditorSnapshot) ohne Host: PB_DEMO gesetzt -> echter DSP-Lauf über ein musikähnliches Signal. */
    bool demoRequested() { return SystemStats::getEnvironmentVariable ("PB_DEMO", {}).isNotEmpty(); }

    AudioBuffer<float> demoSignal (double sr, double seconds)
    {
        AudioBuffer<float> b (2, (int) (sr * seconds));
        Random rng (7);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / sr, beat = std::fmod (t, 0.5), half = std::fmod (t + 0.25, 0.5);
            const double swell = 0.10 + 0.12 * (0.5 + 0.5 * std::sin (MathConstants<double>::twoPi * t / 4.0));
            double x = swell * (std::sin (MathConstants<double>::twoPi * 110.0 * t) + 0.5 * std::sin (MathConstants<double>::twoPi * 330.0 * t));
            x += 0.8 * std::exp (-beat / 0.09) * std::sin (MathConstants<double>::twoPi * 52.0 * beat);
            x += 0.35 * std::exp (-half / 0.03) * (rng.nextFloat() * 2.0f - 1.0f);
            b.setSample (0, i, (float) x);
            b.setSample (1, i, (float) (x * 0.95));
        }
        return b;
    }
}

/** FH Limiter 2: großer Limiter mit Stilen, True Peak, Oversampling, Lautheitsmessung und Dither. */
class Limiter2Processor : public pb::Processor
{
public:
    Limiter2Processor() : pb::Processor (createLayout()) {}

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::dbParam ("gain", "param.gain", 0.0f, 30.0f, 0.0f));
        layout.add (pb::floatParam ("ceiling", "param.ceiling", -30.0f, 0.0f, -1.0f, "dB", -6.0f, 1));
        layout.add (pb::choiceParam ("style", "param.style", Limiter2Dsp::styleNames(), (int) Limiter2Dsp::Style::modern));
        layout.add (pb::floatParam ("lookahead", "param.lookahead", 0.0f, 5.0f, 2.0f, "ms", 1.5f, 2));
        layout.add (pb::floatParam ("attack", "param.attack", 0.0f, 1000.0f, 50.0f, "ms", 60.0f, 0));
        layout.add (pb::msParam ("release", "param.release", 1.0f, 5000.0f, 250.0f));
        layout.add (pb::percentParam ("linktrans", "param.linktrans", 0.75f));
        layout.add (pb::percentParam ("linkrel", "param.linkrel", 1.0f));
        layout.add (pb::choiceParam ("oversampling", "param.oversampling", Limiter2Dsp::oversamplingNames(), 0));
        layout.add (pb::boolParam ("truepeak", "param.truepeak", true));
        layout.add (pb::boolParam ("unity", "param.unity", false));
        layout.add (pb::choiceParam ("dither", "param.dither", Limiter2Dsp::ditherNames(), 0));
        layout.add (pb::choiceParam ("shaping", "param.shaping", Limiter2Dsp::shapingNames(), 2));
        layout.add (pb::boolParam ("dcfilter", "param.dcfilter", false));
        layout.add (std::make_unique<pb::Translated<AudioParameterFloat>> (   // Ziel-Lautheit, nur Anzeige; ganze LU (Plus/Minus-Knöpfe)
            ParameterID { "target", 1 }, "param.target", NormalisableRange<float> (-30.0f, -6.0f, 1.0f), -14.0f,
            AudioParameterFloatAttributes().withLabel ("LUFS").withStringFromValueFunction ([] (float v, int)
                                                                                           { return String (roundToInt (v)) + " LUFS"; })));
        // Vorstufen vor dem Limiter-Kern (alle 0/aus = wie bisher)
        layout.add (pb::dbParam ("upward", "param.upward", 0.0f, 10.0f, 0.0f));
        layout.add (pb::floatParam ("transient", "param.transient", 0.0f, 200.0f, 0.0f, "%", 0.0f, 0));
        layout.add (pb::boolParam ("softclip", "param.softclip", false));
        layout.add (pb::percentParam ("clipmix", "param.clipmix", 1.0f));
        layout.add (pb::choiceParam ("clipmode", "param.clipmode", Limiter2Dsp::clipModeNames(), 0));
        return layout;
    }

    StringArray getEditorParameters() const override { return {}; }   // eigener Editor (createEditor)

    // Werks-Presets: je Kategorie von zurückhaltend bis extrem. Nur Abweichungen vom Standard
    // (Gain 0, Ceiling -1, Modern, Lookahead 2, Attack 50, Release 250, Link 75/100 %, True Peak an, Ziel -14 LUFS,
    // Upward 0, Transienten 0 %, Soft Clip aus mit Mix 100 % und Charakter 0 Rund / 1 Warm / 2 Knackig).
    // Stil: 0 Transparent, 1 Punchy, 2 Dynamic, 3 Aggressive, 4 Safe, 5 Modern. Oversampling: 0 aus, 1 2x, 2 4x, 3 8x.
    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "Master", "Letzte Spitzen",        { { "gain", 2 }, { "style", 4 }, { "lookahead", 3 }, { "attack", 100 }, { "release", 300 } } },
            { "Master", "Master sanft",          { { "gain", 4 }, { "style", 0 }, { "release", 400 }, { "oversampling", 2 } } },
            { "Master", "Master Allround",       { { "gain", 6 }, { "oversampling", 1 } } },
            { "Master", "Master Punch",          { { "gain", 7 }, { "transient", 60 }, { "oversampling", 1 } } },
            { "Master", "Master dicht",          { { "gain", 8 }, { "upward", 3 }, { "softclip", 1 }, { "clipmix", 50 }, { "oversampling", 2 } } },
            { "Master", "Master laut",           { { "gain", 9 }, { "style", 3 }, { "release", 150 }, { "oversampling", 2 } } },
            { "Master", "Master sehr laut",      { { "gain", 13 }, { "style", 3 }, { "lookahead", 1 }, { "attack", 20 }, { "release", 80 }, { "linktrans", 50 },
                                                   { "oversampling", 2 } } },

            { "Mixing", "Gesang Spitzen", { { "gain", 3 }, { "ceiling", -3 }, { "style", 4 }, { "release", 120 } } },
            { "Mixing", "Bass Spitzen",          { { "gain", 4 }, { "ceiling", -3 }, { "style", 0 }, { "lookahead", 5 }, { "release", 300 } } },
            { "Mixing", "Drumbus Punch",         { { "gain", 5 }, { "ceiling", -3 }, { "style", 1 }, { "lookahead", 1 }, { "attack", 10 }, { "release", 60 } } },
            { "Mixing", "Drumbus dicht",         { { "gain", 8 }, { "ceiling", -3 }, { "style", 3 }, { "lookahead", 1 }, { "release", 40 } } },

            { "Export", "Podcast", { { "gain", 6 }, { "ceiling", -2 }, { "style", 4 }, { "release", 200 }, { "target", -16 } } },
            { "Export", "Streaming",  { { "gain", 5 }, { "oversampling", 2 } } },
            { "Export", "CD 16 Bit",  { { "gain", 6 }, { "ceiling", -0.3f }, { "dither", 3 }, { "dcfilter", 1 } } },

            { "Kreativ", "Warm geclippt",        { { "gain", 10 }, { "style", 0 }, { "softclip", 1 }, { "clipmode", 1 }, { "oversampling", 2 } } },
            { "Kreativ", "Zerquetscht",         { { "gain", 20 }, { "style", 3 }, { "lookahead", 0 }, { "attack", 0 }, { "release", 20 }, { "linktrans", 0 } } },
        };
    }
    // Akzent der Profi-Linie (palette.json): FH Limiter 2
    Colour getPluginColour() const override { return pb::pro::accentFor ("Limiter 2").dark; }

    // Editor der FH Profi-Linie (Source/ProEditor.h). Editor-Bild ohne Host (PB_DEMO): echter DSP-Lauf als Verlauf.
    AudioProcessorEditor* createEditor() override
    {
        limiter2ui::Editor::Demo demo;
        if (demoRequested())
        {
            constexpr double sr = 48000.0;
            Limiter2Dsp run;
            run.prepare (sr, 480, 2);
            // Gain wie im DSP-Lauf auch am Regler, damit Bild und Werte zusammenpassen
            if (auto* g = params.getParameter ("gain"))
                g->setValueNotifyingHost (g->convertTo0to1 (9.0f));
            auto s = settings();
            auto signal = demoSignal (sr, 12.0);
            AudioBuffer<float> block (2, 480);
            Limiter2Dsp::Column tmp[64];
            for (int pos = 0; pos + 480 <= signal.getNumSamples(); pos += 480)
            {
                for (int ch = 0; ch < 2; ++ch)
                    block.copyFrom (ch, 0, signal, ch, pos, 480);
                run.process (block, s);
                const int n = run.readColumns (tmp, 64);
                demo.columns.insert (demo.columns.end(), tmp, tmp + n);
            }
            demo.momentary = run.loudness.momentary.load();
            demo.shortTerm = run.loudness.shortTerm.load();
            demo.integrated = run.loudness.integrated.load();
            demo.tpMax = run.truePeakHold.load();
        }
        return new limiter2ui::Editor (*this, dsp, demo);
    }

    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels);
        setDspLatency (dsp.latencyFor (settings()));
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        dsp.process (buffer, settings());
        setDspLatency (dsp.getLatencySamples());
    }

private:
    Limiter2Dsp::Settings settings() const
    {
        Limiter2Dsp::Settings s;
        s.gainDb = param ("gain");
        s.ceilingDb = param ("ceiling");
        s.style = (int) param ("style");
        s.lookaheadMs = param ("lookahead");
        s.attackMs = param ("attack");
        s.releaseMs = param ("release");
        s.linkTransients = param ("linktrans");
        s.linkRelease = param ("linkrel");
        s.oversampling = (int) param ("oversampling");
        s.truePeak = param ("truepeak") > 0.5f;
        s.unityGain = param ("unity") > 0.5f;
        s.dither = (int) param ("dither");
        s.shaping = (int) param ("shaping");
        s.dcFilter = param ("dcfilter") > 0.5f;
        s.upwardDb = param ("upward");
        s.transient = param ("transient") / 100.0f;
        s.softClip = param ("softclip") > 0.5f;
        s.clipMix = param ("clipmix");
        s.clipMode = (int) param ("clipmode");
        return s;
    }

    Limiter2Dsp dsp;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Limiter2Processor(); }
