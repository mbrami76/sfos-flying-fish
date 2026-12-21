// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-005, REQ-SEC-006: a scripted stand-in for the privileged part. It accepts
// the link, speaks the protocol and prints what it receives; a line with VIOLATION is a fault of
// the network part. Test data only.
//
// fake-helper SOCKET PICTURE.jpg [DELAY-MS]
//   password abcd-2345: ok; busy-0000: busy; anything else: wrong, rate limited after 30 in a row
// fake-helper --run-as UID GID PROGRAM ARGS...   starts a program without supplementary groups
// fake-helper --connect SOCKET   connects to a link and says whether the other end closes it
//
//   text "big": a frame of the largest size; "bad": an unknown message; "long": an oversize
//   record; "bye", "close": the message of that name
#include <cstdio>
#include <grp.h>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

#include "protocol.h"
#include "record.h"

using namespace flyingfish::protocol;

namespace {

std::string g_jpeg;
int g_delay = 0;
int g_wrong = 0;

long long now()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

bool sendAll(int fd, const uint8_t *data, size_t size)
{
    while (size) {
        const ssize_t n = send(fd, data, size, MSG_NOSIGNAL);
        if (n <= 0) return false;
        data += n;
        size -= size_t(n);
    }
    return true;
}

bool sendRecord(int fd, const std::vector<uint8_t> &message)
{
    std::vector<uint8_t> record(message.size() + 4);
    appendRecord(&message[0], message.size(), &record[0], record.size());
    return sendAll(fd, &record[0], record.size());
}

bool sendMessage(int fd, const Message &m)
{
    std::vector<uint8_t> out(kMaxHelperToPageMessage);
    const size_t n = encode(m, &out[0], out.size());
    out.resize(n);
    return n && sendRecord(fd, out);
}

bool sendFrame(int fd, uint32_t number, size_t total)
{
    std::string jpeg = g_jpeg;
    // Padding before the end marker makes a frame of a wanted size.
    if (total > 9 + jpeg.size()) jpeg.insert(jpeg.size() - 2, total - 9 - jpeg.size(), '\0');
    Message m;
    m.type = MsgType::Frame;
    m.number = number;
    m.width = 180;
    m.height = 400;
    m.data = reinterpret_cast<const uint8_t *>(jpeg.data());
    m.size = jpeg.size();
    return sendMessage(fd, m);
}

void serve(int fd)
{
    RecordReader reader(kMaxPageToHelperMessage);
    bool authenticated = false, connected = false;
    long long resultAt = 0, frameAt = 0;
    int result = 0;
    uint32_t number = 0;
    uint8_t buffer[16384];
    for (;;) {
        const long long t = now();
        if (resultAt && t >= resultAt) {
            resultAt = 0;
            Message m;
            m.type = MsgType::AuthResult;
            m.result = uint8_t(result);
            m.waitSeconds = 30;
            if (!sendMessage(fd, m)) return;
            std::printf("sent AUTH_RESULT %d\n", result);
            if (result != AuthOk) {
                Message close;
                close.type = MsgType::Close;
                sendMessage(fd, close);
            }
            if (result == AuthOk) {
                authenticated = true;
                Message mode;
                mode.type = MsgType::TextMode;
                sendMessage(fd, mode);
                sendFrame(fd, ++number, 0);
            }
        }
        if (frameAt && t >= frameAt) {
            frameAt = 0;
            if (authenticated) sendFrame(fd, ++number, 0);
        }
        pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 20) <= 0) continue;
        const ssize_t got = recv(fd, buffer, sizeof buffer, 0);
        if (got <= 0) return;
        for (size_t used = 0; used < size_t(got);) {
            size_t taken = 0;
            const RecordResult r = reader.push(buffer + used, size_t(got) - used, &taken);
            used += taken;
            if (r == RecordResult::NeedMore) continue;
            if (r != RecordResult::Record) { std::printf("VIOLATION record\n"); return; }
            Message m;
            const DecodeError e = decode(Direction::NetToHelper,
                                         authenticated ? State::Authenticated : State::NotAuthenticated,
                                         reader.message(), reader.size(), &m);
            if (e != DecodeError::Ok) {
                std::printf("VIOLATION %s type %d\n", decodeErrorName(e), reader.message()[0]);
                return;
            }
            std::printf("recv %s %zu\n", msgTypeName(m.type), reader.size());
            switch (m.type) {
            case MsgType::ClientConnected:
                if (connected) std::printf("VIOLATION second client\n");
                connected = true;
                break;
            case MsgType::ClientGone:
                connected = false;
                authenticated = false;
                frameAt = 0;
                break;
            case MsgType::Auth: {
                if (!connected || resultAt) std::printf("VIOLATION auth out of order\n");
                const std::string password(reinterpret_cast<const char *>(m.data), m.size);
                if (password == "abcd-2345") { result = AuthOk; g_wrong = 0; }
                else if (password == "busy-0000") result = AuthBusy;
                else result = ++g_wrong > 30 ? AuthRateLimited : AuthWrongPassword;
                resultAt = now() + g_delay + 1;
                break;
            }
            case MsgType::FrameAck:
                if (m.number == number) frameAt = now() + 300;
                break;
            case MsgType::Text: {
                const std::string text(reinterpret_cast<const char *>(m.data), m.size);
                Message out;
                if (text == "big") sendFrame(fd, ++number, kMaxHelperToPageMessage);
                else if (text == "bad") sendRecord(fd, std::vector<uint8_t>(1, 0x99));
                else if (text == "long") {
                    const uint8_t header[4] = {0x7F, 0xFF, 0xFF, 0xFF};
                    sendAll(fd, header, sizeof header);
                } else if (text == "bye") { out.type = MsgType::Bye; sendMessage(fd, out); }
                else if (text == "close") { out.type = MsgType::Close; sendMessage(fd, out); }
                break;
            }
            default:
                break;
            }
        }
    }
}

} // namespace

