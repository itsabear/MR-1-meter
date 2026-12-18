#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "NodeProcessor.h"

// A small window: the name MR-1 will show (typed, or the track's), the track's short-term
// loudness, and whether MR-1 is getting it.
class NodeEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit NodeEditor(NodeProcessor&);
    ~NodeEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    NodeProcessor& proc;
    juce::TextEditor nameBox;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NodeEditor)
};
