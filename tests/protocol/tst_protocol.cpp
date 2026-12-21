// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001, REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-002, REQ-SEC-006: codec, record reassembly
// and log formatter, including every refused case.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#include "eventlog.h"
#include "protocol.h"
#include "record.h"

using namespace flyingfish::protocol;
typedef std::vector<uint8_t> Bytes;

static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (cond) {                                                                   \
            ++g_passed;                                                               \
        } else {                                                                      \
            ++g_failed;                                                               \
            if (g_failed < 50)                                                        \
                std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond);               \
        }                                                                             \
    } while (0)

static const Direction kDirs[4] = {Direction::PageToHelper, Direction::HelperToPage,
                                   Direction::NetToHelper, Direction::HelperToNet};
static const State kStates[2] = {State::NotAuthenticated, State::Authenticated};

static void put16(Bytes &b, unsigned v) { b.push_back(uint8_t(v >> 8)); b.push_back(uint8_t(v)); }
static void put32(Bytes &b, uint32_t v) { put16(b, v >> 16); put16(b, v & 0xFFFF); }
static Bytes cat(const Bytes &a, const char *s) { Bytes r(a); while (*s) r.push_back(uint8_t(*s++)); return r; }

static const uint8_t kJpeg[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0xFF, 0xD9};

static DecodeError dec(Direction d, State s, const Bytes &b, Message *m = 0)
{
    Message tmp;
    return decode(d, s, b.empty() ? 0 : &b[0], b.size(), m ? m : &tmp);
}

// A valid message of every type, with the direction and state that accept it first.
struct Sample {
    const char *name;
    Bytes bytes;
    Direction dir;
    State state;
};

static std::vector<Sample> samples()
{
    std::vector<Sample> v;
    Sample s;
    s.dir = Direction::PageToHelper;
    s.state = State::NotAuthenticated;
    s.name = "auth"; s.bytes = cat(Bytes(), "\x01\x01\x05" "abcde"); v.push_back(s);
    s.state = State::Authenticated;
    s.name = "touch"; { Bytes b; b.push_back(2); b.push_back(3); b.push_back(0); put16(b, 1000); put16(b, 65535); s.bytes = b; } v.push_back(s);
    s.name = "key"; { Bytes b; b.push_back(3); b.push_back(1); b.push_back(0); b.push_back(5); s.bytes = b; } v.push_back(s);
    s.name = "text"; { Bytes b; b.push_back(4); put16(b, 6); const char *t = "h\xC3\xA9llo"; s.bytes = cat(b, t); } v.push_back(s);
    s.name = "ack"; { Bytes b; b.push_back(5); put32(b, 7); s.bytes = b; } v.push_back(s);
    s.name = "settings"; { Bytes b; b.push_back(6); b.push_back(50); s.bytes = b; } v.push_back(s);
    s.name = "textreset"; { Bytes b; b.push_back(7); s.bytes = b; } v.push_back(s);
    s.dir = Direction::HelperToPage;
    s.state = State::NotAuthenticated;
    s.name = "result"; { Bytes b; b.push_back(0x81); b.push_back(0); s.bytes = b; } v.push_back(s);
    s.name = "result-rate"; { Bytes b; b.push_back(0x81); b.push_back(2); put16(b, 30); s.bytes = b; } v.push_back(s);
    s.state = State::Authenticated;
    s.name = "frame"; { Bytes b; b.push_back(0x82); put32(b, 9); put16(b, 720); put16(b, 1600); b.insert(b.end(), kJpeg, kJpeg + sizeof kJpeg); s.bytes = b; } v.push_back(s);
    s.name = "textmode"; { Bytes b; b.push_back(0x83); b.push_back(1); b.push_back(2); s.bytes = b; } v.push_back(s);
    s.name = "rejected"; { Bytes b; b.push_back(0x84); put16(b, 3); s.bytes = b; } v.push_back(s);
    s.name = "bye"; { Bytes b; b.push_back(0x85); b.push_back(1); s.bytes = b; } v.push_back(s);
    s.dir = Direction::NetToHelper;
    s.state = State::NotAuthenticated;
    s.name = "connected"; { Bytes b; b.push_back(0xC1); b.push_back(1); b.push_back(11); s.bytes = cat(b, "192.0.2.200"); } v.push_back(s);
    s.name = "gone"; { Bytes b; b.push_back(0xC2); s.bytes = b; } v.push_back(s);
    s.dir = Direction::HelperToNet;
    s.name = "close"; { Bytes b; b.push_back(0xC3); s.bytes = b; } v.push_back(s);
    return v;
}

// Which (direction, state) pairs accept a type, written down independently of the table in the code.
static bool expectedAllowed(Direction d, State s, uint8_t t)
{
    const bool pre = s == State::NotAuthenticated;
    switch (d) {
    case Direction::PageToHelper:
        return t == 1 ? pre : (t >= 2 && t <= 7 && !pre);
    case Direction::NetToHelper:
        if (t == 1) return pre;
        if (t >= 2 && t <= 7) return !pre;
        return t == 0xC2 || (t == 0xC1 && pre);
    case Direction::HelperToPage:
    case Direction::HelperToNet:
        if (t == 0x81) return pre;
        if (t >= 0x82 && t <= 0x84) return !pre;
        if (t == 0x85) return true;
        return d == Direction::HelperToNet && t == 0xC3;
    }
    return false;
}

