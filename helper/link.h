// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006: the privileged end of the Unix socket to the network part. It listens, takes one
// connection at a time from the expected user and group, and moves records. The socket is the
// only one of this process that others can reach.
#pragma once

#include <QtCore/QObject>
#include <QtCore/QSocketNotifier>

#include <memory>
#include <string>
#include <sys/types.h>

#include "record.h"

namespace flyingfish {

class LinkOwner {
public:
    virtual ~LinkOwner() {}
    virtual size_t recordLimit() = 0;
    virtual void linkAccepted() = 0;
    virtual void linkRecord(const uint8_t *data, size_t size) = 0;
    virtual void linkBadRecord(size_t announced) = 0;
    virtual void linkLost() = 0;
    virtual void linkRefused() = 0; // a peer that is not the network part, or a second one
};

class Link : public QObject {
    Q_OBJECT
public:
    struct Config {
        std::string path;
        gid_t group; // of the socket file; gid_t(-1): as the folder gives it
        uid_t netUid;
        gid_t netGid;
    };

    Link(const Config &config, LinkOwner *owner, QObject *parent = 0);
    ~Link();

    // Removes a socket that no process serves, so that nothing waits for it.
    static void removeStale(const std::string &path);

    // False, with a log line, when the socket cannot be made or another server answers on it.
    bool listen();
    // Writes out, then closes connection and socket and removes the file.
    void close();
    void send(const uint8_t *data, size_t size);
    // Writes out and ends the connection; linkLost() follows from the event loop.
    void drop();

private slots:
    void accept();
    void read();
    void write();

private:
    void flushNow();
    void closeConnection();

    const Config m_config;
    LinkOwner *const m_owner;
    int m_listen;
    int m_fd;
    bool m_dropped;
    QSocketNotifier *m_listenNotifier;
    QSocketNotifier *m_readNotifier;
    QSocketNotifier *m_writeNotifier;
    std::unique_ptr<protocol::RecordReader> m_reader;
    std::string m_out;
};

} // namespace flyingfish
