// Renders the MR-1 screens from a generated test mix through the real meter and renderer.
//   mr_render_demo <out_dir>    -> writes <out_dir>/<name>.ppm for each screen layout
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "mr/demo_mix.hpp"
#include "mr/dsp.hpp"
#include "mr/render.h"

static bool writePpm(const std::string& path, const std::vector<uint8_t>& rgb) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", MR_W, MR_H);
    std::fwrite(rgb.data(), 1, rgb.size(), f);
    std::fclose(f);
    return true;
}

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const double fs = 48000;
    mr::Meter meter;
    meter.prepare(fs, 2);
    mr::DemoMix mix(fs);
    mr_ui_t ui;
    mr_ui_init(&ui);
    std::vector<uint8_t> rgb(MR_W * MR_H * 3);

    const int perFrame = 800;   // 1/60 s
    double toneHz = 0, toneT = 0;   // TUNE shots: a note instead of the mix
    bool chord = false;
    std::vector<float> l(perFrame), r(perFrame);
    auto run = [&](double seconds) {
        const int frames = static_cast<int>(seconds * 60);
        for (int k = 0; k < frames; ++k) {
            for (int i = 0; i < perFrame; ++i) {
                if (toneHz > 0) {   // a plucked-string-like note for TUNE: 8 harmonics, slightly stretched
                    double v = 0;
                    for (int h = 1; h <= 8; ++h) v += std::sin(2 * M_PI * h * toneHz * std::sqrt(1 + 0.00008 * h * h) * toneT) / (h * 1.3);
                    if (chord) v += std::sin(2 * M_PI * toneHz * 1.26 * toneT) + std::sin(2 * M_PI * toneHz * 1.4983 * toneT);
                    l[i] = r[i] = static_cast<float>(0.2 * v);
                    toneT += 1.0 / fs;
                } else mix.next(l[i], r[i]);
            }
            const float* ch[2] = {l.data(), r.data()};
            meter.process(ch, 2, perFrame);
            mr_frame_t f;
            const bool have = meter.latest(f);
            if (mr_ui_tick(&ui, have ? &f : nullptr, 1.0f / 60.0f) == MR_ACT_RESET_INTEGRATED) meter.requestReset();
        }
    };
    auto shot = [&](const char* name) {
        mr_render(&ui, rgb.data());
        const std::string p = out + "/" + name + ".ppm";
        std::printf("%s %s\n", writePpm(p, rgb) ? "wrote" : "FAILED", p.c_str());
    };

    shot("00_no_signal");
    run(30);
    ui.mode[0] = MR_MODE_LOUD;  ui.mode[1] = MR_MODE_RTA;   shot("01_loud_rta");
    ui.mode[0] = MR_MODE_PHASE; ui.mode[1] = MR_MODE_PPM;   run(0.5); shot("02_phase_peak");
    ui.mode[0] = MR_MODE_VU;    ui.mode[1] = MR_MODE_NODES; run(0.5); shot("03_vu_nodes");
    ui.wide = 1; ui.sel = 0; ui.mode[0] = MR_MODE_LOUD;     run(0.5); shot("04_wide_loud");
    ui.mode[0] = MR_MODE_PHASE;                             run(0.5); shot("05_wide_phase");
    ui.mode[0] = MR_MODE_RTA;                               run(0.5); shot("06_wide_rta");
    ui.wide = 0; ui.mode[0] = MR_MODE_LOUD; ui.mode[1] = MR_MODE_RTA;
    mr_ui_event(&ui, MR_EV_KEY_DOWN, MR_KEY_HOLD);          run(0.5); shot("07_hold");
    mr_ui_event(&ui, MR_EV_KEY_DOWN, MR_KEY_HOLD);   // HOLD off again
    ui.mode[0] = MR_MODE_SCOPE; ui.mode[1] = MR_MODE_SCOPE; ui.scope_span = 2;   // A WAVE 10 ms; B the same settings
    run(0.5); shot("08_scope_wave_half");
    ui.scope_span = 7; run(0.5); shot("09_scope_stream_half");
    ui.wide = 1; ui.scope_span = 3; run(0.5); shot("10_scope_wave_wide");
    ui.scope_span = 7; run(0.5); shot("11_scope_stream_wide");
    ui.scope_span = 1; ui.scope_zoom = 5; run(0.5); shot("12_scope_wave_x16");

    // TUNE: the tuner measures the note; the plugin switches it on while a window shows TUNE
    auto pitch = [](int midi, double cents) { return 440.0 * std::pow(2.0, (midi - 69 + cents / 100.0) / 12.0); };
    ui.mode[0] = MR_MODE_TUNE; ui.mode[1] = MR_MODE_LOUD; ui.sel = 0; ui.wide = 1;
    meter.setTuner(true, 440);
    toneHz = pitch(64, 6); run(1.5); shot("13_tune_wide_sharp");
    toneHz = pitch(40, 0.3); run(1.5); shot("14_tune_wide_in_tune");
    toneHz = pitch(45, -12); run(1.5); shot("15_tune_wide_flat");
    ui.wide = 0; toneHz = pitch(28, 3); run(2.0); shot("16_tune_half");
    ui.wide = 1; chord = true; toneHz = pitch(60, 0); run(1.0); shot("17_tune_chord");
    chord = false; toneHz = 0; meter.setTuner(false, 440);

    // the box when quiet: the same screen, a quarter as bright
    ui.dim_on = 1;
    ui.quiet_s = MR_DIM_S + 1.0f;
    shot("18_dim");
    ui.dim_on = 0; ui.quiet_s = 0;

    // Pip: hidden until three fingers; waits for the plugin's time, then an egg that hatches
    mr_pet_t& pip = ui.pet;
    ui.wide = 0; ui.sel = 1; ui.mode[1] = MR_MODE_LOUD;
    mr_pet_toggle(&pip);                        run(0.5); shot("19_pip_waking");
    mr_pet_clock(&pip, 1800000000u);            run(0.5); shot("20_pip_egg");
    mr_pet_touch(&pip, MR_PET_TAP, 320, 200);   run(2.0); shot("21_pip_warm");
    run(4.0);                                               shot("22_pip_hatch");
    run(3.0);
    auto key = [&](int k) { int kx, ky; const char* l; mr_pet_key(k, &kx, &ky, &l); mr_pet_touch(&pip, MR_PET_TAP, kx, ky); };
    key(23); key(2); key(10); key(3);   // B E A R
    run(0.5);                                               shot("23_pip_name");
    key(27); run(0.5);                                      shot("23b_pip_hello");
    run(3.0);                                               shot("23c_pip_baby_half");
    {   // petting: a slow stroke to and fro
        float cx, base, pp; mr_pet_where(&pip, &cx, &base, &pp);
        uint32_t ms = 100000; int fx = (int)cx - 40;
        mr_pet_finger(&pip, 1, fx, (int)(base - 8 * pp), 20, ms);
        for (int i = 0; i < 60; ++i) { ms += 20; fx += (i / 15) & 1 ? -3 : 3; mr_pet_finger(&pip, 1, fx, (int)(base - 8 * pp), 20, ms); run(1.0 / 60); }
        shot("23d_pip_purr");
        mr_pet_finger(&pip, 0, fx, 0, 0, ms + 20); run(2.0);
        // a slap
        ms += 500; fx = (int)cx - 80;
        mr_pet_finger(&pip, 1, fx, (int)(base - 8 * pp), 20, ms);
        for (int i = 0; i < 3; ++i) { ms += 20; fx += 60; mr_pet_finger(&pip, 1, fx, (int)(base - 8 * pp), 20, ms); }
        mr_pet_finger(&pip, 0, fx, 0, 0, ms + 20); run(0.3);
        shot("23e_pip_hurt");
        run(3.0); pip.s.bond = -0.6f; run(0.2);             shot("23f_pip_wary");
        pip.s.bond = 0.8f;
    }
    pip.s.stage = MR_PET_ADULT; pip.s.full = 0.7f; pip.s.happy = 0.5f; pip.s.energy = 0.8f; pip.s.clean = 0.3f;
    run(0.5);                                               shot("24_pip_adult_half");
    mr_pet_touch(&pip, MR_PET_DOUBLE, 320, 200); run(0.5);  shot("25_pip_wide");
    mr_pet_touch(&pip, MR_PET_TAP, 1100, 104);   run(0.3);  shot("26_pip_feed_menu");
    mr_pet_touch(&pip, MR_PET_TAP, 1100, 104);   run(0.7);  shot("27_pip_honey");
    run(3.0); mr_pet_touch(&pip, MR_PET_TAP, 1100, 224); run(0.9); shot("28_pip_clean_wave");
    run(3.0); pip.clip_t = pip.t;                           shot("29_pip_clip");
    run(2.0); mr_pet_touch(&pip, MR_PET_TAP, 1100, 164); run(0.3);
    for (int i = 0; i < 3; ++i) { run(0.37); mr_pet_touch(&pip, MR_PET_TAP, 0, 0); }
    run(0.4);                                               shot("30_pip_game");
    pip.game.over = 1; run(1.0); pip.scene = MR_PET_HOME;
    mr_pet_clock(&pip, pip.now_s + 30 * 3600);  run(0.5); shot("31_pip_away");
    mr_pet_touch(&pip, MR_PET_TAP, 600, 200);
    pip.s.full = 0; pip.s.sick = 1; pip.s.sick_h = 95.5f;
    mr_pet_clock(&pip, pip.now_s + 3600);       run(0.5); shot("32_pip_grave");
    return 0;
}
