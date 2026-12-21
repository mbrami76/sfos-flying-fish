// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-005, REQ-SEC-007: the values of the phone overview, from what the device user can
// read. Only numbers and fixed codes leave this module: no name and no address. No Qt.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "protocol.h"

namespace flyingfish {
namespace status {

const uint64_t kIntervalMs = 2000;
const char *const kUserData = "/home";
const char *const kSystem = "/";

// One address of a network interface: 4 or 16 bytes with its mask.
struct InterfaceAddress {
    std::string name;
    bool v6;
    uint8_t address[16];
    uint8_t mask[16];
};

class Source {
public:
    virtual ~Source() {}
    // The start of a text file, at most 64 KiB.
    virtual bool read(const std::string &path, std::string *content) = 0;
    // Names in a folder.
    virtual bool list(const std::string &path, std::vector<std::string> *names) = 0;
    // Bytes free to the device user and in total of the file system that holds path.
    virtual bool space(const std::string &path, uint64_t *freeBytes, uint64_t *totalBytes) = 0;
    virtual bool exists(const std::string &path) = 0;
    virtual std::vector<InterfaceAddress> addresses() = 0;
};

struct CpuTimes {
    uint64_t total;
    uint64_t idle;
};

// The parsers. Each returns false, or the unknown code, for anything it cannot make sense of.
bool parseMeminfo(const std::string &text, uint32_t *usedMiB, uint32_t *totalMiB);
bool parseStat(const std::string &text, CpuTimes *out);
// Percent of the time between two readings.
uint8_t cpuLoad(const CpuTimes &before, const CpuTimes &after);
// protocol::Network... for an interface; kNotCounted for loopback and tunnel devices.
const int kNotCounted = 0;
int networkKind(const std::string &name, bool wireless);
// Signal of the named interface from /proc/net/wireless, 0 to 100.
uint8_t wifiSignal(const std::string &text, const std::string &name);
// The interface whose subnet holds the address; empty when none does.
std::string interfaceTowards(const std::string &peer, const std::vector<InterfaceAddress> &addresses);

class Sampler {
public:
    explicit Sampler(Source &source);
    // Forgets the earlier CPU reading: the next load is unknown.
    void reset();
    // peer is the address of the connected page, used only to tell which kind of link carries it.
    protocol::PhoneStatus sample(const std::string &peer);

private:
    void storage(const char *path, uint32_t *freeMiB, uint32_t *totalMiB);
    void battery(protocol::PhoneStatus *out);
    void network(const std::string &peer, protocol::PhoneStatus *out);

    Source &m_source;
    bool m_haveCpu;
    CpuTimes m_cpu;
};

} // namespace status
} // namespace flyingfish
