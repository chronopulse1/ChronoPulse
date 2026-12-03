#include "BeatScopeBuilder.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr double kPi = 3.141592653589793238462643383279502884;
struct AverageWindow { QVector<double> sum; int count = 0; };
static void addWindow(AverageWindow& w, const QVector<float>& s, int start, int len) {
    if (start < 0 || len <= 0 || start + len > s.size()) return;
    if (w.sum.isEmpty()) { w.sum.resize(len); std::fill(w.sum.begin(), w.sum.end(), 0.0); }
    if (w.sum.size() != len) return;
    for (int i=0;i<len;++i) w.sum[i] += s[start+i];
    ++w.count;
}
static QVector<float> finish(const AverageWindow& w) {
    QVector<float> out(w.sum.size(), 0.0f);
    if (w.count <= 0) return out;
    for (int i=0;i<w.sum.size();++i) out[i] = float(w.sum[i] / double(w.count));
    return out;
}
static int avgInt(const QVector<int>& v) {
    if (v.isEmpty()) return 0;
    long long s = 0; for (int x : v) s += x;
    return int(std::llround(double(s) / double(v.size())));
}

static bool computeAmplitudeDegrees(int aMarkerIndex,
                                    int cMarkerIndex,
                                    double sampleRateHz,
                                    double bph,
                                    double liftAngleDegrees,
                                    double* outAmplitudeDegrees) {
    if (!outAmplitudeDegrees
        || sampleRateHz <= 0.0
        || bph <= 0.0
        || liftAngleDegrees <= 0.0
        || cMarkerIndex <= aMarkerIndex) {
        return false;
    }

    /*
        Match MainWindow::Amplitude():

            amplitude = liftAngle / (2 * sin((pi*T1) / (7200/BPH)))

        T1 is the A-to-C interval in seconds. The C marker supplied to the
        builder already reflects the selected C semantics, so this readout
        automatically follows C peak vs C onset.
    */
    const double t1Seconds = double(cMarkerIndex - aMarkerIndex) / double(sampleRateHz);
    const double angle = (kPi * t1Seconds) / (7200.0 / bph);
    const double sine = std::sin(angle);

    if (std::abs(sine) <= 1.0e-12) {
        return false;
    }

    const double amplitude = 0.5 * liftAngleDegrees / sine;
    if (!std::isfinite(amplitude) || amplitude <= 0.0 || amplitude >= 720.0) {
        return false;
    }

    *outAmplitudeDegrees = amplitude;
    return true;
}

static void setPanelAmplitude(BeatScopePanelData& panel,
                              double sampleRateHz,
                              double bph,
                              double liftAngleDegrees) {
    double amplitude = 0.0;
    panel.amplitudeDegreesValid = computeAmplitudeDegrees(panel.aMarkerIndex,
                                                          panel.cMarkerIndex,
                                                          sampleRateHz,
                                                          bph,
                                                          liftAngleDegrees,
                                                          &amplitude);
    panel.amplitudeDegrees = panel.amplitudeDegreesValid ? amplitude : 0.0;
}
}

int BeatScopeBuilder::msToSamples(double ms, double sr) { return int(std::lround(ms * double(sr) / 1000.0)); }
bool BeatScopeBuilder::isTickIndex(int i, const BeatScopeBuildConfig& cfg) { const bool even = (i % 2) == 0; return cfg.firstEventIsTic ? even : !even; }
int BeatScopeBuilder::medianBeatInterval(const QVector<BeatScopeEventPair>& events) {
    QVector<int> d;
    for (int i=0;i+1<events.size();++i) if (events[i+1].aSampleIndex > events[i].aSampleIndex) {
        uint64_t delta = events[i+1].aSampleIndex - events[i].aSampleIndex;
        if (delta <= uint64_t(std::numeric_limits<int>::max())) d.push_back(int(delta));
    }
    if (d.isEmpty()) return 0; std::sort(d.begin(), d.end()); return d[d.size()/2];
}

