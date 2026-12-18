#pragma once

#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"

// MR-1's window: a bar of plugin controls on top, the meter (the same picture the box shows)
// filling the rest. Click a window in the meter to select it; scroll over it to change its mode;
// Cmd + scroll over SCOPE changes its duration.
class MR1Editor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit MR1Editor(MR1Processor&);
    ~MR1Editor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    struct Look : juce::LookAndFeel_V4 {
        Look();
        juce::Font mono(float h) const;
        juce::Font getTextButtonFont(juce::TextButton&, int h) override { return mono(h * 0.5f); }
        juce::Font getComboBoxFont(juce::ComboBox& b) override { return mono(b.getHeight() * 0.5f); }
        juce::Font getPopupMenuFont() override { return mono(14.0f); }
    };

    void timerCallback() override;
    void handle(int action);
    void reset();
    void select(int w);
    void syncControls();
    juce::Rectangle<float> meterArea() const;   // where the screen picture is drawn
    int windowAt(juce::Point<float> p) const;   // 0 = A, 1 = B, -1 = neither
    void touch(int ev, juce::Point<float> p);   // the box's tap controls, on the picture here

    MR1Processor& proc;
    Look look;
    std::vector<uint8_t> rgb;
    juce::Image screen;
    uint32_t lastSeq = 0;
    double lastMs = 0;

    juce::TextButton selA{"A"}, selB{"B"}, wide{"Wide"}, hold{"Hold"}, resetBtn{"Reset"};
    juce::ComboBox modeA, modeB, target;
    juce::ComboBox scopeSpan, scopeZoom;   // a second bar row, there while a window shows SCOPE or TUNE
    juce::ComboBox tuneRef;                // the tuner's A, in that row
    bool scopeRow = false;                 // the row is there
    bool scopeShown = false, tuneShown = false;   // which screens' controls it holds

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MR1Editor)
};
