// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-004, REQ-SEC-006, REQ-UX-001: what the application makes of the status.
// No Qt, no bus. Test data only.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "appview.h"

using namespace flyingfish::appview;

static long g_passed = 0, g_failed = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) ++g_passed;                                             \
        else { ++g_failed; std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond); } \
    } while (0)

typedef std::string S;
typedef std::vector<std::string> List;

static bool set(Secret &secret, const char *text)
{
    std::vector<uint16_t> wide(text, text + std::strlen(text));
    return secret.set(wide.data(), wide.size());
}

static bool holds(const void *object, size_t size, const char *part)
{
    const std::string bytes(static_cast<const char *>(object), size);
    return bytes.find(part) != std::string::npos;
}

static void testSecret()
{
    Secret secret;
    CHECK(secret.empty());
    CHECK(set(secret, "abc-def-234"));
    CHECK(secret.length() == 11 && secret.at(0) == 'a' && secret.at(10) == '4' && secret.at(11) == '\0');
    CHECK(holds(&secret, sizeof secret, "abc-def-234"));
    secret.clear(); // the buffer itself, not only the length
    CHECK(secret.empty() && secret.at(0) == '\0');
    CHECK(!holds(&secret, sizeof secret, "abc") && !holds(&secret, sizeof secret, "234"));
    const char *const bad[] = {"", "abc-def-23", "abc-def-2345", "abcxdef-234", "<b>-def-234",
                               "abc-DEF-234", "abc-de\n-234", "abc-def 234"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        set(secret, "abc-def-234");
        CHECK(!set(secret, bad[i]));
        CHECK(secret.empty() && !holds(&secret, sizeof secret, "abc"));
    }
    const uint16_t wide[11] = {0x161, 'b', 'c', '-', 'd', 'e', 'f', '-', '2', '3', '4'};
    CHECK(!secret.set(wide, 11)); // not taken for 'a'
    CHECK(!secret.set(0, 11));
}

static void testStopText()
{
    CHECK(stopText("") == StopSilent && stopText("none") == StopSilent && stopText("requested") == StopSilent);
    CHECK(stopText("too-many-failures") == StopTooManyFailures);
    CHECK(stopText("shutting-down") == StopShutdown);
    CHECK(stopText("owner-gone") == StopOwnerGone);
    CHECK(stopText("fault") == StopOther && stopText("<a href=x>y</a>") == StopOther);
    CHECK(stopText(S(100000, 'x')) == StopOther);
}

static void testAddresses()
{
    CHECK(addressText("192.0.2.1") == "192.0.2.1");
    CHECK(addressText("2001:DB8::1") == "2001:db8::1");
    CHECK(addressText("") == "" && addressText("<b>1</b>") == "" && addressText("192.0.2.1\n") == "");
    CHECK(addressText(S("192.0.2.1\0x", 11)) == "" && addressText(S(100000, '1')) == "");
    CHECK(addressText("host.example") == "" && addressText("192.0.2.1:8443") == "");

    List given;
    given.push_back("198.51.100.1");
    given.push_back("2001:DB8::1");
    given.push_back("junk");
    given.push_back("198.51.100.1");
    given.push_back("192.0.2.10");
    given.push_back("192.0.2.11");
    const List out = urls(given);
    CHECK(out.size() == 3 && out[0] == "https://198.51.100.1:8443" && out[1] == "https://[2001:db8::1]:8443"
          && out[2] == "https://192.0.2.10:8443");
    CHECK(urls(List()).empty());
    CHECK(urls(List(1000, "192.0.2.7")).size() == 1);
}

static void testFingerprint()
{
    // Made here: the pattern of a fingerprint looks like a device address in a source file.
    S full;
    for (int i = 0; i < 32; ++i) {
        char pair[4];
        std::snprintf(pair, sizeof pair, "%02X", i);
        full += (i ? ":" : "") + S(pair);
    }
    CHECK(shortFingerprint(full) == full.substr(0, 11) + " ... " + full.substr(84));
    const S grouped = groupedFingerprint(full);
    CHECK(grouped.size() == full.size() && grouped[23] == '\n' && grouped[47] == '\n' && grouped[71] == '\n');
    CHECK(grouped.substr(72) == full.substr(72));
    CHECK(shortFingerprint("") == "" && groupedFingerprint("<i>x</i>") == "");
    CHECK(shortFingerprint(full + ":00") == "" && groupedFingerprint(S(100000, 'A')) == "");
}

static void testNotices()
{
    Notices n;
    CHECK(n.update(false, false, "") == Notices::None);
    CHECK(n.update(true, false, "") == Notices::None);
    CHECK(n.update(true, true, "192.0.2.2") == Notices::Connected);
    CHECK(n.update(true, true, "192.0.2.2") == Notices::None);
    CHECK(n.update(true, true, "192.0.2.3") == Notices::Connected); // another PC between two reads
    CHECK(n.update(true, false, "") == Notices::Disconnected);
    CHECK(n.update(true, false, "") == Notices::None);
    CHECK(n.update(false, false, "") == Notices::Close); // the "disconnected" one goes too
    CHECK(n.update(false, false, "") == Notices::None);
    CHECK(n.update(true, true, "") == Notices::Connected);
    CHECK(n.update(false, true, "") == Notices::Close);
    CHECK(n.update(true, false, "") == Notices::None);
}

int main()
{
    testSecret();
    testStopText();
    testAddresses();
    testFingerprint();
    testNotices();
    std::printf("Totals: %ld passed, %ld failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