bool BeatScopeBuilder::buildZoom(const QVector<float>& signal, const QVector<BeatScopeEventPair>& events,
                                 bool tick, const BeatScopeBuildConfig& cfg,
                                 BeatScopePanelData* out, int* avgA, int* avgC) {
    int neg = msToSamples(cfg.zoomNegativeMs, cfg.sampleRateHz);
    const int pos = msToSamples(cfg.zoomPositiveMs, cfg.sampleRateHz);

    /*
        BeatScope v3.11:
        At very low BPH, especially 3600 BPH, the A-to-C pulse duration can be
        far longer than the old fixed 25 ms left side of the tic/toc zoom
        panels. In C-aligned mode that made A fall outside the zoom panel.

        The orange amplitude lookup marks are intentionally anchored at A:

            orange_x = A + pulse_duration_for_labeled_amplitude

        Therefore, if A is clipped out of the panel, the degree lookup either
        disappears or is placed incorrectly by the fallback path.

        The full-period panel was fixed earlier; this applies the same idea to
        the tic/toc zoom panels.  The left side is automatically expanded just
        enough to include the observed A-to-C pulse plus a little packet/safety
        margin.  This does not change event timing, amplitude math, or marker
        semantics; it only widens the displayed window at low BPH.
    */
    if (cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC) {
        int maxPulseSamples = 0;

        for (int i = 0; i < events.size(); ++i) {
            if (isTickIndex(i, cfg) != tick) {
                continue;
            }

            const auto& ev = events[i];
            if (ev.cSampleIndex > ev.aSampleIndex) {
                const uint64_t pulse = ev.cSampleIndex - ev.aSampleIndex;
                if (pulse <= uint64_t(std::numeric_limits<int>::max())) {
                    maxPulseSamples = std::max(maxPulseSamples, int(pulse));
                }
            }
        }

        const int packetPreSamples = msToSamples(cfg.packetPreMs, cfg.sampleRateHz);
        const int safetySamples = msToSamples(2.0, cfg.sampleRateHz);

        if (maxPulseSamples > 0) {
            neg = std::max(neg, maxPulseSamples + packetPreSamples + safetySamples);
        }
    }

    const int len = neg + pos + 1;
    AverageWindow w; QVector<int> aOffsets, cOffsets;
    for (int i=0;i<events.size();++i) {
        if (isTickIndex(i, cfg) != tick) continue;
        const auto& ev = events[i];
        uint64_t ref64 = cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC ? ev.cSampleIndex : ev.aSampleIndex;
        if (ref64 < uint64_t(neg) || ref64 > uint64_t(std::numeric_limits<int>::max())) continue;
        int ref = int(ref64); int start = ref - neg;
        if (start < 0 || start + len > signal.size()) continue;
        addWindow(w, signal, start, len);
        aOffsets.push_back(int(ev.aSampleIndex) - start);
        cOffsets.push_back(int(ev.cSampleIndex) - start);
    }
    if (w.count <= 0) return false;
    out->samples = finish(w); out->aMarkerIndex = avgInt(aOffsets); out->cMarkerIndex = avgInt(cOffsets);
    *avgA = out->aMarkerIndex; *avgC = out->cMarkerIndex; return true;
}

