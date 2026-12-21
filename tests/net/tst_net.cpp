// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-002, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-COMP-001: request
// parser, WebSocket frames, admission and session rules, with fuzzing.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "eventlog.h"
#include "http.h"
#include "protocol.h"
#include "session.h"
#include "websocket.h"

using namespace flyingfish;
using namespace flyingfish::net;
using protocol::LogEvent;
using protocol::PeerAddress;
typedef std::string S;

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

static const uint8_t *u8(const S &s) { return reinterpret_cast<const uint8_t *>(s.data()); }

static std::vector<NetAddress> hosts()
{
    std::vector<NetAddress> v(2);
    NetAddress::parse("192.0.2.10", &v[0]);
    NetAddress::parse("2001:db8::10", &v[1]);
    return v;
}

static const char *kKey = "dGhlIHNhbXBsZSBub25jZQ==";

static S upgradeRequest(const S &host = "192.0.2.10:8443", const S &origin = "https://192.0.2.10:8443",
                        const S &extra = "", const S &version = "13", const S &method = "GET",
                        const S &path = "/ws")
{
    return method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: keep-alive, Upgrade\r\n"
           "Upgrade: websocket\r\nOrigin: " + origin + "\r\nSec-WebSocket-Version: " + version
           + "\r\nSec-WebSocket-Key: " + kKey
           + "\r\nSec-WebSocket-Extensions: permessage-deflate\r\n" + extra + "\r\n";
}

// Parses a request given in the pieces cut at the positions of split.
static HttpParser::Result parse(const S &request, size_t split, HttpRequest *out, size_t *used = 0)
{
    HttpParser p;
    size_t a = 0, b = 0;
    HttpParser::Result r = p.push(u8(request), split, &a);
    if (r == HttpParser::NeedMore) r = p.push(u8(request) + split, request.size() - split, &b);
    if (r == HttpParser::Request && out) *out = p.request();
    if (used) *used = a + b;
    return r;
}

static Answer answer(const S &request, Resource *resource = 0)
{
    HttpRequest r;
    Resource res;
    if (parse(request, 0, &r) != HttpParser::Request) return Answer::Close;
    return route(r, hosts(), 8443, resource ? resource : &res);
}

static S get(const S &path, const S &headers = "Host: 192.0.2.10:8443\r\n", const S &method = "GET",
             const S &version = "HTTP/1.1")
{
    return method + " " + path + " " + version + "\r\n" + headers + "\r\n";
}

