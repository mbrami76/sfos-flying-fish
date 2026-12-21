// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-FUNC-001, REQ-FUNC-002,
// REQ-FUNC-003: password, rate limit and the server's state machine, with a clock and modules
// made by the test. No Qt, no device, no socket. Test data only.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "auth.h"
#include "controllogic.h"

using namespace flyingfish;
using namespace flyingfish::control;
using protocol::LogEvent;

static long g_passed = 0, g_failed = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) ++g_passed;                                             \
        else { ++g_failed; std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond); } \
    } while (0)

typedef std::string S;
static const uint8_t *u8(const S &s) { return reinterpret_cast<const uint8_t *>(s.data()); }

static bool kernelBytes(void *, uint8_t *out, size_t n)
{
    static FILE *f = std::fopen("/dev/urandom", "rb");
    return f && std::fread(out, 1, n, f) == n;
}

// Every byte value in turn.
static bool countingBytes(void *context, uint8_t *out, size_t n)
{
    unsigned *next = static_cast<unsigned *>(context);
    for (size_t i = 0; i < n; ++i) out[i] = uint8_t((*next)++);
    return true;
}
static bool brokenBytes(void *, uint8_t *out, size_t n) { std::memset(out, 0xFF, n); return true; }
static bool noBytes(void *, uint8_t *, size_t) { return false; }
// The password this gives is "abcdefghj".
static bool fixedBytes(void *, uint8_t *out, size_t n)
{
    for (size_t i = 0; i < n; ++i) out[i] = uint8_t(i);
    return true;
}

static S shown(const auth::Password &p)
{
    char t[auth::kShownChars + 1];
    p.shown(t);
    return S(t);
}

static bool matches(const auth::Password &p, const S &entry) { return p.matches(u8(entry), entry.size()); }

static void testAlphabet()
{
    const S alphabet(auth::kAlphabet);
    CHECK(alphabet.size() == 31);
    CHECK(alphabet.find_first_of("ilo01") == S::npos);
    for (size_t i = 0; i < alphabet.size(); ++i)
        CHECK(alphabet.find(alphabet[i], i + 1) == S::npos);

    // 100000 passwords from the kernel source. Chi-square over the symbols, all positions
    // together and each on its own; 30 degrees of freedom, limit 73 (p = 0.0001).
    const int kSamples = 100000;
    std::vector<long> total(31, 0), position(auth::kPasswordChars * 31, 0);
    auth::Password p;
    bool wellFormed = true;
    for (int n = 0; n < kSamples; ++n) {
        CHECK(p.generate(kernelBytes, 0));
        const S t = shown(p);
        wellFormed = wellFormed && t.size() == 11 && t[3] == '-' && t[7] == '-';
        for (int i = 0; i < 9; ++i) {
            const size_t at = alphabet.find(t[size_t(i + i / 3)]);
            if (at == S::npos) { wellFormed = false; continue; }
            ++total[at];
            ++position[size_t(i) * 31 + at];
        }
    }
    CHECK(wellFormed);
    double chi = 0;
    const double expected = double(kSamples) * auth::kPasswordChars / 31.0;
    for (int k = 0; k < 31; ++k) chi += (total[size_t(k)] - expected) * (total[size_t(k)] - expected) / expected;
    std::printf("password: %d samples, chi-square (30 df) all positions %.1f", kSamples, chi);
    CHECK(chi < 73);
    double worst = 0;
    for (int i = 0; i < 9; ++i) {
        double c = 0;
        const double e = kSamples / 31.0;
        for (int k = 0; k < 31; ++k) c += (position[size_t(i * 31 + k)] - e) * (position[size_t(i * 31 + k)] - e) / e;
        if (c > worst) worst = c;
    }
    std::printf(", worst position %.1f\n", worst);
    CHECK(worst < 80);

    // Rejection: of all 256 byte values the last 8 are dropped, the rest give each symbol 8 times.
    std::vector<int> seen(31, 0);
    unsigned next = 0;
    S all;
    for (int n = 0; n < 31; ++n) { // 31 * 8 = 248 symbols
        CHECK(p.generate(countingBytes, &next));
        const S t = shown(p);
        all += t.substr(0, 3) + t.substr(4, 3) + t.substr(8, 2); // eight of the nine
        next = unsigned((n + 1) * 8);
    }
    for (size_t i = 0; i < all.size(); ++i) ++seen[alphabet.find(all[i])];
    for (int k = 0; k < 31; ++k) CHECK(seen[size_t(k)] == 8);
    next = 248;
    CHECK(p.generate(countingBytes, &next) && shown(p) == "abc-def-ghj"); // 248 to 255 skipped
    CHECK(!p.generate(brokenBytes, 0) && !p.isSet() && shown(p).empty());
    CHECK(!p.generate(noBytes, 0) && !p.isSet());
}

