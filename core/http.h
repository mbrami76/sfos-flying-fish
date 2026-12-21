// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-006, REQ-COMP-001: strict parser of the one request a connection may
// send, the decision what to answer and the response header block.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "netaddress.h"

namespace flyingfish {
namespace net {

const size_t kMaxRequestBytes = 8 * 1024;
const unsigned kMaxRequestHeaders = 32;

struct HttpRequest {
    std::string method;
    std::string target;
    // Empty when the header is absent; a header listed here may appear only once.
    std::string host;
    std::string origin;
    std::string upgrade;
    std::string connection;
    std::string wsKey;
    std::string wsVersion;
    bool wsProtocol;
    HttpRequest() : wsProtocol(false) {}
};

class HttpParser {
public:
    enum Result { NeedMore, Request, Bad };

    HttpParser() : m_size(0), m_done(false), m_bad(false) {}

    // Takes bytes up to the end of the header block; consumed tells how many. Bytes left over
    // mean the sender did not wait for the answer.
    Result push(const uint8_t *data, size_t size, size_t *consumed);
    const HttpRequest &request() const { return m_request; }

private:
    bool parse();

    char m_buffer[kMaxRequestBytes];
    size_t m_size;
    bool m_done;
    bool m_bad;
    HttpRequest m_request;
};

enum class Resource { Index, Style, App, Favicon, Socket, None };

enum class Answer {
    Close,       // no answer at all
    Page,        // 200, or 204 for the icon
    NotFound,    // 404
    BadMethod,   // 405
    Misdirected, // 421: the Host is not an address of the phone
    Upgrade      // 101
};

// hosts are the addresses the program listens on.
Answer route(const HttpRequest &request, const std::vector<NetAddress> &hosts, uint16_t port,
             Resource *resource);

// Whether a Host value is an IP literal of the list with this port.
bool isAllowedHost(const std::string &host, const std::vector<NetAddress> &hosts, uint16_t port);

// The whole 421 answer, without its body for HEAD. It takes nothing from the request, so that
// nothing of the request or of the phone can be in it.
std::string misdirectedResponse(bool head);

// Header block of a page, 204, 404, 405 or 421 answer; the connection is closed after it.
std::string responseHead(int status, const char *contentType, size_t contentLength);
std::string upgradeResponse(const std::string &webSocketKey);

} // namespace net
} // namespace flyingfish
