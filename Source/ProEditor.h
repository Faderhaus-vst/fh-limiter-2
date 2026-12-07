#pragma once

// FH Limiter 2 im Look der FH Profi-Linie (kit/FhPro.h). Vorlage: profi-linie-handoff, Abschnitt "FH Limiter 2",
// mockups/quelle/Limiter2.dc.html (Maße in Design-Pixeln des Inhalts 960 x 520).
//
//   links   großer Verlauf (0..652): Eingang grau, Ausgang als Fläche mit Linie, Absenkung in Akzent von oben,
//           Ceiling-Linie mit Chip (senkrecht ziehen) und aktuelle GR
//   rechts  Lautheits-Ring (666, 10, 280 x 292): Skala −30..−6 LUFS, Bogen bis Short-term, innen Momentary, Kerbe = Ziel,
//           Mitte Integrated; links True-Peak-Balken, rechts GR-Balken; Zeilen Distance/Short-term/Momentary/True peak max;
//           Target (‹ ›) und LEARN
//   unten   Konsole (212 hoch): Gain als Ring, Ceiling/Lookahead/Attack/Release/Clip Mix, Upward/Transients/Link Trans./
//           Link Release als Bogenschieber, SOFT CLIP mit Clip Character
//   Fuß     Style, Oversampling, Dither, Noise Shaping, True Peak, Unity, DC Filter

#include "FhPro.h"
#include "Limiter2Dsp.h"
#include <vector>

namespace limiter2ui
{
    namespace pro = pb::pro;
    using Column = Limiter2Dsp::Column;