static void testHttp()
{
    static const char *paths[] = {"/", "/style.css", "/app.js", "/favicon.ico"};
    for (const char *p : paths) {
        CHECK(answer(get(p)) == Answer::Page);
        CHECK(answer(get(p, "Host: 192.0.2.10:8443\r\n", "HEAD")) == Answer::Page);
    }
    CHECK(answer(get("/", "Host: [2001:db8::10]:8443\r\n")) == Answer::Page);
    CHECK(answer(get("/index.html")) == Answer::NotFound);
    CHECK(answer(get("/?a=1")) == Answer::NotFound);
    CHECK(answer(get("/../etc/passwd")) == Answer::NotFound);
    CHECK(answer(get("//")) == Answer::NotFound);
    for (const char *m : {"POST", "PUT", "DELETE", "OPTIONS", "TRACE", "CONNECT", "get"})
        CHECK(answer(get("/", "Host: 192.0.2.10:8443\r\n", m)) == Answer::BadMethod);

    for (const char *host : {"192.0.2.11:8443", "192.0.2.10", "192.0.2.10:443", "phone.local:8443",
                             "[192.0.2.10]:8443", "2001:db8::10:8443", "127.0.0.1:8443",
                             "192.0.2.10:8443x", ":8443"})
        CHECK(answer(get("/", S("Host: ") + host + "\r\n")) == Answer::Misdirected);

    const S h = "Host: 192.0.2.10:8443\r\n";
    const S refused[] = {
        get("/", ""), get("/", h + h), get("/", "Host:\r\n"), get("/", h, "GET", "HTTP/1.0"),
        get("/", h, "GET", "HTTP/2.0"), get("/", h + "Content-Length: 1\r\n"),
        get("/", h + "Content-Length: 0\r\nContent-Length: 0\r\n"),
        get("/", h + "Transfer-Encoding: chunked\r\n"), get("/", h + "Expect: 100-continue\r\n"),
        get("/", h + " folded\r\n"), get("/", h + "Bad Name: x\r\n"), get("/", h + "Name : x\r\n"),
        get("/", h + "nocolon\r\n"), get("/", h + ": empty\r\n"), get("/", h + "X: a\x01\r\n"),
        get("/", h + "X: \x80\r\n"), get("/", h + S("X: a\0b\r\n", 8)),
        "GET / HTTP/1.1\nHost: 192.0.2.10:8443\n\n", "\r\n" + get("/"), "GET  / HTTP/1.1\r\n" + h + "\r\n",
        "GET /\r\n" + h + "\r\n", "GET http://x/ HTTP/1.1\r\n" + h + "\r\n",
        "GET / HTTP/1.1\r\nHost: 192.0.2.10:8443\rX\r\n\r\n",
    };
    for (const S &r : refused) CHECK(answer(r) == Answer::Close);

    S many = h;
    for (unsigned i = 1; i < kMaxRequestHeaders; ++i) many += "X: y\r\n";
    CHECK(answer(get("/", many)) == Answer::Page);
    CHECK(answer(get("/", many + "X: y\r\n")) == Answer::Close);

    const size_t base = get("/", h + "X: \r\n").size();
    CHECK(answer(get("/", h + "X: " + S(kMaxRequestBytes - base, 'a') + "\r\n")) == Answer::Page);
    CHECK(answer(get("/", h + "X: " + S(kMaxRequestBytes - base + 1, 'a') + "\r\n")) == Answer::Close);

    // Bytes after the request are not consumed.
    size_t used = 0;
    CHECK(parse(get("/") + get("/"), 3, 0, &used) == HttpParser::Request && used == get("/").size());

    CHECK(webSocketAccept(kKey) == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
    CHECK(isValidWebSocketKey(kKey));
    for (const char *k : {"", "dGhlIHNhbXBsZSBub25jZQ=", "dGhlIHNhbXBsZSBub25jZR==",
                          "dGhlIHNhbXBsZSBub25j!Q==", "dGhlIHNhbXBsZSBub25jZQAA"})
        CHECK(!isValidWebSocketKey(k));

    Resource res;
    CHECK(answer(upgradeRequest(), &res) == Answer::Upgrade && res == Resource::Socket);
    CHECK(answer(upgradeRequest("[2001:db8::10]:8443", "https://[2001:db8::10]:8443")) == Answer::Upgrade);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "https://evil.example")) == Answer::Close);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "http://192.0.2.10:8443")) == Answer::Close);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "null")) == Answer::Close);
    CHECK(answer(upgradeRequest("192.0.2.9:8443", "https://192.0.2.9:8443")) == Answer::Misdirected);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "https://192.0.2.10:8443", "", "8")) == Answer::Close);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "https://192.0.2.10:8443",
                                "Sec-WebSocket-Protocol: x\r\n")) == Answer::Close);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "https://192.0.2.10:8443", "Origin: x\r\n")) == Answer::Close);
    CHECK(answer(upgradeRequest("192.0.2.10:8443", "https://192.0.2.10:8443", "", "13", "HEAD")) == Answer::BadMethod);
    S noOrigin = upgradeRequest();
    noOrigin.erase(noOrigin.find("Origin:"), S("Origin: https://192.0.2.10:8443\r\n").size());
    CHECK(answer(noOrigin) == Answer::Close);

    const S page = responseHead(200, "text/css", 12);
    CHECK(page.find("Content-Security-Policy: default-src 'self'; frame-ancestors 'none'\r\n") != S::npos);
    CHECK(page.find("X-Content-Type-Options: nosniff\r\n") != S::npos);
    CHECK(page.find("Referrer-Policy: no-referrer\r\n") != S::npos);
    CHECK(page.find("Cache-Control: no-store\r\n") != S::npos);
    CHECK(page.find("Content-Type: text/css\r\n") != S::npos);
    CHECK(page.find("Content-Length: 12\r\n") != S::npos);
    CHECK(page.find("Strict-Transport") == S::npos);
    CHECK(responseHead(204, 0, 0).find("Content-Length") == S::npos);

    const S body = "Open this page by the address shown on the phone.\n";
    const S misdirected = "HTTP/1.1 421 Misdirected Request\r\n"
        "Content-Security-Policy: default-src 'self'; frame-ancestors 'none'\r\n"
        "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\nContent-Type: text/plain\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    CHECK(misdirectedResponse(false) == misdirected + body);
    CHECK(misdirectedResponse(true) == misdirected);
    // Whatever the request holds, the answer is the same: no name, address, cookie or script.
    CHECK(answer(get("/<script>x", "Host: evil.example\r\nCookie: a=b\r\n")) == Answer::Misdirected);
    for (const char *part : {"evil", "script>", "a=b", "192.0.2", "Set-Cookie"})
        CHECK(misdirectedResponse(false).find(part) == S::npos);

    // Every truncation waits for more; every split position gives the same request.
    for (const S &request : {get("/app.js"), upgradeRequest()}) {
        for (size_t n = 0; n < request.size(); ++n)
            CHECK(parse(request.substr(0, n), 0, 0) == HttpParser::NeedMore);
        for (size_t n = 0; n <= request.size(); ++n) {
            HttpRequest r;
            CHECK(parse(request, n, &r) == HttpParser::Request && r.host == "192.0.2.10:8443");
        }
    }
}