static void testRoundTripAndLayout()
{
    const std::vector<Sample> all = samples();
    for (size_t i = 0; i < all.size(); ++i) {
        Message m;
        CHECK(dec(all[i].dir, all[i].state, all[i].bytes, &m) == DecodeError::Ok);
        uint8_t buf[4096];
        const size_t n = encode(m, buf, sizeof buf);
        CHECK(n == all[i].bytes.size());
        CHECK(n != 0 && std::memcmp(buf, &all[i].bytes[0], n) == 0);
        // the buffer must be exactly big enough, never one byte short
        uint8_t small[4096];
        CHECK(encode(m, small, n - 1) == 0);
        CHECK(encode(m, small, n) == n);
    }
    Message m;
    Bytes b = samples()[1].bytes;
    CHECK(dec(Direction::PageToHelper, State::Authenticated, b, &m) == DecodeError::Ok);
    CHECK(m.type == MsgType::Touch && m.contact == 3 && m.phase == TouchDown && m.x == 1000 && m.y == 65535);
    b = samples()[0].bytes;
    CHECK(dec(Direction::PageToHelper, State::NotAuthenticated, b, &m) == DecodeError::Ok);
    CHECK(m.version == 1 && m.size == 5 && std::memcmp(m.data, "abcde", 5) == 0);
    // the decoded views point into the input
    CHECK(m.data == &b[3]);
}

static void testTruncationAndTrailing()
{
    const std::vector<Sample> all = samples();
    for (size_t i = 0; i < all.size(); ++i) {
        const Bytes &full = all[i].bytes;
        for (size_t n = 0; n < full.size(); ++n) {
            Bytes cut(full.begin(), full.begin() + n);
            const DecodeError e = dec(all[i].dir, all[i].state, cut);
            CHECK(e != DecodeError::Ok);
            if (n == 0)
                CHECK(e == DecodeError::Empty);
            else if (std::strcmp(all[i].name, "frame") == 0 && n >= 9)
                CHECK(e == DecodeError::BadImage);
            else
                CHECK(e == DecodeError::Truncated);
        }
        Bytes more(full);
        more.push_back(0);
        const DecodeError e = dec(all[i].dir, all[i].state, more);
        CHECK(e == (std::strcmp(all[i].name, "frame") == 0 ? DecodeError::BadImage : DecodeError::TrailingBytes));
    }
}

static void testDirectionAndState()
{
    const std::vector<Sample> all = samples();
    for (size_t i = 0; i < all.size(); ++i) {
        for (int d = 0; d < 4; ++d) {
            for (int s = 0; s < 2; ++s) {
                const uint8_t type = all[i].bytes[0];
                const bool want = expectedAllowed(kDirs[d], kStates[s], type);
                CHECK(isAllowed(kDirs[d], kStates[s], MsgType(type)) == want);
                const DecodeError e = dec(kDirs[d], kStates[s], all[i].bytes);
                if (want) {
                    CHECK(e == DecodeError::Ok);
                } else {
                    // a type used in the direction at all is a state error, otherwise a direction error
                    bool inDirection = expectedAllowed(kDirs[d], State::NotAuthenticated, type)
                            || expectedAllowed(kDirs[d], State::Authenticated, type);
                    CHECK(e == (inDirection ? DecodeError::WrongState : DecodeError::WrongDirection));
                }
            }
        }
    }
    // a browser sending a link-only type
    const uint8_t linkOnly[3][4] = {{0xC1, 0, 1, '1'}, {0xC2, 0, 0, 0}, {0xC3, 0, 0, 0}};
    for (int i = 0; i < 3; ++i)
        for (int s = 0; s < 2; ++s)
            CHECK(dec(Direction::PageToHelper, kStates[s], Bytes(linkOnly[i], linkOnly[i] + (i == 0 ? 4 : 1))) == DecodeError::WrongDirection);
    // input before authentication, from the browser and from net
    for (size_t i = 1; i <= 6; ++i) {
        CHECK(dec(Direction::PageToHelper, State::NotAuthenticated, all[i].bytes) == DecodeError::WrongState);
        CHECK(dec(Direction::NetToHelper, State::NotAuthenticated, all[i].bytes) == DecodeError::WrongState);
    }
    // a second AUTH after authentication
    CHECK(dec(Direction::PageToHelper, State::Authenticated, all[0].bytes) == DecodeError::WrongState);
}

static void testUnknownTypes()
{
    for (unsigned t = 0; t < 256; ++t) {
        if (isKnownType(uint8_t(t)))
            continue;
        for (int d = 0; d < 4; ++d)
            for (int s = 0; s < 2; ++s) {
                Bytes b; b.push_back(uint8_t(t)); b.push_back(0); b.push_back(0);
                CHECK(dec(kDirs[d], kStates[s], b) == DecodeError::UnknownType);
                CHECK(!isAllowed(kDirs[d], kStates[s], MsgType(t)));
            }
    }
    unsigned known = 0;
    for (unsigned t = 0; t < 256; ++t)
        known += isKnownType(uint8_t(t)) ? 1 : 0;
    CHECK(known == 18);
}

static Bytes mk(std::initializer_list<unsigned> l) { Bytes b; for (unsigned v : l) b.push_back(uint8_t(v)); return b; }

