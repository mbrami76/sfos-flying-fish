// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003: test driver of the text module; see main.cpp.
#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QQueue>
#include <QtCore/QSocketNotifier>
#include <QtCore/QTimer>

#include "input.h"
#include "text.h"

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
    void onDone();
    void onModeChanged(int mode, int reason);
    void onRejected(int count);
    void onFailed(int reason);

private:
    bool run(const QByteArray &line);
    void say(const char *format, int first = 0, int second = 0);

    int m_width;
    int m_height;
    int m_fd;
    int m_outstanding; // accepted texts without done()
    bool m_idle;       // "idle" waits for them
    flyingfish::Input m_input;
    flyingfish::Text m_text;
    QSocketNotifier *m_notifier;
    QByteArray m_buffer;
    QQueue<QByteArray> m_lines;
    QTimer m_timer;
    QElapsedTimer m_clock;
};