// A frame as a browser sends it.
static S frame(int opcode, const S &payload, int first = 0x80, bool masked = true)
{
    S f(1, char(first | opcode));
    const size_t n = payload.size();
    const int bit = masked ? 0x80 : 0;
    if (n < 126) {
        f += char(bit | int(n));
    } else {
        const int extended = n < 65536 ? 2 : 8;
        f += char(bit | (extended == 2 ? 126 : 127));
        for (int i = extended - 1; i >= 0; --i) f += char((uint64_t(n) >> (8 * i)) & 0xFF);
    }
    if (!masked) return f + payload;
    const uint8_t mask[4] = {0x11, 0x22, 0x33, 0x44};
    f.append(reinterpret_cast<const char *>(mask), 4);
    for (size_t i = 0; i < n; ++i) f += char(uint8_t(payload[i]) ^ mask[i & 3]);
    return f;
}

// 0 for a complete frame, -1 for an incomplete one, the close code for a refused one.
static int feed(const S &data, size_t limit = 8192, size_t split = 0, S *payload = 0)
{
    FrameParser p(8192);
    p.setLimit(limit);
    size_t a = 0, b = 0;
    FrameParser::Result r = p.push(u8(data), split, &a);
    if (r == FrameParser::NeedMore) r = p.push(u8(data) + split, data.size() - split, &b);
    if (r == FrameParser::Error) return p.errorCode();
    if (r == FrameParser::NeedMore) return -1;
    if (payload) payload->assign(reinterpret_cast<const char *>(p.payload() ? p.payload() : u8(data)), p.size());
    return 0;
}

static S closePayload(unsigned code, const S &reason = "")
{
    return S(1, char(code >> 8)) + S(1, char(code & 0xFF)) + reason;
}

