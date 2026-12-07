// FH Limiter 2: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: PB Kit\I18N.md.
// Preset-Namen: Schlüssel = bisheriger deutscher Name (steht so in gespeicherten Projekten), nie ändern.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        // Parameter (Host und Editor)
        { "param.gain",         "Gain",            "Gain" },
        { "param.ceiling",      "Ceiling",         "Ceiling" },
        { "param.style",        "Style",           "Stil" },
        { "param.lookahead",    "Lookahead",       "Lookahead" },
        { "param.attack",       "Attack",          "Attack" },
        { "param.release",      "Release",         "Release" },
        { "param.linktrans",    "Link Trans.",     "Link Trans." },
        { "param.linkrel",      "Link Release",    "Link Release" },
        { "param.oversampling", "Oversampling",    "Oversampling" },
        { "param.truepeak",     "True Peak",       "True Peak" },
        { "param.unity",        "Unity Listen",    "Unity-Abhören" },
        { "param.dither",       "Dither",          "Dither" },
        { "param.shaping",      "Noise Shaping",   "Noise-Shaping" },
        { "param.dcfilter",     "DC Filter",       "DC-Filter" },
        { "param.target",       "Target",          "Ziel" },
        { "param.upward",       "Upward",          "Upward" },
        { "param.transient",    "Transients",      "Transienten" },
        { "param.softclip",     "Soft Clip",       "Soft Clip" },
        { "param.clipmix",      "Clip Mix",        "Clip-Mix" },
        { "param.clipmode",     "Clip Character",  "Clip-Charakter" },

        // Auswahl (Reihenfolge in Limiter2Dsp.h, nie ändern)
        { "choice.oversampling.off",  "Off",       "Aus" },
        { "choice.dither.off",        "Off",       "Aus" },
        { "choice.shaping.flat",      "Flat",      "Flach" },
        { "choice.shaping.light",     "Light",     "Leicht" },
        { "choice.shaping.optimized", "Optimized", "Optimiert" },
        { "choice.clipmode.round",    "Round",     "Rund" },
        { "choice.clipmode.warm",     "Warm",      "Warm" },
        { "choice.clipmode.crisp",    "Crisp",     "Knackig" },

        // Anzeige
        { "label.character",   "Character",          "Charakter" },
        { "label.learn",       "Learn",              "Lernen" },
        { "label.measuring",   "Measuring …",        "Misst …" },
        { "label.measuringPct", "Measuring … {0} %", "Misst … {0} %" },
        { "label.tooQuiet",    "Too quiet",          "Zu leise" },
        { "label.input",       "Input",              "Eingang" },
        { "label.output",      "Output",             "Ausgang" },
        { "label.reduction",   "Reduction",          "Absenkung" },
        { "label.integrated",  "Integrated (LUFS)",  "Integriert (LUFS)" },
        { "label.toTarget",    "Distance to target", "Abstand zum Ziel" },
        { "label.shortTerm",   "Short-term",         "Short-term" },
        { "label.momentary",   "Momentary",          "Momentary" },
        { "label.truePeakMax", "True peak max",      "True Peak max." },
        { "label.lufsInt",     "LUFS int",           "LUFS int." },
        { "label.softClip",    "Soft Clip",          "Soft Clip" },
        { "label.unity",       "Unity",              "Unity" },
        { "tip.history",      "History: input (grey), output (area and line), gain reduction from the top. Drag the ceiling line or its chip",
                              "Verlauf: Eingang (grau), Ausgang (Fläche und Linie), Absenkung von oben. Ceiling-Linie oder Chip ziehen" },
        { "tip.loudness",     "Loudness: arc = short-term, inner line = momentary, notch = target, centre = integrated. "
                              "Left bar: output level, right bar: gain reduction",
                              "Lautheit: Bogen = Short-term, innere Linie = Momentary, Kerbe = Ziel, Mitte = integriert. "
                              "Linker Balken: Ausgangspegel, rechter Balken: Absenkung" },

        // Tooltips
        { "tip.softclip",     "Gently round off peaks before the limiter - the limiter has less work to do",
                              "Spitzen vor dem Limiter weich abrunden - der Limiter muss weniger arbeiten" },
        { "tip.clipmix",      "Amount of soft clipping",
                              "Anteil des Soft Clips" },
        { "tip.clipmode",     "Round: soft, symmetrical · Warm: asymmetrical, even harmonics · Crisp: late and firm",
                              "Rund: weich, symmetrisch · Warm: unsymmetrisch, gerade Obertöne · Knackig: spät und fest" },
        { "tip.upward",       "Lift quiet passages (upward compression), silence stays silent",
                              "Leise Passagen anheben (Upward-Kompression), Stille bleibt still" },
        { "tip.transient",    "Emphasize hits before the limiter - more punch despite limiting",
                              "Anschläge vor dem Limiter betonen - mehr Punch trotz Limiting" },
        { "tip.learn",        "Measure the input for a few seconds and set the gain so the target is reached",
                              "Eingang einige Sekunden messen und den Gain so setzen, dass das Ziel erreicht wird" },
        { "tip.target",       "Target loudness (display only): -14 streaming, -23 broadcast (EBU R128)",
                              "Ziel-Lautheit (nur Anzeige): -14 Streaming, -23 Rundfunk (EBU R128)" },
        { "tip.reset",        "Restart integrated loudness and the true peak maximum",
                              "Integrierte Lautheit und True-Peak-Maximum neu beginnen" },
        { "tip.truepeak",     "Also limit peaks between samples (measurement filter per ITU-R BS.1770-4)",
                              "Spitzen auch zwischen den Samples begrenzen (Messfilter nach ITU-R BS.1770-4)" },
        { "tip.unity",        "Output lowered by the gain: you only hear what the limiting changes",
                              "Ausgang um den Gain leiser: man hört nur, was das Limiting verändert" },
        { "tip.dcfilter",     "Remove DC offset before the limiter (5 Hz high-pass)",
                              "Gleichanteil vor dem Limiter entfernen (Hochpass 5 Hz)" },
        { "tip.oversampling", "Less aliasing from the fast gain changes - increases latency and CPU load",
                              "Weniger Aliasing durch die schnelle Regelung - erhöht Latenz und Rechenlast" },
        { "tip.dither",       "Round to this bit depth with dither (for the last step before export)",
                              "Auf diese Wortbreite runden, mit Dither (für den letzten Schritt vor dem Export)" },

        // Werks-Presets (Schlüssel = bisheriger deutscher Name)
        { "Letzte Spitzen",   "Last Peaks",        "Letzte Spitzen" },
        { "Master sanft",     "Gentle Master",     "Master sanft" },
        { "Master dicht",     "Dense Master",      "Master dicht" },
        { "Master laut",      "Loud Master",       "Master laut" },
        { "Master sehr laut", "Very Loud Master",  "Master sehr laut" },
        { "Gesang Spitzen",   "Vocal Peaks",       "Gesang Spitzen" },
        { "Bass Spitzen",     "Bass Peaks",        "Bass Spitzen" },
        { "Drumbus Punch",    "Drum Bus Punch",    "Drumbus Punch" },
        { "Drumbus dicht",    "Dense Drum Bus",    "Drumbus dicht" },
        { "Warm geclippt",    "Warm Clipped",      "Warm geclippt" },
        { "Zerquetscht",      "Crushed",           "Zerquetscht" },
    };
    return table;
}
