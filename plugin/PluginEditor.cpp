#include "PluginEditor.h"

namespace {
constexpr int kBar = 44;   // control bar height, px
constexpr int kRow = 34;   // the SCOPE row under it
const juce::Colour cBg(0xff0b0b0b), cBar(0xff161616), cLine(0xff2a2a2a), cText(0xffd8d8d2), cDim(0xff7a7a74),
    cOrange(0xffff4400);
}  // namespace

MR1Editor::Look::Look() {
    setColourScheme({0xff161616, 0xff0b0b0b, 0xff1d1d1d, 0xff3a3a3a, 0xffd8d8d2, 0xff242424, 0xff000000, 0xffff4400,
                     0xffd8d8d2});
    setColour(juce::TextButton::buttonOnColourId, cOrange);
    setColour(juce::TextButton::textColourOnId, juce::Colours::black);
    setColour(juce::ComboBox::outlineColourId, cLine);
}

juce::Font MR1Editor::Look::mono(float h) const {
    return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), juce::jlimit(11.0f, 16.0f, h), juce::Font::plain));
}

MR1Editor::MR1Editor(MR1Processor& p)
    : AudioProcessorEditor(&p), proc(p), rgb(static_cast<size_t>(MR_W * MR_H * 3)),
      screen(juce::Image::ARGB, MR_W, MR_H, true) {
    setLookAndFeel(&look);

    for (int m = 0; m < MR_MODE_COUNT; ++m) {
        modeA.addItem(mr_mode_name(m), m + 1);
        modeB.addItem(mr_mode_name(m), m + 1);
    }
    for (int t = 0; t < MR_TARGET_COUNT; ++t)
        target.addItem(juce::String(mr_target_name(t)) + "  " + juce::String(mr_target_lufs(t), 0) + " LUFS", t + 1);

    selA.onClick = [this] { select(0); };
    selB.onClick = [this] { select(1); };
    modeA.onChange = [this] { proc.ui.mode[0] = static_cast<uint8_t>(modeA.getSelectedId() - 1); handle(MR_ACT_NONE); };
    modeB.onChange = [this] { proc.ui.mode[1] = static_cast<uint8_t>(modeB.getSelectedId() - 1); handle(MR_ACT_NONE); };
    target.onChange = [this] { proc.ui.target = static_cast<uint8_t>(target.getSelectedId() - 1); handle(MR_ACT_NONE); };
    wide.onClick = [this] { handle(mr_ui_event(&proc.ui, MR_EV_KEY_DOWN, MR_KEY_WIDE)); };
    hold.onClick = [this] { handle(mr_ui_event(&proc.ui, MR_EV_KEY_DOWN, MR_KEY_HOLD)); };
    resetBtn.onClick = [this] { reset(); };
    resetBtn.setTooltip("Start integrated loudness, LRA and peak hold over");
    for (int s = 0; s < MR_SCOPE_SPANS; ++s) scopeSpan.addItem(mr_scope_span_name(s), s + 1);
    for (int z = 0; z < MR_SCOPE_ZOOMS; ++z) scopeZoom.addItem(mr_scope_zoom_name(z), z + 1);
    scopeSpan.onChange = [this] { proc.ui.scope_span = static_cast<uint8_t>(scopeSpan.getSelectedId() - 1); handle(MR_ACT_NONE); };
    scopeZoom.onChange = [this] { proc.ui.scope_zoom = static_cast<uint8_t>(scopeZoom.getSelectedId() - 1); handle(MR_ACT_NONE); };
    for (int r = 0; r < MR_TUNE_REFS; ++r) tuneRef.addItem(juce::String(static_cast<int>(mr_tune_ref_hz(r))) + " Hz", r + 1);
    tuneRef.onChange = [this] { proc.ui.tune_ref = static_cast<uint8_t>(tuneRef.getSelectedId() - 1); handle(MR_ACT_NONE); };

    for (juce::Component* c : std::initializer_list<juce::Component*>{&selA, &modeA, &selB, &modeB, &target, &wide, &hold, &resetBtn, &scopeSpan, &scopeZoom, &tuneRef}) {
        c->setWantsKeyboardFocus(false);
        addAndMakeVisible(c);
    }
    syncControls();

    setResizable(true, true);
    setResizeLimits(720, 260, 2560, 1000);
    setSize(1100, kBar + 1 + kRow + 1 + 1100 * MR_H / MR_W);
    setWantsKeyboardFocus(true);
    lastMs = juce::Time::getMillisecondCounterHiRes();
    startTimerHz(60);
}

