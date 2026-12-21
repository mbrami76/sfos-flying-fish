// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002: turns command lines from a pipe into calls of the input module.
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QQueue>
#include <QtCore/QSocketNotifier>
#include <QtCore/QTimer>

#include "input.h"

class Driver : public QObject {
    Q_OBJECT
public:
    Driver(int width, int height, int pipeFd, QObject *parent = 0);
public slots:
    void start();
private slots:
    void readPipe();
    void next();
    void onReady();
    void onTextDone();
    void onTextRefused(int characters);
    void onFailed(int reason);
private:
    struct Step {
        int contact;
        int phase;
        int x;
        int y;
    };

    bool run(const QByteArray &line);
    bool touchPixel(int contact, int phase, int x, int y);
    void path(int contacts, const int *from, const int *to, int ms, int holdMs);

    flyingfish::Input m_input;
    int m_width;
    int m_height;
    int m_fd;
    QSocketNotifier *m_notifier;
    QByteArray m_buffer;
    QQueue<QByteArray> m_lines;
    QQueue<Step> m_steps;
    int m_stepMs;
    QTimer m_timer;
    bool m_typing;
};
