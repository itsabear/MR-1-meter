#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

#include "mr/dsp.hpp"
#include "mr/link.hpp"

// MR Node: put one on a track. Audio passes through untouched; the track's short-term
// loudness and peak go to MR-1 ten times a second over MR Link.
class NodeProcessor : public juce::AudioProcessor {
public:
    NodeProcessor();
    ~NodeProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MR Node"; }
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
    void updateTrackProperties(const TrackProperties&) override;

    // message thread: the name MR-1 shows. Typed name wins, then the host's track name.
    void setUserName(const juce::String& n);
    juce::String getUserName() const { return userName; }
    juce::String getTrackName() const { return trackName; }
    juce::String shownName() const;

    // for the editor
    std::atomic<float> lastShortTerm{MR_DB_NONE};
    std::atomic<int> slot{-2};   // -2 nothing sent yet, -1 MR-1's table is full / no link
    bool linkOk() const { return link.ok(); }

private:
    void refreshName();

    mr::Link link;
    const uint64_t id = mr::Link::newId();
    mr::Loudness loud;
    int publishEvery = 4800, sincePublish = 0;
    float peak = 0;

    juce::String userName, trackName;
    juce::SpinLock nameLock;     // audio thread only try-locks it
    char name[MR_NODE_NAME_LEN] = {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NodeProcessor)
};