static void testFrames()
{
    S out;
    CHECK(feed(frame(OpBinary, "abc"), 64, 0, &out) == 0 && out == "abc");
    CHECK(feed(frame(OpBinary, S(8192, 'x')), 8192, 0, &out) == 0 && out.size() == 8192);
    CHECK(feed(frame(OpBinary, "")) == 0);
    CHECK(feed(frame(OpPing, S(125, 'p'))) == 0);
    CHECK(feed(frame(OpPong, "")) == 0);
    CHECK(feed(frame(OpClose, "")) == 0);
    CHECK(feed(frame(OpClose, closePayload(1000, "bye"))) == 0);
    CHECK(feed(frame(OpClose, closePayload(3000))) == 0);

    CHECK(feed(frame(OpBinary, "a", 0x80, false)) == CloseProtocol);
    for (int rsv : {0x40, 0x20, 0x10}) CHECK(feed(frame(OpBinary, "a", 0x80 | rsv)) == CloseProtocol);
    for (int op : {3, 4, 5, 6, 7, 11, 12, 13, 14, 15}) CHECK(feed(frame(op, "a")) == CloseProtocol);
    CHECK(feed(frame(0, "a")) == CloseProtocol);                 // continuation
    CHECK(feed(frame(OpBinary, "a", 0x00)) == CloseProtocol);    // fragmented data
    CHECK(feed(frame(OpPing, "a", 0x00)) == CloseProtocol);      // fragmented control
    CHECK(feed(frame(OpPing, S(126, 'p'))) == CloseProtocol);
    CHECK(feed(frame(OpText, "a")) == CloseUnsupported);
    CHECK(feed(frame(OpClose, "x")) == CloseProtocol);
    for (unsigned code : {0u, 999u, 1004u, 1005u, 1006u, 1015u, 2999u, 5000u, 65535u})
        CHECK(feed(frame(OpClose, closePayload(code))) == CloseProtocol);
    CHECK(feed(frame(OpClose, closePayload(1000, "\xff"))) == CloseBadData);

    // The limit is applied to the announced length: the header alone is refused.
    CHECK(feed(frame(OpBinary, S(65, 'x')).substr(0, 2), 64) == CloseTooBig);
    CHECK(feed(frame(OpBinary, S(8193, 'x')).substr(0, 4)) == CloseTooBig);
    CHECK(feed(frame(OpBinary, S(70000, 'x')).substr(0, 10)) == CloseTooBig);
    CHECK(feed(S("\x82\xff\x80\0\0\0\0\0\0\0", 10)) == CloseProtocol);
    CHECK(feed(S("\x82\xfe\x00\x10", 4)) == CloseProtocol);      // not the shortest form

    // Two frames in one read; an error is permanent; the limit can change between frames.
    FrameParser p(8192);
    p.setLimit(64);
    const S two = frame(OpBinary, "one") + frame(OpBinary, S(100, 'x'));
    size_t used = 0, more = 0;
    CHECK(p.push(u8(two), two.size(), &used) == FrameParser::Frame && p.size() == 3);
    p.setLimit(8192);
    CHECK(p.push(u8(two) + used, two.size() - used, &more) == FrameParser::Frame && p.size() == 100);
    p.setLimit(1);
    CHECK(p.push(u8(two), two.size(), &used) == FrameParser::Error);
    CHECK(p.push(u8(two), two.size(), &used) == FrameParser::Error);

    for (const S &f : {frame(OpBinary, "hello"), frame(OpBinary, S(300, 'q')), frame(OpClose, closePayload(1000, "r"))}) {
        for (size_t n = 0; n < f.size(); ++n) CHECK(feed(f.substr(0, n)) == -1);
        for (size_t n = 0; n <= f.size(); ++n) CHECK(feed(f, 8192, n) == 0);
    }

    uint8_t header[10];
    CHECK(serverFrameHeader(OpBinary, 125, header) == 2 && header[0] == 0x82 && header[1] == 125);
    CHECK(serverFrameHeader(OpBinary, 126, header) == 4 && header[1] == 126 && header[3] == 126);
    CHECK(serverFrameHeader(OpBinary, 2097152, header) == 10 && header[1] == 127 && header[7] == 0x20);
    CHECK(serverFrame(OpPing, 0, 0) == S("\x89\x00", 2));
}

struct Recorder : SessionActions {
    std::vector<S> link;            // messages to the privileged part
    std::vector<std::pair<int, S> > page;
    std::vector<std::pair<int, int> > closed;
    std::vector<int> pings, aborted;
    int drops = 0;
    int refusals = 0;
    void toHelper(const uint8_t *d, size_t n) override { link.push_back(S(reinterpret_cast<const char *>(d), n)); }
    void toPage(int id, const uint8_t *d, size_t n) override { page.push_back({id, S(reinterpret_cast<const char *>(d), n)}); }
    void ping(int id) override { pings.push_back(id); }
    void close(int id, int code) override { closed.push_back({id, code}); }
    void abort(int id) override { aborted.push_back(id); }
    void dropLink() override { ++drops; }
    void log(LogEvent e, const PeerAddress *, uint32_t, uint32_t) override { if (e == LogEvent::ConnectionRefused) ++refusals; }
};