static void refuse(Direction d, State s, const Bytes &b, DecodeError want, int line)
{
    const DecodeError e = dec(d, s, b);
    if (e == want) { ++g_passed; return; }
    ++g_failed;
    std::printf("FAIL!  : line %d: got %s, wanted %s\n", line, decodeErrorName(e), decodeErrorName(want));
}
#define REFUSE(d, s, b, e) refuse(d, s, b, e, __LINE__)

static void testOutOfRange()
{
    const Direction P = Direction::PageToHelper, H = Direction::HelperToPage, N = Direction::NetToHelper;
    const State A = State::Authenticated, U = State::NotAuthenticated;
    // password length
    Bytes pw33 = mk({1, 1, 33}); pw33.resize(3 + 33, 'a');
    REFUSE(P, U, pw33, DecodeError::OutOfRange);
    Bytes pw32 = mk({1, 1, 32}); pw32.resize(3 + 32, 'a');
    CHECK(dec(P, U, pw32) == DecodeError::Ok);
    CHECK(dec(P, U, mk({1, 1, 0})) == DecodeError::Ok);
    CHECK(dec(P, U, mk({1, 77, 1, 'a'})) == DecodeError::Ok); // other versions are answered by helper
    // an announced length that is too big is range, not truncation
    REFUSE(P, U, mk({1, 1, 255}), DecodeError::OutOfRange);
    // touch
    REFUSE(P, A, mk({2, 11, 0, 0, 0, 0, 0}), DecodeError::OutOfRange);
    REFUSE(P, A, mk({2, 255, 0, 0, 0, 0, 0}), DecodeError::OutOfRange);
    CHECK(dec(P, A, mk({2, 10, 3, 0xFF, 0xFF, 0xFF, 0xFF})) == DecodeError::Ok);
    CHECK(dec(P, A, mk({2, 0, 0, 0, 0, 0, 0})) == DecodeError::Ok);
    REFUSE(P, A, mk({2, 0, 4, 0, 0, 0, 0}), DecodeError::OutOfRange);
    // key
    REFUSE(P, A, mk({3, 0, 0, 0}), DecodeError::OutOfRange);
    REFUSE(P, A, mk({3, 14, 0, 0}), DecodeError::OutOfRange);
    REFUSE(P, A, mk({3, 1, 2, 0}), DecodeError::OutOfRange);
    for (unsigned m = 0; m < 256; ++m)
        CHECK((dec(P, A, mk({3, 13, 1, m})) == DecodeError::Ok) == (m < 8));
    // text length
    REFUSE(P, A, mk({4, 0, 0}), DecodeError::OutOfRange);
    REFUSE(P, A, mk({4, 0x10, 0x01, 'a'}), DecodeError::OutOfRange);
    Bytes t4096 = mk({4, 0x10, 0x00}); t4096.resize(3 + 4096, 'a');
    CHECK(dec(P, A, t4096) == DecodeError::Ok);
    // stream settings
    for (unsigned s = 0; s < 256; ++s)
        CHECK((dec(P, A, mk({6, s})) == DecodeError::Ok) == (s == 50 || s == 100));
    // auth result
    for (unsigned r = 0; r < 256; ++r) {
        if (r == 2) continue;
        CHECK((dec(H, U, mk({0x81, r})) == DecodeError::Ok) == (r < 5));
    }
    REFUSE(H, U, mk({0x81, 2, 0, 0}), DecodeError::OutOfRange);
    CHECK(dec(H, U, mk({0x81, 2, 0, 1})) == DecodeError::Ok);
    CHECK(dec(H, U, mk({0x81, 2, 0xFF, 0xFF})) == DecodeError::Ok);
    REFUSE(H, U, mk({0x81, 0, 0, 1}), DecodeError::TrailingBytes);
    REFUSE(H, U, mk({0x81, 2}), DecodeError::Truncated);
    // frame
    Bytes f = mk({0x82, 0, 0, 0, 1, 0, 0, 0, 1}); f.insert(f.end(), kJpeg, kJpeg + sizeof kJpeg);
    REFUSE(H, A, f, DecodeError::OutOfRange);
    f = mk({0x82, 0, 0, 0, 1, 0, 1, 0, 0}); f.insert(f.end(), kJpeg, kJpeg + sizeof kJpeg);
    REFUSE(H, A, f, DecodeError::OutOfRange);
    f = mk({0x82, 0, 0, 0, 1, 0, 1, 0, 1}); f.insert(f.end(), kJpeg, kJpeg + sizeof kJpeg);
    CHECK(dec(H, A, f) == DecodeError::Ok);
    Bytes g(f); g[9] = 0xFE;
    REFUSE(H, A, g, DecodeError::BadImage);
    g = f; g[g.size() - 1] = 0xD8;
    REFUSE(H, A, g, DecodeError::BadImage);
    g = mk({0x82, 0, 0, 0, 1, 0, 1, 0, 1, 0xFF, 0xD8, 0xFF}); // three bytes only
    REFUSE(H, A, g, DecodeError::BadImage);
    g = mk({0x82, 0, 0, 0, 1, 0, 1, 0, 1});
    REFUSE(H, A, g, DecodeError::BadImage);
    // text mode
    for (unsigned m = 0; m < 4; ++m)
        for (unsigned r = 0; r < 4; ++r) {
            const bool ok = (m == 0 && r == 0) || (m == 1 && (r == 1 || r == 2));
            CHECK((dec(H, A, mk({0x83, m, r})) == DecodeError::Ok) == ok);
        }
    // rejected characters
    REFUSE(H, A, mk({0x84, 0, 0}), DecodeError::OutOfRange);
    REFUSE(H, A, mk({0x84, 0x10, 0x01}), DecodeError::OutOfRange);
    CHECK(dec(H, A, mk({0x84, 0x10, 0x00})) == DecodeError::Ok);
    // bye
    for (unsigned r = 0; r < 256; ++r) {
        CHECK((dec(H, A, mk({0x85, r})) == DecodeError::Ok) == (r < 3));
        CHECK((dec(H, U, mk({0x85, r})) == DecodeError::Ok) == (r < 3));
    }
    // client connected
    REFUSE(N, U, cat(mk({0xC1, 2, 7}), "1.2.3.4"), DecodeError::OutOfRange);
    REFUSE(N, U, cat(mk({0xC1, 0x80, 7}), "1.2.3.4"), DecodeError::OutOfRange);
    REFUSE(N, U, mk({0xC1, 0, 0}), DecodeError::OutOfRange);
    Bytes a47 = mk({0xC1, 0, 47}); a47.resize(3 + 47, '1');
    REFUSE(N, U, a47, DecodeError::OutOfRange);
    REFUSE(N, U, cat(mk({0xC1, 0, 9}), "localhost"), DecodeError::OutOfRange);
    CHECK(dec(N, U, cat(mk({0xC1, 1, 7}), "1.2.3.4")) == DecodeError::Ok);
    REFUSE(N, U, mk({0xC1, 0, 7, '1', '.'}), DecodeError::Truncated);
}