static void testEntry()
{
    auth::Password p;
    CHECK(!matches(p, "") && !matches(p, S(9, '\0')) && !matches(p, "abcdefghj")); // none set
    CHECK(p.generate(fixedBytes, 0) && shown(p) == "abc-def-ghj");
    const char *good[] = {"abcdefghj", "abc-def-ghj", "abc-defghj", "abcdef-ghj", "ABCDEFGHJ",
                          "ABC-DEF-GHJ", "aBc-DeF-gHj"};
    for (const char *g : good) CHECK(matches(p, g));
    const S bad[] = {
        "", "a", "abcdefgh", "abcdefghjk", "abc-def-gh", "abc-def-ghjk", "abcdefghk", "bbcdefghj",
        " abcdefghj", "abcdefghj ", "abc def ghj", "abc\tdefghj", "abcdefgh ", "ab-cdefghj",
        "abcd-efghj", "abc--defghj", "-abcdefghj", "abcdefghj-", "abc-def-ghj-", "abc_def_ghj",
        "abc\xe2\x80\x90" "defghj", "abc\xe2\x88\x92" "defghj", "\xd0\xb0" "bcdefghj",
        "\xef\xbd\x81" "bcdefghj", S("abcdefghj\0", 10), S("abcdefgh\0", 9), S(32, 'a'),
        "abcdefghj\n", "ABC-DEF-GHI"};
    for (const S &b : bad) CHECK(!matches(p, b));
    // Every single changed character is noticed, at every place.
    const S right = "abcdefghj";
    for (size_t i = 0; i < right.size(); ++i)
        for (int c = 0; c < 256; ++c) {
            S e = right;
            e[i] = char(c);
            const bool same = c == right[i] || c == right[i] - 'a' + 'A';
            CHECK(matches(p, e) == same);
        }
    CHECK(!p.matches(0, 0));
    p.clear();
    CHECK(!matches(p, "abcdefghj") && shown(p).empty());
}

static void testRateLimiter()
{
    auth::RateLimiter r;
    uint64_t t = 5000;
    // wait after the n-th wrong password in a row
    const unsigned want[] = {0, 0, 0, 1, 2, 4, 8, 16, 32, 60, 60, 60, 60, 60, 60,
                             60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60, 60};
    for (unsigned n = 1; n <= 30; ++n) {
        CHECK(r.waitSeconds(t) == 0);
        const bool stop = r.failed(t);
        CHECK(stop == (n >= 30));
        CHECK(r.waitSeconds(t) == want[n - 1]);
        if (want[n - 1]) {
            // during the wait: the seconds left, rounded up, and asking changes nothing
            CHECK(r.waitSeconds(t + 1) == want[n - 1]);
            CHECK(r.waitSeconds(t + uint64_t(want[n - 1]) * 1000 - 1) == 1);
            CHECK(r.waitSeconds(t + uint64_t(want[n - 1]) * 1000) == 0);
        }
        t += uint64_t(want[n - 1]) * 1000;
    }
    r.reset();
    CHECK(r.waitSeconds(t) == 0);
    for (int i = 0; i < 3; ++i) CHECK(!r.failed(t) && r.waitSeconds(t) == 0);
}

// The modules and the link, as records of what was asked of them.
struct Fake : Actions {
    std::vector<S> sent;
    std::vector<S> calls; // every call that reaches capture, input or text
    std::vector<S> logs;
    int shutdowns = 0, drops = 0, changes = 0;
    bool listening = false, listenFails = false, inputFails = false, textRefuses = false;
    bool textDoneAtOnce = false;
    std::vector<CaptureStart> capture; // results of the next starts; Started when empty
    int mode = 0, reason = 0;
    Control *logic = 0;

