#include "Limiter2Dsp.h"

using namespace juce;

namespace
{
    constexpr int coreEstimatorPhases = 8, coreEstimatorHalf = 12;      // Kern ohne Oversampling mit True Peak
    constexpr int guardEstimatorPhases = 16, guardEstimatorHalf = 32;   // Wächter mit True Peak
    constexpr int guardWindowTruePeak = 32, guardWindowOversampled = 16;
    constexpr float guardReleaseMs = 20.0f;

    inline float dbToGain (float db) noexcept   { return std::exp (db * 0.11512925465f); }
    inline float gainToDb (float g) noexcept    { return 8.6858896381f * std::log (g); }

    struct Shaping { int order; float h[3]; };
    Shaping shapingFor (int index) noexcept
    {
        switch (index)
        {
            case 0:  return { 0, { 0.0f, 0.0f, 0.0f } };                // flach (nur TPDF)
            case 1:  return { 1, { 1.0f, 0.0f, 0.0f } };                // 1. Ordnung: Rauschen nach oben
            default: return { 3, { 1.623f, -0.982f, 0.109f } };        // gehörangepasst (F-gewichtet, 3. Ordnung)
        }
    }

    int bitsFor (int index) noexcept
    {
        static constexpr int bits[] = { 0, 24, 20, 16, 12, 8 };
        return bits[jlimit (0, 5, index)];
    }
}

//==============================================================================
void Limiter2Dsp::SlidingMax::prepare (int maxWindow)
{
    value.assign ((size_t) maxWindow + 2, 0.0f);
    index.assign ((size_t) maxWindow + 2, 0);
    window = 1;
    reset();
}

float Limiter2Dsp::SlidingMax::push (float x) noexcept
{
    const int cap = (int) value.size();
    while (size > 0 && value[(size_t) ((head + size - 1) % cap)] <= x)
        --size;
    const int slot = (head + size) % cap;
    value[(size_t) slot] = x;
    index[(size_t) slot] = n;
    ++size;
    while (index[(size_t) head] <= n - window)
    {
        head = (head + 1) % cap;
        --size;
    }
    ++n;
    return value[(size_t) head];
}

//==============================================================================
void Limiter2Dsp::Stage::prepare (int maxWindow, int phases, int halfTaps)
{
    estimatorHalf = halfTaps;
    for (auto& e : estimator)
        e.prepare (phases, halfTaps, true, true);
    for (auto& h : hold)
        h.prepare (maxWindow + 2 * halfTaps);
    for (auto& b : box)
        b.prepare (maxWindow);
    for (auto& a : audio)
        a.prepare (maxWindow + 2 * halfTaps + 1);
    configure (1, false, false);
}

void Limiter2Dsp::Stage::configure (int window, bool plateau, bool estimate)
{
    useEstimator = estimate;
    const int hd = useEstimator ? estimatorHalf : 0;
    const int hp = plateau ? hd : 0;
    for (auto& h : hold)
        h.setWindow (window + 2 * hp);
    for (auto& b : box)
        b.setWindow (window);
    delay = hd + hp + window - 1;
    for (auto& a : audio)
        a.setDelay (delay);
    reset();
}

void Limiter2Dsp::Stage::reset()
{
    for (auto& e : estimator) e.reset();
    for (auto& h : hold)      h.reset();
    for (auto& b : box)       b.reset();
    for (auto& a : audio)     a.reset();
    fast = {};
    slow = {};
}

