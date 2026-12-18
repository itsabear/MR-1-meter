#include "mr/dsp.hpp"

#include <algorithm>
#include <cstring>

extern "C" const float mr_rta_centres[MR_RTA_BANDS] = {
    20, 25, 31.5f, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630,
    800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};

namespace mr {

static constexpr double kPi = 3.14159265358979323846;

// =================================================================== Loudness
void Loudness::kWeighting(double fs, Biquad& shelf, Biquad& hp) {
    // Coefficients for any sample rate, after BS.1770 annex 1 (same derivation as libebur128).
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan(kPi * f0 / fs);
        const double Vh = std::pow(10.0, G / 20.0);
        const double Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan(kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        hp.b0 = 1.0; hp.b1 = -2.0; hp.b2 = 1.0;
        hp.a1 = 2.0 * (K * K - 1.0) / a0;
        hp.a2 = (1.0 - K / Q + K * K) / a0;
    }
    shelf.reset();
    hp.reset();
}

void Loudness::prepare(double sampleRate, int channels) {
    fs_ = sampleRate;
    channels_ = std::clamp(channels, 1, 8);
    for (int c = 0; c < 8; ++c) kWeighting(fs_, shelf_[c], hp_[c]);
    subLen_ = std::max(1, static_cast<int>(std::lround(fs_ * 0.1)));
    subPos_ = 0;
    subSum_.fill(0);
    ring_.assign(30, 0.0);
    ringPos_ = ringFill_ = 0;
    blocks400_.clear();
    blocks400_.reserve(144000);   // 4 hours of 100 ms hops, no allocation on the audio thread
    blocks3s_.clear();
    blocks3s_.reserve(144000);
    momentary_ = shortTerm_ = MR_DB_NONE;
}

void Loudness::resetIntegrated() {
    blocks400_.clear();
    blocks3s_.clear();
}

void Loudness::process(const float* const* ch, int numCh, int n) {
    const int nc = std::min(numCh, channels_);
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < nc; ++c) {
            const double y = hp_[c].process(shelf_[c].process(ch[c][i]));
            subSum_[c] += y * y;
        }
        if (++subPos_ == subLen_) closeSubBlock();
    }
}

void Loudness::closeSubBlock() {
    double e = 0;
    for (int c = 0; c < channels_; ++c) e += subSum_[c] / subLen_;   // G = 1.0 for L, R (and C)
    subSum_.fill(0);
    subPos_ = 0;

    ring_[ringPos_] = e;
    ringPos_ = (ringPos_ + 1) % 30;
    ringFill_ = std::min(ringFill_ + 1, 30);

    auto meanOfLast = [&](int count) {
        double s = 0;
        for (int k = 1; k <= count; ++k) s += ring_[(ringPos_ - k + 30) % 30];
        return s / count;
    };
    if (ringFill_ >= 4) {
        const double m = meanOfLast(4);
        momentary_ = energyToLufs(m);
        if (blocks400_.size() < blocks400_.capacity()) blocks400_.push_back(m);
    }
    if (ringFill_ >= 30) {
        const double s = meanOfLast(30);
        shortTerm_ = energyToLufs(s);
        if (blocks3s_.size() < blocks3s_.capacity()) blocks3s_.push_back(s);
    }
}

static const double kAbsGate = std::pow(10.0, (-70.0 + 0.691) / 10.0);   // -70 LUFS as energy

float Loudness::integrated() {
    double sum = 0;
    size_t cnt = 0;
    for (double e : blocks400_) if (e > kAbsGate) { sum += e; ++cnt; }
    if (cnt == 0) return MR_DB_NONE;
    const double rel = (sum / cnt) * 0.1;   // -10 LU
    double sum2 = 0;
    size_t cnt2 = 0;
    for (double e : blocks400_) if (e > kAbsGate && e > rel) { sum2 += e; ++cnt2; }
    return cnt2 ? energyToLufs(sum2 / cnt2) : MR_DB_NONE;
}