static PeerAddress peer(const S &text)
{
    PeerAddress p;
    PeerAddress::parse(u8(text), text.size(), &p);
    return p;
}

static const S kAuth("\x01\x01\x04pass", 7);
static const S kOk("\x81\x00", 2), kWrong("\x81\x01", 2), kBusy("\x81\x03", 2);
static const S kClose("\xC3", 1);
static const S kByeDown("\x85\x02", 2), kByeError("\x85\x01", 2);
static const S kGone("\xC2", 1);
static const S kTouch("\x02\x00\x00\x00\x01\x00\x01", 7);
static const S kFrame("\x82\x00\x00\x00\x01\x00\x01\x00\x01\xFF\xD8\xFF\xD9", 13);
static const S kAck("\x05\x00\x00\x00\x01", 5);

struct Rig {
    Recorder r;
    Sessions s;
    uint64_t now = 1000;
    Rig() : s(r) { s.linkUp(now); }
    int open(const S &from = "192.0.2.20")
    {
        const int id = s.accept(peer(from), now);
        if (id >= 0) s.upgraded(id, now);
        return id;
    }
    void page(int id, const S &m) { s.message(id, u8(m), m.size(), now); }
    void helper(const S &m) { s.helperMessage(u8(m), m.size(), now); }
    // A failed login as the privileged part sends it: the result and the CLOSE behind it.
    void refuse(const S &result = S("\x81\x01", 2)) { helper(result); helper(S("\xC3", 1)); }
    int auths() const { int n = 0; for (const S &m : r.link) n += m == kAuth; return n; }
    int gones() const { int n = 0; for (const S &m : r.link) n += m == kGone; return n; }
    bool sent(int id, const S &m) const { for (auto &p : r.page) if (p.first == id && p.second == m) return true; return false; }
    int code(int id) const { for (auto &c : r.closed) if (c.first == id) return c.second; return -1; }
};

static void testAdmission()
{
    Rig g;
    for (unsigned i = 0; i < kMaxConnectionsPerPeer; ++i) CHECK(g.open() >= 0);
    CHECK(g.open() < 0 && g.r.refusals == 1);
    for (unsigned i = 0; i < kMaxConnections - kMaxConnectionsPerPeer; ++i) CHECK(g.open("192.0.2.21") >= 0);
    CHECK(g.open("192.0.2.22") < 0 && g.s.count() == kMaxConnections);
    g.s.closed(0, g.now);
    CHECK(g.open("192.0.2.22") == 0);
}

static void testAdmissionGroups()
{
    // One IPv6 host with many addresses of the same /64 counts as one peer.
    {
        Rig g;
        int accepted = 0;
        const char *same[] = {"2001:db8:1234:5678::1", "2001:db8:1234:5678::2", "2001:db8:1234:5678:aaaa:bbbb:cccc:dddd",
                              "2001:db8:1234:5678:1111:2222:3333:4444", "2001:db8:1234:5678::9", "2001:db8:1234:5678::a"};
        for (const char *a : same) accepted += g.open(a) >= 0;
        CHECK(accepted == int(kMaxConnectionsPerPeer));
        CHECK(g.open("2001:db8:ffff::1") >= 0);
    }
    // A host with one IPv4 and one IPv6 address keeps the documented limit of all slots.
    {
        Rig g;
        int v4 = 0, v6 = 0;
        for (unsigned i = 0; i < kMaxConnectionsPerPeer; ++i) v4 += g.open("203.0.113.9") >= 0;
        for (unsigned i = 0; i < kMaxConnectionsPerPeer; ++i) v6 += g.open("2001:db8::1") >= 0;
        CHECK(v4 == int(kMaxConnectionsPerPeer) && v6 == int(kMaxConnectionsPerPeer));
    }
    // IPv4 clients of a dual-stack listener arrive as IPv4-mapped addresses and stay separate peers.
    {
        Rig g;
        int accepted = 0;
        const char *mapped[] = {"::ffff:10.0.2.2", "::ffff:10.0.2.3", "::ffff:10.0.2.4",
                                "::ffff:10.0.2.5", "::ffff:10.0.2.6", "::ffff:10.0.2.7"};
        for (const char *a : mapped) accepted += g.open(a) >= 0;
        CHECK(accepted == 6);
    }
}