int main(int argc, char **argv)
{
    if (argc > 4 && std::strcmp(argv[1], "--run-as") == 0) {
        if (setgroups(0, 0) != 0 || setgid(gid_t(std::atoi(argv[3]))) != 0
            || setuid(uid_t(std::atoi(argv[2]))) != 0)
            return 1;
        execv(argv[4], argv + 4);
        return 1;
    }
    if (argc > 2 && std::strcmp(argv[1], "--connect") == 0) {
        sockaddr_un to;
        std::memset(&to, 0, sizeof to);
        to.sun_family = AF_UNIX;
        std::strncpy(to.sun_path, argv[2], sizeof to.sun_path - 1);
        const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0 || connect(fd, reinterpret_cast<sockaddr *>(&to), sizeof to) != 0) {
            std::printf("connect failed\n");
            return 0;
        }
        pollfd p = {fd, POLLIN, 0};
        char byte;
        std::printf(poll(&p, 1, 2000) > 0 && recv(fd, &byte, 1, 0) <= 0 ? "closed\n" : "open\n");
        return 0;
    }
    if (argc < 3) return 2;
    std::setvbuf(stdout, 0, _IOLBF, 0);
    if (FILE *f = std::fopen(argv[2], "rb")) {
        char buffer[4096];
        for (size_t n; (n = std::fread(buffer, 1, sizeof buffer, f)) > 0;) g_jpeg.append(buffer, n);
        std::fclose(f);
    }
    if (g_jpeg.size() < 4) return 2;
    if (argc > 3) g_delay = std::atoi(argv[3]);

    sockaddr_un address;
    std::memset(&address, 0, sizeof address);
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, argv[1], sizeof address.sun_path - 1);
    unlink(argv[1]);
    const int server = socket(AF_UNIX, SOCK_STREAM, 0);
    // Anyone may connect: the peer check under test is that of the network part.
    if (server < 0 || bind(server, reinterpret_cast<sockaddr *>(&address), sizeof address) != 0
        || chmod(argv[1], 0666) != 0 || listen(server, 4) != 0)
        return 1;
    std::printf("ready\n");
    for (;;) {
        const int fd = accept(server, 0, 0);
        if (fd < 0) return 1;
        std::printf("link open\n");
        serve(fd);
        std::printf("link closed\n");
        close(fd);
    }
}