bool BeatScopeBuilder::buildPeriod(const QVector<float>& signal, const QVector<BeatScopeEventPair>& events,
                                   const BeatScopeBuildConfig& cfg, int tickA, int tickC,
                                   int tockA, int tockC, BeatScopePeriodData* out, int* refIndex) {
    int beatSamples = medianBeatInterval(events); if (beatSamples <= 0) return false;

    int neg = msToSamples(cfg.periodNegativeMs, cfg.sampleRateHz);
    int pos = msToSamples(cfg.periodPositiveMs, cfg.sampleRateHz);

    /*
        Low-BPH watches can have a much larger A-to-C pulse duration. At
        3600 BPH, a normal ~300 degree amplitude can put A roughly 55 ms
        before C. The old fixed 25 ms pre-window was therefore too short in
        AlignAtC mode: C was visible, but the beginning of A was clipped off
        the left side of the full-period panel.

        For C-aligned period displays, dynamically expand the left-side window
        so the complete A-to-C packet is visible. This does not change A/C
        event timing or amplitude math; it only widens the display window.
    */
    if (cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC) {
        const int ticPulseSamples = tickC - tickA;
        const int tocPulseSamples = tockC - tockA;
        const int maxPulseSamples = std::max(ticPulseSamples, tocPulseSamples);
        const int packetPreSamples = msToSamples(cfg.packetPreMs, cfg.sampleRateHz);
        const int safetySamples = msToSamples(2.0, cfg.sampleRateHz);

        if (maxPulseSamples > 0) {
            neg = std::max(neg, maxPulseSamples + packetPreSamples + safetySamples);
        }
    }

    int len = neg + beatSamples + pos + 1;
    AverageWindow w; QVector<int> rightRefOffsets;
    for (int i=0;i+1<events.size();++i) {
        if (!isTickIndex(i, cfg)) continue;
        const auto& left = events[i]; const auto& right = events[i+1];
        uint64_t leftRef64 = cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC ? left.cSampleIndex : left.aSampleIndex;
        uint64_t rightRef64 = cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC ? right.cSampleIndex : right.aSampleIndex;
        if (leftRef64 < uint64_t(neg) || leftRef64 > uint64_t(std::numeric_limits<int>::max()) || rightRef64 > uint64_t(std::numeric_limits<int>::max())) continue;
        int leftRef = int(leftRef64); int start = leftRef - neg; int rightRef = int(rightRef64);
        if (start < 0 || start + len > signal.size()) continue;
        addWindow(w, signal, start, len); rightRefOffsets.push_back(rightRef - start);
    }
    if (w.count <= 0) return false;
    out->samples = finish(w); out->beatIntervalSamples = beatSamples;
    int leftRef = neg; int rightRef = avgInt(rightRefOffsets); *refIndex = leftRef;
    int pre = msToSamples(cfg.packetPreMs, cfg.sampleRateHz); int post = msToSamples(cfg.packetPostMs, cfg.sampleRateHz);
    if (cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC) {
        out->leftCMarkerIndex = leftRef; out->leftAMarkerIndex = leftRef - (tickC - tickA);
        out->rightCMarkerIndex = rightRef; out->rightAMarkerIndex = rightRef - (tockC - tockA);
    } else {
        out->leftAMarkerIndex = leftRef; out->leftCMarkerIndex = leftRef + (tickC - tickA);
        out->rightAMarkerIndex = rightRef; out->rightCMarkerIndex = rightRef + (tockC - tockA);
    }
    /*
        QVector::size() returns qsizetype in Qt 6. Keep all marker math in int
        so std::min/std::max do not mix qsizetype and int on MSVC/MinGW.
        The builder never creates display panels larger than int range because
        event sample indices are already range-checked before panel creation.
    */
    const int lastSampleIndex = int(out->samples.size()) - 1;

    out->leftPacketStartIndex = std::max(0, out->leftAMarkerIndex - pre);
    out->leftPacketEndIndex = std::min(lastSampleIndex, out->leftCMarkerIndex + post);
    out->rightPacketStartIndex = std::max(0, out->rightAMarkerIndex - pre);
    out->rightPacketEndIndex = std::min(lastSampleIndex, out->rightCMarkerIndex + post);
    return true;
}