void Limiter2Dsp::Stage::process (float* const* ch, int numCh, int n, const Params& p, float* grOut) noexcept
{
    const float targetLin = dbToGain (p.targetDb);
    const float slowReleaseCoef = std::exp (p.slowReleaseLogCoef);

    for (int i = 0; i < n; ++i)
    {
        float req[2] = { 0.0f, 0.0f }, maxReq = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            const float x = ch[c][i];
            const float d = useEstimator ? estimator[(size_t) c].push (x) : std::abs (x);
            req[c] = d > targetLin ? gainToDb (d) - p.targetDb : 0.0f;
            maxReq = jmax (maxReq, req[c]);
        }

        for (int c = 0; c < numCh; ++c)
        {
            const float r = req[c] + p.linkTransients * (maxReq - req[c]);
            const float t = hold[(size_t) c].push (r);
            auto& f = fast[(size_t) c];
            f = t >= f ? t : t + (f - t) * p.fastReleaseCoef;
        }

        float maxFast = 0.0f;
        if (p.useSlow)
            for (int c = 0; c < numCh; ++c)
                maxFast = jmax (maxFast, fast[(size_t) c]);

        float gr = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            float e = fast[(size_t) c];
            if (p.useSlow)
            {
                const float fl = e + p.linkRelease * (maxFast - e);
                auto& s = slow[(size_t) c];
                if (fl > s)
                {
                    s = fl + (s - fl) * p.slowAttackCoef;
                }
                else
                {
                    // programmabhängig: tiefe, lange Absenkung kehrt langsamer zurück (weniger Pumpen)
                    const float coef = p.programDependency > 0.0f
                                         ? std::exp (p.slowReleaseLogCoef / (1.0f + p.programDependency * jmin (s, 12.0f) / 6.0f))
                                         : slowReleaseCoef;
                    s = fl + (s - fl) * coef;
                }
                e = jmax (e, s);
            }

            const float g = box[(size_t) c].push (e);
            gr = jmax (gr, g);
            const float delayed = audio[(size_t) c].push (ch[c][i]);
            ch[c][i] = g > 0.0f ? delayed * dbToGain (-g) : delayed;
        }

        if (grOut != nullptr)
            grOut[i] = gr;
    }
}

//==============================================================================
Limiter2Dsp::StyleShape Limiter2Dsp::shapeOf (int style) noexcept
{
    //                    schnelle Release, Attack x, Release x, programmabh., Sättigung
    switch ((Style) jlimit (0, 5, style))
    {
        case Style::transparent: return { 40.0f, 1.0f, 1.5f, 0.5f, 0.0f };
        case Style::punchy:      return {  6.0f, 2.0f, 0.8f, 0.0f, 0.1f };
        case Style::dynamic:     return { 12.0f, 1.0f, 1.0f, 1.0f, 0.0f };
        case Style::aggressive:  return {  2.0f, 0.5f, 0.5f, 0.0f, 0.5f };
        case Style::safe:        return { 80.0f, 0.3f, 2.0f, 0.3f, 0.0f };
        case Style::modern:      break;
    }
    return { 15.0f, 1.0f, 1.0f, 0.6f, 0.2f };
}