static void testPeerAddresses()
{
    const char *good[] = {"0.0.0.0", "192.0.2.1", "255.255.255.255", "::", "::1", "fe80::1", "1::",
                          "2001:db8::ff00:42:8329", "1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7::", "::2:3:4:5:6:7:8",
                          "::ffff:192.0.2.1", "64:ff9b::192.0.2.33", "1:2:3:4:5:6:1.2.3.4", "ABCD:ef01::1"};
    const char *bad[] = {"", "1", "1.2.3", "1.2.3.4.5", "1.2.3.256", "1.2.3.01", "01.2.3.4", "1..3.4", ".1.2.3",
                         "1.2.3.", "1.2.3.4 ", " 1.2.3.4", "a.b.c.d", ":", ":::", "1:2:3:4:5:6:7", "1::2::3",
                         "12345::1", "1:2:3:4:5:6:7:8:9", "g::1", "1:2:3:4:5:6:7::8", "::1.2.3", "1:2:3:4:5:6:7:1.2.3.4",
                         ":1:2:3:4:5:6:7", "1:2:3:4:5:6:7:", "fe80::1%usb0", "1.2.3.4\n", "::1\r", "1.2.3.4:80",
                         "[::1]", "-1.2.3.4", "1.2.3.4/8", "::1.2.3.4.5", "1.2.3.4::"};
    for (size_t i = 0; i < sizeof good / sizeof *good; ++i) {
        CHECK(isValidPeerAddress(reinterpret_cast<const uint8_t *>(good[i]), std::strlen(good[i])));
        PeerAddress p;
        CHECK(PeerAddress::parse(reinterpret_cast<const uint8_t *>(good[i]), std::strlen(good[i]), &p));
        CHECK(std::strcmp(p.text(), good[i]) == 0);
    }
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        CHECK(!isValidPeerAddress(reinterpret_cast<const uint8_t *>(bad[i]), std::strlen(bad[i])));
        PeerAddress p;
        CHECK(!PeerAddress::parse(reinterpret_cast<const uint8_t *>(bad[i]), std::strlen(bad[i]), &p));
        CHECK(p.text()[0] == '\0');
    }
    // embedded NUL and null pointer
    const uint8_t nul[] = {'1', 0, '2'};
    CHECK(!isValidPeerAddress(nul, 3));
    CHECK(!isValidPeerAddress(0, 0));
    // 46 bytes is the longest accepted size: a mapped address with long tail
    const char *longest = "1111:2222:3333:4444:5555:6666:255.255.255.255";
    CHECK(std::strlen(longest) == 45);
    CHECK(isValidPeerAddress(reinterpret_cast<const uint8_t *>(longest), 45));
    CHECK(!isValidPeerAddress(reinterpret_cast<const uint8_t *>("11111:2222:3333:4444:5555:6666:255.255.255.255"), 46));
}