    bool listen() override { listening = !listenFails; return listening; }
    void shutdown() override { listening = false; ++shutdowns; }
    void toNet(const uint8_t *d, size_t n) override { sent.push_back(S(reinterpret_cast<const char *>(d), n)); }
    void dropLink() override { ++drops; }
    CaptureStart startCapture(int *why) override
    {
        calls.push_back("startCapture");
        *why = 1;
        if (capture.empty()) return CaptureStart::Started;
        const CaptureStart r = capture.front();
        capture.erase(capture.begin());
        return r;
    }
    void stopCapture() override { calls.push_back("stopCapture"); }
    void setScale(int p) override { calls.push_back("scale " + std::to_string(p)); }
    void acknowledge(uint32_t n) override { calls.push_back("ack " + std::to_string(n)); }
    bool openInput() override { calls.push_back("openInput"); return !inputFails; }
    void closeInput() override { calls.push_back("closeInput"); }
    void touch(int c, int p, int, int) override { calls.push_back("touch " + std::to_string(c) + " " + std::to_string(p)); }
    void key(int k, int a, int) override { calls.push_back("key " + std::to_string(k) + " " + std::to_string(a)); }
    void openText(bool force) override { calls.push_back("openText"); mode = force; reason = force; }
    void closeText() override { calls.push_back("closeText"); }
    bool typeText(const uint8_t *d, size_t n) override
    {
        if (textRefuses) return false;
        calls.push_back("text " + S(reinterpret_cast<const char *>(d), n));
        if (textDoneAtOnce) logic->textDone();
        return true;
    }
    void setOrientation(int o) override { calls.push_back("orientation " + std::to_string(o)); }
    protocol::PhoneStatus readStatus(const char *, bool restart) override
    {
        calls.push_back(restart ? "status restart" : "status");
        return protocol::PhoneStatus();
    }
    void resetText() override
    {
        calls.push_back("resetText");
        if (mode) { mode = 0; reason = 0; logic->textModeChanged(); }
    }
    void setTextForceAscii(bool f) override { mode = f; reason = f; logic->textModeChanged(); }
    void textMode(int *m, int *r) override { *m = mode; *r = reason; }
    void log(LogEvent e, const protocol::PeerAddress *peer, uint32_t a, uint32_t b) override
    {
        char line[160];
        protocol::formatLogLine(e, peer, a, b, line, sizeof line);
        logs.push_back(line);
    }
    void changed() override { ++changes; }

    bool logged(const S &start) const
    {
        for (const S &l : logs) if (l.compare(0, start.size(), start) == 0) return true;
        return false;
    }
    int count(const S &call) const { int n = 0; for (const S &c : calls) n += c == call; return n; }
};

static const S kConnected("\xC1\x00\x0a" "192.0.2.20", 13);
static const S kGone("\xC2", 1), kClose("\xC3", 1);
static const S kOk("\x81\x00", 2), kWrong("\x81\x01", 2), kBadVersion("\x81\x04", 2);
static const S kByeStopped("\x85\x00", 2), kByeError("\x85\x01", 2), kByeDown("\x85\x02", 2);
static const S kTouch("\x02\x01\x00\x00\x01\x00\x01", 7);
static const S kEnter("\x03\x01\x00\x00", 4);
static const S kAck("\x05\x00\x00\x00\x07", 5);
static const S kHalf("\x06\x32", 2);
static const S kReset("\x07", 1);
static S text(const S &t) { return S("\x04", 1) + char(t.size() >> 8) + char(t.size() & 255) + t; }
static S authMessage(const S &password, int version = 1)
{
    return S("\x01", 1) + char(version) + char(password.size()) + password;
}
static const S kAuth = authMessage("abc-def-ghj");
static const S kBadAuth = authMessage("zzzz-zzzz");

struct Rig {
    Fake f;
    Control c;
    uint64_t now = 100000;
    Rig() : c(f, fixedBytes, 0)
    {
        f.logic = &c;
        CHECK(c.start());
        c.accepted();
    }
    void in(const S &m) { c.record(u8(m), m.size(), now); }
    void announce() { in(kConnected); }
    void login() { announce(); in(kAuth); CHECK(c.connected()); forget(); }
    void forget() { f.sent.clear(); f.calls.clear(); f.logs.clear(); }
    bool released() const { return f.count("closeText") && f.count("closeInput") && f.count("stopCapture"); }
    bool endedWith(const S &bye) const
    {
        return f.sent.size() >= 2 && f.sent[f.sent.size() - 2] == bye && f.sent.back() == kClose;
    }
};

