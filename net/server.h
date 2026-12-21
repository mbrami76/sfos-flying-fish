// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-004, REQ-SEC-006, REQ-CONN-001, REQ-CONN-002, REQ-COMP-001: the
// sockets. The rules are in core; this part moves bytes and carries out the actions.
#pragma once

#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <memory>
#include <openssl/ssl.h>
#include <string>
#include <vector>

#include "http.h"
#include "record.h"
#include "session.h"
#include "settings.h"
#include "websocket.h"

class QSocketNotifier;

struct Page {
    const char *contentType;
    std::string body;
};

class Server : public QObject, private flyingfish::net::SessionActions {
public:
    Server(const Settings &settings, SSL_CTX *tls, const std::vector<Page> &pages);
    ~Server();
    // False when the program cannot run.
    bool start();

private:
    struct Listener {
        int fd;
        flyingfish::net::NetAddress address;
        unsigned scope;
        QSocketNotifier *notifier;
    };
    struct Client;

    void toHelper(const uint8_t *data, size_t size) override;
    void toPage(int id, const uint8_t *data, size_t size) override;
    void ping(int id) override;
    void close(int id, int code) override;
    void abort(int id) override;
    void dropLink() override;
    void log(flyingfish::protocol::LogEvent event, const flyingfish::protocol::PeerAddress *peer,
             uint32_t first, uint32_t second) override;

    uint64_t now() const;
    void tick();
    bool updateListeners(bool starting);
    void acceptFrom(int fd);
    void serve(int id, bool readable);
    void handshake(Client &c);
    void readClient(int id);
    void takeBytes(int id, const uint8_t *data, size_t size);
    void takeRequest(int id);
    void queue(Client &c, const std::string &bytes);
    void flush(Client &c);
    void watch(Client &c);
    void connectLink();
    void closeLink();
    void closeListeners();
    void readLink();
    void flushLink();
    // Removes what was marked as gone, after the call that marked it has returned.
    void reap();

    const Settings m_settings;
    SSL_CTX *const m_tls;
    const std::vector<Page> m_pages;
    flyingfish::net::Sessions m_sessions;
    std::vector<Listener> m_listeners;
    std::unique_ptr<Client> m_clients[flyingfish::net::kMaxConnections];
    QTimer m_timer;
    uint64_t m_lastScan;

    int m_link;
    bool m_listened; // the addresses have been opened once
    bool m_failed;   // that first time did not work
    bool m_linkDrop;
    bool m_linkPeerReported;
    QSocketNotifier *m_linkRead;
    QSocketNotifier *m_linkWrite;
    std::unique_ptr<flyingfish::protocol::RecordReader> m_reader;
    std::string m_linkOut;
};