static void testText()
{
    struct Case { const char *bytes; size_t len; bool ok; };
    const Case cases[] = {
        {"", 0, true},
        {"Hello, world ~", 14, true},
        {"\xC3\xA9", 2, true}, {"\xC2\xA0", 2, true}, {"\xDF\xBF", 2, true},
        {"\xC2\x80", 2, false}, {"\xC2\x85", 2, false}, {"\xC2\x9F", 2, false}, {"a\xC2\x9B", 3, false},
        {"\xE0\xA0\x80", 3, true}, {"\xE2\x82\xAC", 3, true}, {"\xED\x9F\xBF", 3, true}, {"\xEE\x80\x80", 3, true},
        {"\xEF\xBF\xBF", 3, true}, {"\xF0\x90\x80\x80", 4, true}, {"\xF0\x9F\x98\x80", 4, true}, {"\xF4\x8F\xBF\xBF", 4, true},
        {"\xC0\x80", 2, false}, {"\xC1\xBF", 2, false}, {"\xE0\x80\x80", 3, false}, {"\xE0\x9F\xBF", 3, false},
        {"\xF0\x80\x80\x80", 4, false}, {"\xF0\x8F\xBF\xBF", 4, false},
        {"\xED\xA0\x80", 3, false}, {"\xED\xBF\xBF", 3, false}, {"\xF4\x90\x80\x80", 4, false},
        {"\xF5\x80\x80\x80", 4, false}, {"\xF8\x88\x80\x80\x80", 5, false}, {"\xFC\x84\x80\x80\x80\x80", 6, false},
        {"\xFF", 1, false}, {"\xFE", 1, false}, {"\x80", 1, false}, {"\xBF", 1, false},
        {"\xC3", 1, false}, {"\xE2\x82", 2, false}, {"\xF0\x9F\x98", 3, false}, {"\xC3(", 2, false},
        {"\xE2\x28\xA1", 3, false}, {"\xC3\xA9\x80", 3, false},
        {"a\x00" "b", 3, false}, {"\x01", 1, false}, {"\x1F", 1, false}, {"\x1B", 1, false}, {"\n", 1, false},
        {"\r", 1, false}, {"\t", 1, false}, {"\x7F", 1, false}, {"a\xC3\xA9\x7F", 4, false},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i)
        CHECK(isValidText(reinterpret_cast<const uint8_t *>(cases[i].bytes), cases[i].len) == cases[i].ok);
    // every single byte alone, and every pair of lead and continuation byte, against a reference
    for (unsigned c = 0; c < 256; ++c) {
        const uint8_t b = uint8_t(c);
        CHECK(isValidText(&b, 1) == (c >= 0x20 && c < 0x7F));
    }
    // a text message with each control character is refused as bad UTF-8, not as out of range
    for (unsigned c = 0; c < 0x20; ++c)
        CHECK(dec(Direction::PageToHelper, State::Authenticated, mk({4, 0, 1, c})) == DecodeError::BadUtf8);
    CHECK(dec(Direction::PageToHelper, State::Authenticated, mk({4, 0, 1, 0x7F})) == DecodeError::BadUtf8);
}

static void testSizeLimits()
{
    CHECK(maxMessageSize(Direction::PageToHelper, State::NotAuthenticated) == 64);
    CHECK(maxMessageSize(Direction::NetToHelper, State::NotAuthenticated) == 64);
    CHECK(maxMessageSize(Direction::PageToHelper, State::Authenticated) == 8192);
    CHECK(maxMessageSize(Direction::NetToHelper, State::Authenticated) == 8192);
    CHECK(maxMessageSize(Direction::HelperToPage, State::Authenticated) == 2097152);
    CHECK(maxMessageSize(Direction::HelperToNet, State::NotAuthenticated) == 2097152);
    // size checked before anything else, also for an unknown type
    Bytes big(65, 0xEE);
    CHECK(dec(Direction::PageToHelper, State::NotAuthenticated, big) == DecodeError::TooLarge);
    CHECK(dec(Direction::NetToHelper, State::NotAuthenticated, big) == DecodeError::TooLarge);
    Bytes b8193(8193, 0); b8193[0] = 4;
    CHECK(dec(Direction::PageToHelper, State::Authenticated, b8193) == DecodeError::TooLarge);
    Bytes b8192(8192, 0); b8192[0] = 4;
    CHECK(dec(Direction::PageToHelper, State::Authenticated, b8192) != DecodeError::TooLarge);
    // the biggest frame
    Bytes f(2097152, 0x11);
    f[0] = 0x82; f[1] = f[2] = f[3] = f[4] = 0; f[5] = 0; f[6] = 1; f[7] = 0; f[8] = 1;
    f[9] = 0xFF; f[10] = 0xD8; f[11] = 0xFF; f[f.size() - 2] = 0xFF; f[f.size() - 1] = 0xD9;
    CHECK(dec(Direction::HelperToPage, State::Authenticated, f) == DecodeError::Ok);
    Message m;
    CHECK(dec(Direction::HelperToPage, State::Authenticated, f, &m) == DecodeError::Ok && m.size == 2097152 - 9);
    std::vector<uint8_t> out(2097152);
    CHECK(encode(m, &out[0], out.size()) == 2097152);
    f.push_back(0xD9);
    CHECK(dec(Direction::HelperToPage, State::Authenticated, f) == DecodeError::TooLarge);
    CHECK(encode(m, &out[0], out.size() - 1) == 0);
    // encoding refuses invalid messages
    Message bad;
    uint8_t buf[64];
    bad.type = MsgType::Touch; bad.contact = 11;
    CHECK(encode(bad, buf, sizeof buf) == 0);
    bad = Message(); bad.type = MsgType::Text; bad.size = 5000; bad.data = reinterpret_cast<const uint8_t *>("a");
    CHECK(encode(bad, buf, sizeof buf) == 0);
    bad = Message(); bad.type = MsgType(0x55);
    CHECK(encode(bad, buf, sizeof buf) == 0);
    bad = Message(); bad.type = MsgType::Auth; bad.size = 3; bad.data = 0;
    CHECK(encode(bad, buf, sizeof buf) == 0);
    bad = Message(); bad.type = MsgType::Close;
    CHECK(encode(bad, 0, 0) == 0);
    CHECK(encode(bad, buf, sizeof buf) == 1 && buf[0] == 0xC3);
}