void Limiter2Dsp::prepare (double sr, int, int numChannels)
{
    sampleRate = sr;
    channels = jlimit (1, 2, numChannels);

    for (int k = 1; k <= 3; ++k)
    {
        oversamplers[(size_t) k] = std::make_unique<dsp::Oversampling<float>> (
            2, (size_t) k, dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        oversamplers[(size_t) k]->initProcessing (chunk);
    }

    const int maxLookahead = (int) std::ceil (maxLookaheadMs * 0.001 * sr);
    core.prepare (8 * maxLookahead + 1, coreEstimatorPhases, coreEstimatorHalf);
    guard.prepare (guardWindowTruePeak, guardEstimatorPhases, guardEstimatorHalf);
    for (auto& m : meterTp)
        m.prepare (1, 6, false, true);   // Anzeige: True Peak genau nach BS.1770-4
    loudness.prepare (sr);

    coreGrOs.assign ((size_t) chunk * 8, 0.0f);
    coreGr.assign ((size_t) chunk, 0.0f);
    guardGr.assign ((size_t) chunk, 0.0f);
    inPeak.assign ((size_t) chunk, 0.0f);

    columnLength = jmax (1, (int) std::lround (sr / columnsPerSecond));
    dcCoef = (float) std::exp (-MathConstants<double>::twoPi * 5.0 / sr);

    inputGain.reset (sr, 0.02);
    unityGain.reset (sr, 0.02);
    ceilingDb.reset (sr, 0.02);
    dcMix.reset (sr, 0.02);
    saturation.reset (sr, 0.05);
    upwardAmount.reset (sr, 0.05);
    transientAmount.reset (sr, 0.05);
    clipAmount.reset (sr, 0.02);

    // Upward: Hüllkurve der Leistung (10 ms hoch, 150 ms runter); Transienten: Spitze (sofort hoch, 80 ms runter)
    // gegen ihre geglättete Kopie (15 ms hoch)
    const auto coef = [sr] (double ms) { return (float) std::exp (-1.0 / (ms * 0.001 * sr)); };
    upAttackCoef = coef (10.0);
    upReleaseCoef = coef (150.0);
    trReleaseCoef = coef (80.0);
    trSlowAttackCoef = coef (15.0);

    learnMeter.prepare (sr);
    learnBuf.assign ((size_t) chunk * 2, 0.0f);

    current = { -1, -1, false };
    reset();
}

void Limiter2Dsp::reset()
{
    core.reset();
    guard.reset();
    for (int k = 1; k <= 3; ++k)
        if (oversamplers[(size_t) k] != nullptr)
            oversamplers[(size_t) k]->reset();
    for (auto& m : meterTp)
        m.reset();
    loudness.reset();
    dcX = {};
    dcY = {};
    ditherError = {};
    truePeakMax = 0.0f;
    truePeakHold.store (0.0f);
    columnPos = 0;
    colIn = colOut = colGr = 0.0f;
    inHistory.fill (0.0f);
    upEnv = 0.0f;
    trFast = {};
    trSlow = {};
    first = true;
}

float Limiter2Dsp::softClipCurve (float x, float ceiling, int mode) noexcept
{
    const float a = std::abs (x);
    switch (jlimit (0, 2, mode))
    {
        case 1:   // Warm: negative Halbwelle früher und weicher -> unsymmetrisch, gerade Obertöne
        {
            const float theta = (x < 0.0f ? 0.3f : 0.5f) * ceiling, span = ceiling - theta;
            return a > theta ? std::copysign (theta + span * std::tanh ((a - theta) / span), x) : x;
        }
        case 2:   // Knackig: linear bis 80 %, dann kubisch bis zur Ceiling (Steigung stetig, ab 1,5 x Knie flach)
        {
            const float knee = 0.8f * ceiling, span = ceiling - knee;
            if (a <= knee)
                return x;
            const float u = jmin (1.5f, (a - knee) / span);
            return std::copysign (knee + span * (u - u * u * u / 6.75f), x);
        }
        default:  // Rund: tanh-Knie ab halber Ceiling
        {
            const float theta = 0.5f * ceiling, span = ceiling - theta;
            return a > theta ? std::copysign (theta + span * std::tanh ((a - theta) / span), x) : x;
        }
    }
}

Limiter2Dsp::Structure Limiter2Dsp::structureFor (const Settings& s) const noexcept
{
    return { jlimit (0, 3, s.oversampling),
             (int) std::lround (jlimit (0.0, maxLookaheadMs, (double) s.lookaheadMs) * 0.001 * sampleRate),
             s.truePeak };
}

int Limiter2Dsp::latencyFor (const Settings& s) const noexcept
{
    const auto st = structureFor (s);
    const int f = 1 << st.oversampling;
    int l = st.oversampling > 0 && oversamplers[(size_t) st.oversampling] != nullptr
              ? (int) std::lround (oversamplers[(size_t) st.oversampling]->getLatencyInSamples()) : 0;
    l += st.lookahead + (f == 1 && st.truePeak ? coreEstimatorHalf : 0);
    if (st.truePeak)
        l += 2 * guardEstimatorHalf + guardWindowTruePeak - 1;
    else if (f > 1)
        l += guardWindowOversampled - 1;
    return l;
}

void Limiter2Dsp::configure (const Settings& s)
{
    const auto st = structureFor (s);
    if (st.oversampling == current.oversampling && st.lookahead == current.lookahead && st.truePeak == current.truePeak)
        return;

    current = st;
    factor = 1 << st.oversampling;

    const bool coreEstimates = factor == 1 && st.truePeak;
    core.configure (factor * st.lookahead + 1, false, coreEstimates);

    if (st.truePeak)
        guard.configure (guardWindowTruePeak, true, true);
    else
        guard.configure (factor > 1 ? guardWindowOversampled : 1, false, false);

    if (factor > 1)
        oversamplers[(size_t) st.oversampling]->reset();

    latency = latencyFor (s);
    jassert (core.getDelay() % factor == 0);
}

//==============================================================================
void Limiter2Dsp::process (AudioBuffer<float>& buffer, const Settings& s)
{
    const int numCh = jmin (2, buffer.getNumChannels(), channels == 1 ? 1 : 2);
    const int n = buffer.getNumSamples();
    if (numCh <= 0 || n <= 0 || coreGr.empty())
        return;

    configure (s);

    const float gIn = Decibels::decibelsToGain (jlimit (0.0f, 30.0f, s.gainDb));
    const float ceil = jlimit (-30.0f, 0.0f, s.ceilingDb);
    if (first)
    {
        inputGain.setCurrentAndTargetValue (gIn);
        unityGain.setCurrentAndTargetValue (s.unityGain ? 1.0f / gIn : 1.0f);
        ceilingDb.setCurrentAndTargetValue (ceil);
        dcMix.setCurrentAndTargetValue (s.dcFilter ? 1.0f : 0.0f);
        saturation.setCurrentAndTargetValue (shapeOf (s.style).saturation);
        upwardAmount.setCurrentAndTargetValue (jlimit (0.0f, 10.0f, s.upwardDb));
        transientAmount.setCurrentAndTargetValue (jlimit (0.0f, 2.0f, s.transient));
        clipAmount.setCurrentAndTargetValue (s.softClip ? jlimit (0.0f, 1.0f, s.clipMix) : 0.0f);
        first = false;
    }
    inputGain.setTargetValue (gIn);
    unityGain.setTargetValue (s.unityGain ? 1.0f / gIn : 1.0f);
    ceilingDb.setTargetValue (ceil);
    dcMix.setTargetValue (s.dcFilter ? 1.0f : 0.0f);
    saturation.setTargetValue (shapeOf (s.style).saturation);
    upwardAmount.setTargetValue (jlimit (0.0f, 10.0f, s.upwardDb));
    transientAmount.setTargetValue (jlimit (0.0f, 2.0f, s.transient));
    clipAmount.setTargetValue (s.softClip ? jlimit (0.0f, 1.0f, s.clipMix) : 0.0f);

    // Lernen: neu beginnen, wenn angefordert
    if (const float seconds = learnRequest.exchange (0.0f); seconds > 0.0f)
    {
        learnMeter.reset();
        learnTotal = learnLeft = jmax ((juce::int64) 1, (juce::int64) (seconds * sampleRate));
        learnProgress.store (0.0f);
        learnState.store (learnMeasuring);
    }

    if (truePeakResetRequested.exchange (false))
        truePeakMax = 0.0f;

    for (int pos = 0; pos < n; pos += chunk)
    {
        const int len = jmin (chunk, n - pos);
        float* ptr[2] = { buffer.getWritePointer (0) + pos, buffer.getWritePointer (numCh - 1) + pos };
        processChunk (ptr, numCh, len, s);
    }

    truePeakHold.store (truePeakMax);
}

float Limiter2Dsp::ditherHeadroom (const Settings& s) noexcept
{
    const int bits = bitsFor (s.dither);
    if (bits == 0)
        return 0.0f;
    const auto sh = shapingFor (s.shaping);
    float sumH = 0.0f;
    for (int k = 0; k < sh.order; ++k)
        sumH += std::abs (sh.h[k]);
    const float q = std::ldexp (1.0f, 1 - bits);
    return 1.5f * q * (1.0f + sumH);   // größter Ausschlag von Dither + geformtem Fehler
}

void Limiter2Dsp::processChunk (float* const* ch, int numCh, int n, const Settings& s)
{
    // 1) DC-Filter und Gain (Grundrate); beim Lernen den Eingang vor dem Gain mitschreiben
    const bool learning = learnState.load (std::memory_order_relaxed) == learnMeasuring;
    float learnPeak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float g = inputGain.getNextValue();
        const float dc = dcMix.getNextValue();
        float peak = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            const float x = ch[c][i];
            const float y = x - dcX[(size_t) c] + dcCoef * dcY[(size_t) c];
            dcX[(size_t) c] = x;
            dcY[(size_t) c] = y;
            const float pre = x + dc * (y - x);
            const float v = pre * g;
            if (learning)
            {
                learnBuf[(size_t) (c * chunk + i)] = pre;
                learnPeak = jmax (learnPeak, std::abs (pre));
            }
            ch[c][i] = v;
            peak = jmax (peak, std::abs (v));
        }
        inPeak[(size_t) i] = peak;
    }

    // Lernen: nur Abschnitte mit Signal zählen (über -70 dBFS), danach integrierte Lautheit übergeben
    if (learning && learnPeak > 3.2e-4f)
    {
        const float* lp[2] = { learnBuf.data(), learnBuf.data() + chunk };
        learnMeter.process (lp, numCh, n);
        learnLeft -= n;
        learnProgress.store (jlimit (0.0f, 1.0f, 1.0f - (float) learnLeft / (float) learnTotal));
        if (learnLeft <= 0)
        {
            const float lufs = learnMeter.integrated.load();
            learnedLufs.store (lufs);
            learnState.store (lufs > -70.0f ? learnDone : learnFailed);
        }
    }

    const float cDb = ceilingDb.skip (n);
    const float cLin = dbToGain (cDb);
    const float headroom = ditherHeadroom (s);
    // Mit True Peak 0,001 dB Abstand gegen Rundung in float (Filter-Summen) - sonst landet man bei +0,00001 dB
    const float targetDb = gainToDb (jmax (1.0e-6f, cLin - headroom)) - (current.truePeak ? 0.001f : 0.0f);
    const float sat = saturation.skip (n);
    const auto shape = shapeOf (s.style);

    // 1b) Upward-Kompression: Passagen unter Ceiling - 24 dB anheben (2:1, höchstens 'upwardDb'); unter -70 dBFS
    //     blendet die Anhebung aus (Stille und Rauschen bleiben unten). Stereo verlinkt.
    if (upwardAmount.isSmoothing() || upwardAmount.getTargetValue() > 0.0f)
    {
        const float threshold = cDb - 24.0f;
        for (int i = 0; i < n; ++i)
        {
            const float amount = upwardAmount.getNextValue();
            float power = 0.0f;
            for (int c = 0; c < numCh; ++c)
                power = jmax (power, ch[c][i] * ch[c][i]);
            upEnv = power + (upEnv - power) * (power > upEnv ? upAttackCoef : upReleaseCoef);
            const float level = 4.3429448f * std::log (upEnv + 1.0e-20f);
            const float boost = jmin (amount, jmax (0.0f, threshold - level) * 0.5f) * jlimit (0.0f, 1.0f, (level + 70.0f) * 0.1f);
            if (boost > 0.0f)
            {
                const float g = dbToGain (boost);
                for (int c = 0; c < numCh; ++c)
                    ch[c][i] *= g;
            }
        }
    }

    // 1c) Transienten betonen: Spitze (sofort hoch) gegen geglättete Spitze (15 ms hoch); der Unterschied
    //     (bis 12 dB) x Menge / 2 wird angehoben - 200 % = bis +12 dB. Stereo-Link wie die Transienten des Kerns.
    if (transientAmount.isSmoothing() || transientAmount.getTargetValue() > 0.0f)
    {
        const float link = jlimit (0.0f, 1.0f, s.linkTransients);
        for (int i = 0; i < n; ++i)
        {
            const float amount = transientAmount.getNextValue();
            float boost[2] = { 0.0f, 0.0f }, maxBoost = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                auto& f = trFast[(size_t) c];
                auto& sl = trSlow[(size_t) c];
                f = jmax (std::abs (ch[c][i]), f * trReleaseCoef);
                sl = f > sl ? f + (sl - f) * trSlowAttackCoef : f;
                const float diff = f > 1.0e-7f && sl < f ? jmin (12.0f, gainToDb (f / jmax (sl, f * 0.0625f))) : 0.0f;
                boost[c] = amount * 0.5f * diff;
                maxBoost = jmax (maxBoost, boost[c]);
            }
            for (int c = 0; c < numCh; ++c)
            {
                const float b = boost[c] + link * (maxBoost - boost[c]);
                if (b > 0.0f)
                    ch[c][i] *= dbToGain (b);
            }
        }
    }

    // 2) Hochtasten
    auto* os = factor > 1 ? oversamplers[(size_t) current.oversampling].get() : nullptr;
    dsp::AudioBlock<float> block (ch, (size_t) numCh, (size_t) n);
    float* osCh[2] = { ch[0], ch[numCh - 1] };
    int nOs = n;
    dsp::AudioBlock<float> up;
    if (os != nullptr)
    {
        up = os->processSamplesUp (block);
        for (int c = 0; c < numCh; ++c)
            osCh[c] = up.getChannelPointer ((size_t) c);
        nOs = (int) up.getNumSamples();
    }

    // 3) Stil-Sättigung: weiche Rundung oberhalb der halben Ceiling, anteilig beigemischt
    if (sat > 0.001f)
    {
        const float theta = 0.5f * cLin, span = cLin - theta;
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < nOs; ++i)
            {
                const float x = osCh[c][i], a = std::abs (x);
                if (a > theta)
                {
                    const float clip = std::copysign (theta + span * std::tanh ((a - theta) / span), x);
                    osCh[c][i] = x + sat * (clip - x);
                }
            }
    }

    // 3b) Soft Clip vor dem Kern (auf der hohen Rate): Kennlinie bis zur Ceiling, anteilig beigemischt;
    //     Mix gleitet innerhalb des Stücks linear (kein Knacken beim Ein-/Ausschalten)
    if (clipAmount.isSmoothing() || clipAmount.getTargetValue() > 0.0f)
    {
        const float from = clipAmount.getCurrentValue();
        const float to = clipAmount.skip (n);
        const int mode = s.clipMode;
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < nOs; ++i)
            {
                const float mix = from + (to - from) * (float) (i + 1) / (float) nOs;
                const float x = osCh[c][i];
                osCh[c][i] = x + mix * (softClipCurve (x, cLin, mode) - x);
            }
    }

    // 4) Limiter-Kern
    {
        const double rate = sampleRate * factor;
        const float releaseMs = jmax (1.0f, s.releaseMs);
        const float fastMs = shape.fastReleaseMs * std::sqrt (releaseMs / 250.0f);
        const float attackMs = jmax (0.0f, s.attackMs) * shape.attackScale;

        Stage::Params p;
        p.targetDb = targetDb;
        p.linkTransients = jlimit (0.0f, 1.0f, s.linkTransients);
        p.linkRelease = jlimit (0.0f, 1.0f, s.linkRelease);
        p.fastReleaseCoef = (float) std::exp (-1.0 / (fastMs * 0.001 * rate));
        p.useSlow = true;
        p.slowAttackCoef = attackMs < 0.001f ? 0.0f : (float) std::exp (-1.0 / (attackMs * 0.001 * rate));
        p.slowReleaseLogCoef = (float) (-1.0 / (releaseMs * shape.releaseScale * 0.001 * rate));
        p.programDependency = shape.programDependency;
        core.process (osCh, numCh, nOs, p, coreGrOs.data());

        for (int i = 0; i < n; ++i)
        {
            float m = 0.0f;
            for (int k = 0; k < factor; ++k)
                m = jmax (m, coreGrOs[(size_t) (i * factor + k)]);
            coreGr[(size_t) i] = m;
        }
    }

    // 5) Heruntertasten
    if (os != nullptr)
        os->processSamplesDown (block);

    // 6) Ceiling-Wächter
    {
        Stage::Params p;
        p.targetDb = targetDb;
        p.linkTransients = jlimit (0.0f, 1.0f, s.linkTransients);
        p.linkRelease = 1.0f;
        p.fastReleaseCoef = (float) std::exp (-1.0 / (guardReleaseMs * 0.001 * sampleRate));
        p.useSlow = false;
        guard.process (ch, numCh, n, p, guardGr.data());
        for (int i = 0; i < n; ++i)
            if (guardGr[(size_t) i] > 0.1f)
                ++guardActive;
    }

    // 7) Unity-Abhören: Ausgang um den Gain leiser, damit man nur die Wirkung des Limitings hört
    for (int i = 0; i < n; ++i)
    {
        const float u = unityGain.getNextValue();
        for (int c = 0; c < numCh; ++c)
            ch[c][i] *= u;
    }

    // 8) Dither
    applyDither (ch, numCh, n, s, cLin);

    // 9) Messung
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
            truePeakMax = jmax (truePeakMax, meterTp[(size_t) c].push (ch[c][i]));
    loudness.process (ch, numCh, n);
    pushColumns (numCh, ch, n);
}