static void testStartStop()
{
    Fake f;
    Control c(f, fixedBytes, 0);
    f.logic = &c;
    char pw[auth::kShownChars + 1];
    c.password(pw);
    CHECK(!c.running() && !pw[0] && !f.listening);
    // nothing is looked at while the server is stopped
    c.record(u8(kConnected), kConnected.size(), 1);
    CHECK(f.sent.empty() && f.logs.empty());
    f.listenFails = true;
    CHECK(!c.start() && !c.running());
    c.password(pw);
    CHECK(!pw[0]);
    f.listenFails = false;
    CHECK(c.start() && c.running() && f.listening && f.changes == 1);
    c.password(pw);
    CHECK(S(pw) == "abc-def-ghj" && f.logged("server-started"));
    c.stop(StopRequested);
    c.password(pw);
    CHECK(!c.running() && !pw[0] && f.shutdowns == 1 && f.logged("server-stopped reason=1"));
    c.stop(StopRequested);
    CHECK(f.shutdowns == 1);

    Control n(f, noBytes, 0);
    CHECK(!n.start() && !n.running());

    Rig g;
    g.login();
    CHECK(g.c.connected() && S(g.c.peer()) == "192.0.2.20");
    g.c.stop(StopRequested);
    CHECK(g.endedWith(kByeStopped) && g.released() && !g.c.connected() && S(g.c.peer()).empty());
    Rig h;
    h.login();
    h.c.stop(StopShuttingDown);
    CHECK(h.endedWith(kByeDown) && h.released());
}

static void testLogin()
{
    Rig g;
    g.announce();
    CHECK(g.f.sent.empty() && g.f.calls.empty() && !g.c.connected());
    CHECK(g.f.logged("client-connected peer=192.0.2.20 flags=0"));
    CHECK(g.c.recordLimit() == 64);
    g.in(kAuth);
    CHECK(g.c.connected() && g.c.recordLimit() == 8192 && g.f.logged("auth-ok"));
    CHECK(g.f.sent.size() == 2 && g.f.sent[0] == kOk && g.f.sent[1] == S("\x83\x00\x00", 3));
    CHECK(g.f.calls == (std::vector<S>{"openText", "startCapture", "openInput"}));
    g.in(kGone);
    CHECK(!g.c.connected() && g.released() && g.f.logged("client-gone peer=192.0.2.20"));
    CHECK(g.c.recordLimit() == 64);

    Rig v;
    v.announce();
    v.in(authMessage("abc-def-ghj", 2));
    CHECK(v.f.sent == (std::vector<S>{kBadVersion, kClose}) && v.f.calls.empty());
    CHECK(v.f.logged("auth-bad-version version=2"));
    v.in(kGone);
    v.announce();
    v.in(kAuth);
    CHECK(v.c.connected()); // a wrong version is not a failed attempt
}

// Failed attempts through the state machine, with the clock.
static void testRateLimitAndStop()
{
    Rig g;
    auto attempt = [&](const S &auth) {
        g.forget();
        g.announce();
        g.in(auth);
        const S result = g.f.sent.empty() ? S() : g.f.sent[0];
        CHECK(g.f.sent.size() >= 2 && g.f.sent[1] == kClose && g.f.calls.empty());
        if (g.c.running()) g.in(kGone);
        return result;
    };
    for (int i = 0; i < 3; ++i) CHECK(attempt(kBadAuth) == kWrong);
    CHECK(attempt(kBadAuth) == kWrong);
    // during the wait: the right password is not looked at either, and it does not count
    CHECK(attempt(kAuth) == S("\x81\x02\x00\x01", 4));
    CHECK(g.f.logged("auth-rate-limited wait_s=1"));
    g.now += 999;
    CHECK(attempt(kBadAuth) == S("\x81\x02\x00\x01", 4));
    g.now += 1;
    CHECK(attempt(kBadAuth) == kWrong); // the fifth: 2 s
    CHECK(attempt(kBadAuth) == S("\x81\x02\x00\x02", 4));
    g.now += 2000;
    // success resets
    g.forget();
    g.announce();
    g.in(kAuth);
    CHECK(g.c.connected());
    g.in(kGone);
    for (int i = 0; i < 3; ++i) CHECK(attempt(kBadAuth) == kWrong);
    g.in(kConnected);
    g.in(kAuth);
    CHECK(g.c.connected());
    g.in(kGone);

    // 30 in a row: the server stops, says why, and a new start gives a new life
    for (int i = 1; i <= 30; ++i) {
        CHECK(g.c.running());
        CHECK(attempt(kBadAuth) == kWrong);
        g.now += 60000;
    }
    char pw[auth::kShownChars + 1];
    g.c.password(pw);
    CHECK(!g.c.running() && g.c.stopReason() == StopTooManyFailures && !pw[0] && g.f.shutdowns == 1);
    CHECK(g.f.logged("server-stopped reason=2"));
    CHECK(g.c.start() && g.c.stopReason() == StopNone);
    g.c.accepted();
    g.forget();
    g.announce();
    g.in(kAuth);
    CHECK(g.c.connected());
}