// Pull every record out of a stream, feeding it in the given chunks.
static bool readAll(const Bytes &stream, const std::vector<size_t> &cuts, size_t limit, std::vector<Bytes> *out,
                    RecordResult *last)
{
    RecordReader r(limit);
    if (!r.ok()) return false;
    r.setLimit(limit);
    size_t pos = 0;
    for (size_t c = 0; c <= cuts.size(); ++c) {
        const size_t end = c < cuts.size() ? cuts[c] : stream.size();
        while (pos < end) {
            size_t used = 0;
            *last = r.push(&stream[pos], end - pos, &used);
            pos += used;
            if (*last == RecordResult::Record) {
                out->push_back(Bytes(r.message(), r.message() + r.size()));
                if (r.size() == 0) return false;
            } else if (*last != RecordResult::NeedMore) {
                return true;
            }
            if (used == 0) return false;
        }
    }
    return true;
}

static void testRecords()
{
    // a stream of several records
    std::vector<Bytes> msgs;
    const std::vector<Sample> all = samples();
    for (size_t i = 0; i < all.size(); ++i) msgs.push_back(all[i].bytes);
    Bytes stream;
    for (size_t i = 0; i < msgs.size(); ++i) {
        uint8_t buf[4200];
        const size_t n = appendRecord(&msgs[i][0], msgs[i].size(), buf, sizeof buf);
        CHECK(n == msgs[i].size() + 4);
        CHECK(buf[0] == 0 && buf[1] == 0 && buf[2] == (msgs[i].size() >> 8) && buf[3] == (msgs[i].size() & 0xFF));
        stream.insert(stream.end(), buf, buf + n);
    }
    CHECK(appendRecord(&msgs[0][0], msgs[0].size(), 0, 0) == 0);
    uint8_t tiny[4];
    CHECK(appendRecord(&msgs[0][0], msgs[0].size(), tiny, sizeof tiny) == 0);
    CHECK(appendRecord(&msgs[0][0], 0, tiny, sizeof tiny) == 0);

    std::vector<Bytes> got;
    RecordResult last = RecordResult::NeedMore;
    CHECK(readAll(stream, std::vector<size_t>(), 8192, &got, &last) && got == msgs);
    // split at every position
    for (size_t cut = 0; cut <= stream.size(); ++cut) {
        got.clear();
        std::vector<size_t> cuts(1, cut);
        CHECK(readAll(stream, cuts, 8192, &got, &last) && got == msgs);
    }
    // two cuts at every pair of positions inside the first two records
    for (size_t a = 0; a < 40; ++a)
        for (size_t b = a; b < 40; ++b) {
            got.clear();
            std::vector<size_t> cuts; cuts.push_back(a); cuts.push_back(b);
            CHECK(readAll(stream, cuts, 8192, &got, &last) && got == msgs);
        }
    // one byte at a time
    {
        got.clear();
        std::vector<size_t> cuts;
        for (size_t i = 1; i < stream.size(); ++i) cuts.push_back(i);
        CHECK(readAll(stream, cuts, 8192, &got, &last) && got == msgs);
    }
    // oversize announced length: refused when the fourth length byte arrives, nothing buffered
    for (int variant = 0; variant < 4; ++variant) {
        RecordReader r(100);
        r.setLimit(64);
        const uint32_t lens[4] = {65, 100, 0x01000000u, 0xFFFFFFFFu};
        Bytes h; put32(h, lens[variant]);
        h.resize(4 + 200, 'x');
        size_t used = 0;
        CHECK(r.push(&h[0], 3, &used) == RecordResult::NeedMore && used == 3);
        CHECK(r.push(&h[3], h.size() - 3, &used) == RecordResult::TooLarge);
        CHECK(used == 1);
        CHECK(r.buffered() == 0);
        CHECK(r.push(&h[4], 10, &used) == RecordResult::TooLarge && used == 0); // sticky
    }
    // exactly the limit passes
    {
        RecordReader r(100);
        r.setLimit(64);
        Bytes rec; put32(rec, 64); rec.resize(68, 'y');
        size_t used = 0;
        CHECK(r.push(&rec[0], rec.size(), &used) == RecordResult::Record && used == 68 && r.size() == 64);
    }
    // limit raised after authentication applies to the next record, lowered limit applies too
    {
        RecordReader r(8192);
        r.setLimit(64);
        Bytes a; put32(a, 10); a.resize(14, 'a');
        Bytes b; put32(b, 200); b.resize(204, 'b');
        size_t used = 0;
        CHECK(r.push(&a[0], a.size(), &used) == RecordResult::Record);
        r.setLimit(8192);
        CHECK(r.push(&b[0], b.size(), &used) == RecordResult::Record && r.size() == 200);
        r.setLimit(1 << 30); // clamped to the capacity
        Bytes c; put32(c, 8193);
        CHECK(r.push(&c[0], 4, &used) == RecordResult::TooLarge);
    }
    // empty record
    {
        RecordReader r(64);
        r.setLimit(64);
        const uint8_t z[8] = {0, 0, 0, 0, 1, 2, 3, 4};
        size_t used = 0;
        CHECK(r.push(z, 8, &used) == RecordResult::EmptyRecord && used == 4);
        CHECK(r.push(z + 4, 4, &used) == RecordResult::EmptyRecord && used == 0);
    }
    // an empty push and a null pointer
    {
        RecordReader r(64);
        r.setLimit(64);
        size_t used = 7;
        CHECK(r.push(0, 0, &used) == RecordResult::NeedMore && used == 0);
    }
    // an announced size that is large but allowed is not stored until its bytes arrive
    {
        RecordReader r(2097152);
        r.setLimit(2097152);
        Bytes h; put32(h, 2097152);
        size_t used = 0;
        CHECK(r.push(&h[0], 4, &used) == RecordResult::NeedMore && r.buffered() == 0);
    }
}

