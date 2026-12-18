#include "NodeEditor.h"

namespace {
const juce::Colour cBg(0xff0b0b0b), cWhite(0xfff4f4f0), cGrey(0xff9c9c96), cDim(0xff3a3a37), cOrange(0xffff4400);
juce::FontOptions mono(float h) { return juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), h, juce::Font::bold); }
}  // namespace

NodeEditor::NodeEditor(NodeProcessor& p) : AudioProcessorEditor(&p), proc(p) {
    nameBox.setFont(mono(18));
    nameBox.setInputRestrictions(MR_NODE_NAME_LEN);
    nameBox.setText(proc.getUserName(), false);
    nameBox.setTextToShowWhenEmpty(proc.getTrackName().isNotEmpty() ? proc.getTrackName().toUpperCase() : "NAME", cDim.brighter());
    nameBox.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff161615));
    nameBox.setColour(juce::TextEditor::textColourId, cWhite);
    nameBox.setColour(juce::TextEditor::outlineColourId, cDim);
    nameBox.setColour(juce::TextEditor::focusedOutlineColourId, cOrange);
    nameBox.onTextChange = [this] { proc.setUserName(nameBox.getText()); };
    nameBox.onReturnKey = [this] { unfocusAllComponents(); };
    addAndMakeVisible(nameBox);
    setSize(340, 170);
    startTimerHz(10);
}

NodeEditor::~NodeEditor() { stopTimer(); }

void NodeEditor::resized() { nameBox.setBounds(16, 40, getWidth() - 32, 30); }

void NodeEditor::timerCallback() { repaint(); }

void NodeEditor::paint(juce::Graphics& g) {
    g.fillAll(cBg);
    g.setFont(mono(12));
    g.setColour(cGrey);
    g.drawText("MR NODE", 16, 12, 150, 18, juce::Justification::centredLeft);
    g.drawText("NAME ON MR-1", getWidth() - 166, 12, 150, 18, juce::Justification::centredRight);

    const float s = proc.lastShortTerm.load();
    g.setFont(mono(34));
    g.setColour(cWhite);
    g.drawText(s > -69.95f ? juce::String(s, 1) : juce::String("-.-"), 16, 82, 200, 44, juce::Justification::centredLeft);
    g.setFont(mono(12));
    g.setColour(cGrey);
    g.drawText("LUFS S", 16, 124, 100, 16, juce::Justification::centredLeft);

    // link status
    const int slot = proc.slot.load();
    juce::String st;
    juce::Colour c = cGrey;
    if (!proc.linkOk()) { st = "NO LINK"; c = cOrange; }
    else if (slot == -2) st = "WAITING FOR AUDIO";
    else if (slot < 0) { st = "MR-1 FULL (16 NODES)"; c = cOrange; }
    else { st = "SENDING TO MR-1 * " + juce::String(slot + 1) + "/16"; c = cWhite; }
    g.setColour(c);
    g.drawText(st, getWidth() - 236, 140, 220, 18, juce::Justification::centredRight);
}
