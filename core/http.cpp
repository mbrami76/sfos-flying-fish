// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-006, REQ-COMP-001
#include "http.h"

#include "websocket.h"

namespace flyingfish {
namespace net {

namespace {

bool isTokenChar(char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return true;
    static const char other[] = "!#$%&'*+-.^_`|~";
    for (const char *p = other; *p; ++p)
        if (*p == c) return true;
    return false;
}

std::string lower(std::string s)
{
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] >= 'A' && s[i] <= 'Z') s[i] = char(s[i] - 'A' + 'a');
    return s;
}

std::string trimmed(const std::string &s)
{
    const size_t first = s.find_first_not_of(" \t");
    if (first == std::string::npos) return std::string();
    return s.substr(first, s.find_last_not_of(" \t") - first + 1);
}

// Whether a comma separated header value names the word.
bool hasWord(const std::string &value, const char *word)
{
    size_t at = 0;
    while (at <= value.size()) {
        size_t comma = value.find(',', at);
        if (comma == std::string::npos) comma = value.size();
        if (lower(trimmed(value.substr(at, comma - at))) == word) return true;
        at = comma + 1;
    }
    return false;
}

std::string number(size_t v)
{
    std::string s;
    do { s.insert(s.begin(), char('0' + v % 10)); v /= 10; } while (v);
    return s;
}

} // namespace

HttpParser::Result HttpParser::push(const uint8_t *data, size_t size, size_t *consumed)
{
    size_t i = 0;
    while (!m_done && !m_bad && i < size) {
        const uint8_t c = data[i++];
        const char previous = m_size ? m_buffer[m_size - 1] : '\0';
        // Line ends are CR LF and nothing else; no other control character is accepted.
        const bool lineEnd = c == '\n';
        if (m_size >= kMaxRequestBytes || lineEnd != (previous == '\r')
            || (c < 0x20 && c != '\r' && c != '\n' && c != '\t') || c >= 0x7F) {
            m_bad = true;
            break;
        }
        m_buffer[m_size++] = char(c);
        if (lineEnd && m_size >= 4 && m_buffer[m_size - 3] == '\n') {
            m_done = parse();
            m_bad = !m_done;
        }
    }
    if (consumed) *consumed = i;
    return m_bad ? Bad : m_done ? Request : NeedMore;
}

bool HttpParser::parse()
{
    const std::string head(m_buffer, m_size - 2); // without the empty line
    size_t end = head.find("\r\n");
    if (end == std::string::npos) return false;
    const std::string line = head.substr(0, end);
    if (line.find('\t') != std::string::npos) return false;
    const size_t a = line.find(' ');
    const size_t b = a == std::string::npos ? a : line.find(' ', a + 1);
    if (b == std::string::npos || line.substr(b + 1) != "HTTP/1.1") return false;
    m_request.method = line.substr(0, a);
    m_request.target = line.substr(a + 1, b - a - 1);
    if (m_request.method.empty() || m_request.target.empty() || m_request.target[0] != '/')
        return false;
    for (size_t i = 0; i < m_request.method.size(); ++i)
        if (!isTokenChar(m_request.method[i])) return false;

    unsigned count = 0;
    bool hostSeen = false, lengthSeen = false;
    for (size_t at = end + 2; at < head.size(); at = end + 2) {
        end = head.find("\r\n", at);
        if (end == std::string::npos || ++count > kMaxRequestHeaders) return false;
        const size_t colon = head.find(':', at);
        if (colon == std::string::npos || colon == at || colon > end) return false;
        for (size_t i = at; i < colon; ++i)
            if (!isTokenChar(head[i])) return false;
        const std::string name = lower(head.substr(at, colon - at));
        const std::string value = trimmed(head.substr(colon + 1, end - colon - 1));
        std::string *field = 0;
        if (name == "host") {
            if (hostSeen || value.empty()) return false;
            hostSeen = true;
            field = &m_request.host;
        } else if (name == "content-length") {
            // No body is accepted.
            if (lengthSeen || value != "0") return false;
            lengthSeen = true;
        } else if (name == "transfer-encoding" || name == "expect") {
            return false;
        } else if (name == "origin") {
            field = &m_request.origin;
        } else if (name == "upgrade") {
            field = &m_request.upgrade;
        } else if (name == "connection") {
            field = &m_request.connection;
        } else if (name == "sec-websocket-key") {
            field = &m_request.wsKey;
        } else if (name == "sec-websocket-version") {
            field = &m_request.wsVersion;
        } else if (name == "sec-websocket-protocol") {
            m_request.wsProtocol = true;
        }
        if (field) {
            if (!field->empty() || value.empty()) return false;
            *field = value;
        }
    }
    return hostSeen;
}

