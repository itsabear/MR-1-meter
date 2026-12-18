#include "NodeProcessor.h"

#include "NodeEditor.h"

NodeProcessor::NodeProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {
    loud.prepare(48000.0, 2);
    refreshName();
}

NodeProcessor::~NodeProcessor() { link.release(id); }

void NodeProcessor::prepareToPlay(double sampleRate, int) {
    loud.prepare(sampleRate, juce::jmax(1, getTotalNumInputChannels()));
    publishEvery = juce::jmax(1, static_cast<int>(sampleRate / 10));
    sincePublish = 0;
    peak = 0;
}

bool NodeProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto in = layouts.getMainInputChannelSet();
    if (in != layouts.getMainOutputChannelSet()) return false;
    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void NodeProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    const int ins = getTotalNumInputChannels(), n = buffer.getNumSamples();
    for (int c = ins; c < getTotalNumOutputChannels(); ++c) buffer.clear(c, 0, n);
    if (ins == 0) return;

    loud.process(buffer.getArrayOfReadPointers(), ins, n);
    for (int c = 0; c < ins; ++c) peak = juce::jmax(peak, buffer.getMagnitude(c, 0, n));

    sincePublish += n;
    if (sincePublish < publishEvery) return;
    sincePublish = 0;
    mr_node_t node{};
    {
        const juce::SpinLock::ScopedTryLockType lock(nameLock);
        if (lock.isLocked()) std::memcpy(node.name, name, sizeof node.name);
        else std::memcpy(node.name, "NODE", 4);   // renamed this very instant: next one has it
    }
    node.lufs_s = loud.shortTerm();
    node.peak = mr::toDb(peak);
    peak = 0;
    slot.store(link.publish(id, node, mr::Link::nowMs()));
    lastShortTerm.store(node.lufs_s);
}

// ------------------------------------------------------------------ name
juce::String NodeProcessor::shownName() const {
    return userName.isNotEmpty() ? userName : trackName.isNotEmpty() ? trackName : juce::String("NODE");
}

void NodeProcessor::refreshName() {
    // the screen font is upper-case ASCII; anything else shows as '-'
    char buf[MR_NODE_NAME_LEN] = {};
    const auto s = shownName().trim().toUpperCase();
    for (int i = 0, k = 0; i < s.length() && k < MR_NODE_NAME_LEN; ++i) {
        const juce::juce_wchar ch = s[i];
        buf[k++] = (ch >= 32 && ch <= 95) ? static_cast<char>(ch) : '-';
    }
    const juce::SpinLock::ScopedLockType lock(nameLock);
    std::memcpy(name, buf, sizeof name);
}

void NodeProcessor::setUserName(const juce::String& n) {
    userName = n.trim();
    refreshName();
}

void NodeProcessor::updateTrackProperties(const TrackProperties& p) {
    trackName = p.name.value_or(juce::String());
    refreshName();
}

// ------------------------------------------------------------------ state: the typed name
void NodeProcessor::getStateInformation(juce::MemoryBlock& dest) {
    juce::MemoryOutputStream s(dest, false);
    s.writeInt(0x4D524E53);   // "MRNS"
    s.writeByte(1);
    s.writeString(userName);
}

void NodeProcessor::setStateInformation(const void* data, int size) {
    juce::MemoryInputStream s(data, static_cast<size_t>(size), false);
    if (size < 6 || s.readInt() != 0x4D524E53 || s.readByte() != 1) return;
    setUserName(s.readString().substring(0, 64));
}

juce::AudioProcessorEditor* NodeProcessor::createEditor() { return new NodeEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new NodeProcessor(); }
