#include "PluginProcessor.h"

#include "PluginEditor.h"

MR1Processor::MR1Processor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      demo(std::getenv("MR1_DEMO") != nullptr) {
    mr_ui_init(&ui);
    sendUiToBox();
    meter.prepare(48000.0, 2);
    if (demo) {
        demoMix = std::make_unique<mr::DemoMix>(48000.0);
        demoL.assign(1024, 0.0f);
        demoR = demoL;
    }
}

void MR1Processor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    meter.prepare(sampleRate, demo ? 2 : getTotalNumInputChannels());
    if (demo) {
        demoMix = std::make_unique<mr::DemoMix>(sampleRate);
        demoL.assign(static_cast<size_t>(juce::jmax(512, samplesPerBlock)), 0.0f);
        demoR = demoL;
    }
}

bool MR1Processor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void MR1Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    const int ins = getTotalNumInputChannels();
    for (int c = ins; c < getTotalNumOutputChannels(); ++c) buffer.clear(c, 0, buffer.getNumSamples());
    lastAudioMs.store(juce::Time::getMillisecondCounterHiRes());
    // each time the host starts playing, integrated starts over: one play pass, one measurement
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition()) {
            if (pos->getIsPlaying() && !wasPlaying) meter.requestReset();
            wasPlaying = pos->getIsPlaying();
        }
    if (demo && demoMix) {
        feedDemo(buffer.getNumSamples());
    } else if (ins > 0) {
        meter.process(buffer.getArrayOfReadPointers(), ins, buffer.getNumSamples());
    }
    // audio passes through unchanged
}

void MR1Processor::feedDemo(int samples) {
    const int cap = static_cast<int>(demoL.size());
    for (int done = 0; done < samples;) {
        const int n = juce::jmin(cap, samples - done);
        for (int i = 0; i < n; ++i) demoMix->next(demoL[static_cast<size_t>(i)], demoR[static_cast<size_t>(i)]);
        const float* ch[2] = {demoL.data(), demoR.data()};
        meter.process(ch, 2, n);
        done += n;
    }
}

void MR1Processor::demoTick(int samples) {
    if (demo && demoMix) feedDemo(samples);
}

juce::AudioProcessorEditor* MR1Processor::createEditor() { return new MR1Editor(*this); }

// state: the device settings that should come back with the project
void MR1Processor::getStateInformation(juce::MemoryBlock& dest) {
    juce::MemoryOutputStream s(dest, false);
    s.writeInt(0x4D523153);   // "MR1S"
    s.writeByte(3);           // version
    s.writeByte(static_cast<char>(ui.mode[0]));
    s.writeByte(static_cast<char>(ui.mode[1]));
    s.writeByte(static_cast<char>(ui.sel));
    s.writeByte(static_cast<char>(ui.wide));
    s.writeByte(static_cast<char>(ui.target));
    s.writeByte(static_cast<char>(ui.scope_span));   // version 2 on
    s.writeByte(static_cast<char>(ui.scope_zoom));
    s.writeByte(static_cast<char>(ui.tune_ref));     // version 3 on
}

void MR1Processor::setStateInformation(const void* data, int size) {
    juce::MemoryInputStream s(data, static_cast<size_t>(size), false);
    if (size < 10 || s.readInt() != 0x4D523153) return;
    const int version = s.readByte();
    if (version < 1 || version > 3) return;
    auto clampTo = [](int v, int n) { return static_cast<uint8_t>(juce::jlimit(0, n - 1, v)); };
    ui.mode[0] = clampTo(s.readByte(), MR_MODE_COUNT);
    ui.mode[1] = clampTo(s.readByte(), MR_MODE_COUNT);
    ui.sel = clampTo(s.readByte(), 2);
    ui.wide = clampTo(s.readByte(), 2);
    ui.target = clampTo(s.readByte(), MR_TARGET_COUNT);
    if (version >= 2) {
        ui.scope_span = clampTo(s.readByte(), MR_SCOPE_SPANS);
        ui.scope_zoom = clampTo(s.readByte(), MR_SCOPE_ZOOMS);
    }
    if (version >= 3) ui.tune_ref = clampTo(s.readByte(), MR_TUNE_REFS);
    sendUiToBox();
}

void MR1Processor::uiEvent(int ev, int arg) {
    if (ev == MR_EV_KEY_DOWN && arg == MR_KEY_RESET) {   // what holding the box's RESET key for 1/2 s does (mr_ui_tick)
        ui.pk_hold[0] = ui.pk_hold[1] = MR_DB_NONE;
        ui.hist_pos = ui.hist_fill = 0;
        ui.reset_flash_s = 0.35f;
        meter.requestReset();
        ++resetCount;
    } else {
        mr_ui_event(&ui, ev, arg);   // only RESET returns an action, handled above
    }
    sendUiToBox();   // an open editor picks the change up on its next frame
}

void MR1Processor::sendUiToBox() {
    box.setUi({{ui.mode[0], ui.mode[1]}, ui.sel, ui.wide, static_cast<uint8_t>(ui.target | ui.tune_ref << 4), ui.hold, resetCount,
               static_cast<uint8_t>(ui.scope_span | ui.scope_zoom << 4), 0});   // the time goes in as it is sent
    // the tuner only runs while TUNE is on screen: otherwise it costs nothing
    const bool tune = ui.wide ? ui.mode[ui.sel] == MR_MODE_TUNE : (ui.mode[0] == MR_MODE_TUNE || ui.mode[1] == MR_MODE_TUNE);
    meter.setTuner(tune, mr_tune_ref_hz(ui.tune_ref));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MR1Processor(); }
