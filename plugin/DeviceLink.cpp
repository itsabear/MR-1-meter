#include "DeviceLink.h"

#include <juce_events/juce_events.h>

#include <cstddef>
#include <cstdio>
#include <ctime>

#include "mr/render.h"

#include <cstring>
#include <string>
#include <vector>

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOBSD.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <IOKit/serial/ioss.h>
#include <fcntl.h>
#include <algorithm>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

// call-out devices (/dev/cu.usbmodem...) that could be the box: the NANO's USB-C is a WCH CH343
// USB-serial chip; Espressif's own VID covers a board wired to the P4's native USB
static std::vector<std::string> findBoxes() {
    io_iterator_t it = 0;
    if (IOServiceGetMatchingServices(0, IOServiceMatching(kIOSerialBSDServiceValue), &it) != KERN_SUCCESS) return {};
    std::vector<std::string> found;
    while (io_object_t s = IOIteratorNext(it)) {
        int vid = 0;
        if (auto v = IORegistryEntrySearchCFProperty(s, kIOServicePlane, CFSTR("idVendor"), kCFAllocatorDefault,
                                                     kIORegistryIterateRecursively | kIORegistryIterateParents)) {
            if (CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(static_cast<CFNumberRef>(v), kCFNumberIntType, &vid);
            CFRelease(v);
        }
        if (vid == 0x1A86 || vid == 0x303A)
            if (auto p = IORegistryEntryCreateCFProperty(s, CFSTR(kIOCalloutDeviceKey), kCFAllocatorDefault, 0)) {
                char buf[256];
                if (CFStringGetCString(static_cast<CFStringRef>(p), buf, sizeof buf, kCFStringEncodingUTF8)) found.push_back(buf);
                CFRelease(p);
            }
        IOObjectRelease(s);
    }
    IOObjectRelease(it);
    return found;
}

// the box prints "mr1: ..." once a second; anything else on a CH343 is left alone
static bool isBox(int fd) {
    std::string seen;
    for (int ms = 0; ms < 2500; ms += 20) {
        char b[256];
        ssize_t k;
        while ((k = ::read(fd, b, sizeof b)) > 0) seen.append(b, static_cast<size_t>(k));
        if (seen.find("mr1:") != std::string::npos) return true;
        if (seen.size() > 8192) seen.erase(0, seen.size() - 8);
        ::usleep(20000);
    }
    return false;
}

static int openBox(const std::string& path) {
    // O_CLOEXEC: programs Live starts later (Max for Live's Node helpers) must not inherit the port,
    // or they keep it, with our exclusive lock, after MR-1 closes it, and MR-1 can never open it again
    const int fd = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, TIOCEXCL) != 0) { ::close(fd); return -1; }   // one sender only (another MR-1, idf.py monitor)
    termios t{};
    tcgetattr(fd, &t);
    cfmakeraw(&t);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cflag &= ~static_cast<tcflag_t>(HUPCL);
    tcsetattr(fd, TCSANOW, &t);
    speed_t baud = 2000000;   // the firmware's UART0 speed (sdkconfig.defaults)
    if (ioctl(fd, IOSSIOSPEED, &baud) != 0) { ::close(fd); return -1; }
    // the NANO's USB port resets the chip on some DTR/RTS combinations (auto-reset circuit): leave both released
    int bits = TIOCM_DTR | TIOCM_RTS;
    ioctl(fd, TIOCMBIC, &bits);
    return fd;
}

// all of it, waiting up to 20 ms for room; false when the box is gone
static bool writeAll(int fd, const uint8_t* p, size_t n) {
    while (n) {
        const ssize_t k = ::write(fd, p, n);
        if (k > 0) { p += k; n -= static_cast<size_t>(k); continue; }
        if (k < 0 && errno != EAGAIN && errno != EINTR) return false;
        pollfd w{fd, POLLOUT, 0};
        if (::poll(&w, 1, 20) <= 0) return true;   // box not reading: drop the rest, it resyncs
        if (w.revents & (POLLERR | POLLHUP)) return false;
    }
    return true;
}
#endif