enum Where { kIdle, kAnnounced, kRefused, kLive, kEnding, kWheres };

static void go(Rig &g, Where w)
{
    if (w == kAnnounced) g.announce();
    if (w == kRefused) { g.announce(); g.in(kBadAuth); }
    if (w == kLive) g.login();
    if (w == kEnding) { g.login(); g.in(kConnected); CHECK(!g.c.connected()); }
    g.forget();
}

// Every type byte in every state.
static void testEveryMessageInEveryState()
{
    for (int w = 0; w < kWheres; ++w) {
        for (int type = 0; type < 256; ++type) {
            S m(1, char(type));
            switch (type) {
            case 0x01: m = kAuth; break;
            case 0x02: m = kTouch; break;
            case 0x03: m = kEnter; break;
            case 0x04: m = text("a"); break;
            case 0x05: m = kAck; break;
            case 0x06: m = kHalf; break;
            case 0x07: m = kReset; break;
            case 0x08: m = S("\x08\x02", 2); break;
            case 0x09: m = S("\x09\x01", 2); break;
            case 0x81: m = kOk; break;
            case 0x82: m = S("\x82\x00\x00\x00\x01\x00\x01\x00\x01\xFF\xD8\xFF\xD9", 13); break;
            case 0x83: m = S("\x83\x00\x00", 3); break;
            case 0x84: m = S("\x84\x00\x01", 3); break;
            case 0x85: m = kByeStopped; break;
            case 0xC1: m = kConnected; break;
            default: break;
            }
            Rig g;
            go(g, Where(w));
            g.in(m);
            const bool gone = type == 0xC2;
            const bool input = type >= 0x02 && type <= 0x09;
            // What is allowed; everything else ends the client.
            const bool allowed = gone || (w == kIdle && type == 0xC1) || (w == kAnnounced && type == 0x01)
                || (w == kLive && input) || w == kEnding;
            if (!allowed) {
                CHECK(g.endedWith(kByeError) && g.f.logged("protocol-error") && !g.c.connected());
                CHECK(w == kLive ? g.released() : g.f.calls.empty());
            } else if (w == kLive && input) {
                CHECK(g.c.connected() && !g.f.logged("protocol-error"));
                CHECK(type == 0x07 || g.f.calls.size() == 1);
            } else if (w == kLive) { // gone
                CHECK(!g.c.connected() && g.released() && g.f.sent.empty());
            } else if (w == kAnnounced && type == 0x01) {
                CHECK(g.c.connected() && g.f.calls.size() == 3);
            } else {
                // Idle, Refused, Ending: nothing reaches capture, input or text.
                CHECK(g.f.calls.empty() && g.f.sent.empty() && !g.c.connected());
            }
            // Nothing but a good AUTH after CLIENT_CONNECTED leads to the modules.
            if (w != kLive && !(w == kAnnounced && type == 0x01)) CHECK(g.f.calls.empty() || g.released());
        }
    }
    // malformed and oversize messages, before and after the password
    const S junk[] = {S("\x02\x0b\x00\x00\x00\x00\x00", 7), S("\x04\x00\x01\x1f", 4), S("\x04\x00\x02\xc2\x85", 5),
                      S("\x06\x21", 2), S("\x07\x00", 2), S("\x99", 1), S(100, '\x04'), S("\xC1\x00\x01x", 4)};
    for (int w = 0; w < kEnding; ++w)
        for (const S &m : junk) {
            Rig g;
            go(g, Where(w));
            g.in(m);
            CHECK(g.endedWith(kByeError) && !g.c.connected());
        }
    Rig r;
    r.login();
    r.c.badRecord(9000);
    CHECK(r.endedWith(kByeError) && r.released() && r.f.drops == 1 && r.f.logged("record-rejected length=9000"));
    Rig q;
    q.announce();
    q.c.badRecord(65);
    CHECK(q.endedWith(kByeError) && q.f.drops == 1 && q.f.calls.empty());
    Rig i;
    i.c.badRecord(0);
    CHECK(i.f.drops == 1 && i.f.sent.empty());
    // after an end here, what was still on the way changes nothing, and a new client is served
    Rig g;
    go(g, kEnding);
    g.in(kTouch);
    g.in(text("zz"));
    CHECK(g.f.calls.empty() && g.f.sent.empty() && g.c.recordLimit() == 8192);
    g.announce();
    g.in(kAuth);
    CHECK(g.c.connected());
}

