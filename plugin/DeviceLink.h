#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "mr/dsp.hpp"
#include "mr/link.hpp"
#include "mr/wire.h"

// Sends the meter to the MR-1 box over USB, from a background thread (never the audio thread).
// Finds the box by its Espressif USB vendor id, reconnects when it is plugged back in.
// The box's touch gestures come back as "mr1 ui: <event> <arg>" lines; onEvent gets each one
// on the message thread (never after this is destroyed).
class DeviceLink : private juce::Thread {
public:
    DeviceLink(mr::Meter& m, mr::Link& nodes, std::function<void(int ev, int arg)> onEvent);
    ~DeviceLink() override;

    void setUi(const mr_wire_ui_t& u);   // message thread: the screen settings to send
    bool connected() const { return fd_.load() >= 0; }
    bool inUse() const { return busy_.load(); }   // no box, and a box-like port is held by another app

private:
    void run() override;
    void closePort();

    mr::Meter& meter;
    mr::Link& nodes;
    std::atomic<uint64_t> ui_{0};        // mr_wire_ui_t up to its time, packed so the thread reads it whole
    std::atomic<int> fd_{-1};
    std::function<void(int, int)> onEvent;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);   // message thread only
    std::atomic<bool> busy_{false};
    std::string lineBuf;                                          // USB thread only
    std::map<std::string, uint32_t> notBox;                       // USB thread only: port -> when to look again
};