MR1Editor::~MR1Editor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void MR1Editor::resized() {
    auto r = getLocalBounds().removeFromTop(kBar).reduced(10, 8);
    r.removeFromLeft(118);   // the name
    selA.setBounds(r.removeFromLeft(28));
    r.removeFromLeft(4);
    modeA.setBounds(r.removeFromLeft(96));
    r.removeFromLeft(14);
    selB.setBounds(r.removeFromLeft(28));
    r.removeFromLeft(4);
    modeB.setBounds(r.removeFromLeft(96));

    r.removeFromRight(118);   // box status
    resetBtn.setBounds(r.removeFromRight(64));
    r.removeFromRight(6);
    hold.setBounds(r.removeFromRight(56));
    r.removeFromRight(6);
    wide.setBounds(r.removeFromRight(56));
    r.removeFromRight(14);
    target.setBounds(r.removeFromRight(juce::jmin(200, r.getWidth())));

    auto row = getLocalBounds().withTrimmedTop(kBar + 1).removeFromTop(kRow).reduced(10, 5);
    row.removeFromLeft(118);        // under the name
    if (scopeShown) {
        row.removeFromLeft(70);     // "Duration"
        scopeSpan.setBounds(row.removeFromLeft(150));
        row.removeFromLeft(60);     // "Zoom"
        scopeZoom.setBounds(row.removeFromLeft(80));
        row.removeFromLeft(24);
    }
    row.removeFromLeft(80);         // "Tuner A ="
    tuneRef.setBounds(row.removeFromLeft(90));
    scopeSpan.setVisible(scopeShown);
    scopeZoom.setVisible(scopeShown);
    tuneRef.setVisible(tuneShown);
}

// ------------------------------------------------------------------ state
void MR1Editor::handle(int action) {
    if (action == MR_ACT_RESET_INTEGRATED) {
        proc.meter.requestReset();
        ++proc.resetCount;
    }
    proc.sendUiToBox();
    syncControls();
}

void MR1Editor::reset() {
    proc.uiEvent(MR_EV_KEY_DOWN, MR_KEY_RESET);
    syncControls();
}

void MR1Editor::select(int w) { handle(mr_ui_event(&proc.ui, MR_EV_KEY_DOWN, w == 0 ? MR_KEY_A : MR_KEY_B)); }

void MR1Editor::syncControls() {
    const auto& u = proc.ui;
    modeA.setSelectedId(u.mode[0] + 1, juce::dontSendNotification);
    modeB.setSelectedId(u.mode[1] + 1, juce::dontSendNotification);
    target.setSelectedId(u.target + 1, juce::dontSendNotification);
    selA.setToggleState(u.sel == 0, juce::dontSendNotification);
    selB.setToggleState(u.sel == 1, juce::dontSendNotification);
    wide.setToggleState(u.wide != 0, juce::dontSendNotification);
    hold.setToggleState(u.hold != 0, juce::dontSendNotification);
    // WIDE shows one window: the other one's controls step back
    modeA.setAlpha(u.wide && u.sel != 0 ? 0.4f : 1.0f);
    modeB.setAlpha(u.wide && u.sel != 1 ? 0.4f : 1.0f);
    scopeSpan.setSelectedId(u.scope_span + 1, juce::dontSendNotification);
    scopeZoom.setSelectedId(u.scope_zoom + 1, juce::dontSendNotification);
    tuneRef.setSelectedId(u.tune_ref + 1, juce::dontSendNotification);
    auto shown = [&u](int m) { return u.wide ? u.mode[u.sel] == m : (u.mode[0] == m || u.mode[1] == m); };
    const bool sc = shown(MR_MODE_SCOPE), tu = shown(MR_MODE_TUNE);
    if (sc != scopeShown || tu != tuneShown) {   // the row's controls come and go with the screens; its space stays, so the picture never jumps
        scopeShown = sc;
        tuneShown = tu;
        scopeRow = sc || tu;
        resized();
        repaint();
    }
}

