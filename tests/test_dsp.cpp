// MR-1 measuring core tests. Signals are generated here: the sine sequences
// follow the EBU Tech 3341 (loudness) and Tech 3342 (LRA) test cases.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "mr/dsp.hpp"

static int failures = 0, checks = 0;

static void check(const char* name, double got, double want, double tol) {
    ++checks;
    const bool ok = std::abs(got - want) <= tol;
    if (!ok) ++failures;
    std::printf("%s  %-46s got %8.2f  want %8.2f +-%.2f\n", ok ? "PASS" : "FAIL", name, got, want, tol);
}

static void checkTrue(const char* name, bool cond) {
    ++checks;
    if (!cond) ++failures;
    std::printf("%s  %s\n", cond ? "PASS" : "FAIL", name);
}

struct Seg { double dbfs, seconds; };

static constexpr double kFs = 48000.0;

// stereo sine segments at 997 Hz (the 3341 test frequency), fed in 512-sample blocks
static void feedSine(mr::Meter& m, const std::vector<Seg>& segs, double freq = 997.0, bool invertRight = false) {
    std::vector<float> l(512), r(512);
    double phase = 0;
    const double inc = 2 * M_PI * freq / kFs;
    for (const auto& s : segs) {
        const double a = std::pow(10.0, s.dbfs / 20.0);
        long total = std::lround(s.seconds * kFs);
        while (total > 0) {
            const int n = static_cast<int>(std::min<long>(512, total));
            for (int i = 0; i < n; ++i) {
                const float v = static_cast<float>(a * std::sin(phase));
                phase += inc;
                l[i] = v;
                r[i] = invertRight ? -v : v;
            }
            const float* ch[2] = {l.data(), r.data()};
            m.process(ch, 2, n);
            total -= n;
        }
    }
}

static float integrated(const std::vector<Seg>& segs) {
    mr::Meter m;
    m.prepare(kFs, 2);
    feedSine(m, segs);
    return m.loudness().integrated();
}

static float lra(const std::vector<Seg>& segs) {
    mr::Meter m;
    m.prepare(kFs, 2);
    feedSine(m, segs);
    return m.loudness().range();
}