bool isAllowedHost(const std::string &host, const std::vector<NetAddress> &hosts, uint16_t port)
{
    const std::string suffix = ":" + number(port);
    if (host.size() <= suffix.size()
        || host.compare(host.size() - suffix.size(), suffix.size(), suffix) != 0)
        return false;
    std::string name = host.substr(0, host.size() - suffix.size());
    const bool bracketed = name.size() > 2 && name[0] == '[' && name[name.size() - 1] == ']';
    if (bracketed) name = name.substr(1, name.size() - 2);
    NetAddress address;
    if (!NetAddress::parse(name, &address) || address.v6 != bracketed) return false;
    for (size_t i = 0; i < hosts.size(); ++i)
        if (hosts[i] == address) return true;
    return false;
}

Answer route(const HttpRequest &r, const std::vector<NetAddress> &hosts, uint16_t port,
             Resource *resource)
{
    *resource = Resource::None;
    // A foreign name that resolves to the phone is refused for every request.
    if (!isAllowedHost(r.host, hosts, port)) return Answer::Misdirected;
    if (r.method != "GET" && r.method != "HEAD") return Answer::BadMethod;
    static const struct { const char *path; Resource resource; } paths[] = {
        {"/", Resource::Index},           {"/style.css", Resource::Style},
        {"/app.js", Resource::App},       {"/favicon.ico", Resource::Favicon},
        {"/ws", Resource::Socket},
    };
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i)
        if (r.target == paths[i].path) *resource = paths[i].resource;
    if (*resource == Resource::None) return Answer::NotFound;
    if (*resource != Resource::Socket) return Answer::Page;
    if (r.method != "GET") return Answer::BadMethod;
    // Offered extensions are ignored, so none is in use; a subprotocol is never asked for.
    if (lower(r.upgrade) != "websocket" || !hasWord(r.connection, "upgrade") || r.wsVersion != "13"
        || !isValidWebSocketKey(r.wsKey) || r.wsProtocol || r.origin != "https://" + r.host)
        return Answer::Close;
    return Answer::Upgrade;
}

std::string responseHead(int status, const char *contentType, size_t contentLength)
{
    const char *text = status == 200 ? "200 OK" : status == 204 ? "204 No Content"
                     : status == 404 ? "404 Not Found"
                     : status == 421 ? "421 Misdirected Request" : "405 Method Not Allowed";
    std::string s = std::string("HTTP/1.1 ") + text + "\r\n";
    s += "Content-Security-Policy: default-src 'self'; frame-ancestors 'none'\r\n";
    s += "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n";
    s += "Cache-Control: no-store\r\nConnection: close\r\n";
    if (status == 405) s += "Allow: GET, HEAD\r\n";
    if (contentType) s += std::string("Content-Type: ") + contentType + "\r\n";
    if (status != 204) s += "Content-Length: " + number(contentLength) + "\r\n";
    return s + "\r\n";
}

std::string misdirectedResponse(bool head)
{
    const std::string text = "Open this page by the address shown on the phone.\n";
    return responseHead(421, "text/plain", text.size()) + (head ? std::string() : text);
}

std::string upgradeResponse(const std::string &key)
{
    return "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
           "Sec-WebSocket-Accept: " + webSocketAccept(key) + "\r\n\r\n";
}

} // namespace net
} // namespace flyingfish