DeviceLink::DeviceLink(mr::Meter& m, mr::Link& l, std::function<void(int, int)> cb)
    : juce::Thread("MR-1 USB"), meter(m), nodes(l), onEvent(std::move(cb)) { startThread(); }

DeviceLink::~DeviceLink() {
    *alive = false;     // events already queued for the message thread are dropped
    stopThread(4000);   // a port probe can take 2.5 s
    closePort();
}

void DeviceLink::setUi(const mr_wire_ui_t& u) {
    static_assert(offsetof(mr_wire_ui_t, unix_s) == sizeof(uint64_t), "the settings are packed into one atomic; the time is added when sending");
    uint64_t v;
    std::memcpy(&v, &u, sizeof v);
    ui_.store(v);
}

void DeviceLink::closePort() {
#if JUCE_MAC
    if (const int fd = fd_.exchange(-1); fd >= 0) ::close(fd);
#endif
}

void DeviceLink::run() {
#if JUCE_MAC
    std::vector<uint8_t> pk(MR_WIRE_MAX);
    mr_frame_t f;
    uint32_t lastSeq = 0;
    while (!threadShouldExit()) {
        int fd = fd_.load();
        if (fd < 0) {
            const auto paths = findBoxes();
            const auto now = juce::Time::getMillisecondCounter();
            for (auto it = notBox.begin(); it != notBox.end();)   // unplugged: forget it
                it = std::find(paths.begin(), paths.end(), it->first) == paths.end() ? notBox.erase(it) : std::next(it);
            bool inUse = false;
            for (const auto& path : paths) {
                if (threadShouldExit()) break;
                // someone else's CH343 gadget: left alone for a minute, not locked for 2.5 s every pass
                if (auto k = notBox.find(path); k != notBox.end() && now < k->second) continue;
                const int c = openBox(path);
                if (c < 0) { inUse = inUse || errno == EBUSY; continue; }   // another app holds it, locked
                if (isBox(c)) { fd_.store(fd = c); break; }
                ::close(c);
                notBox[path] = now + 60000;
            }
            busy_.store(fd < 0 && inUse);
            if (fd < 0) { wait(1000); continue; }
        }
        // the box's own text: its fps line (dropped) and touch gestures (applied on the message thread)
        char in[512];
        ssize_t got;
        while ((got = ::read(fd, in, sizeof in)) > 0) lineBuf.append(in, static_cast<size_t>(got));
        for (size_t nl; (nl = lineBuf.find('\n')) != std::string::npos; lineBuf.erase(0, nl + 1)) {
            int ev, arg;
            if (std::sscanf(lineBuf.c_str(), "mr1 ui: %d %d", &ev, &arg) == 2 && ((ev >= 0 && ev <= MR_EV_ZOOM) || ev == MR_EV_SET))
                juce::MessageManager::callAsync([a = alive, cb = onEvent, ev, arg] { if (*a) cb(ev, arg); });
        }
        if (lineBuf.size() > 4096) lineBuf.clear();   // no newline in 4 KB: not text from the box

        if (meter.latest(f) && f.seq != lastSeq) {
            lastSeq = f.seq;
            f.node_count = static_cast<uint8_t>(nodes.read(f.nodes, mr::Link::nowMs()));
            mr_wire_ui_t u;
            const uint64_t v = ui_.load();
            std::memcpy(&u, &v, sizeof v);
            u.unix_s = static_cast<uint32_t>(std::time(nullptr));   // the box's clock (Pip)
            if (!writeAll(fd, pk.data(), mr_wire_encode(pk.data(), &u, &f))) { closePort(); continue; }
        }
        wait(5);   // frames come at about 60 Hz
    }
#endif
    // shortcut: macOS only; Windows needs SetupAPI + COM port code when Windows matters
}
