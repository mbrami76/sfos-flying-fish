// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-004, REQ-SEC-005, REQ-SEC-006, REQ-FUNC-001, REQ-FUNC-002,
// REQ-FUNC-003: the server of the privileged part. The rules are in core/controllogic; this part
// joins them to the link socket and to capture, input and text. It needs a QGuiApplication on
// the Wayland platform.
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>

#include "capture.h"
#include "controllogic.h"
#include "input.h"
#include "link.h"
#include "phonesource.h"
#include "status.h"

namespace flyingfish {

class Text;

class Control : public QObject, private control::Actions, private LinkOwner {
    Q_OBJECT
public:
    explicit Control(const Link::Config &link, QObject *parent = 0);
    ~Control();

    // A new password, then listening. False when the server could not start.
    bool start();
    // Ends a session, closes the socket and forgets the password.
    void stop(control::StopReason reason = control::StopRequested);

    // Status, for the application.
    bool running() const { return m_logic.running(); }
    control::StopReason stopReason() const { return m_logic.stopReason(); }
    // xxx-xxx-xxx; false when the server does not run.
    bool password(char out[auth::kShownChars + 1]) const;
    bool connected() const { return m_logic.connected(); }
    QString peer() const { return QString::fromLatin1(m_logic.peer()); }
    int textMode() const { return m_logic.textMode(); }
    bool forceAscii() const { return m_logic.forceAscii(); }
    void setForceAscii(bool force);

signals:
    void statusChanged();

private slots:
    void onTimer();
    void onFrame(quint32 number, int width, int height, const QByteArray &jpeg);
    void onCaptureFailed(int reason);
    void onInputFailed(int reason);
    void onTextModeChanged(int mode, int reason);
    void onTextRejected(int count);
    void onTextDone();
    void onTextFailed(int reason);

private:
    // control::Actions
    bool listen() override;
    void shutdown() override;
    void toNet(const uint8_t *data, size_t size) override;
    void dropLink() override;
    control::CaptureStart startCapture(int *reason) override;
    void stopCapture() override;
    void setScale(int percent) override;
    void acknowledge(uint32_t number) override;
    bool openInput() override;
    void closeInput() override;
    void touch(int contact, int phase, int x, int y) override;
    void setOrientation(int orientation) override;
    void key(int key, int action, int modifiers) override;
    void openText(bool forceAscii) override;
    void closeText() override;
    bool typeText(const uint8_t *utf8, size_t size) override;
    void resetText() override;
    void setTextForceAscii(bool force) override;
    void textMode(int *mode, int *reason) override;
    protocol::PhoneStatus readStatus(const char *peer, bool restart) override;
    void log(protocol::LogEvent event, const protocol::PeerAddress *peer, uint32_t first,
             uint32_t second) override;
    void changed() override;

    // LinkOwner
    size_t recordLimit() override;
    void linkAccepted() override;
    void linkRecord(const uint8_t *data, size_t size) override;
    void linkBadRecord(size_t announced) override;
    void linkLost() override;
    void linkRefused() override;

    uint64_t now() const;
    // Arms the timer for the next deadline of the rules; without one the process sleeps.
    void schedule();

    control::Control m_logic;
    Link m_link;
    Capture m_capture;
    Input m_input;
    PhoneSource m_phone;
    status::Sampler m_sampler;
    Text *m_text;
    QTimer m_timer;
    bool m_startingCapture;
    int m_captureFailure;
};

} // namespace flyingfish