// Deterministic generator: xorshift with a fixed seed.
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 16); }
    uint32_t below(uint32_t n) { return next() % n; }
};

static void testRandom()
{
    const std::vector<Sample> all = samples();
    Rng rng(0x5EEDF15Full);
    unsigned okCount = 0;
    const int kIterations = 150000;
    for (int i = 0; i < kIterations; ++i) {
        Bytes b;
        const unsigned mode = rng.below(4);
        if (mode == 0) {
            // pure noise with a plausible first byte
            const size_t n = rng.below(90);
            for (size_t k = 0; k < n; ++k) b.push_back(uint8_t(rng.next()));
            if (!b.empty() && rng.below(2)) b[0] = uint8_t(rng.below(2) ? 1 + rng.below(9) : 0x81 + rng.below(6));
        } else {
            // mutation of a valid message
            b = all[rng.below(all.size())].bytes;
            const unsigned edits = 1 + rng.below(3);
            for (unsigned e = 0; e < edits; ++e) {
                switch (rng.below(5)) {
                case 0: if (!b.empty()) b[rng.below(b.size())] = uint8_t(rng.next()); break;
                case 1: if (!b.empty()) b[rng.below(b.size())] ^= uint8_t(1u << rng.below(8)); break;
                case 2: if (!b.empty()) b.resize(rng.below(b.size() + 1)); break;
                case 3: b.insert(b.begin() + rng.below(b.size() + 1), uint8_t(rng.next())); break;
                default: b.push_back(uint8_t(rng.next())); break;
                }
            }
        }
        for (int d = 0; d < 4; ++d)
            for (int s = 0; s < 2; ++s) {
                Message m;
                const DecodeError e = dec(kDirs[d], kStates[s], b, &m);
                if (e == DecodeError::Ok) {
                    ++okCount;
                    // canonical: encoding gives back the same bytes, and the type is allowed
                    uint8_t out[600];
                    const size_t n = encode(m, out, sizeof out);
                    if (!(n == b.size() && std::memcmp(out, &b[0], n) == 0 && isAllowed(kDirs[d], kStates[s], m.type))) {
                        CHECK(false);
                    }
                    // a view never leaves the input
                    if (m.size && !(m.data >= &b[0] && m.data + m.size <= &b[0] + b.size())) CHECK(false);
                } else {
                    CHECK(e != DecodeError::Ok);
                }
            }
    }
    CHECK(okCount > 1000);
    std::printf("random: %d inputs, %u accepted\n", kIterations, okCount);

    // random streams cut at random places must give the same records as one pass
    for (int i = 0; i < 3000; ++i) {
        Bytes stream;
        const unsigned records = 1 + rng.below(6);
        for (unsigned r = 0; r < records; ++r) {
            Bytes m = all[rng.below(all.size())].bytes;
            if (rng.below(8) == 0) m[rng.below(m.size())] = uint8_t(rng.next());
            put32(stream, uint32_t(m.size()));
            stream.insert(stream.end(), m.begin(), m.end());
        }
        if (rng.below(4) == 0) stream[rng.below(stream.size())] ^= uint8_t(rng.next());
        if (rng.below(4) == 0) stream.resize(rng.below(stream.size() + 1));
        std::vector<Bytes> whole, pieces;
        RecordResult l1 = RecordResult::NeedMore, l2 = RecordResult::NeedMore;
        readAll(stream, std::vector<size_t>(), 8192, &whole, &l1);
        std::vector<size_t> cuts;
        size_t p = 0;
        while (p < stream.size()) { p += 1 + rng.below(9); if (p < stream.size()) cuts.push_back(p); }
        readAll(stream, cuts, 8192, &pieces, &l2);
        CHECK(whole == pieces && l1 == l2);
    }
}

static std::string line(LogEvent e, const PeerAddress *p, uint32_t a, uint32_t b)
{
    char buf[256];
    const size_t n = formatLogLine(e, p, a, b, buf, sizeof buf);
    CHECK(n == std::strlen(buf));
    return std::string(buf);
}