float Loudness::range() {
    double sum = 0;
    size_t cnt = 0;
    for (double e : blocks3s_) if (e > kAbsGate) { sum += e; ++cnt; }
    if (cnt < 2) return 0.0f;
    const double rel = (sum / cnt) * 0.01;   // -20 LU
    std::vector<float> v;
    v.reserve(cnt);
    for (double e : blocks3s_) if (e > kAbsGate && e > rel) v.push_back(energyToLufs(e));
    if (v.size() < 2) return 0.0f;
    std::sort(v.begin(), v.end());
    auto pct = [&](double p) { return v[static_cast<size_t>(std::lround(p * (v.size() - 1)))]; };
    return pct(0.95) - pct(0.10);
}

// =================================================================== True peak
void TruePeak::prepare(double /*sampleRate*/) {
    // 96-tap windowed-sinc prototype, 4 phases, cutoff 0.9 x the input Nyquist.
    const int N = kPhases * kTaps;
    const double centre = (N - 1) / 2.0, fc = 0.9, beta = 7.0;
    auto i0 = [](double x) {  // modified Bessel I0
        double s = 1, t = 1;
        for (int k = 1; k < 30; ++k) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
        return s;
    };
    std::vector<double> proto(N);
    for (int n = 0; n < N; ++n) {
        const double t = (n - centre) / kPhases;
        const double x = kPi * fc * t;
        const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(x) / x;
        const double r = (n - centre) / centre;
        const double win = i0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0(beta);
        proto[n] = sinc * win;
    }
    for (int p = 0; p < kPhases; ++p) {
        double s = 0;
        for (int k = 0; k < kTaps; ++k) s += proto[p + kPhases * k];
        for (int k = 0; k < kTaps; ++k) h_[p][k] = static_cast<float>(proto[p + kPhases * k] / s);
    }
    reset();
}

void TruePeak::reset() {
    hist_.fill(0);
    pos_ = 0;
}

float TruePeak::process(const float* x, int n) {
    float mx = 0;
    for (int i = 0; i < n; ++i) {
        hist_[pos_] = x[i];
        for (int p = 0; p < kPhases; ++p) {
            float acc = 0;
            int idx = pos_;
            for (int k = 0; k < kTaps; ++k) {
                acc += h_[p][k] * hist_[idx];
                idx = idx == 0 ? kTaps - 1 : idx - 1;
            }
            mx = std::max(mx, std::abs(acc));
        }
        pos_ = (pos_ + 1) % kTaps;
    }
    return mx;
}

// =================================================================== RTA
void Rta::prepare(double sampleRate) {
    fs_ = sampleRate;
    ring_.assign(kN, 0.0f);
    window_.resize(kN);
    buf_.resize(kN);
    windowPower_ = 0;
    for (int i = 0; i < kN; ++i) {
        window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(2 * kPi * i / (kN - 1)));
        windowPower_ += static_cast<double>(window_[i]) * window_[i];
    }
    pos_ = sinceLast_ = 0;
    bands_.fill(MR_DB_NONE);
    fresh_ = false;
}

void Rta::push(float x) {
    ring_[pos_] = x;
    pos_ = (pos_ + 1) % kN;
    if (++sinceLast_ >= kHop) {
        sinceLast_ = 0;
        analyse();
    }
}

bool Rta::take(float out[MR_RTA_BANDS]) {
    if (!fresh_) return false;
    std::copy(bands_.begin(), bands_.end(), out);
    fresh_ = false;
    return true;
}