static void testTimeoutAndRate()
{
    Rig g;
    CHECK(g.c.deadline() == 0);
    g.announce();
    CHECK(g.c.deadline() == g.now + kAuthTimeoutMs);
    g.c.tick(g.now + kAuthTimeoutMs - 1);
    CHECK(g.f.sent.empty());
    g.c.tick(g.now + kAuthTimeoutMs);
    CHECK(g.endedWith(kByeError) && g.f.logged("auth-timeout") && g.c.deadline() == 0);
    g.forget();
    g.in(kAuth);
    CHECK(g.f.sent.empty() && g.f.calls.empty()); // too late

    Rig h;
    h.login();
    CHECK(h.c.deadline() == 0); // nothing to wake up for in a session
    for (unsigned n = 0; n < protocol::kMaxInputMessagesPerSecond; ++n) h.in(kTouch);
    CHECK(h.c.connected());
    h.now += 1000;
    for (unsigned n = 0; n < protocol::kMaxInputMessagesPerSecond; ++n) h.in(kAck);
    CHECK(h.c.connected());
    h.forget();
    h.in(kTouch);
    CHECK(!h.c.connected() && h.endedWith(kByeError) && h.released() && h.f.count("touch 1 0") == 0);
    CHECK(h.f.logged("input-rate-exceeded messages=2001"));

    // the window slides: no burst across a border
    Rig w;
    w.login();
    w.now += 900;
    for (unsigned n = 0; n < 1500; ++n) w.in(kTouch);
    w.now += 200;
    for (unsigned n = 0; n < 500; ++n) w.in(kTouch);
    CHECK(w.c.connected());
    w.in(kTouch);
    CHECK(!w.c.connected());
}

static std::vector<S> typed(const Fake &f)
{
    std::vector<S> out;
    for (const S &c : f.calls)
        if (c.compare(0, 4, "text") == 0 || c.compare(0, 3, "key") == 0) out.push_back(c);
    return out;
}

