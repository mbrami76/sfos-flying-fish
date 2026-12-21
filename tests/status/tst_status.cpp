// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-005, REQ-SEC-007: the readings of the phone overview against files held in memory,
// and the codec of its two messages.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "protocol.h"
#include "status.h"

using namespace flyingfish;
using namespace flyingfish::status;
using protocol::PhoneStatus;

static unsigned s_passed = 0, s_failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) ++s_passed;                                             \
        else { ++s_failed; std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond); } \
    } while (0)

struct Fake : Source {
    std::map<std::string, std::string> files;
    std::map<std::string, std::vector<std::string> > folders;
    std::map<std::string, std::pair<uint64_t, uint64_t> > spaces;
    std::vector<InterfaceAddress> list_;

    bool read(const std::string &p, std::string *c) override
    {
        if (!files.count(p)) return false;
        *c = files[p];
        return true;
    }
    bool list(const std::string &p, std::vector<std::string> *n) override
    {
        if (!folders.count(p)) return false;
        *n = folders[p];
        return true;
    }
    bool space(const std::string &p, uint64_t *f, uint64_t *t) override
    {
        if (!spaces.count(p)) return false;
        *f = spaces[p].first;
        *t = spaces[p].second;
        return true;
    }
    bool exists(const std::string &p) override { return files.count(p) != 0; }
    std::vector<InterfaceAddress> addresses() override { return list_; }

    void interface(const std::string &name, const char *flags, const char *state)
    {
        folders["/sys/class/net/"].push_back(name);
        files["/sys/class/net/" + name + "/flags"] = flags;
        files["/sys/class/net/" + name + "/operstate"] = state;
    }
    void subnet(const std::string &name, uint8_t a, uint8_t b, uint8_t c, uint8_t d, int bytes)
    {
        InterfaceAddress i = InterfaceAddress();
        i.name = name;
        i.address[0] = a; i.address[1] = b; i.address[2] = c; i.address[3] = d;
        for (int k = 0; k < bytes; ++k) i.mask[k] = 255;
        list_.push_back(i);
    }
};

static void testMemoryAndCpu()
{
    uint32_t used = 7, total = 7;
    CHECK(parseMeminfo("MemTotal:  4096000 kB\nMemFree: 1 kB\nMemAvailable: 1024000 kB\n", &used, &total));
    CHECK(total == 4000 && used == 3000);
    used = total = 7;
    CHECK(!parseMeminfo("", &used, &total) && !parseMeminfo("MemTotal: 10 kB\n", &used, &total));
    CHECK(!parseMeminfo("MemTotal: 10 kB\nMemAvailable: 11 kB\n", &used, &total));
    CHECK(!parseMeminfo("MemTotal: 0 kB\nMemAvailable: 0 kB\n", &used, &total));
    CHECK(!parseMeminfo("MemTotal: 99999999999999999999999 kB\nMemAvailable: 1 kB\n", &used, &total));
    CHECK(used == 7 && total == 7);

    CpuTimes a, b;
    CHECK(parseStat("cpu  100 0 100 700 100 0 0 0 5 0\ncpu0 1 1 1 1\n", &a) && a.total == 1000 && a.idle == 800);
    CHECK(parseStat("cpu  200 0 200 1100 100 0 0 0\n", &b) && cpuLoad(a, b) == 33);
    CHECK(!parseStat("cpu0 1 2 3 4\n", &b) && !parseStat("cpu  1 2 3\n", &b) && !parseStat("", &b));
    // no time passed, a counter that wrapped or went back, idle above the whole
    CHECK(cpuLoad(a, a) == 255);
    const CpuTimes wrapped = { 10, 5 };
    CHECK(cpuLoad(a, wrapped) == 255);
    const CpuTimes odd = { 1100, 700 };
    CHECK(cpuLoad(a, odd) == 255);
    const CpuTimes absurd = { 1100, 1000 };
    CHECK(cpuLoad(a, absurd) == 255);
}

static void testNetwork()
{
    CHECK(networkKind("wlan0", false) == protocol::NetworkWifi && networkKind("x0", true) == protocol::NetworkWifi);
    CHECK(networkKind("usb0", false) == protocol::NetworkUsb && networkKind("rndis0", false) == protocol::NetworkUsb);
    CHECK(networkKind("rmnet_data0", false) == protocol::NetworkMobile);
    CHECK(networkKind("eth0", false) == protocol::NetworkOther);
    CHECK(networkKind("lo", false) == kNotCounted && networkKind("ip6tnl0", false) == kNotCounted);

    const std::string wireless = "Inter-| sta-|   Quality\n face | tus | link level noise\n"
                                 " wlan0: 0000   54.  -60.  -256  0 0 0 0 0 0\n";
    CHECK(wifiSignal(wireless, "wlan0") == 80);
    CHECK(wifiSignal(wireless, "wlan1") == 255 && wifiSignal("", "wlan0") == 255);
    CHECK(wifiSignal(" wlan0: 0000 35. 0. 0.\n", "wlan0") == 50);
    CHECK(wifiSignal(" wlan0: 0000 70. -30. 0\n", "wlan0") == 100);
    CHECK(wifiSignal(" wlan0: 0000 1. -120. 0\n", "wlan0") == 0);
    CHECK(wifiSignal(" wlan0: 0000\n", "wlan0") == 255);

    Fake f;
    f.subnet("lo", 127, 0, 0, 1, 1);
    f.subnet("wlan0", 192, 168, 1, 20, 3);
    f.subnet("odd0", 0, 0, 0, 0, 0); // no mask: matches nothing
    CHECK(interfaceTowards("192.168.1.9", f.list_) == "wlan0");
    CHECK(interfaceTowards("10.1.2.3", f.list_).empty() && interfaceTowards("junk", f.list_).empty());
}