void Limiter2Dsp::applyDither (float* const* ch, int numCh, int n, const Settings& s, float ceilingLin) noexcept
{
    const int bits = bitsFor (s.dither);
    if (bits == 0)
        return;

    const auto sh = shapingFor (s.shaping);
    const float q = std::ldexp (1.0f, 1 - bits);
    const float top = std::floor (ceilingLin / q) * q;   // höchster Rasterwert unter der Ceiling

    const auto uniform = [this]() noexcept
    {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return (float) (rng >> 8) * (1.0f / 16777216.0f);
    };

    for (int c = 0; c < numCh; ++c)
    {
        auto& e = ditherError[(size_t) c];
        for (int i = 0; i < n; ++i)
        {
            float v = ch[c][i];
            for (int k = 0; k < sh.order; ++k)
                v -= sh.h[k] * e[(size_t) k];
            const float d = (uniform() - uniform()) * q;   // TPDF, +/- 1 LSB
            const float out = jlimit (-top, top, std::round ((v + d) / q) * q);
            for (int k = 3; k > 0; --k)
                e[(size_t) k] = e[(size_t) k - 1];
            e[0] = jlimit (-2.0f * q, 2.0f * q, out - v);
            ch[c][i] = out;
        }
    }
}

//==============================================================================
void Limiter2Dsp::pushColumns (int numCh, float* const* ch, int n) noexcept
{
    float grMax = 0.0f;
    const int shift = jlimit (0, (int) inHistory.size() - 1, (int) std::lround ((double) latency / columnLength));

    for (int i = 0; i < n; ++i)
    {
        float out = 0.0f;
        for (int c = 0; c < numCh; ++c)
            out = jmax (out, std::abs (ch[c][i]));
        const float gr = coreGr[(size_t) i] + guardGr[(size_t) i];
        grMax = jmax (grMax, gr);
        colIn = jmax (colIn, inPeak[(size_t) i]);
        colOut = jmax (colOut, out);
        colGr = jmax (colGr, gr);

        if (++columnPos >= columnLength)
        {
            const int size = (int) inHistory.size();
            inHistory[(size_t) inHistoryPos] = colIn;
            const float inShifted = inHistory[(size_t) ((inHistoryPos - shift + size) % size)];
            inHistoryPos = (inHistoryPos + 1) % size;

            const auto scope = columnFifo.write (1);
            if (scope.blockSize1 > 0)
                fifo[(size_t) scope.startIndex1] = { Decibels::gainToDecibels (inShifted, -120.0f),
                                                     Decibels::gainToDecibels (colOut, -120.0f), colGr };
            columnPos = 0;
            colIn = colOut = colGr = 0.0f;
        }
    }

    auto cur = reductionNow.load();
    while (grMax > cur && ! reductionNow.compare_exchange_weak (cur, grMax)) {}
}

int Limiter2Dsp::readColumns (Column* dest, int maxColumns) noexcept
{
    const auto scope = columnFifo.read (jmin (maxColumns, columnFifo.getNumReady()));
    int k = 0;
    for (int i = 0; i < scope.blockSize1; ++i)
        dest[k++] = fifo[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i)
        dest[k++] = fifo[(size_t) (scope.startIndex2 + i)];
    return k;
}