static void testKeyOrder()
{
    Rig g;
    g.login();
    g.in(kEnter);
    CHECK(typed(g.f) == (std::vector<S>{"key 1 0"})); // nothing before it: at once
    g.forget();
    g.in(text("one"));
    g.in(text("two")); // the module queues texts itself
    g.in(kEnter);
    g.in(text("three"));
    g.in(S("\x03\x02\x00\x00", 4));
    g.in(kTouch); // touches are not held
    CHECK(typed(g.f) == (std::vector<S>{"text one", "text two"}) && g.f.count("touch 1 0") == 1);
    g.c.textDone();
    CHECK(typed(g.f).size() == 2);
    g.c.textDone();
    CHECK(typed(g.f) == (std::vector<S>{"text one", "text two", "key 1 0", "text three"}));
    g.c.textDone();
    CHECK(typed(g.f).back() == "key 2 0" && typed(g.f).size() == 5);

    // a text that is done within the call, and one that is refused
    Rig h;
    h.login();
    h.f.textDoneAtOnce = true;
    h.in(text("x"));
    h.in(kEnter);
    CHECK(typed(h.f) == (std::vector<S>{"text x", "key 1 0"}));
    h.f.textDoneAtOnce = false;
    h.f.textRefuses = true;
    h.forget();
    h.in(text("\xc3\xa9t\xc3\xa9"));
    CHECK(h.f.sent == (std::vector<S>{S("\x84\x00\x03", 3)}));
    h.in(kEnter);
    CHECK(typed(h.f) == (std::vector<S>{"key 1 0"}));

    // at most eight texts wait behind a key
    Rig t;
    t.login();
    t.in(text("a"));
    t.in(kEnter);
    for (int i = 0; i < 8; ++i) t.in(text("b"));
    CHECK(t.f.sent.empty());
    t.in(text("cde"));
    CHECK(t.f.sent == (std::vector<S>{S("\x84\x00\x03", 3)}) && t.c.connected());

    // the refusal is logged once a second at most, with no text in the line
    {
        size_t lines = 0;
        for (const S &l : t.f.logs) lines += l.compare(0, 12, "text-refused") == 0;
        CHECK(lines == 1 && t.f.logged("text-refused reason=2"));
        t.in(text("cde"));
        t.in(text("cde"));
        lines = 0;
        for (const S &l : t.f.logs) lines += l.compare(0, 12, "text-refused") == 0;
        CHECK(lines == 1);
        t.now += 1000;
        t.in(text("cde"));
        lines = 0;
        for (const S &l : t.f.logs) lines += l.compare(0, 12, "text-refused") == 0;
        CHECK(lines == 2);
        for (const S &l : t.f.logs) CHECK(l.find("cde") == S::npos);
    }

    // what waits is dropped with the client
    Rig d;
    d.login();
    d.in(text("a"));
    d.in(kEnter);
    d.in(kGone);
    d.forget();
    d.c.textDone();
    d.login();
    d.in(kEnter);
    CHECK(typed(d.f) == (std::vector<S>{"key 1 0"}));

    Rig m;
    m.login();
    m.in(text("a"));
    for (size_t i = 0; i < kMaxHeld; ++i) {
        if (i % 1000 == 0) m.now += 1000;
        m.in(kEnter);
    }
    CHECK(m.c.connected());
    m.now += 1000;
    m.in(kEnter);
    CHECK(!m.c.connected() && m.released());
}