static void testLogin()
{
    Rig g;
    const int a = g.open();
    // Nothing but AUTH passes before the result.
    g.page(a, kAuth);
    CHECK(g.r.link.size() == 2 && g.r.link[0] == S("\xC1\x00\x0a" "192.0.2.20", 13) && g.r.link[1] == kAuth);
    CHECK(g.s.pageLimit(a) == protocol::kMaxPreAuthMessage);
    g.helper(kOk);
    CHECK(g.sent(a, kOk) && g.s.pageLimit(a) == protocol::kMaxPageToHelperMessage);
    g.page(a, kTouch);
    CHECK(g.r.link.back() == kTouch);
    g.helper(kFrame);
    CHECK(g.sent(a, kFrame));

    // A second client is told busy by this part; its password goes nowhere.
    const int b = g.open("192.0.2.21");
    const size_t before = g.r.link.size();
    g.page(b, kAuth);
    CHECK(g.sent(b, kBusy) && g.code(b) == CloseNormal && g.r.link.size() == before);

    g.s.closed(a, g.now);
    CHECK(g.r.link.back() == kGone);
    // Messages of the ended session still in the stream are dropped.
    const size_t pages = g.r.page.size();
    g.helper(kFrame);
    CHECK(g.r.drops == 0 && g.r.page.size() == pages);
    g.r.page.clear();
    g.r.closed.clear(); // the id of the ended session is used again
    const int c = g.open("192.0.2.22");
    g.page(c, kAuth);
    g.helper(kFrame);
    CHECK(g.r.drops == 0 && !g.sent(c, kFrame));
    g.refuse();
    CHECK(g.sent(c, kWrong) && g.code(c) == CloseNormal && g.r.link.back() == kGone);
    g.helper(kFrame); // no session and nothing stale: an error
    CHECK(g.r.drops == 1);
}

static void testInputBeforeResult()
{
    for (const S &early : {kTouch, kAck, kAuth, S("\x04\x00\x01x", 4), S("\xC2", 1)}) {
        Rig g;
        const int a = g.open();
        g.page(a, kAuth);
        const size_t before = g.r.link.size();
        g.page(a, early);
        CHECK(g.r.link.size() == before && g.sent(a, kByeError) && g.code(a) == CloseProtocol);
    }
    for (const S &early : {kTouch, kAck, S(), S("\x99", 1), S("\x01\x01\x40", 3)}) {
        Rig g;
        const int a = g.open();
        g.page(a, early);
        CHECK(g.r.link.empty() && g.code(a) == CloseProtocol);
    }
}

static void testParallelLogins()
{
    Rig g;
    std::vector<int> ids;
    for (int i = 0; i < 8; ++i) ids.push_back(g.open(i < 4 ? "192.0.2.20" : "192.0.2.21"));
    for (int id : ids) g.page(id, kAuth);
    CHECK(g.auths() == 1);
    for (int i = 0; i < 6; ++i) {
        g.helper(kWrong);
        // The next one waits for the CLOSE behind the refusal, which must not end it.
        CHECK(g.auths() == i + 1 && g.sent(ids[size_t(i)], kWrong));
        g.helper(kClose);
        CHECK(g.auths() == i + 2 && g.code(ids[size_t(i + 1)]) == -1);
    }
    g.helper(kOk);
    CHECK(g.sent(ids[6], kOk) && g.sent(ids[7], kBusy) && g.auths() == 7);
}

// A result that arrives after its browser left must not reach the next one.
static void testOrphanedAttempt()
{
    for (const S &result : {kOk, kWrong}) {
        Rig g;
        const int a = g.open(), b = g.open();
        g.page(a, kAuth);
        g.page(b, kAuth);
        g.s.closed(a, g.now);
        CHECK(g.auths() == 1 && g.gones() == 0);
        g.helper(result);
        if (result == kWrong) g.helper(kClose);
        CHECK(g.gones() == 1 && g.auths() == 2 && !g.sent(b, result));
        g.refuse();
        CHECK(g.sent(b, kWrong));
    }
    Rig g;
    const int a = g.open();
    g.page(a, kAuth);
    g.helper(S("\xC3", 1));      // CLOSE instead of a result
    CHECK(g.code(a) == CloseNormal);
    g.now += kAttemptTimeoutMs;
    g.s.tick(g.now);
    CHECK(g.r.drops == 1);
}

