// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-006, REQ-FUNC-003: who may call, what the status
// holds and when the stopped service ends, with a clock given by the test. No Qt, no bus. Test
// data only.
#include <cstdio>
#include <string>
#include <vector>

#include "service.h"

using namespace flyingfish;
using namespace flyingfish::service;

static long g_passed = 0, g_failed = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) ++g_passed;                                             \
        else { ++g_failed; std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond); } \
    } while (0)

typedef std::string S;
typedef std::vector<std::string> List;
typedef std::vector<uint32_t> Ids;

static void testIdleExit()
{
    IdleExit idle(1000);
    CHECK(idle.deadline() == 61000);
    CHECK(!idle.due(60999) && idle.due(61000));
    idle.called(30000); // a call starts the wait again
    CHECK(!idle.due(61000) && idle.due(90000));
    idle.setRunning(true, 40000);
    CHECK(idle.deadline() == 0 && !idle.due(uint64_t(-1)));
    idle.called(50000);
    CHECK(idle.deadline() == 0);
    idle.setRunning(true, 60000);
    idle.setRunning(false, 100000); // the wait starts at the stop
    CHECK(idle.deadline() == 160000);
    idle.setRunning(false, 120000); // other changes while stopped do not
    CHECK(idle.deadline() == 160000);
    idle.called(150000);
    CHECK(!idle.due(160000) && idle.due(210000));
}

static void testOwner()
{
    RunOwner owner;
    CHECK(owner.name().empty() && !owner.is("") && !owner.left("") && !owner.left(":1.5"));
    owner.started(":1.5", false);
    CHECK(owner.is(":1.5") && !owner.is(":1.6"));
    owner.started(":1.6", true); // Start while running: the first owner stays
    CHECK(owner.is(":1.5") && !owner.is(":1.6"));
    CHECK(!owner.left(":1.6") && owner.is(":1.5"));
    CHECK(owner.left(":1.5"));
    CHECK(!owner.left(":1.5")); // reported by the query and by the watcher: one stop
    // Left before the Start was handled: nothing is owned yet, the query after the watch says so.
    CHECK(!owner.left(":1.7"));
    owner.started(":1.7", false);
    CHECK(owner.left(":1.7"));
    // A Stop, then the old owner leaves during the run of another caller.
    owner.started(":1.8", false);
    owner.stopped();
    CHECK(owner.name().empty() && !owner.left(":1.8"));
    owner.started(":1.9", false);
    CHECK(!owner.left(":1.8") && owner.is(":1.9"));
    owner.started(":1.10", false); // a new run replaces an owner that was not cleared
    CHECK(!owner.left(":1.9") && owner.is(":1.10"));
    // A run nobody started by a call has no owner and is not taken later.
    owner.stopped();
    owner.started(":1.11", true);
    CHECK(owner.name().empty());
}

static void testCaller()
{
    CHECK(callerAllowed(100000, 100000));
    CHECK(!callerAllowed(0, 100000)); // root too
    CHECK(!callerAllowed(100001, 100000));
    CHECK(!callerAllowed(-1, 100000));
    CHECK(!callerAllowed(-1, uint32_t(-1)));
    CHECK(!callerAllowed(100000 + (1LL << 32), 100000));
}

static void testGroups()
{
    CHECK(onlyGroups(Ids(), 995, 3001));
    CHECK(onlyGroups(Ids(1, 3001), 995, 3001));
    CHECK(onlyGroups(Ids{995, 3001}, 995, 3001));
    CHECK(!onlyGroups(Ids{3001, 999}, 995, 3001));
    CHECK(!onlyGroups(Ids(1, 100000), 995, 3001));
}

static S fingerprint()
{
    S f;
    for (int i = 0; i < 32; ++i) f += i ? ":A0" : "0F";
    return f;
}

static void testFingerprint()
{
    const S good = fingerprint();
    CHECK(fingerprintFrom(good) == good);
    CHECK(fingerprintFrom(good + "\n") == good);
    CHECK(fingerprintFrom("").empty());
    CHECK(fingerprintFrom(good.substr(1)).empty());
    CHECK(fingerprintFrom(good + "0").empty());
    CHECK(fingerprintFrom(good + "\n\n").empty());
    S lower = good;
    lower[1] = 'f';
    CHECK(fingerprintFrom(lower).empty());
    S colon = good;
    colon[2] = '0';
    CHECK(fingerprintFrom(colon).empty());
}

static void testStatus()
{
    const ServerState live = {true, "abc-def-ghj", true, "10.0.2.2", true, true, 0};
    const List addresses(1, "192.0.2.1");
    Status s = makeStatus(live, addresses, fingerprint() + "\n", "1.2.3");
    CHECK(s.running && s.password == "abc-def-ghj" && s.connected && s.peer == "10.0.2.2");
    CHECK(s.textMode == "ascii" && s.forceAscii && s.stopReason == "none" && s.version == "1.2.3");
    CHECK(s.addresses == addresses && s.fingerprint == fingerprint());

    // nothing of a session or a password outlives the server
    const ServerState stopped = {false, "abc-def-ghj", true, "10.0.2.2", false, false, 2};
    s = makeStatus(stopped, List(), "", "1.2.3");
    CHECK(!s.running && s.password.empty() && !s.connected && s.peer.empty());
    CHECK(s.textMode == "unicode" && !s.forceAscii && s.stopReason == "too-many-failures");
    CHECK(s.addresses.empty() && s.fingerprint.empty());

    const ServerState idle = {true, "abc-def-ghj", false, "10.0.2.2", false, false, 1};
    CHECK(makeStatus(idle, List(), "", "").peer.empty());
    CHECK(makeStatus(idle, List(), "", "").stopReason == "requested");
    ServerState odd = idle;
    odd.stopReason = 3;
    CHECK(makeStatus(odd, List(), "", "").stopReason == "shutting-down");
    odd.stopReason = 4;
    CHECK(makeStatus(odd, List(), "", "").stopReason == "owner-gone");
    odd.stopReason = 99;
    CHECK(makeStatus(odd, List(), "", "").stopReason == "none");
}

static net::NetAddress address(const char *text)
{
    net::NetAddress a;
    CHECK(net::NetAddress::parse(text, &a));
    return a;
}

static void testAddresses()
{
    const List wanted{"usb0", "wlan0"};
    CHECK(statusAddress(address("192.168.2.15"), "usb0", true, wanted));
    CHECK(statusAddress(address("2001:db8::1"), "wlan0", true, wanted));
    CHECK(!statusAddress(address("192.168.2.15"), "usb0", false, wanted));
    CHECK(!statusAddress(address("192.168.2.15"), "rmnet0", true, wanted));
    CHECK(!statusAddress(address("127.0.0.1"), "usb0", true, wanted));
    CHECK(!statusAddress(address("0.0.0.0"), "usb0", true, wanted));
    CHECK(!statusAddress(address("fe80::1"), "wlan0", true, wanted));

    // The order of the wanted interfaces, not that of the kernel.
    const std::vector<InterfaceAddress> found{{address("192.168.1.5"), "wlan0", true},
                                              {address("10.1.1.1"), "rmnet0", true},
                                              {address("192.168.2.15"), "usb0", true}};
    CHECK((statusAddresses(found, wanted) == List{"192.168.2.15", "192.168.1.5"}));
}

int main()
{
    testIdleExit();
    testCaller();
    testOwner();
    testGroups();
    testFingerprint();
    testStatus();
    testAddresses();
    std::printf("Totals: %ld passed, %ld failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
