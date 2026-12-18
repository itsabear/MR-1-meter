// MR-1 measuring core. No framework, no allocation on the audio thread after prepare().
#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

#include "mr/frame.h"

namespace mr {

// ------------------------------------------------------------------ helpers
inline float toDb(double linear, float floorDb = MR_DB_NONE) {
    if (linear <= 0.0) return floorDb;
    double db = 20.0 * std::log10(linear);
    return db < floorDb ? floorDb : static_cast<float>(db);
}

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;
    inline double process(double x) {  // transposed direct form II
        double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0; }
};

// ------------------------------------------------------------------ loudness (BS.1770-5, R128, Tech 3342)
class Loudness {
public:
    void prepare(double sampleRate, int channels);
    void process(const float* const* ch, int numCh, int n);
    void resetIntegrated();

    float momentary() const { return momentary_; }
    float shortTerm() const { return shortTerm_; }
    float integrated();          // computed on demand from the gating blocks
    float range();               // LRA, computed on demand

    static void kWeighting(double fs, Biquad& shelf, Biquad& highpass);

private:
    void closeSubBlock();
    static float energyToLufs(double e) { return e <= 0 ? MR_DB_NONE : static_cast<float>(-0.691 + 10.0 * std::log10(e)); }

    double fs_ = 48000;
    int channels_ = 2;
    std::array<Biquad, 8> shelf_{}, hp_{};
    int subLen_ = 4800;          // 100 ms
    int subPos_ = 0;
    std::array<double, 8> subSum_{};
    std::vector<double> ring_;   // per 100 ms sub-block: channel-summed mean square
    int ringPos_ = 0, ringFill_ = 0;
    std::vector<double> blocks400_;   // gating blocks for integrated (energy)
    std::vector<double> blocks3s_;    // short-term energies for LRA
    float momentary_ = MR_DB_NONE, shortTerm_ = MR_DB_NONE;
};

// ------------------------------------------------------------------ true peak (4x polyphase FIR)
class TruePeak {
public:
    void prepare(double sampleRate);
    // returns max |x| of the oversampled signal for this block
    float process(const float* x, int n);
    void reset();

private:
    static constexpr int kPhases = 4;
    static constexpr int kTaps = 24;   // per phase -> 96-tap prototype
    std::array<std::array<float, kTaps>, kPhases> h_{};
    std::array<float, kTaps> hist_{};
    int pos_ = 0;
};

// ------------------------------------------------------------------ 1/3-octave RTA
class Rta {
public:
    void prepare(double sampleRate);
    void push(float monoSample);
    // true if new band levels were computed since the last call
    bool take(float out[MR_RTA_BANDS]);

private:
    void analyse();
    static void fft(std::vector<std::complex<float>>& a);

    static constexpr int kN = 8192;
    static constexpr int kHop = 2048;
    double fs_ = 48000;
    std::vector<float> ring_, window_;
    std::vector<std::complex<float>> buf_;
    int pos_ = 0, sinceLast_ = 0;
    double windowPower_ = 1;
    std::array<float, MR_RTA_BANDS> bands_{};
    bool fresh_ = false;
};

// ------------------------------------------------------------------ tuner (strobe)
// Which note: YIN on the sound brought down to about 12 kHz, 10 times a second.
// How far off: each harmonic n (1 .. 8) is mixed down against n x the note's exact pitch and low-passed, so
// what is left turns at the difference (the strobe's beat); its phase over 1/4 s gives the beat to a
// few thousandths of a hertz, about 0.1 cent. Costs nothing while off.
class Tuner {
public:
    static constexpr int kHarm = 8;        // harmonics 1 .. 8 are followed; the strobe shows 1, 2, 4, 8
    void prepare(double sampleRate);
    void reset();
    void push(float x, float refHz);       // per input sample, (L + R) / 2
    void fill(mr_frame_t& f, double dt);   // once per frame, dt = seconds since the last

private:
    void detect(float refHz);
    void retune(int midi, float refHz);