// ------------------------------------------------------------------ frame loop
void MR1Editor::timerCallback() {
    const double now = juce::Time::getMillisecondCounterHiRes();
    const float dt = static_cast<float>(juce::jlimit(0.0, 0.25, (now - lastMs) / 1000.0));
    lastMs = now;

    // demo mode with no audio callback running: drive the meter from here (48 kHz, 1/60 s)
    if (proc.demo && now - proc.lastAudioMs.load() > 250.0) proc.demoTick(800);

    mr_frame_t f;
    const mr_frame_t* fresh = nullptr;
    if (proc.meter.latest(f) && f.seq != lastSeq) {
        lastSeq = f.seq;
        f.node_count = static_cast<uint8_t>(proc.link.read(f.nodes, mr::Link::nowMs()));
        fresh = &f;
    }
    handle(mr_ui_tick(&proc.ui, fresh, dt));
    mr_render(&proc.ui, rgb.data());

    {
        juce::Image::BitmapData bd(screen, juce::Image::BitmapData::writeOnly);
        const uint8_t* src = rgb.data();
        for (int y = 0; y < MR_H; ++y) {
            uint8_t* line = bd.getLinePointer(y);
            for (int x = 0; x < MR_W; ++x, src += 3)
                reinterpret_cast<juce::PixelARGB*>(line + x * bd.pixelStride)->setARGB(255, src[0], src[1], src[2]);
        }
    }
    repaint();
}

// ------------------------------------------------------------------ painting
juce::Rectangle<float> MR1Editor::meterArea() const {
    const auto area = getLocalBounds().withTrimmedTop(kBar + 1 + kRow + 1).toFloat();
    return juce::RectanglePlacement(juce::RectanglePlacement::centred)
        .appliedTo(juce::Rectangle<float>(0, 0, MR_W, MR_H), area);
}

void MR1Editor::paint(juce::Graphics& g) {
    g.fillAll(cBg);
    const auto bar = getLocalBounds().removeFromTop(kBar);
    g.setColour(cBar);
    g.fillRect(bar);
    g.setColour(cLine);
    g.fillRect(bar.getX(), bar.getBottom(), bar.getWidth(), 1);

    const auto name = bar.reduced(12, 0);
    g.setFont(look.mono(16.0f).boldened());
    g.setColour(cOrange);
    g.drawText("MR-1", name, juce::Justification::centredLeft);
    g.setFont(look.mono(12.0f));
    g.setColour(cDim);
    g.drawText("studiobehr", name.withTrimmedLeft(46), juce::Justification::centredLeft);

    const bool box = proc.box.connected();
    const auto status = bar.reduced(12, 0).removeFromRight(110);
    g.setColour(box ? cOrange : cDim);
    g.fillEllipse(juce::Rectangle<float>(7, 7).withCentre({status.getX() + 4.0f, status.getCentreY() + 0.5f}));
    g.setFont(look.mono(12.0f));
    g.drawText(box ? "Box connected" : proc.box.inUse() ? "Box in use" : "No box", status.withTrimmedLeft(14),
               juce::Justification::centredLeft);

    {
        const auto row = getLocalBounds().withTrimmedTop(kBar + 1).removeFromTop(kRow);
        g.setColour(cBg.brighter(0.04f));
        g.fillRect(row);
        g.setColour(cLine);
        g.fillRect(row.getX(), row.getBottom(), row.getWidth(), 1);
    }
    if (scopeRow) {
        const auto row = getLocalBounds().withTrimmedTop(kBar + 1).removeFromTop(kRow);
        g.setFont(look.mono(11.0f));
        g.setColour(cDim);
        g.drawText(scopeShown && tuneShown ? "Scope, Tune" : scopeShown ? "Scope" : "Tune", row.withTrimmedLeft(12).withWidth(118),
                   juce::Justification::centredLeft);
        if (scopeShown) {
            g.drawText("Duration", juce::Rectangle<int>(scopeSpan.getX() - 70, row.getY(), 66, row.getHeight()), juce::Justification::centredRight);
            g.drawText("Zoom", juce::Rectangle<int>(scopeZoom.getX() - 56, row.getY(), 50, row.getHeight()), juce::Justification::centredRight);
        }
        if (tuneShown)
            g.drawText("Tuner A =", juce::Rectangle<int>(tuneRef.getX() - 80, row.getY(), 74, row.getHeight()), juce::Justification::centredRight);
    }

    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
    g.drawImage(screen, meterArea());
}