    inline juce::String lufsText (float v)
    {
        return v <= -90.0f ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) : pro::fmt::number (v, 1);
    }

    //==============================================================================
    /** Verlauf und Lautheits-Ring (alles über der Konsole). */
    class Display : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        static constexpr int historySize = 1200;   // 12 s bei 100 Spalten/s

        explicit Display (juce::AudioProcessorValueTreeState& p)
            : ceiling (p, "ceiling"), target (p, "target"), truePeak (p, "truepeak")
        {
            columns.resize (historySize);
        }

        void push (const Column& c)
        {
            columns[(size_t) write] = c;
            write = (write + 1) % historySize;
        }

        const Column& at (int k) const     { return columns[(size_t) ((write + k) % historySize)]; }

        float momentary = -100.0f, shortTerm = -100.0f, integrated = -100.0f, tpMax = 0.0f, outNow = -120.0f, grNow = 0.0f;

        bool hitTest (int, int y) override   { return y < 308; }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto& T = look.tokens();
            const auto acc = look.acc();
            const auto lineC = look.dark ? pro::mix (juce::Colours::white, acc, 0.5f) : acc;
            const auto lf = pro::font (10.0f, pro::Weight::semiBold, 0.0f, true);

            //--- Verlauf -----------------------------------------------------------------
            for (float d : { 0.0f, -6.0f, -12.0f, -18.0f, -24.0f })
            {
                g.setColour (d == 0.0f ? T.grid2 : T.grid);
                g.fillRect (juce::Rectangle<float> (0.0f, LY (d) - 0.5f, W, 1.0f));
                pro::drawText (g, d == 0.0f ? juce::String ("0") : pro::fmt::realMinus (juce::String ((int) d)),
                               { W - 46.0f, LY (d) + 2.0f, 40.0f, pro::lineHeight (10.0f) }, lf, T.faint, juce::Justification::centredRight);
            }

            // je Pixel die Spitze der Spalten darin
            constexpr int n = (int) W;
            juce::Path in, out, gr, grLine;
            in.startNewSubPath (0.0f, 298.0f);
            out.startNewSubPath (0.0f, 298.0f);
            gr.startNewSubPath (0.0f, LY (0.0f));
            float grMax = 0.0f;
            for (int i = 0; i <= n; ++i)
            {
                const int k0 = (int) ((float) i / (float) (n + 1) * historySize), k1 = juce::jmax (k0 + 1, (int) ((float) (i + 1) / (float) (n + 1) * historySize));
                Column c { -120.0f, -120.0f, 0.0f };
                for (int k = k0; k < k1 && k < historySize; ++k)
                {
                    const auto& a = at (k);
                    c.inDb = juce::jmax (c.inDb, a.inDb);
                    c.outDb = juce::jmax (c.outDb, a.outDb);
                    c.grDb = juce::jmax (c.grDb, a.grDb);
                }
                const float x = (float) i;
                in.lineTo (x, juce::jmax (4.0f, LY (juce::jmin (0.0f, c.inDb))));
                out.lineTo (x, LY (c.outDb));
                const float gy = LY (0.0f) + juce::jmin (c.grDb, 30.0f) * 284.0f / 30.0f;
                gr.lineTo (x, gy);
                if (i == 0) grLine.startNewSubPath (x, gy); else grLine.lineTo (x, gy);
                grMax = juce::jmax (grMax, gy);
            }
            in.lineTo (W, 298.0f);
            in.closeSubPath();
            out.lineTo (W, 298.0f);
            out.closeSubPath();
            gr.lineTo (W, LY (0.0f));
            gr.closeSubPath();

            g.setColour (look.dark ? juce::Colour (154, 163, 174).withAlpha (0.10f) : juce::Colour (90, 98, 110).withAlpha (0.08f));
            g.fillPath (in);
            g.setColour (look.dark ? juce::Colour (220, 224, 230).withAlpha (0.10f) : juce::Colour (40, 44, 50).withAlpha (0.08f));
            g.fillPath (out);
            g.setColour (look.dark ? juce::Colour (230, 234, 240).withAlpha (0.45f) : juce::Colour (40, 44, 50).withAlpha (0.4f));
            g.strokePath (out, juce::PathStrokeType (1.2f));
            g.setGradientFill (juce::ColourGradient::vertical (acc.withAlpha (look.dark ? 0.55f : 0.45f), LY (0.0f), acc.withAlpha (0.05f),
                                                               juce::jmax (LY (0.0f) + 1.0f, grMax)));
            g.fillPath (gr);
            g.setColour (lineC);
            g.strokePath (grLine, juce::PathStrokeType (1.8f));

            const float ce = ceiling.plain();
            {
                juce::Path line, dashed;
                line.startNewSubPath (0.0f, LY (ce));
                line.lineTo (W, LY (ce));
                const float dash[] = { 7.0f, 6.0f };
                juce::PathStrokeType (ceHot || dragging ? 2.0f : 1.4f).createDashedStroke (dashed, line, dash, 2);
                g.setColour (acc);
                g.fillPath (dashed);
            }
            pro::drawChip (g, ceChipPos(), ceChipText(), look);
            pro::drawText (g, "GR " + (grNow > 0.05f ? pro::fmt::realMinus ("-") : juce::String()) + pro::fmt::number (grNow, 1) + " dB",
                           { 20.0f, LY (ce) + 44.0f, 120.0f, pro::lineHeight (10.5f) }, pro::font (10.5f, pro::Weight::bold, 0.0f, true),
                           look.accText(), juce::Justification::centredLeft);

            //--- Lautheits-Ring ----------------------------------------------------------
            const auto box = juce::Rectangle<float> (666.0f, 10.0f, 280.0f, 292.0f);
            g.setColour (look.dark ? juce::Colour (12, 14, 16).withAlpha (0.6f) : juce::Colours::white.withAlpha (0.75f));
            g.fillRoundedRectangle (box, 12.0f);
            g.setColour (T.line2);
            g.drawRoundedRectangle (box.reduced (0.5f), 12.0f, 1.0f);

            for (int l = -30; l <= -6; l += 2)
            {
                const float a = ang ((float) l);
                juce::Path t;
                t.startNewSubPath (P (R + 9.0f, a));
                t.lineTo (P (R + (l % 6 == 0 ? 15.0f : 12.0f), a));
                g.setColour (T.faint);
                g.strokePath (t, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                if (l % 6 == 0)
                {
                    const auto p = P (R + 26.0f, a);
                    pro::drawText (g, pro::fmt::realMinus (juce::String (l)), { p.x - 20.0f, p.y - 7.0f, 40.0f, pro::lineHeight (9.5f) },
                                   pro::font (9.5f, pro::Weight::semiBold, 0.0f, true), T.faint);
                }
            }
            const auto round = juce::PathStrokeType (10.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.setColour (T.track);
            g.strokePath (pro::arc ({ cx, cy }, R, A0, A0 + SW), round);
            if (shortTerm > -30.0f)
            {
                const auto v = pro::arc ({ cx, cy }, R, A0, ang (shortTerm));
                g.setColour (acc.withAlpha (0.16f));
                g.strokePath (v, juce::PathStrokeType (18.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (acc);
                g.strokePath (v, round);
            }
            if (momentary > -30.0f)
            {
                g.setColour (look.dark ? juce::Colours::white.withAlpha (0.55f) : juce::Colour (30, 34, 40).withAlpha (0.45f));
                g.strokePath (pro::arc ({ cx, cy }, R - 14.0f, A0, ang (momentary)),
                              juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            {
                const float nt = ang (target.plain());
                juce::Path notch;
                notch.startNewSubPath (P (R - 9.0f, nt));
                notch.lineTo (P (R + 9.0f, nt));
                g.setColour (look.dark ? juce::Colours::white : juce::Colour (0xff1c1f24));
                g.strokePath (notch, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Balken: links Ausgang (True Peak), rechts Absenkung
            const auto meter = [&] (float x, float v, juce::Colour c)
            {
                g.setColour (T.track);
                g.fillRoundedRectangle ({ x, 28.0f, 6.0f, 150.0f }, 3.0f);
                const float h = juce::jlimit (0.0f, 1.0f, v) * 150.0f;
                if (h > 0.5f)
                {
                    g.setColour (c);
                    g.fillRoundedRectangle ({ x, 178.0f - h, 6.0f, h }, 3.0f);
                }
            };
            meter (690.0f, (outNow + 30.0f) / 30.0f, look.dark ? juce::Colour (0xffe6e9ed) : juce::Colour (0xff4a5058));
            meter (916.0f, grNow / 12.0f, acc);

            pro::drawText (g, lufsText (integrated), { cx - 60.0f, 84.0f, 120.0f, 28.0f }, pro::font (24.0f, pro::Weight::bold, 0.0f, true), T.text);
            pro::drawText (g, pro::upper (pb::tr ("label.lufsInt")), { cx - 60.0f, 112.0f, 120.0f, pro::lineHeight (9.5f) },
                           pro::font (9.5f, pro::Weight::bold, 0.14f), T.muted);

            // Zeilen
            const float tgt = target.plain(), dist = integrated - tgt;
            const bool hasI = integrated > -90.0f;
            const juce::String distText = hasI ? (dist > 0.0f ? "+" : dist < 0.0f ? pro::fmt::realMinus ("-") : juce::String())
                                                    + pro::fmt::number (std::abs (dist), 1) + " LU"
                                               : lufsText (-100.0f);
            const auto tpDb = juce::Decibels::gainToDecibels (tpMax, -100.0f);
            const std::pair<juce::String, juce::String> rows[] = {
                { pb::tr ("label.toTarget"), distText },
                { pb::tr ("label.shortTerm"), lufsText (shortTerm) + " LUFS" },
                { pb::tr ("label.momentary"), lufsText (momentary) + " LUFS" },
                { pb::tr ("label.truePeakMax"), lufsText (tpDb) + " dBTP" },
            };
            const float rh = pro::lineHeight (11.0f);
            float y = 196.0f;
            for (int i = 0; i < 4; ++i)
            {
                pro::drawText (g, rows[i].first, { 682.0f, y, 160.0f, rh }, pro::font (11.0f, pro::Weight::semiBold), T.muted,
                               juce::Justification::centredLeft);
                pro::drawText (g, rows[i].second, { 832.0f, y, 100.0f, rh }, pro::font (11.0f, pro::Weight::bold, 0.0f, true),
                               i == 0 && hasI && std::abs (dist) < 1.0f ? look.accText() : T.text, juce::Justification::centredRight);
                y += rh + 3.0f;
            }
        }

        //--- Maus: Ceiling ziehen ----------------------------------------------------------
        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool h = onCeiling (e.position);
            if (h != ceHot)
            {
                ceHot = h;
                setMouseCursor (h ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override   { ceHot = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            dragging = onCeiling (e.position);
            if (dragging)
            {
                start = ceiling.plain();
                ceiling.begin();
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float fine = e.mods.isShiftDown() ? pro::interact::fineFactor : 1.0f;
            ceiling.setPlain (juce::jlimit (-30.0f, 0.0f, start - (float) e.getDistanceFromDragStartY() * 30.0f / 284.0f * fine));
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
                ceiling.end();
            dragging = false;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (onCeiling (e.position))
                ceiling.reset();
        }

        juce::String getTooltip() override
        {
            const auto p = getMouseXYRelative().toFloat();
            if (p.x < W)                                     return pb::tr ("tip.history");
            if (p.x >= 666.0f && p.y < 190.0f)               return pb::tr ("tip.loudness");
            return {};
        }

    private:
        static constexpr float W = 652.0f, cx = 806.0f, cy = 104.0f, R = 62.0f, A0 = -135.0f, SW = 270.0f;

        static float LY (float db)   { return 14.0f + (-db / 30.0f) * 284.0f; }
        static float ang (float l)   { return A0 + SW * juce::jlimit (0.0f, 1.0f, (l + 30.0f) / 24.0f); }
        static juce::Point<float> P (float r, float deg)
        {
            const float a = juce::degreesToRadians (deg);
            return { cx + r * std::sin (a), cy - r * std::cos (a) };
        }

        juce::String ceChipText() const
        {
            return pb::tr ("param.ceiling") + " " + ceiling.text() + (truePeak.value01() > 0.5f ? "TP" : "");
        }
        juce::Point<float> ceChipPos() const { return { 14.0f, juce::jmax (26.0f, LY (ceiling.plain()) + 6.0f) }; }

        bool onCeiling (juce::Point<float> p) const
        {
            if (pro::chipBounds (ceChipPos(), ceChipText(), pro::ChipStyle::accent).expanded (2.0f).contains (p))
                return true;
            return p.x < W && std::abs (p.y - LY (ceiling.plain())) < 6.0f;
        }

        pro::ParamRef ceiling, target, truePeak;
        std::vector<Column> columns;
        int write = 0;
        float start = 0.0f;
        bool ceHot = false, dragging = false;
    };

    //==============================================================================
    /** Target (‹ Wert ›) und LEARN unter den Lautheitszeilen. LEARN misst den Eingang einige Sekunden und setzt Gain. */
    class TargetRow : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        TargetRow (juce::AudioProcessorValueTreeState& p, Limiter2Dsp& d) : target (p, "target"), gain (p, "gain"), dsp (d) {}

        void poll()
        {
            switch (dsp.learnState.load())
            {
                case Limiter2Dsp::learnMeasuring:
                    learnKey = "label.measuringPct";
                    progress = juce::roundToInt (dsp.learnProgress.load() * 100.0f);
                    break;
                case Limiter2Dsp::learnDone:
                    dsp.learnState.store (Limiter2Dsp::learnIdle);
                    gain.setOncePlain (Limiter2Dsp::gainForTarget (dsp.learnedLufs.load(), target.plain()));
                    learnKey = "label.learn";
                    break;
                case Limiter2Dsp::learnFailed:
                    dsp.learnState.store (Limiter2Dsp::learnIdle);
                    learnKey = "label.tooQuiet";
                    break;
                default:
                    break;
            }
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            const auto& T = look.tokens();
            const float h = (float) getHeight();
            pro::drawText (g, pro::upper (pb::tr ("param.target")), { 0.0f, 0.0f, 120.0f, h }, pro::font (10.5f, pro::Weight::bold, 0.13f), T.muted,
                           juce::Justification::centredLeft);

            const auto [l, v, r, learn] = areas();
            const auto af = pro::font (14.0f, pro::Weight::regular);
            pro::drawText (g, juce::String::charToString ((juce::juce_wchar) 0x2039), l, af, T.muted);
            pro::drawText (g, juce::String::charToString ((juce::juce_wchar) 0x203a), r, af, T.muted);
            g.setColour (T.ctrl);
            g.fillRoundedRectangle (v, 12.0f);
            g.setColour (T.line2);
            g.drawRoundedRectangle (v.reduced (0.5f), 12.0f, 1.0f);
            pro::drawText (g, valueText(), v, valueFont(), T.text);

            const bool on = learnKey == "label.measuringPct";
            g.setColour (on ? look.A (0.14f) : juce::Colours::transparentBlack);
            g.fillRoundedRectangle (learn, 12.0f);
            g.setColour (on ? look.acc() : T.line2);
            g.drawRoundedRectangle (learn.reduced (0.5f), 12.0f, 1.0f);
            const auto dot = juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ learn.getX() + 13.0f, learn.getCentreY() });
            if (on)
            {
                g.setColour (look.acc());
                g.fillEllipse (dot);
            }
            else
            {
                g.setColour (T.faint);
                g.drawEllipse (dot.reduced (0.75f), 1.5f);
            }
            pro::drawText (g, learnText(), learn.withTrimmedLeft (22.0f).withTrimmedRight (10.0f), learnFont(),
                           on ? (look.dark ? look.acc() : T.text) : T.muted, juce::Justification::centredLeft);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mouseWasClicked())
                return;
            const auto [l, v, r, learn] = areas();
            if (l.contains (e.position))       target.setOncePlain (juce::jmax (-30.0f, target.plain() - 1.0f));
            else if (r.contains (e.position))  target.setOncePlain (juce::jmin (-6.0f, target.plain() + 1.0f));
            else if (learn.contains (e.position))
            {
                dsp.startLearning (5.0);
                learnKey = "label.measuringPct";
                progress = 0;
            }
            repaint();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto [l, v, r, learn] = areas();
            if (v.contains (e.position) && w.deltaY != 0.0f)
                target.setOncePlain (juce::jlimit (-30.0f, -6.0f, target.plain() + (w.deltaY > 0.0f ? 1.0f : -1.0f)));
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto [l, v, r, learn] = areas();
            if (v.contains (e.position))
                target.reset();
        }

        juce::String getTooltip() override
        {
            const auto p = getMouseXYRelative().toFloat();
            const auto [l, v, r, learn] = areas();
            return learn.contains (p) ? pb::tr ("tip.learn") : pb::tr ("tip.target");
        }

    private:
        static juce::Font valueFont()   { return pro::font (12.0f, pro::Weight::bold, 0.0f, true); }
        static juce::Font learnFont()   { return pro::font (10.0f, pro::Weight::bold, 0.14f); }
        juce::String valueText() const  { return pro::fmt::realMinus (juce::String (juce::roundToInt (target.plain()))) + " LUFS"; }
        juce::String learnText() const
        {
            return pro::upper (learnKey == "label.measuringPct" ? pb::tr (learnKey, progress) : pb::tr (learnKey));
        }

        struct Areas { juce::Rectangle<float> left, value, right, learn; };
        Areas areas() const
        {
            // rechtsbündig: ‹ Wert › LEARN (wie im Mockup, Abstand 4, vor LEARN 6 + 4)
            const float h = (float) getHeight();
            const float lw = std::ceil (22.0f + pro::textWidth (learnFont(), learnText()) + 10.0f + 2.0f);
            const float vw = std::ceil (20.0f + pro::textWidth (valueFont(), valueText()) + 2.0f);
            float x = (float) getWidth() - lw;
            Areas a;
            a.learn = { x, 0.0f, lw, h };
            x -= 10.0f + 18.0f;
            a.right = { x, 0.0f, 18.0f, h };
            x -= 4.0f + vw;
            a.value = { x, 0.0f, vw, h };
            x -= 4.0f + 18.0f;
            a.left = { x, 0.0f, 18.0f, h };
            return a;
        }

        pro::ParamRef target, gain;
        Limiter2Dsp& dsp;
        juce::String learnKey { "label.learn" };
        int progress = 0;
    };

    //==============================================================================
    /** Clip Character unter SOFT CLIP: Beschriftung, darunter ‹ Wert ›; Klick auf den Wert öffnet die Liste. Bei
        ausgeschaltetem Soft Clip 40 % Deckkraft. */
    class ClipCharacter : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit ClipCharacter (juce::AudioProcessorValueTreeState& p) : mode (p, "clipmode"), softClip (p, "softclip") {}

        void paint (juce::Graphics& g) override
        {
            const auto& T = pro::lookOf (*this).tokens();
            const float w = (float) getWidth();
            pro::drawText (g, pro::upper (pb::tr ("param.clipmode")), { 0.0f, 0.0f, w, pro::lineHeight (9.5f) },
                           pro::font (9.5f, pro::Weight::bold, 0.14f), T.muted);
            const auto [l, v, r] = areas();
            const auto af = pro::font (14.0f);
            pro::drawText (g, juce::String::charToString ((juce::juce_wchar) 0x2039), l, af, T.muted);
            pro::drawText (g, juce::String::charToString ((juce::juce_wchar) 0x203a), r, af, T.muted);
            g.setColour (T.ctrl);
            g.fillRoundedRectangle (v, 11.0f);
            g.setColour (T.line2);
            g.drawRoundedRectangle (v.reduced (0.5f), 11.0f, 1.0f);
            pro::drawText (g, mode.text(), v, valueFont(), T.text);
        }

        void update()
        {
            const float a = softClip.value01() > 0.5f ? 1.0f : 0.4f;
            if (std::abs (getAlpha() - a) > 0.01f)
                setAlpha (a);
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mouseWasClicked())
                return;
            const auto [l, v, r] = areas();
            const int n = juce::jmax (1, mode.numChoices()), cur = juce::roundToInt (mode.plain());
            if (l.contains (e.position))       mode.setOncePlain ((float) ((cur + n - 1) % n));
            else if (r.contains (e.position))  mode.setOncePlain ((float) ((cur + 1) % n));
            else if (v.contains (e.position))
            {
                juce::PopupMenu menu;
                const auto items = mode.choices();
                for (int i = 0; i < items.size(); ++i)
                    menu.addItem (i + 1, items[i], true, i == cur);
                auto options = juce::PopupMenu::Options().withTargetComponent (this);
                if (auto* lf = dynamic_cast<pro::LookAndFeel*> (&getLookAndFeel()))
                    options = lf->menuOptions (*this);
                juce::Component::SafePointer<ClipCharacter> self (this);
                menu.showMenuAsync (options, [self] (int result)
                {
                    if (self != nullptr && result > 0)
                        self->mode.setOncePlain ((float) (result - 1));
                });
            }
            repaint();
        }

    private:
        static juce::Font valueFont()   { return pro::font (11.5f, pro::Weight::bold); }

        struct Areas { juce::Rectangle<float> left, value, right; };
        Areas areas() const
        {
            const float top = pro::lineHeight (9.5f) + 4.0f;
            const float vw = juce::jmax (62.0f, std::ceil (18.0f + pro::textWidth (valueFont(), mode.text()) + 2.0f));
            const float x = ((float) getWidth() - vw) * 0.5f;
            return { { x - 16.0f, top, 16.0f, 22.0f }, { x, top, vw, 22.0f }, { x + vw, top, 16.0f, 22.0f } };
        }

        pro::ParamRef mode, softClip;
    };

    //==============================================================================
    class Editor : public pro::Editor
    {
    public:
        struct Demo
        {
            std::vector<Column> columns;
            float momentary = -100.0f, shortTerm = -100.0f, integrated = -100.0f, tpMax = 0.0f;
        };

        Editor (pb::Processor& p, Limiter2Dsp& d, const Demo& demo)
            : pro::Editor (p, pro::accentFor ("Limiter 2")), dsp (d), live (demo.columns.empty()),
              display (p.params), targetRow (p.params, d),
              gain (p.params, "gain"),
              ceiling (p.params, "ceiling", 64), lookahead (p.params, "lookahead", 58), attack (p.params, "attack", 58),
              release (p.params, "release", 58), clipMix (p.params, "clipmix", 58),
              upward (p.params, "upward", 80), transients (p.params, "transient", 80), linkTrans (p.params, "linktrans", 80),
              linkRel (p.params, "linkrel", 80),
              softClip (p.params, "softclip", "label.softClip"), clipChar (p.params)
        {
            for (auto& c : demo.columns)
                display.push (c);
            display.momentary = demo.momentary;
            display.shortTerm = demo.shortTerm;
            display.integrated = demo.integrated;
            display.tpMax = demo.tpMax;
            if (! demo.columns.empty())
            {
                display.outNow = demo.columns.back().outDb;
                for (size_t i = demo.columns.size() > 8 ? demo.columns.size() - 8 : 0; i < demo.columns.size(); ++i)
                    display.grNow = juce::jmax (display.grNow, demo.columns[i].grDb);
            }

            auto& c = content();
            c.addAndMakeVisible (display);
            c.addAndMakeVisible (shade);
            for (juce::Component* comp : std::initializer_list<juce::Component*> {
                     &targetRow, &gain, &ceiling, &lookahead, &attack, &release, &clipMix,
                     &upward, &transients, &linkTrans, &linkRel, &softClip, &clipChar })
                c.addAndMakeVisible (comp);

            gain.setFormatter ([] (float v) { return (v > 0.05f ? "+" : "") + pro::fmt::number (v, 1) + " dB"; });
            lookahead.setFormatter ([] (float v) { return pro::fmt::number (v, 2) + " ms"; });
            transients.setFormatter ([] (float v) { return pro::fmt::percent (v); });

            softClip.setTooltipKey ("tip.softclip");
            clipMix.setTooltipKey ("tip.clipmix");
            pb::setTooltipKey (clipChar, "tip.clipmode");
            upward.setTooltipKey ("tip.upward");
            transients.setTooltipKey ("tip.transient");

            setFooterItems ({ { "style", {}, false }, { "oversampling", {}, false }, { "dither", {}, false }, { "shaping", {}, false },
                              { "truepeak", {}, true }, { "unity", "label.unity", true }, { "dcfilter", {}, true } });
            layoutContent();
            tick();
        }

    protected:
        void layoutContent() override
        {
            // Konsole: 212 hoch am unteren Rand (Oberkante 308), Maße aus Limiter2.dc.html
            constexpr int top = contentH - 212;
            display.setBounds (0, 0, designW, contentH);
            shade.setBounds (0, top, designW, 212);
            targetRow.setBounds (682, 270, 940 - 682, 24);

            gain.setTopCentre (92, top + 6);
            ceiling.setTopCentre (222, top + 62 - (64 + 12) / 2);
            const int kx[] = { 352, 472, 592, 726 };
            int i = 0;
            for (auto* k : { &lookahead, &attack, &release, &clipMix })
                k->setTopCentre (kx[i++], top + 62 - (58 + 12) / 2);
            const int ax[] = { 222, 352, 472, 592 };
            i = 0;
            for (auto* a : { &upward, &transients, &linkTrans, &linkRel })
                a->setTopCentre (ax[i++], top + 138);
            softClip.setTopCentre (866, top + 34);
            clipChar.setBounds (866 - 80, top + 72, 160, (int) std::ceil (pro::lineHeight (9.5f) + 4.0f + 22.0f));
        }

        void tick() override
        {
            if (live)
            {
                Column buffer[256];
                int got;
                while ((got = dsp.readColumns (buffer, 256)) > 0)
                    for (int k = 0; k < got; ++k)
                    {
                        display.push (buffer[k]);
                        display.outNow = buffer[k].outDb;
                    }
                const float gr = dsp.reductionNow.exchange (0.0f);
                display.grNow = gr >= display.grNow ? gr : juce::jmax (gr, display.grNow - 0.6f);
                display.momentary = dsp.loudness.momentary.load();
                display.shortTerm = dsp.loudness.shortTerm.load();
                display.integrated = dsp.loudness.integrated.load();
                display.tpMax = dsp.truePeakHold.load();
                targetRow.poll();
            }
            gain.setActivityDb (display.grNow);
            clipChar.update();
            display.repaint (0, 0, designW, 308);
        }

    private:
        Limiter2Dsp& dsp;
        bool live;
        Display display;
        pro::ConsoleShade shade;
        TargetRow targetRow;
        pro::RingKnob gain;
        pro::Knob ceiling, lookahead, attack, release, clipMix;
        pro::ArcSlider upward, transients, linkTrans, linkRel;
        pro::GlowTag softClip;
        ClipCharacter clipChar;
    };
}