static void testSampler()
{
    Fake f;
    Sampler s(f);
    PhoneStatus v = s.sample("10.0.2.2"); // nothing readable: everything unknown
    CHECK(v.dataFree == 0xFFFFFFFFu && v.memoryTotal == 0xFFFFFFFFu && v.cpu == 255 && v.battery == 255);
    CHECK(v.charging == 255 && v.wifi == 255 && v.usb == 255 && v.mobile == 255 && v.other == 255);
    CHECK(v.signal == 255 && v.carrier == 0);

    f.spaces["/home"] = std::make_pair(uint64_t(3) << 30, uint64_t(10) << 30);
    f.spaces["/"] = std::make_pair(uint64_t(5) << 30, uint64_t(4) << 30); // more free than there is
    f.files["/proc/stat"] = "cpu  100 0 100 700 100 0 0 0\n";
    f.folders["/sys/class/power_supply/"] = std::vector<std::string>{ "usb", "bms", "battery" };
    f.files["/sys/class/power_supply/usb/type"] = "USB\n";
    f.files["/sys/class/power_supply/bms/type"] = "Battery\n";
    f.files["/sys/class/power_supply/bms/capacity"] = "11\n";
    f.files["/sys/class/power_supply/battery/type"] = "Battery\n";
    f.files["/sys/class/power_supply/battery/capacity"] = "64\n";
    f.files["/sys/class/power_supply/battery/status"] = "Charging\n";
    f.interface("lo", "0x9\n", "unknown\n");
    f.interface("wlan0", "0x1003\n", "up\n");
    f.interface("usb0", "0x1002\n", "down\n");
    f.interface("rmnet0", "0x1003\n", "unknown\n");
    f.interface("rmnet1", "0x1002\n", "down\n");
    f.subnet("wlan0", 192, 168, 1, 20, 3);
    f.files["/proc/net/wireless"] = " wlan0: 0000   54.  -55.  -256\n";

    s.reset();
    v = s.sample("192.168.1.9");
    CHECK(v.dataFree == 3072 && v.dataTotal == 10240 && v.systemTotal == 0xFFFFFFFFu);
    CHECK(v.cpu == 255 && v.battery == 64 && v.charging == protocol::Charging);
    CHECK(v.wifi == 1 && v.usb == 0 && v.mobile == 1 && v.other == 255);
    CHECK(v.signal == 90 && v.carrier == protocol::NetworkWifi);
    f.files["/proc/stat"] = "cpu  200 0 200 1100 100 0 0 0\n";
    CHECK(s.sample("192.168.1.9").cpu == 33);
    s.reset();
    CHECK(s.sample("192.168.1.9").cpu == 255);
    f.files["/sys/class/power_supply/battery/capacity"] = "250\n"; // absurd: the other one
    CHECK(s.sample("192.168.1.9").battery == 11);
}

static void testCodec()
{
    using namespace flyingfish::protocol;
    Message m;
    m.type = MsgType::Status;
    m.status.dataFree = 1;
    m.status.dataTotal = 2;
    m.status.battery = 50;
    uint8_t wire[64];
    CHECK(encode(m, wire, sizeof wire) == kStatusBytes);
    Message back;
    CHECK(decode(Direction::HelperToPage, State::Authenticated, wire, kStatusBytes, &back) == DecodeError::Ok);
    CHECK(back.status.dataFree == 1 && back.status.dataTotal == 2 && back.status.battery == 50
          && back.status.cpu == 255 && back.status.memoryUsed == 0xFFFFFFFFu && back.status.carrier == 0);
    CHECK(decode(Direction::HelperToPage, State::NotAuthenticated, wire, kStatusBytes, &back) == DecodeError::WrongState);
    CHECK(decode(Direction::HelperToPage, State::Authenticated, wire, kStatusBytes - 1, &back) == DecodeError::Truncated);
    CHECK(decode(Direction::HelperToPage, State::Authenticated, wire, kStatusBytes + 1, &back) == DecodeError::TrailingBytes);
    // every byte field refuses a value outside its range
    const uint8_t bad[] = { 101, 101, 4, 2, 2, 2, 2, 101, 5 };
    for (size_t i = 0; i < sizeof bad; ++i) {
        uint8_t copy[64];
        std::memcpy(copy, wire, kStatusBytes);
        copy[25 + i] = bad[i];
        CHECK(decode(Direction::HelperToPage, State::Authenticated, copy, kStatusBytes, &back) == DecodeError::OutOfRange);
    }
    m.status.dataFree = 3; // more free than the whole
    CHECK(encode(m, wire, sizeof wire) == 0);

    const uint8_t on[] = { 0x09, 1 };
    CHECK(decode(Direction::PageToHelper, State::Authenticated, on, 2, &back) == DecodeError::Ok && back.mode == 1);
    CHECK(decode(Direction::PageToHelper, State::NotAuthenticated, on, 2, &back) == DecodeError::WrongState);
}

int main()
{
    testMemoryAndCpu();
    testNetwork();
    testSampler();
    testCodec();
    std::printf("Totals: %u passed, %u failed\n", s_passed, s_failed);
    return s_failed ? 1 : 0;
}