    static constexpr int kRing = 2048, kWin = 1024, kHist = 16;
    double fs_ = 48000, fsd_ = 12000;
    int decim_ = 4, skip_ = 0;
    double acc_ = 0;
    Biquad aa_[2];                         // anti-alias before taking every decim_-th sample
    std::array<float, kRing> ring_{};
    int pos_ = 0, sinceDetect_ = 0, filled_ = 0;
    std::array<float, kWin + kRing / 4> lin_{};
    std::array<float, kRing / 4 + 1> d_{};
    int state_ = 0, midi_ = -1, quiet_ = 0;
    float ref_ = 440, note_ = 0;           // the note's exact pitch, Hz
    std::array<std::complex<double>, kHarm> osc_{}, rot_{};
    std::array<std::array<std::complex<double>, 4>, kHarm> lp_{};
    std::array<bool, kHarm> on_{};
    double lpA_ = 0;
    int renorm_ = 0, histN_ = 0, histPos_ = 0;
    std::array<double, kHarm> phiPrev_{}, phiAcc_{};
    std::array<std::array<double, kHist>, kHarm> hist_{};
    int settle_ = 0;                       // frames to wait after a new note while the low-passes fill
    double pow_ = 0, expl_ = 1;            // the sound's power this frame; the share harmonics 1..5 explain
    int powN_ = 0;
};

// ------------------------------------------------------------------ the whole meter
class Meter {
public:
    void prepare(double sampleRate, int maxChannels);
    void process(const float* const* ch, int numCh, int n);   // audio thread

    void requestReset() { resetRequested_.store(true); }        // any thread
    // any thread: measure pitch (only while a window shows TUNE), against A = refHz
    void setTuner(bool on, float refHz) { tuneRef_.store(refHz); tuneOn_.store(on); }

    // any thread: copy the latest frame. Returns false if nothing was published yet.
    bool latest(mr_frame_t& out) const;

    // direct access for tests (audio thread only)
    Loudness& loudness() { return loud_; }

private:
    void publish();

    double fs_ = 48000;
    int publishEvery_ = 800, sincePublish_ = 0;
    Loudness loud_;
    std::array<TruePeak, 2> tp_{};
    Rta rta_;

    // per-frame accumulators
    float pk_[2]{}, tpk_[2]{};
    float tpMax_ = 0;
    // ballistics state
    double rmsMs_[2]{}, rmsCoef_ = 0;
    double vuY_[2]{}, vuV_[2]{}, vuW_ = 0, vuZeta_ = 0.81;
    double ppm_[2]{}, ppmAtt_ = 0, ppmRel_ = 0;
    double cLR_ = 0, cLL_ = 0, cRR_ = 0, corrCoef_ = 0;
    std::array<std::array<int8_t, 2>, MR_GONIO_POINTS> gonio_{};
    int gonioPos_ = 0, gonioDecim_ = 2, gonioSkip_ = 0;
    std::array<float, MR_SCOPE_POINTS> scope_{};   // (L + R) / 2, averaged over scopeDecim_ samples
    int scopePos_ = 0, scopeDecim_ = 2, scopeSkip_ = 0, scopeShift_ = 0, scopeCalm_ = 0;
    float scopeAcc_ = 0;
    float wave_[MR_WAVE_SLICES][2][2]{};   // this frame's slices: [L, R][min, max]
    std::array<float, MR_RTA_BANDS> rtaBands_{};
    int slowCount_ = 0;
    float lastI_ = MR_DB_NONE, lastLra_ = 0;

    std::atomic<bool> resetRequested_{false};
    std::atomic<bool> tuneOn_{false};
    std::atomic<float> tuneRef_{440.0f};
    Tuner tuner_;
    bool tuning_ = false;

    // seqlock-protected frame for the reader side
    mutable std::atomic<uint32_t> seq_{0};
    mr_frame_t shared_{};
    uint32_t frameSeq_ = 0;
};

}  // namespace mr