int main() {
    std::printf("-- loudness, EBU Tech 3341 style cases (997 Hz stereo sine)\n");
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-23, 20}});
        check("case 1  -23 dBFS: momentary", m.loudness().momentary(), -23.0, 0.1);
        check("case 1  -23 dBFS: short-term", m.loudness().shortTerm(), -23.0, 0.1);
        check("case 1  -23 dBFS: integrated", m.loudness().integrated(), -23.0, 0.1);
    }
    check("case 2  -33 dBFS: integrated", integrated({{-33, 20}}), -33.0, 0.1);
    check("case 3  -36/-23/-36: integrated (relative gate)", integrated({{-36, 10}, {-23, 60}, {-36, 10}}), -23.0, 0.1);
    check("case 4  -72/-36/-23/-36/-72: integrated", integrated({{-72, 10}, {-36, 10}, {-23, 60}, {-36, 10}, {-72, 10}}), -23.0, 0.1);
    check("case 5  -26/-20/-26: integrated", integrated({{-26, 20}, {-20, 20.1}, {-26, 20}}), -23.0, 0.1);
    {
        // other sample rates use the same K-weighting derivation
        for (double fs : {44100.0, 96000.0}) {
            mr::Loudness L;
            L.prepare(fs, 2);
            std::vector<float> x(static_cast<size_t>(fs * 20));
            const double a = std::pow(10.0, -23.0 / 20.0);
            for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(a * std::sin(2 * M_PI * 997.0 * i / fs));
            const float* ch[2] = {x.data(), x.data()};
            L.process(ch, 2, static_cast<int>(x.size()));
            char name[64];
            std::snprintf(name, sizeof name, "case 1 at %.1f kHz: integrated", fs / 1000);
            check(name, L.integrated(), -23.0, 0.1);
        }
    }

    std::printf("-- loudness range, EBU Tech 3342 style cases\n");
    check("LRA case 1  -20/-30", lra({{-20, 20}, {-30, 20}}), 10.0, 1.0);
    check("LRA case 2  -20/-15", lra({{-20, 20}, {-15, 20}}), 5.0, 1.0);
    check("LRA case 3  -40/-20", lra({{-40, 20}, {-20, 20}}), 20.0, 1.0);
    check("LRA case 4  -50/-35/-20/-35/-50", lra({{-50, 20}, {-35, 20}, {-20, 20}, {-35, 20}, {-50, 20}}), 15.0, 1.0);

    std::printf("-- true peak\n");
    {
        // fs/4 sine at 45 degrees: every sample lands at 0.707 of the real peak
        mr::Meter m;
        m.prepare(kFs, 2);
        const double a = 0.5;
        std::vector<float> x(48000);
        for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(a * std::sin(M_PI / 2 * i + M_PI / 4));
        const float* ch[2] = {x.data(), x.data()};
        m.process(ch, 2, static_cast<int>(x.size()));
        mr_frame_t f{};
        m.latest(f);
        check("12 kHz at 45 deg: true peak (dBTP)", f.tp_max, 20 * std::log10(a), 0.3);
        check("12 kHz at 45 deg: sample peak (dBFS)", f.peak_l, 20 * std::log10(a * std::sqrt(0.5)), 0.05);
    }
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-6, 2}}, 1000.0);
        mr_frame_t f{};
        m.latest(f);
        check("1 kHz -6 dBFS: true peak", f.tp_max, -6.0, 0.1);
    }

    std::printf("-- level meters (1 kHz sine, -10 dBFS, after 2 s)\n");
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-10, 2}}, 1000.0);
        mr_frame_t f{};
        m.latest(f);
        check("sample peak", f.peak_l, -10.0, 0.05);
        check("RMS (sine = peak - 3 dB)", f.rms_l, -13.01, 0.2);
        check("VU (RMS-equivalent)", f.vu_l, -13.01, 0.3);
        check("PPM (quasi-peak)", f.ppm_l, -10.0, 0.5);
    }

    std::printf("-- scope (1 kHz sine, -24 dBFS, after 2 s)\n");
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-24, 2}}, 1000.0);
        mr_frame_t f{};
        m.latest(f);
        const double a = std::pow(10.0, -24.0 / 20.0);   // 0.063: shifted up x8 still fits, x16 would not
        check("scope: points per second", f.scope_hz, 24000.0, 0.5);
        check("scope: shift (x8)", f.scope_shift, 3.0, 0.0);
        int pk = 0;
        for (int i = 0; i < MR_SCOPE_POINTS; ++i) pk = std::max(pk, std::abs(static_cast<int>(f.scope[i])));
        check("scope: highest point (2:1 average dulls 1 kHz a little)", pk, a * 8 * 127, 3.0);
        check("stream: slice max, L", f.wave[3][0][1] / 32767.0, a, 0.002);
        check("stream: slice min, R", f.wave[3][1][0] / 32767.0, -a, 0.002);
    }

    std::printf("-- correlation\n");
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-10, 1}}, 440.0);
        mr_frame_t f{};
        m.latest(f);
        check("mono: +1", f.corr, 1.0, 0.01);
    }
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-10, 1}}, 440.0, true);
        mr_frame_t f{};
        m.latest(f);
        check("polarity flipped: -1", f.corr, -1.0, 0.01);
    }
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        std::mt19937 rng(1);
        std::normal_distribution<float> nd(0.0f, 0.1f);
        std::vector<float> l(48000), r(48000);
        for (int i = 0; i < 48000; ++i) { l[i] = nd(rng); r[i] = nd(rng); }
        const float* ch[2] = {l.data(), r.data()};
        m.process(ch, 2, 48000);
        mr_frame_t f{};
        m.latest(f);
        check("independent noise: about 0", f.corr, 0.0, 0.1);
    }

    std::printf("-- RTA (1 kHz sine, -20 dBFS)\n");
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        feedSine(m, {{-20, 1}}, 1000.0);
        mr_frame_t f{};
        m.latest(f);
        check("1 kHz band", f.rta[17], -20.0, 1.0);
        checkTrue("500 Hz and 2 kHz bands at least 40 dB lower", f.rta[14] < -60 && f.rta[20] < -60);
    }

    std::printf("-- frames\n");
    {
        mr::Meter m;
        m.prepare(kFs, 2);
        mr_frame_t f{};
        checkTrue("no frame before audio", !m.latest(f));
        feedSine(m, {{-20, 1}}, 1000.0);
        checkTrue("about 60 frames per second", m.latest(f) && f.seq >= 59 && f.seq <= 61);
        m.requestReset();
        feedSine(m, {{-40, 0.5}}, 1000.0);
        checkTrue("reset clears the true-peak hold", m.latest(f) && f.tp_max < -35);
    }

    std::printf("-- tuner\n");
    {
        // a note: harmonics with levels amp[k], harmonic n at n f0 sqrt(1 + B n^2) (stiff string), fed for `secs`
        struct Tone { double f0; std::vector<double> amp; double B; };
        auto feed = [](mr::Meter& m, const std::vector<Tone>& tones, double secs, double dbfs = -12, double noiseDb = -200) {
            static double t = 0;
            std::vector<float> l(512);
            std::mt19937 rng(7);
            std::normal_distribution<double> nd(0.0, std::pow(10.0, noiseDb / 20.0));
            const double g = std::pow(10.0, dbfs / 20.0);
            for (long total = std::lround(secs * kFs); total > 0;) {
                const int n = static_cast<int>(std::min<long>(512, total));
                for (int i = 0; i < n; ++i, t += 1.0 / kFs) {
                    double v = 0, norm = 0;
                    for (const auto& tn : tones)
                        for (size_t k = 0; k < tn.amp.size(); ++k) {
                            const double h = static_cast<double>(k + 1);
                            v += tn.amp[k] * std::sin(2 * M_PI * h * tn.f0 * std::sqrt(1 + tn.B * h * h) * t + h);
                            norm += tn.amp[k];
                        }
                    l[static_cast<size_t>(i)] = static_cast<float>(g * v / norm + nd(rng));
                }
                const float* ch[2] = {l.data(), l.data()};
                m.process(ch, 2, n);
                total -= n;
            }
        };
        auto pitch = [](int midi, double cents, double ref = 440) { return ref * std::pow(2.0, (midi - 69 + cents / 100.0) / 12.0); };
        auto stretch = [](double B) { return 600.0 * std::log2(1.0 + B); };   // a stiff string's fundamental is itself this sharp
        const std::vector<double> sine = {1}, guitar = {1, 0.8, 0.55, 0.45, 0.3, 0.25, 0.15, 0.1}, bass = {0.35, 1, 0.6, 0.4, 0.2};
        mr_frame_t f{};
        {
            mr::Meter m; m.prepare(kFs, 2);
            feed(m, {{pitch(69, 7), sine, 0}}, 1.0);
            m.latest(f);
            checkTrue("off: no reading (and no cost) unless TUNE is shown", f.tune_state == 0);
            m.setTuner(true, 440);
            feed(m, {{pitch(69, 7), sine, 0}}, 1.0);
            m.latest(f);
            checkTrue("sine A4 +7 cents: one note, A4", f.tune_state == 1 && f.tune_midi == 69);
            check("sine A4 +7 cents: cents", f.tune_cents, 7.0, 0.1);
            check("sine A4 +7 cents: Hz", f.tune_hz, pitch(69, 7), 0.02);
            check("sine: band 1 at full level", f.tune_lvl[0], 255, 0);
            checkTrue("sine: the octave bands dark", f.tune_lvl[1] < 8 && f.tune_lvl[3] < 8);
        }
        {
            mr::Meter m; m.prepare(kFs, 2); m.setTuner(true, 440);
            feed(m, {{pitch(40, -12), guitar, 0.00008}}, 0.5);
            m.latest(f);
            check("guitar E2 -12 cents, after 0.5 s", f.tune_cents, -12.0 + stretch(0.00008), 0.2);
            feed(m, {{pitch(40, -12), guitar, 0.00008}}, 1.0);
            m.latest(f);
            checkTrue("guitar E2: E2", f.tune_state == 1 && f.tune_midi == 40);
            check("guitar E2 -12 cents, after 1.5 s", f.tune_cents, -12.0 + stretch(0.00008), 0.1);
            // band k turns at harmonic 2^k minus 2^k x E2: twice the band above's beat, plus the string's stretch
            const double e2 = pitch(40, 0), f1 = pitch(40, -12);
            for (int k = 0; k < MR_TUNE_BANDS; ++k) {
                const int n = 1 << k;
                const char* name[] = {"strobe band 1 (fundamental) speed, Hz", "strobe band 2 (octave) speed, Hz",
                                      "strobe band 3 (2 octaves) speed, Hz", "strobe band 4 (3 octaves) speed, Hz"};
                check(name[k], f.tune_beat[k], n * f1 * std::sqrt(1 + 0.00008 * n * n) - n * e2, 0.03);
            }
        }
        {
            mr::Meter m; m.prepare(kFs, 2); m.setTuner(true, 440);
            feed(m, {{pitch(28, 3), bass, 0.00025}}, 1.5);
            m.latest(f);
            checkTrue("bass E1 (41 Hz, weak fundamental): E1", f.tune_state == 1 && f.tune_midi == 28);
            check("bass E1 +3 cents", f.tune_cents, 3.0 + stretch(0.00025), 0.2);
        }
        {
            mr::Meter m; m.prepare(kFs, 2); m.setTuner(true, 440);
            feed(m, {{pitch(64, 0.5), guitar, 0.0001}}, 1.0, -30, -70);
            m.latest(f);
            checkTrue("guitar E4 at -30 dBFS with noise at -70: E4", f.tune_state == 1 && f.tune_midi == 64);
            check("guitar E4 +0.5 cents, quiet and noisy", f.tune_cents, 0.5 + stretch(0.0001), 0.2);
        }
        {
            mr::Meter m; m.prepare(kFs, 2); m.setTuner(true, 442);
            feed(m, {{440.0, sine, 0}}, 1.0);
            m.latest(f);
            check("A = 442: a 440 Hz A reads flat, cents", f.tune_cents, 1200 * std::log2(440.0 / 442.0), 0.1);
            feed(m, {{pitch(45, -40), guitar, 0}}, 1.0);
            m.latest(f);
            checkTrue("40 cents flat stays on its note (A2), not the one below", f.tune_midi == 45);
        }
        {
            mr::Meter m; m.prepare(kFs, 2); m.setTuner(true, 440);
            feed(m, {{pitch(60, 0), guitar, 0}, {pitch(64, 0), guitar, 0}, {pitch(67, 0), guitar, 0}, {pitch(71, 0), guitar, 0}}, 1.0);
            m.latest(f);
            checkTrue("a chord (Cmaj7): not a single note", f.tune_state == 2);
            feed(m, {{pitch(60, 0), sine, 0}}, 1.0, -80);
            m.latest(f);
            checkTrue("near silence: no note", f.tune_state == 0);
        }
        {   // what it costs: 20 s of guitar with the tuner on vs off
            auto run = [&](bool on) {
                mr::Meter m; m.prepare(kFs, 2); m.setTuner(on, 440);
                const auto t0 = std::chrono::steady_clock::now();
                feed(m, {{pitch(40, 0), guitar, 0}}, 20.0);
                return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            };
            run(false);
            const double off = run(false), on = run(true);
            std::printf("      tuner cost: %.2f%% of one core (meter alone %.2f%%; the test signal's own sines included in both)\n",
                        100 * (on - off) / 20.0, 100 * off / 20.0);
            checkTrue("tuner costs under 1% of one core", (on - off) / 20.0 < 0.01);
        }
    }

    std::printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