static void testHelperMessages()
{
    // a refusal without its CLOSE ends the link after the time for a result
    {
        Rig g;
        const int a = g.open(), b = g.open();
        g.page(a, kAuth);
        g.page(b, kAuth);
        g.refuse(S("\x81\x02\x00\x05", 4));
        CHECK(g.auths() == 2 && g.code(b) == -1);
        g.helper(kWrong);
        g.helper(kWrong); // a second result before the CLOSE
        CHECK(g.r.drops == 1);
        Rig h;
        const int c = h.open();
        h.page(c, kAuth);
        h.helper(kWrong);
        h.now += kAttemptTimeoutMs;
        h.s.tick(h.now);
        CHECK(h.r.drops == 1);
    }
    for (const S &bad : {S(), S("\x99", 1), S("\x81\x07", 2), kOk, kFrame, kTouch, S("\xC1\x00\x01" "1", 4)}) {
        Rig g;
        g.helper(bad);
        CHECK(g.r.drops == 1);
    }
    Rig g;
    const int a = g.open();
    g.page(a, kAuth);
    g.helper(kOk);
    g.helper(kOk);
    CHECK(g.r.drops == 1);
    g.s.linkDown(g.now);
    CHECK(g.sent(a, kByeDown) && g.code(a) == CloseGoingAway);
    const int b = g.open();
    g.page(b, kAuth);
    CHECK(g.sent(b, kByeDown) && g.code(b) == CloseGoingAway);

    Rig h;
    const int c = h.open();
    h.page(c, kAuth);
    h.helper(kOk);
    h.helper(S("\x85\x00", 2));
    CHECK(h.sent(c, S("\x85\x00", 2)) && h.code(c) == CloseNormal && h.r.link.back() == kGone);
}

static void testTimers()
{
    Rig g;
    const int handshake = g.s.accept(peer("192.0.2.30"), g.now);
    const int silent = g.open("192.0.2.31");
    g.now += kHandshakeTimeoutMs - 1;
    g.s.tick(g.now);
    CHECK(g.code(handshake) == -1 && g.code(silent) == -1);
    g.now += 1;
    g.s.tick(g.now);
    CHECK(g.code(handshake) == 0 && g.code(silent) == CloseNormal);
    g.now += kCloseTimeoutMs;
    g.s.tick(g.now);
    CHECK(g.r.aborted.size() == 2);

    // A silent stranger never holds the link.
    Rig h;
    const int stranger = h.open("192.0.2.31");
    const int user = h.open();
    h.page(user, kAuth);
    h.helper(kOk);
    CHECK(h.sent(user, kOk) && h.code(stranger) == -1);

    // Pings every 5 s; without a pong the session dies and can be replaced.
    for (int step = 1; step <= 100; ++step) {
        h.s.tick(h.now + uint64_t(step) * 100);
        for (int id : h.r.pings) h.s.pong(id);
    }
    CHECK(h.code(user) == -1 && !h.r.pings.empty());
    h.now += 10000;
    h.r.pings.clear();
    uint64_t died = 0;
    for (uint64_t t = 0; t <= 20000 && !died; t += 100) {
        h.s.tick(h.now + t);
        if (h.code(user) >= 0) died = t;
    }
    CHECK(died >= kPongTimeoutMs && died <= kPongTimeoutMs + kPingIntervalMs);
    CHECK(h.r.link.back() == kGone && !h.r.aborted.empty());
    h.now += died;
    const int next = h.open("192.0.2.32");
    h.page(next, kAuth);
    CHECK(h.r.link.back() == kAuth);
}

static uint32_t g_seed = 0x5F1F2026u;
static uint32_t random32()
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