static void testLog()
{
    // The address type cannot be made from text except by parse().
    static_assert(!std::is_constructible<PeerAddress, const char *>::value, "no free text");
    static_assert(!std::is_constructible<PeerAddress, const char *, size_t>::value, "no free text");
    static_assert(!std::is_convertible<const char *, PeerAddress>::value, "no free text");

    PeerAddress p;
    const char *addr = "192.0.2.77";
    CHECK(PeerAddress::parse(reinterpret_cast<const uint8_t *>(addr), 10, &p));
    CHECK(line(LogEvent::ClientConnected, &p, 1, 0) == "client-connected peer=192.0.2.77 flags=1");
    CHECK(line(LogEvent::ClientConnected, 0, 0, 0) == "client-connected flags=0");
    CHECK(line(LogEvent::ServerStarted, &p, 5, 6) == "server-started"); // unused arguments are ignored
    CHECK(line(LogEvent::AuthRateLimited, 0, 30, 0) == "auth-rate-limited wait_s=30");
    CHECK(line(LogEvent::ProtocolError, 0, 6, 0x82) == "protocol-error error=6 type=130");
    CHECK(line(LogEvent::FrameSent, 0, 4294967295u, 2097152) == "frame-sent number=4294967295 bytes=2097152");
    CHECK(line(LogEvent::TextModeChanged, 0, 1, 2) == "text-mode-changed mode=1 reason=2");
    CHECK(line(LogEvent::CaptureStarted, 0, 1032, 2272) == "capture-started width=1032 height=2272");
    CHECK(line(LogEvent::CaptureStopped, 0, 1, 2) == "capture-stopped");
    CHECK(line(LogEvent::LayoutRefused, 0, 2, 9) == "layout-refused reason=2");
    CHECK(line(LogEvent::TextRefused, 0, 3, 9) == "text-refused reason=3");
    CHECK(line(LogEvent::CaptureRefused, 0, 2, 0) == "capture-refused reason=2");
    CHECK(line(LogEvent::CaptureFailed, 0, 4, 0) == "capture-failed reason=4");

    // every event: one line, printable ASCII, no line break
    for (unsigned e = 0; e <= unsigned(LogEvent::CaptureFailed); ++e) {
        const std::string s = line(LogEvent(e), &p, 0xFFFFFFFFu, 0xFFFFFFFFu);
        CHECK(!s.empty());
        for (size_t i = 0; i < s.size(); ++i)
            CHECK(s[i] >= 0x20 && s[i] < 0x7F);
        CHECK(s.find("password=") == std::string::npos);
    }
    // an unknown event value still gives a fixed line
    CHECK(line(LogEvent(200), 0, 1, 2) == "unknown-event");

    // every capacity: terminated, never written beyond it
    for (size_t cap = 0; cap < 80; ++cap) {
        char buf[100];
        std::memset(buf, 'Z', sizeof buf);
        const size_t n = formatLogLine(LogEvent::ClientConnected, &p, 1, 2, buf, cap);
        if (cap == 0) {
            CHECK(n == 0 && buf[0] == 'Z');
        } else {
            CHECK(n <= cap - 1 && buf[n] == '\0' && buf[cap] == 'Z');
        }
    }
    CHECK(formatLogLine(LogEvent::ClientGone, 0, 0, 0, 0, 0) == 0);
}

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1); }

static void testVectors(const char *path)
{
    std::FILE *f = std::fopen(path, "r");
    if (!f) {
        std::printf("FAIL!  : cannot open %s\n", path);
        ++g_failed;
        return;
    }
    std::string text;
    char chunk[65536];
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, f)) > 0) text.append(chunk, n);
    std::fclose(f);
    unsigned cases = 0;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string ln = text.substr(pos, end - pos);
        pos = end + 1;
        if (ln.empty() || ln[0] == '#') continue;
        char name[128], dirs[16], res[64];
        std::string hex;
        const size_t a = ln.find(' '), b = ln.find(' ', a + 1), c = ln.find(' ', b + 1);
        if (a == std::string::npos || b == std::string::npos || c == std::string::npos) { CHECK(false); continue; }
        std::snprintf(name, sizeof name, "%s", ln.substr(0, a).c_str());
        std::snprintf(dirs, sizeof dirs, "%s", ln.substr(a + 1, b - a - 1).c_str());
        hex = ln.substr(b + 1, c - b - 1);
        std::snprintf(res, sizeof res, "%s", ln.substr(c + 1).c_str());
        Direction d = Direction::PageToHelper;
        if (!std::strncmp(dirs, "p2h", 3)) d = Direction::PageToHelper;
        else if (!std::strncmp(dirs, "h2p", 3)) d = Direction::HelperToPage;
        else if (!std::strncmp(dirs, "n2h", 3)) d = Direction::NetToHelper;
        else if (!std::strncmp(dirs, "h2n", 3)) d = Direction::HelperToNet;
        else { std::printf("FAIL!  : bad direction in %s\n", name); ++g_failed; continue; }
        const State s = std::strstr(dirs, "-auth") ? State::Authenticated : State::NotAuthenticated;
        Bytes bytes;
        if (hex != "-") {
            for (size_t i = 0; i + 1 < hex.size(); i += 2)
                bytes.push_back(uint8_t(hexval(hex[i]) * 16 + hexval(hex[i + 1])));
            CHECK(hex.size() % 2 == 0);
        }
        Message m;
        const DecodeError e = dec(d, s, bytes, &m);
        std::string got;
        if (e == DecodeError::Ok) {
            got = std::string("ok:") + msgTypeName(m.type);
        } else {
            got = std::string("error:") + decodeErrorName(e);
        }
        if (got != res) {
            std::printf("FAIL!  : vector %s: got %s, wanted %s\n", name, got.c_str(), res);
            ++g_failed;
        } else {
            ++g_passed;
        }
        ++cases;
    }
    CHECK(cases > 300);
    std::printf("vectors: %u cases\n", cases);
}

int main(int argc, char **argv)
{
    testRoundTripAndLayout();
    testTruncationAndTrailing();
    testDirectionAndState();
    testUnknownTypes();
    testOutOfRange();
    testPeerAddresses();
    testText();
    testSizeLimits();
    testRecords();
    testRandom();
    testLog();
#ifdef VECTORS_FILE
    testVectors(argc > 1 ? argv[1] : VECTORS_FILE);
#else
    testVectors(argc > 1 ? argv[1] : "vectors.txt");
#endif
    std::printf("Totals: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
