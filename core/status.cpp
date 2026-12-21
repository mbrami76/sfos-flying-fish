// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-005, REQ-SEC-007
#include "status.h"

#include <cstring>

#include "netaddress.h"

namespace flyingfish {
namespace status {

using protocol::PhoneStatus;

namespace {

const char kNet[] = "/sys/class/net/";
const char kPower[] = "/sys/class/power_supply/";

// Decimal digits at *at, after blanks. False without a digit or above the limit.
bool number(const std::string &text, size_t *at, uint64_t *out)
{
    size_t i = *at;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    const size_t start = i;
    uint64_t v = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) {
        if (v > (uint64_t(1) << 56)) return false;
        v = v * 10 + uint64_t(text[i] - '0');
    }
    if (i == start) return false;
    *at = i;
    *out = v;
    return true;
}

// Position after "key" at the start of a line.
bool field(const std::string &text, const std::string &key, size_t *at)
{
    for (size_t line = 0; line < text.size();) {
        if (text.compare(line, key.size(), key) == 0) {
            *at = line + key.size();
            return true;
        }
        line = text.find('\n', line);
        if (line == std::string::npos) break;
        ++line;
    }
    return false;
}

std::string trimmed(const std::string &text)
{
    const size_t end = text.find_last_not_of(" \t\r\n");
    return end == std::string::npos ? std::string() : text.substr(0, end + 1);
}

uint32_t mib(uint64_t bytes)
{
    const uint64_t v = bytes >> 20;
    return v >= protocol::kUnknownSize ? protocol::kUnknownSize - 1 : uint32_t(v);
}

bool startsWith(const std::string &name, const char *prefix)
{
    return name.compare(0, std::strlen(prefix), prefix) == 0;
}

} // namespace

bool parseMeminfo(const std::string &text, uint32_t *usedMiB, uint32_t *totalMiB)
{
    size_t at = 0;
    uint64_t total = 0, available = 0;
    if (!field(text, "MemTotal:", &at) || !number(text, &at, &total)) return false;
    if (!field(text, "MemAvailable:", &at) || !number(text, &at, &available)) return false;
    // In KiB; more than a petabyte is not a phone.
    if (total == 0 || total >= (uint64_t(1) << 40) || available > total) return false;
    *totalMiB = mib(total << 10);
    *usedMiB = mib((total - available) << 10);
    return true;
}

bool parseStat(const std::string &text, CpuTimes *out)
{
    size_t at = 0;
    if (!field(text, "cpu ", &at)) return false;
    // user nice system idle iowait irq softirq steal; guest time is counted in user already
    uint64_t v[8] = { 0 };
    size_t n = 0;
    while (n < 8 && number(text, &at, &v[n])) ++n;
    if (n < 4) return false;
    out->total = 0;
    for (size_t i = 0; i < 8; ++i) out->total += v[i];
    out->idle = v[3] + v[4];
    return true;
}

uint8_t cpuLoad(const CpuTimes &before, const CpuTimes &after)
{
    // A counter that went back (wrap, or a processor switched off) says nothing.
    if (after.total <= before.total || after.idle < before.idle) return protocol::kUnknownByte;
    const uint64_t total = after.total - before.total, idle = after.idle - before.idle;
    if (idle > total || total >= (uint64_t(1) << 56)) return protocol::kUnknownByte;
    return uint8_t(((total - idle) * 100 + total / 2) / total);
}

int networkKind(const std::string &name, bool wireless)
{
    static const char *const ignored[] = { "lo", "dummy", "sit", "tunl", "ip6", "ifb" };
    for (size_t i = 0; i < sizeof ignored / sizeof *ignored; ++i)
        if (startsWith(name, ignored[i])) return kNotCounted;
    if (wireless || startsWith(name, "wlan")) return protocol::NetworkWifi;
    if (startsWith(name, "usb") || startsWith(name, "rndis")) return protocol::NetworkUsb;
    if (startsWith(name, "rmnet") || startsWith(name, "ccmni") || startsWith(name, "wwan")
        || startsWith(name, "ppp"))
        return protocol::NetworkMobile;
    return protocol::NetworkOther;
}

uint8_t wifiSignal(const std::string &text, const std::string &name)
{
    for (size_t line = 0; line < text.size();) {
        size_t at = text.find_first_not_of(' ', line);
        if (at != std::string::npos && text.compare(at, name.size() + 1, name + ":") == 0) {
            // status, then link quality, then level in dBm; each number may end with a dot
            at = text.find_first_not_of(' ', at + name.size() + 1);
            at = at == std::string::npos ? at : text.find(' ', at);
            uint64_t quality = 0, level = 0;
            if (at == std::string::npos || !number(text, &at, &quality)) break;
            if (at < text.size() && text[at] == '.') ++at;
            while (at < text.size() && text[at] == ' ') ++at;
            if (at < text.size() && text[at] == '-') {
                ++at;
                if (!number(text, &at, &level) || level == 0 || level > 200) break;
                // -100 dBm and below is nothing, -50 dBm and above is full
                return uint8_t(level >= 100 ? 0 : level <= 50 ? 100 : (100 - level) * 2);
            }
            // without a level, the quality on its usual scale of 70
            return uint8_t(quality >= 70 ? 100 : quality * 100 / 70);
        }
        line = text.find('\n', line);
        if (line == std::string::npos) break;
        ++line;
    }
    return protocol::kUnknownByte;
}

std::string interfaceTowards(const std::string &peer, const std::vector<InterfaceAddress> &addresses)
{
    net::NetAddress to;
    if (!net::NetAddress::parse(peer, &to)) return std::string();
    for (size_t i = 0; i < addresses.size(); ++i) {
        const InterfaceAddress &a = addresses[i];
        if (a.v6 != to.v6) continue;
        const size_t n = a.v6 ? 16 : 4;
        bool same = true, masked = false;
        for (size_t k = 0; k < n; ++k) {
            same = same && (a.address[k] & a.mask[k]) == (to.bytes[k] & a.mask[k]);
            masked = masked || a.mask[k];
        }
        if (same && masked) return a.name;
    }
    return std::string();
}

Sampler::Sampler(Source &source) : m_source(source), m_haveCpu(false)
{
    m_cpu.total = m_cpu.idle = 0;
}

void Sampler::reset() { m_haveCpu = false; }

PhoneStatus Sampler::sample(const std::string &peer)
{
    PhoneStatus out;
    std::string text;
    storage(kUserData, &out.dataFree, &out.dataTotal);
    storage(kSystem, &out.systemFree, &out.systemTotal);
    if (m_source.read("/proc/meminfo", &text)) parseMeminfo(text, &out.memoryUsed, &out.memoryTotal);
    CpuTimes now;
    if (m_source.read("/proc/stat", &text) && parseStat(text, &now)) {
        if (m_haveCpu) out.cpu = cpuLoad(m_cpu, now);
        m_cpu = now;
        m_haveCpu = true;
    } else {
        m_haveCpu = false;
    }
    battery(&out);
    network(peer, &out);
    return out;
}

void Sampler::storage(const char *path, uint32_t *freeMiB, uint32_t *totalMiB)
{
    uint64_t freeBytes = 0, totalBytes = 0;
    if (!m_source.space(path, &freeBytes, &totalBytes) || totalBytes == 0 || freeBytes > totalBytes) return;
    *freeMiB = mib(freeBytes);
    *totalMiB = mib(totalBytes);
}

// The supply of type "Battery" named "battery", else the first one that gives a level.
void Sampler::battery(PhoneStatus *out)
{
    std::vector<std::string> names;
    if (!m_source.list(kPower, &names)) return;
    for (size_t i = 0; i < names.size() && i < 32; ++i) {
        const std::string folder = kPower + names[i] + "/";
        std::string text;
        if (!m_source.read(folder + "type", &text) || trimmed(text) != "Battery") continue;
        uint64_t level = 0;
        size_t at = 0;
        if (!m_source.read(folder + "capacity", &text) || !number(text, &at, &level) || level > 100) continue;
        if (out->battery != protocol::kUnknownByte && names[i] != "battery") continue;
        out->battery = uint8_t(level);
        out->charging = protocol::kUnknownByte;
        if (m_source.read(folder + "status", &text)) {
            const std::string s = trimmed(text);
            if (s == "Discharging") out->charging = protocol::Discharging;
            else if (s == "Charging") out->charging = protocol::Charging;
            else if (s == "Full") out->charging = protocol::Full;
            else if (s == "Not charging") out->charging = protocol::NotCharging;
        }
    }
}

void Sampler::network(const std::string &peer, PhoneStatus *out)
{
    std::vector<std::string> names;
    if (!m_source.list(kNet, &names)) return;
    const std::string towards = interfaceTowards(peer, m_source.addresses());
    std::string wifi;
    for (size_t i = 0; i < names.size() && i < 64; ++i) {
        const std::string folder = kNet + names[i];
        const int kind = networkKind(names[i], m_source.exists(folder + "/wireless"));
        if (kind == kNotCounted) continue;
        std::string flags, state;
        // IFF_UP in the flags, a hexadecimal number "0x...": the last digit holds it.
        const bool enabled = m_source.read(folder + "/flags", &flags) && !trimmed(flags).empty()
            && std::strchr("13579bdfBDF", trimmed(flags)[trimmed(flags).size() - 1]);
        const bool down = m_source.read(folder + "/operstate", &state)
            && (trimmed(state) == "down" || trimmed(state) == "notpresent" || trimmed(state) == "lowerlayerdown");
        const bool up = enabled && !down;
        uint8_t &of = kind == protocol::NetworkWifi ? out->wifi : kind == protocol::NetworkUsb ? out->usb
                      : kind == protocol::NetworkMobile ? out->mobile : out->other;
        if (of != 1) of = up ? 1 : 0;
        if (up && kind == protocol::NetworkWifi && wifi.empty()) wifi = names[i];
        if (names[i] == towards) out->carrier = uint8_t(kind);
    }
    std::string text;
    if (!wifi.empty() && m_source.read("/proc/net/wireless", &text)) out->signal = wifiSignal(text, wifi);
}

} // namespace status
} // namespace flyingfish