static void testModules()
{
    Rig g;
    g.login();
    g.in(kHalf);
    g.in(kAck);
    CHECK(g.f.count("scale 50") == 1 && g.f.count("ack 7") == 1);
    const uint8_t jpeg[] = {0xFF, 0xD8, 0xFF, 0xD9};
    g.c.frame(3, 360, 800, jpeg, sizeof jpeg);
    CHECK(g.f.sent.back() == S("\x82\x00\x00\x00\x03\x01\x68\x03\x20\xFF\xD8\xFF\xD9", 13));
    g.c.textRejected(5);
    CHECK(g.f.sent.back() == S("\x84\x00\x05", 3));
    g.in(kGone);
    g.forget();
    g.c.frame(4, 360, 800, jpeg, sizeof jpeg);
    g.c.textRejected(5);
    g.c.textModeChanged();
    g.c.moduleFailed(ModuleInput, 5);
    CHECK(g.f.sent.empty() && g.f.calls.empty());

    // ORIENTATION reaches the module and nothing is answered
    Rig o;
    o.login();
    o.forget();
    o.in(S("\x08\x01", 2));
    CHECK(o.f.sent.empty() && o.f.count("orientation 1") == 1);

    // REQ-FUNC-005: status on sends one reading at once, then one every two seconds until off
    {
        Rig u;
        u.in(S("\x09\x01", 2)); // before the login: the client is ended
        CHECK(u.f.count("status restart") == 0);
        Rig s;
        s.login();
        s.forget();
        CHECK(s.c.deadline() == 0);
        s.in(S("\x09\x01", 2));
        CHECK(s.f.sent.size() == 1 && s.f.sent[0].size() == protocol::kStatusBytes && s.f.sent[0][0] == '\x86');
        CHECK(s.f.count("status restart") == 1 && s.f.logged("status-started"));
        CHECK(s.c.deadline() == s.now + 2000);
        s.in(S("\x09\x01", 2));
        CHECK(s.f.sent.size() == 1);
        s.now += 1999;
        s.c.tick(s.now);
        CHECK(s.f.sent.size() == 1);
        s.now += 1;
        s.c.tick(s.now);
        CHECK(s.f.sent.size() == 2 && s.f.count("status") == 1);
        s.in(S("\x09\x00", 2));
        CHECK(s.c.deadline() == 0 && s.f.logged("status-stopped"));
        s.now += 5000;
        s.c.tick(s.now);
        CHECK(s.f.sent.size() == 2);
        // switching fast reads once in two seconds and logs at most one pair a second
        s.forget();
        for (int i = 0; i < 100; ++i) {
            s.in(S("\x09\x01", 2));
            s.in(S("\x09\x00", 2));
        }
        CHECK(s.f.sent.size() == 1);
        unsigned lines = 0;
        for (size_t i = 0; i < s.f.logs.size(); ++i) lines += s.f.logs[i].find("status-") == 0;
        CHECK(lines == 2);
        // nothing after the client left
        s.in(S("\x09\x01", 2));
        s.in(kGone);
        CHECK(s.c.deadline() == 0);
        s.forget();
        s.now += 5000;
        s.c.tick(s.now);
        CHECK(s.f.sent.empty());
        Rig v; // nor after a stop on the phone
        v.login();
        v.in(S("\x09\x01", 2));
        v.c.stop(StopRequested);
        CHECK(v.c.deadline() == 0);
    }

    // TEXT_RESET is answered once, changed or not
    Rig r;
    r.login();
    r.in(kReset);
    CHECK(r.f.sent == (std::vector<S>{S("\x83\x00\x00", 3)}));
    r.f.mode = 1;
    r.f.reason = 2;
    r.forget();
    r.in(kReset);
    CHECK(r.f.sent == (std::vector<S>{S("\x83\x00\x00", 3)}) && r.f.count("resetText") == 1);

    // the forced setting reaches a running session and the next one
    Rig a;
    a.login();
    a.c.setForceAscii(true);
    CHECK(a.f.sent == (std::vector<S>{S("\x83\x01\x01", 3)}) && a.c.textMode() == 1 && a.c.forceAscii());
    a.in(kGone);
    CHECK(a.c.textMode() == 1);
    a.announce();
    a.forget();
    a.in(kAuth);
    CHECK(a.f.sent.back() == S("\x83\x01\x01", 3));

    for (int module = ModuleCapture; module <= ModuleText; ++module) {
        Rig f;
        f.login();
        f.c.moduleFailed(Module(module), 7);
        CHECK(f.endedWith(kByeDown) && f.released() && f.c.running() && !f.c.connected());
        CHECK(f.f.logged("session-failed module=" + std::to_string(module) + " reason=7"));
    }
    Rig i;
    i.f.inputFails = true;
    i.announce();
    i.in(kAuth);
    CHECK(!i.c.connected() && i.endedWith(kByeDown) && i.released());

    Rig p;
    p.f.capture = {CaptureStart::Failed};
    p.announce();
    p.in(kAuth);
    CHECK(!p.c.connected() && p.endedWith(kByeDown) && p.released() && p.f.count("openInput") == 0);

    // a display that is not ready is tried again
    Rig q;
    q.f.capture = {CaptureStart::NotReady, CaptureStart::NotReady};
    q.announce();
    q.in(kAuth);
    CHECK(q.c.connected() && q.f.count("openInput") == 0 && q.c.deadline() == q.now + kCaptureRetryMs);
    q.c.tick(q.now += kCaptureRetryMs);
    q.c.tick(q.now += kCaptureRetryMs);
    CHECK(q.c.connected() && q.f.count("startCapture") == 3 && q.f.count("openInput") == 1 && q.c.deadline() == 0);
    int modes = 0;
    for (const S &m : q.f.sent) modes += m == S("\x83\x00\x00", 3);
    CHECK(modes == 1);

    Rig s;
    s.f.capture.assign(10, CaptureStart::NotReady);
    s.announce();
    s.in(kAuth);
    for (int n = 0; n < 10; ++n) s.c.tick(s.now += kCaptureRetryMs);
    CHECK(!s.c.connected() && s.f.count("startCapture") == int(kCaptureAttempts) && s.released());

    Rig l;
    l.login();
    l.c.disconnected();
    CHECK(!l.c.connected() && l.released());
}

int main()
{
    testAlphabet();
    testEntry();
    testRateLimiter();
    testStartStop();
    testLogin();
    testRateLimitAndStop();
    testEveryMessageInEveryState();
    testTimeoutAndRate();
    testKeyOrder();
    testModules();
    std::printf("Totals: %ld passed, %ld failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
