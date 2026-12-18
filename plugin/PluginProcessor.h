#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <memory>
#include <vector>

#include "mr/demo_mix.hpp"
#include "mr/dsp.hpp"
#include "mr/link.hpp"
#include "mr/render.h"

#include "DeviceLink.h"

// MR Master: measures the signal (audio passes through untouched) and hosts the MR-1 simulator.
class MR1Processor : public juce::AudioProcessor {
public:
    MR1Processor();

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MR-1"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& dest) override;
    void setStateInformation(const void* data, int size) override;

    mr::Meter meter;   // audio thread writes, the editor reads frames
    mr_ui_t ui;        // the device's UI state; message thread only
    mr::Link link;     // MR Node readings from the tracks
    uint8_t resetCount = 0;   // message thread: bumped on RESET so the box clears its history too
    void sendUiToBox();       // message thread: after any change to ui
    // message thread: a key or knob event from the box's touch screen or the editor; RESET fires at once
    void uiEvent(int ev, int arg);
    DeviceLink box{meter, link, [this](int ev, int arg) { uiEvent(ev, arg); }};   // last: its thread uses meter and link

    // MR1_DEMO=1 in the environment: meter a built-in test mix instead of the input
    // (the audio itself still passes through untouched).
    const bool demo;
    // in demo mode with no audio running (e.g. standalone without a device), the editor
    // calls this once per frame to feed the meter from the test mix
    void demoTick(int samples);
    std::atomic<double> lastAudioMs{0.0};
    bool wasPlaying = false;   // audio thread: host transport state last block

private:
    void feedDemo(int samples);
    std::unique_ptr<mr::DemoMix> demoMix;
    std::vector<float> demoL, demoR;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MR1Processor)
};
