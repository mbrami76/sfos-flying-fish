// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-001: runs one test scenario around the capture module and prints what happened.
#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>

#include "capture.h"

struct Options {
    int scale;
    int seconds;
    QString ack;       // "auto", "none", "wrong" or "delay"
    int ackDelayMs;
    QString dump;
    int cycles;
    int maxBytes;
    int switchAfter;   // seconds, 0 = never
    int switchTo;
    Options() : scale(100), seconds(5), ack("auto"), ackDelayMs(0), cycles(0), maxBytes(0), switchAfter(0), switchTo(100) {}
};

class Driver : public QObject {
    Q_OBJECT
public:
    Driver(const Options &o, QObject *parent = 0);
public slots:
    void run();
private slots:
    void onFrame(quint32 number, int width, int height, const QByteArray &jpeg);
    void onFailed(int reason);
    void finish();
    void doSwitch();
    void nextCycle();
private:
    void ack(quint32 number);
    void report(const char *what);
    Options m_o;
    flyingfish::Capture m_cap;
    QElapsedTimer m_clock;
    QTimer m_end;
    int m_frames;
    long long m_bytes;
    int m_firstMs;
    bool m_dumped;
    int m_cycle;
    int m_exit;
    double m_cpu0;
};