void Rta::fft(std::vector<std::complex<float>>& a) {
    const int n = static_cast<int>(a.size());
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = -2 * kPi / len;
        const std::complex<float> wl(static_cast<float>(std::cos(ang)), static_cast<float>(std::sin(ang)));
        for (int i = 0; i < n; i += len) {
            std::complex<float> w(1, 0);
            for (int k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

void Rta::analyse() {
    for (int i = 0; i < kN; ++i) buf_[i] = {ring_[(pos_ + i) % kN] * window_[i], 0.0f};
    fft(buf_);
    const double df = fs_ / kN;
    const double norm = 2.0 / (static_cast<double>(kN) * windowPower_);
    for (int b = 0; b < MR_RTA_BANDS; ++b) {
        const double fc = mr_rta_centres[b];
        const double lo = fc / std::pow(2.0, 1.0 / 6.0) / df, hi = fc * std::pow(2.0, 1.0 / 6.0) / df;
        double p = 0;
        const int k0 = std::max(1, static_cast<int>(std::floor(lo)));
        const int k1 = std::min(kN / 2 - 1, static_cast<int>(std::ceil(hi)));
        for (int k = k0; k <= k1; ++k) {
            const double overlap = std::min(hi, k + 0.5) - std::max(lo, k - 0.5);
            if (overlap > 0) p += std::norm(buf_[k]) * std::min(1.0, overlap);
        }
        const double ms = p * norm;                      // mean square in the band
        bands_[b] = ms > 0 ? static_cast<float>(10.0 * std::log10(2.0 * ms)) : MR_DB_NONE;   // 0 dB = full-scale sine
        if (bands_[b] < -120.0f) bands_[b] = -120.0f;
    }
    fresh_ = true;
}

// =================================================================== Tuner
void Tuner::prepare(double sampleRate) {
    fs_ = sampleRate;
    decim_ = std::max(1, static_cast<int>(std::lround(fs_ / 12000.0)));
    fsd_ = fs_ / decim_;
    // 4th-order Butterworth low-pass at 0.3 x the new rate: what would fold back lands 30 dB down
    const double w = std::tan(M_PI * 0.3 * fsd_ / fs_);
    const double qs[2] = {0.5411961, 1.3065630};
    for (int k = 0; k < 2; ++k) {
        const double n = 1.0 / (1.0 + w / qs[k] + w * w);
        aa_[k].b0 = w * w * n; aa_[k].b1 = 2 * aa_[k].b0; aa_[k].b2 = aa_[k].b0;
        aa_[k].a1 = 2 * (w * w - 1) * n; aa_[k].a2 = (1 - w / qs[k] + w * w) * n;
    }
    reset();
}

void Tuner::reset() {
    for (auto& b : aa_) b.reset();
    ring_.fill(0);
    pos_ = sinceDetect_ = filled_ = skip_ = 0;
    acc_ = 0;
    state_ = 0; midi_ = -1; quiet_ = 0;
    on_.fill(false);
}

void Tuner::retune(int midi, float refHz) {
    midi_ = midi;
    ref_ = refHz;
    note_ = static_cast<float>(refHz * std::pow(2.0, (midi - 69) / 12.0));
    // the low-pass keeps the beat and drops the neighbouring harmonics (note_ apart): 4 poles at note / 8
    const double fc = std::clamp(note_ / 8.0, 2.0, 30.0);
    lpA_ = 1.0 - std::exp(-2.0 * M_PI * fc / fsd_);
    for (int b = 0; b < kHarm; ++b) {
        const double fn = (b + 1) * static_cast<double>(note_);
        on_[b] = fn < 0.3 * fsd_;
        rot_[b] = std::polar(1.0, -2.0 * M_PI * fn / fsd_);
        osc_[b] = 1.0;
        lp_[b].fill(0.0);
        phiPrev_[b] = phiAcc_[b] = 0;
    }
    histN_ = histPos_ = 0;
    settle_ = -1;   // worked out on the next frame, when dt is known
    expl_ = 1;
}

void Tuner::push(float x, float refHz) {
    acc_ = aa_[1].process(aa_[0].process(x));
    if (++skip_ < decim_) return;
    skip_ = 0;
    const float s = static_cast<float>(acc_);
    pow_ += static_cast<double>(s) * s;
    ++powN_;
    ring_[pos_] = s;
    pos_ = (pos_ + 1) % kRing;
    if (filled_ < kRing) ++filled_;
    if (midi_ >= 0) {
        for (int b = 0; b < kHarm; ++b) {
            if (!on_[b]) continue;
            osc_[b] *= rot_[b];
            std::complex<double> y = static_cast<double>(s) * osc_[b];
            for (auto& z : lp_[b]) { z += lpA_ * (y - z); y = z; }
        }
        if (++renorm_ >= 4096) {   // keep the reference turning at exactly 1.0 long
            renorm_ = 0;
            for (auto& o : osc_) o /= std::abs(o);
        }
    }
    if (++sinceDetect_ >= static_cast<int>(fsd_ / 10.0)) {
        sinceDetect_ = 0;
        detect(refHz);
    }
}

// YIN (de Cheveigne & Kawahara 2002) over the newest kWin samples
void Tuner::detect(float refHz) {
    const int tauMax = std::min(static_cast<int>(fsd_ / 30.0), kRing / 4);   // down to 30 Hz (low B is 31)
    const int tauMin = std::max(2, static_cast<int>(fsd_ / 1400.0));
    const int len = kWin + tauMax;
    if (filled_ < len) return;
    double e = 0;
    for (int j = 0; j < len; ++j) {
        lin_[j] = ring_[(pos_ - len + j + kRing) % kRing];
        if (j < kWin) e += static_cast<double>(lin_[j]) * lin_[j];
    }
    const double rms = std::sqrt(e / kWin);
    if (rms < 0.0018) {   // -55 dBFS: nothing to tune (held a moment, so a note's tail doesn't flicker)
        if (++quiet_ >= 2) { state_ = 0; midi_ = -1; }
        return;
    }
    quiet_ = 0;
    double run = 0;
    d_[0] = 1;
    for (int t = 1; t <= tauMax; ++t) {
        double s = 0;
        for (int j = 0; j < kWin; ++j) { const double q = lin_[j] - lin_[j + t]; s += q * q; }
        run += s;
        d_[t] = static_cast<float>(run > 0 ? s * t / run : 1);   // cumulative mean normalised difference
    }
    int tau = -1;
    for (int t = tauMin; t < tauMax; ++t)
        if (d_[t] < 0.15f) {
            while (t + 1 < tauMax && d_[t + 1] < d_[t]) ++t;
            tau = t;
            break;
        }
    if (tau < 0) {
        tau = tauMin;
        for (int t = tauMin; t < tauMax; ++t) if (d_[t] < d_[tau]) tau = t;
    }
    const double aper = d_[tau];
    if (aper > 0.3) { state_ = 2; return; }   // no clear single period: chords, a mix
    double sh = 0;   // parabola through the dip, for a fraction of a sample
    if (tau > 1 && tau < tauMax) {
        const double a = d_[tau - 1], b = d_[tau], c = d_[tau + 1], den = a - 2 * b + c;
        if (den > 0) sh = 0.5 * (a - c) / den;
    }
    const double f0 = fsd_ / (tau + sh);
    const double semis = 12.0 * std::log2(f0 / refHz) + 69.0;
    // stay on the note until clearly past the half-way point (70 cents), so a flat string doesn't flip
    if (midi_ < 0 || refHz != ref_ || std::abs(semis - midi_) > 0.7) {
        const int m = static_cast<int>(std::lround(semis));
        if (m != midi_ || refHz != ref_) retune(m, refHz);
    }
    state_ = 1;
}

void Tuner::fill(mr_frame_t& f, double dt) {
    const double meanSq = powN_ ? pow_ / powN_ : 0;
    pow_ = 0;
    powN_ = 0;
    f.tune_state = static_cast<uint8_t>(midi_ >= 0 || state_ == 2 ? state_ : 0);
    if (f.tune_state != 1) return;
    if (settle_ < 0) settle_ = static_cast<int>(std::ceil(12.0 / (2.0 * M_PI * std::clamp(note_ / 8.0, 2.0, 30.0)) / dt));
    if (settle_ > 0) {   // the low-passes are still filling: nothing to read yet, the strobe stands still
        --settle_;
        for (int b = 0; b < kHarm; ++b) phiPrev_[b] = std::arg(lp_[b][3]);
        f.tune_state = 0;
        return;
    }
    // each band's phase, unwrapped and kept for 1/4 s: the beat is the turn over that time
    double lvl[kHarm] = {}, beat[kHarm] = {}, top = 0;
    const int prev = (histPos_ - std::min(histN_, kHist - 1) + kHist) % kHist;
    for (int b = 0; b < kHarm; ++b) {
        if (!on_[b]) continue;
        const std::complex<double> z = lp_[b][3];
        lvl[b] = std::abs(z);
        top = std::max(top, lvl[b]);
        double dp = std::arg(z) - phiPrev_[b];
        phiPrev_[b] = std::arg(z);
        dp -= 2 * M_PI * std::floor((dp + M_PI) / (2 * M_PI));
        phiAcc_[b] += dp;
        if (histN_ > 0) {
            const int k = std::min(histN_, kHist - 1);
            beat[b] = (phiAcc_[b] - hist_[b][prev]) / (2 * M_PI * k * dt);
        }
        hist_[b][histPos_] = phiAcc_[b];
    }
    histPos_ = (histPos_ + 1) % kHist;
    if (histN_ < kHist) ++histN_;
    // a single note is almost all harmonics 1..8 of itself; a chord or a mix is not, whatever YIN made of it
    // (a band holding a sine of amplitude A reads A / 2, so its power A^2 / 2 is 2 |z|^2)
    double ex = 0;
    for (int b = 0; b < kHarm; ++b) ex += 2 * lvl[b] * lvl[b];
    if (meanSq > 0) expl_ += 0.25 * (std::min(1.0, ex / meanSq) - expl_);
    if (expl_ < 0.5) { f.tune_state = 2; return; }
    // the reading is the fundamental, as on any tuner. Higher harmonics run sharp on real strings, so they
    // move the strobe but not the number; only a fundamental too weak to trust (some basses) hands over to 2.
    const int rb = lvl[0] >= 0.1 * top || !on_[1] ? 0 : 1;
    const double cents = 1200.0 * std::log2(1.0 + beat[rb] / ((rb + 1) * static_cast<double>(note_)));
    f.tune_midi = static_cast<uint8_t>(midi_);
    f.tune_cents = static_cast<float>(cents);
    f.tune_hz = static_cast<float>(note_ * std::pow(2.0, cents / 1200.0));
    for (int k = 0; k < MR_TUNE_BANDS; ++k) {   // the strobe: the octaves, harmonics 1, 2, 4, 8
        const int b = (1 << k) - 1;
        f.tune_beat[k] = static_cast<float>(beat[b]);
        f.tune_lvl[k] = static_cast<uint8_t>(top > 0 ? std::lround(255.0 * lvl[b] / top) : 0);
    }
}

// =================================================================== Meter
void Meter::prepare(double sampleRate, int maxChannels) {
    fs_ = sampleRate;
    publishEvery_ = std::max(1, static_cast<int>(std::lround(fs_ / 60.0)));
    sincePublish_ = 0;
    loud_.prepare(fs_, std::clamp(maxChannels, 1, 2));
    for (auto& t : tp_) t.prepare(fs_);
    rta_.prepare(fs_);
    pk_[0] = pk_[1] = tpk_[0] = tpk_[1] = 0;
    tpMax_ = 0;
    rmsMs_[0] = rmsMs_[1] = 0;
    rmsCoef_ = std::exp(-1.0 / (fs_ * 0.3));
    vuY_[0] = vuY_[1] = vuV_[0] = vuV_[1] = 0;
    vuW_ = 14.0;   // rad/s with zeta 0.81: about 300 ms to 99 %, 1.3 % overshoot
    ppm_[0] = ppm_[1] = 0;
    ppmAtt_ = 1.0 - std::exp(-1.0 / (fs_ * 0.0017));
    ppmRel_ = std::pow(10.0, -20.0 / (20.0 * 1.7 * fs_));   // 20 dB in 1.7 s
    cLR_ = cLL_ = cRR_ = 0;
    corrCoef_ = std::exp(-1.0 / (fs_ * 0.3));
    for (auto& g : gonio_) g = {0, 0};
    gonioPos_ = 0;
    gonioDecim_ = std::max(1, static_cast<int>(std::ceil(fs_ / 60.0 / MR_GONIO_POINTS)));
    gonioSkip_ = 0;
    scope_.fill(0.0f);
    scopePos_ = scopeSkip_ = scopeShift_ = scopeCalm_ = 0;
    scopeAcc_ = 0;
    scopeDecim_ = std::max(1, static_cast<int>(std::lround(fs_ / 24000.0)));
    for (auto& s : wave_) s[0][0] = s[0][1] = s[1][0] = s[1][1] = 0;
    rtaBands_.fill(MR_DB_NONE);
    tuner_.prepare(fs_);
    tuning_ = false;
}

void Meter::process(const float* const* ch, int numCh, int n) {
    if (numCh <= 0 || n <= 0) return;
    if (resetRequested_.exchange(false)) {
        loud_.resetIntegrated();
        tpMax_ = 0;
        tpk_[0] = tpk_[1] = 0;   // the frame in progress must not carry the old peak over
        for (auto& t : tp_) t.reset();   // nor the oversampler's 24-sample memory
        slowCount_ = 12;         // refresh integrated / LRA on the next frame
    }
    const float* L = ch[0];
    const float* R = numCh > 1 ? ch[1] : ch[0];
    const float* lr[2] = {L, R};
    const bool tune = tuneOn_.load(std::memory_order_relaxed);
    const float tuneRef = tuneRef_.load(std::memory_order_relaxed);
    if (tune && !tuning_) tuner_.reset();   // fresh start each time TUNE comes on screen
    tuning_ = tune;

    int done = 0;
    while (done < n) {
        const int chunk = std::min(n - done, publishEvery_ - sincePublish_);
        const float* part[2] = {L + done, R + done};
        loud_.process(part, numCh > 1 ? 2 : 1, chunk);
        for (int c = 0; c < 2; ++c) tpk_[c] = std::max(tpk_[c], tp_[c].process(lr[c] + done, chunk));

        const double dt = 1.0 / fs_;
        for (int i = done; i < done + chunk; ++i) {
            const double x[2] = {L[i], R[i]};
            for (int c = 0; c < 2; ++c) {
                const double a = std::abs(x[c]);
                pk_[c] = std::max(pk_[c], static_cast<float>(a));
                rmsMs_[c] = rmsCoef_ * rmsMs_[c] + (1.0 - rmsCoef_) * x[c] * x[c];
                const double in = a * 1.1107207345;   // average-responding, reads RMS for a sine
                vuV_[c] += (vuW_ * vuW_ * (in - vuY_[c]) - 2.0 * vuZeta_ * vuW_ * vuV_[c]) * dt;
                vuY_[c] += vuV_[c] * dt;
                if (a > ppm_[c]) ppm_[c] += (a - ppm_[c]) * ppmAtt_;
                else ppm_[c] *= ppmRel_;
            }
            cLR_ = corrCoef_ * cLR_ + (1 - corrCoef_) * x[0] * x[1];
            cLL_ = corrCoef_ * cLL_ + (1 - corrCoef_) * x[0] * x[0];
            cRR_ = corrCoef_ * cRR_ + (1 - corrCoef_) * x[1] * x[1];
            const float mono = static_cast<float>(0.5 * (x[0] + x[1]));
            rta_.push(mono);
            if (tune) tuner_.push(mono, tuneRef);
            if (++gonioSkip_ >= gonioDecim_) {
                gonioSkip_ = 0;
                auto q = [](double v) { return static_cast<int8_t>(std::clamp(std::lround(v * 127.0), -127L, 127L)); };
                gonio_[gonioPos_] = {q(0.5 * (x[0] - x[1])), q(0.5 * (x[0] + x[1]))};
                gonioPos_ = (gonioPos_ + 1) % MR_GONIO_POINTS;
            }
            scopeAcc_ += mono;
            if (++scopeSkip_ >= scopeDecim_) {
                scope_[scopePos_] = scopeAcc_ / static_cast<float>(scopeDecim_);
                scopePos_ = (scopePos_ + 1) % MR_SCOPE_POINTS;
                scopeSkip_ = 0;
                scopeAcc_ = 0;
            }
            auto& w = wave_[std::min(MR_WAVE_SLICES - 1, (sincePublish_ + i - done) * MR_WAVE_SLICES / publishEvery_)];
            for (int c = 0; c < 2; ++c) {
                const float v = static_cast<float>(x[c]);
                if (v < w[c][0]) w[c][0] = v;
                if (v > w[c][1]) w[c][1] = v;
            }
        }
        done += chunk;
        sincePublish_ += chunk;
        if (sincePublish_ >= publishEvery_) {
            sincePublish_ = 0;
            publish();
        }
    }
}

void Meter::publish() {
    mr_frame_t f{};
    f.version = MR_FRAME_VERSION;
    f.seq = ++frameSeq_;
    f.sample_rate = static_cast<float>(fs_);
    f.lufs_m = loud_.momentary();
    f.lufs_s = loud_.shortTerm();
    // integrated and LRA are O(n); refresh them 5 times a second
    if (++slowCount_ >= 12 || f.seq < 3) {
        slowCount_ = 0;
        lastI_ = loud_.integrated();
        lastLra_ = loud_.range();
    }
    f.lufs_i = lastI_;
    f.lra = lastLra_;
    tpMax_ = std::max({tpMax_, tpk_[0], tpk_[1]});
    f.tp_l = toDb(tpk_[0]);
    f.tp_r = toDb(tpk_[1]);
    f.tp_max = toDb(tpMax_);
    f.peak_l = toDb(pk_[0]);
    f.peak_r = toDb(pk_[1]);
    f.rms_l = toDb(std::sqrt(rmsMs_[0]));
    f.rms_r = toDb(std::sqrt(rmsMs_[1]));
    f.vu_l = toDb(std::max(0.0, vuY_[0]));
    f.vu_r = toDb(std::max(0.0, vuY_[1]));
    f.ppm_l = toDb(ppm_[0]);
    f.ppm_r = toDb(ppm_[1]);
    const double den = std::sqrt(cLL_ * cRR_);
    f.corr = den > 1e-9 ? static_cast<float>(std::clamp(cLR_ / den, -1.0, 1.0)) : 0.0f;
    float bands[MR_RTA_BANDS];
    if (rta_.take(bands)) std::copy(bands, bands + MR_RTA_BANDS, rtaBands_.begin());
    std::copy(rtaBands_.begin(), rtaBands_.end(), f.rta);
    f.gonio_count = MR_GONIO_POINTS;
    for (int i = 0; i < MR_GONIO_POINTS; ++i) {
        const auto& g = gonio_[(gonioPos_ + i) % MR_GONIO_POINTS];
        f.gonio[i][0] = g[0];
        f.gonio[i][1] = g[1];
    }
    // scope: shift up as far as the loudest point allows; down at once, up again only after half a second
    float peak = 0;
    for (float v : scope_) peak = std::max(peak, std::abs(v));
    int need = 0;
    while (need < 4 && peak * static_cast<float>(2 << need) <= 1.0f) ++need;
    if (need < scopeShift_) { scopeShift_ = need; scopeCalm_ = 0; }
    else if (need > scopeShift_ && ++scopeCalm_ >= 30) { ++scopeShift_; scopeCalm_ = 0; }
    f.scope_hz = static_cast<float>(fs_ / scopeDecim_);
    f.scope_shift = static_cast<uint8_t>(scopeShift_);
    const float sg = 127.0f * static_cast<float>(1 << scopeShift_);
    for (int i = 0; i < MR_SCOPE_POINTS; ++i)
        f.scope[i] = static_cast<int8_t>(std::clamp(std::lround(scope_[(scopePos_ + i) % MR_SCOPE_POINTS] * sg), -127L, 127L));
    for (int s = 0; s < MR_WAVE_SLICES; ++s)
        for (int c = 0; c < 2; ++c)
            for (int m = 0; m < 2; ++m) {
                f.wave[s][c][m] = static_cast<int16_t>(std::clamp(std::lround(wave_[s][c][m] * 32767.0f), -32767L, 32767L));
                wave_[s][c][m] = 0;
            }
    if (tuning_) tuner_.fill(f, publishEvery_ / fs_);
    f.node_count = 0;
    pk_[0] = pk_[1] = tpk_[0] = tpk_[1] = 0;

    // seqlock write
    const uint32_t s = seq_.load(std::memory_order_relaxed);
    seq_.store(s + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    std::memcpy(&shared_, &f, sizeof f);
    std::atomic_thread_fence(std::memory_order_release);
    seq_.store(s + 2, std::memory_order_release);
}

bool Meter::latest(mr_frame_t& out) const {
    for (int tries = 0; tries < 100; ++tries) {
        const uint32_t s1 = seq_.load(std::memory_order_acquire);
        if (s1 == 0) return false;
        if (s1 & 1u) continue;
        std::memcpy(&out, &shared_, sizeof out);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (seq_.load(std::memory_order_relaxed) == s1) return true;
    }
    return false;
}

}  // namespace mr