// ------------------------------------------------------------------ input
int MR1Editor::windowAt(juce::Point<float> p) const {
    const auto m = meterArea();
    if (!m.contains(p)) return -1;
    if (proc.ui.wide) return proc.ui.sel;
    return (p.x - m.getX()) / m.getWidth() * MR_W < MR_W / 2 ? 0 : 1;
}

void MR1Editor::touch(int ev, juce::Point<float> p) {
    int arg = -1;
    if (const auto m = meterArea(); m.contains(p))
        arg = static_cast<int>((p.x - m.getX()) / m.getWidth() * MR_W) | static_cast<int>((p.y - m.getY()) / m.getHeight() * MR_H) << 16;
    if (ev == MR_EV_TAP && arg < 0) return;
    mr_touch_ev_t out[3];
    for (int i = 0, n = mr_ui_touch(&proc.ui, ev, arg, out); i < n; ++i) proc.uiEvent(out[i].ev, out[i].arg);
    syncControls();
}

void MR1Editor::mouseDown(const juce::MouseEvent& e) { touch(MR_EV_PRESS, e.position); }   // held on RESET: resets

void MR1Editor::mouseUp(const juce::MouseEvent& e) {
    touch(MR_EV_PRESS, {-1.0f, -1.0f});
    if (e.mouseWasClicked()) touch(MR_EV_TAP, e.mouseDownPosition);
}

void MR1Editor::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const int w = windowAt(e.position);
    if (w < 0 || std::abs(wheel.deltaY) < 1.0e-6f) return;
    if (w != proc.ui.sel) select(w);
    const bool scope = proc.ui.mode[w] == MR_MODE_SCOPE && e.mods.isCommandDown();   // Cmd + scroll: the duration
    handle(mr_ui_event(&proc.ui, scope ? MR_EV_SPAN : MR_EV_TURN, wheel.deltaY > 0 ? 1 : -1));
}

bool MR1Editor::keyPressed(const juce::KeyPress& k) {
    const int c = juce::CharacterFunctions::toUpperCase(k.getTextCharacter());
    if (c == 'A' || c == '1') select(0);
    else if (c == 'B' || c == '2') select(1);
    else if (c == 'W') handle(mr_ui_event(&proc.ui, MR_EV_KEY_DOWN, MR_KEY_WIDE));
    else if (c == 'H') handle(mr_ui_event(&proc.ui, MR_EV_KEY_DOWN, MR_KEY_HOLD));
    else if (c == 'R') reset();
    else if (k.getKeyCode() == juce::KeyPress::rightKey || k.getKeyCode() == juce::KeyPress::upKey)
        handle(mr_ui_event(&proc.ui, MR_EV_TURN, 1));
    else if (k.getKeyCode() == juce::KeyPress::leftKey || k.getKeyCode() == juce::KeyPress::downKey)
        handle(mr_ui_event(&proc.ui, MR_EV_TURN, -1));
    else if (k.getKeyCode() == juce::KeyPress::returnKey)
        handle(mr_ui_event(&proc.ui, MR_EV_PUSH, 0));
    else return false;
    return true;
}