bool BeatScopeBuilder::build(const QVector<float>& signal, const QVector<BeatScopeEventPair>& events,
                             const BeatScopeBuildConfig& cfg, BeatScopeDisplayData* out, QString* err) {
    if (!out) { if (err) *err = "Output pointer is null."; return false; }
    if (signal.isEmpty()) { if (err) *err = "Rectified signal is empty."; return false; }
    if (events.size() < 4) { if (err) *err = "Need at least 4 A/C event pairs."; return false; }
    int ta=0,tc=0,oa=0,oc=0;
    if (!buildZoom(signal, events, true, cfg, &out->tickZoom, &ta, &tc)) { if (err) *err = "Could not build tic zoom."; return false; }
    if (!buildZoom(signal, events, false, cfg, &out->tockZoom, &oa, &oc)) { if (err) *err = "Could not build toc zoom."; return false; }
    if (!buildPeriod(signal, events, cfg, ta, tc, oa, oc, &out->fullPeriod, &out->periodReferenceIndex)) { if (err) *err = "Could not build full period."; return false; }
    out->sampleRateHz = cfg.sampleRateHz;
    out->liftAngleDegrees = cfg.liftAngleDegrees;
    out->zoomReferenceIndex = cfg.alignmentMode == BeatScopeAlignmentMode::AlignAtC ? out->tickZoom.cMarkerIndex : out->tickZoom.aMarkerIndex;
    int beatSamples = out->fullPeriod.beatIntervalSamples;
    out->bph = cfg.bphOverride > 0.0 ? cfg.bphOverride : (beatSamples > 0 ? 3600.0 * double(cfg.sampleRateHz) / double(beatSamples) : 0.0);
    setPanelAmplitude(out->tickZoom, cfg.sampleRateHz, out->bph, cfg.liftAngleDegrees);
    setPanelAmplitude(out->tockZoom, cfg.sampleRateHz, out->bph, cfg.liftAngleDegrees);
    out->alignmentMode = cfg.alignmentMode;
    out->degreeScaleLabels.clear(); out->degreeScalePulseSamples.clear(); out->degreeScaleSampleOffsets.clear();
    if (cfg.drawDegreeScale) {
        /*
            Degree scale semantics:
              - It is a pulse-duration lookup, not a waveform peak scale.
              - If BPH is known/synced, use cfg.bphOverride for the timing.
              - Otherwise fall back to the measured median A-to-A spacing.

            Placement rule:
              - The builder stores pulse durations only.
              - The widget always places lookup marks relative to A:

                    x = A marker + pulse duration

                This means an orange mark answers:

                    "If C occurred here, what amplitude would that A-to-C
                     pulse duration represent?"

                This is true even when the panel itself is C-aligned.
        */
        const int degreeBeatSamples = cfg.bphOverride > 0.0
            ? int(std::llround(3600.0 * double(cfg.sampleRateHz) / cfg.bphOverride))
            : beatSamples;

        if (degreeBeatSamples > 0) {
            const double beatSeconds = double(degreeBeatSamples) / double(cfg.sampleRateHz);
            for (int deg : cfg.degreeLabels) {
                /*
                    BeatScope v3.7 deliberately matches the existing
                    MainWindow::Amplitude() equation from TimeGrapher:

                        amplitude = liftAngle / (2 * sin((pi*T) / (7200/BPH)))

                    Since beatPeriod = 3600/BPH, the inverse used for a degree
                    lookup mark is:

                        T = 2 * beatPeriod * asin(liftAngle / (2*amplitude)) / pi

                    See AMPLITUDE_EQUATION.md for the equation and its
                    references.

                    The builder stores pulseSamples only. The widget places that
                    pulse duration relative to EACH panel's own A/C marker:

                        x = A + pulseSamples
                */
                const double ratioExact = cfg.liftAngleDegrees / (2.0 * double(deg));
                if (ratioExact <= 0.0 || ratioExact >= 1.0) continue;

                const double pulseSeconds = 2.0 * beatSeconds * std::asin(ratioExact) / kPi;
                const int pulseSamples = int(std::lround(pulseSeconds * double(cfg.sampleRateHz)));

                if (pulseSamples > 0) {
                    out->degreeScalePulseSamples.push_back(pulseSamples);
                    out->degreeScaleSampleOffsets.push_back(pulseSamples); // compatibility: now duration, not x
                    out->degreeScaleLabels.push_back(deg);
                }
            }
        }
    }
    return true;
}