static S mutate(const S &base)
{
    S s = base;
    if (random32() % 8 == 0) {
        s.clear();
        for (size_t n = random32() % 200; n; --n) s += char(random32());
        return s;
    }
    for (unsigned n = 1 + random32() % 4; n; --n) {
        const size_t at = s.empty() ? 0 : random32() % s.size();
        switch (random32() % 5) {
        case 0: if (!s.empty()) s[at] = char(random32()); break;
        case 1: s.insert(at, 1, "\r\n :\0\x80\x7f\xff"[random32() % 9]); break;
        case 2: if (!s.empty()) s.erase(at, 1 + random32() % 8); break;
        case 3: s = s.substr(0, at); break;
        default: s.insert(at, s.substr(at, random32() % 40)); break;
        }
    }
    return s;
}

static void testFuzz()
{
    const S requests[] = {get("/"), upgradeRequest(), get("/app.js", "Host: [2001:db8::10]:8443\r\n")};
    for (unsigned i = 0; i < 200000; ++i) {
        const S in = mutate(requests[i % 3]);
        HttpRequest r;
        size_t used = 0;
        const size_t split = in.empty() ? 0 : random32() % in.size();
        const HttpParser::Result result = parse(in, split, &r, &used);
        Resource res;
        if (result == HttpParser::Request) route(r, hosts(), 8443, &res);
        if (used > in.size()) CHECK(used <= in.size());
    }
    const S frames[] = {frame(OpBinary, kAuth), frame(OpBinary, S(200, 'x')), frame(OpClose, closePayload(1000, "ok")), frame(OpPing, "p")};
    for (unsigned i = 0; i < 200000; ++i) {
        const S in = mutate(frames[i % 4]);
        FrameParser p(8192);
        p.setLimit(i % 2 ? 64 : 8192);
        size_t at = 0;
        while (at < in.size()) {
            size_t used = 0;
            const size_t piece = 1 + random32() % (in.size() - at);
            const FrameParser::Result result = p.push(u8(in) + at, piece, &used);
            at += used;
            if (p.size() > (i % 2 ? 64u : 8192u)) CHECK(false);
            if (result == FrameParser::Error) break;
        }
    }
    // Random events on the session rules: the limits and the single attempt always hold.
    const S fromPage[] = {kAuth, kTouch, kAck, S("\x99", 1), S("\x09\x01", 2), S("\x09", 1)};
    const S fromHelper[] = {kOk, kWrong, kFrame, S("\xC3", 1), S("\x85\x00", 2), S("\x99", 1)};
    Rig g;
    bool open = false; // an AUTH without its CLIENT_GONE
    size_t seen = 0;
    for (unsigned i = 0; i < 200000; ++i) {
        const int id = int(random32() % kMaxConnections);
        g.now += random32() % 300;
        switch (random32() % 10) {
        case 0: g.open(random32() % 2 ? "192.0.2.1" : "192.0.2.2"); break;
        case 1: case 2: g.page(id, fromPage[random32() % 6]); break;
        case 3: g.helper(fromHelper[random32() % 6]); break;
        case 4: g.helper(random32() % 2 ? kOk : kWrong); break;
        case 5: g.s.closed(id, g.now); break;
        case 6: g.s.pong(id); break;
        case 7: g.s.tick(g.now); break;
        case 8: if (random32() % 20 == 0) { g.s.linkDown(g.now); open = false; } else g.s.linkUp(g.now); break;
        default: g.open("192.0.2.3"); break;
        }
        // Every AUTH on the link ends before the next one is passed on.
        for (; seen < g.r.link.size(); ++seen) {
            if (g.r.link[seen] == kAuth) {
                if (open) CHECK(false);
                open = true;
            } else if (g.r.link[seen] == kGone) {
                open = false;
            }
        }
        if (g.s.count() > kMaxConnections) CHECK(false);
        if (g.r.link.size() > 10000) { g.r.link.clear(); seen = 0; }
        if (g.r.page.size() > 10000) g.r.page.clear();
        g.r.closed.clear(); g.r.pings.clear(); g.r.aborted.clear();
    }
    std::printf("fuzz: 200000 requests, 200000 frames, 200000 session events, seed 0x5F1F2026\n");
    CHECK(true);
}

int main()
{
    testHttp();
    testFrames();
    testAdmission();
    testAdmissionGroups();
    testLogin();
    testInputBeforeResult();
    testParallelLogins();
    testOrphanedAttempt();
    testHelperMessages();
    testTimers();
    testFuzz();
    std::printf("Totals: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
