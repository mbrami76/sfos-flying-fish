// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-006
// Text of any script into the focused field: non-ASCII text is put on the clipboard and pasted
// with Ctrl+V through Input; ASCII text is typed. When the clipboard is not asked for after
// Ctrl+V the field has refused the paste and ASCII input is selected for the rest of the session.
// The program needs a QGuiApplication on the Wayland platform, without any window, and no extra
// group. The clipboard holds a text only for the time of its paste and is not restored.
// Nothing of a text is logged or written to a file.
#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QMimeData>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>

#include "input.h"
#include "textlogic.h"

namespace flyingfish {

class Text : public QObject {
    Q_OBJECT
public:
    // Values of the failed() signal.
    enum Failure {
        NoDisplay = 1 // no Wayland display, or the clipboard could not be set
    };

    // Whether a Wayland display can be reached. To be asked before a QGuiApplication is made:
    // Qt ends the process when there is none.
    static bool displayAvailable();

    // One object per session. input must be open for type() to accept a text.
    explicit Text(Input *input, QObject *parent = 0);
    ~Text();

    void setForceAscii(bool force);
    // On the user's request only: the next non-ASCII text is pasted again after a refused paste.
    void resetPasteRefused();
    // False when the whole text is refused. Otherwise done() follows, after rejected() if
    // characters were left out (both may come from within this call); releaseAll() drops the
    // text without either.
    bool type(const QByteArray &utf8);
    // Drops all texts, empties the clipboard and releases everything in Input.
    void releaseAll();

    int mode() const { return m_logic.mode(); }     // protocol::TextModeCode
    int reason() const { return m_logic.reason(); } // protocol::TextModeReason

    // For tests: clipboard selections set so far, and the time from Ctrl+V to the request that
    // showed the last paste as taken (-1: none). No content.
    int selectionsSet() const { return m_selections; }
    int lastRequestMs() const { return m_lastRequestMs; }

signals:
    void modeChanged(int mode, int reason);
    void rejected(int count);
    void done();
    void failed(int reason);

private slots:
    void pump();
    void sendPaste();
    void onPasted();
    void onPasteFailed();
    void onPasteTimeout();
    void onTextDone();
    void onTextRefused(int characters);
    void onRequestsOver();
    void reset();

private:
    class Selection;
    friend class Selection;

    bool refuse(text::Refusal refusal);
    void startKeys(const text::Step &step);
    bool offer(const std::string &utf8);
    bool selectionIsOurs() const;
    void clearClipboard();
    void requested();
    void complete();
    void announceMode();

    QPointer<Input> m_input;
    text::Logic m_logic;
    QElapsedTimer m_clock;
    QTimer m_settle;  // quiet time between setting the clipboard and Ctrl+V
    QTimer m_window;  // the time a paste has to ask for the text
    QTimer m_linger;  // quiet time after the last request, before the text is taken back
    QTimer m_next;    // the next waiting text, from the event loop
    qint64 m_offeredAt;
    qint64 m_sentAt;
    QPointer<QMimeData> m_selection; // what this object put on the clipboard, while it is there
    int m_rejected;   // of the text being typed
    int m_texts;      // submitted texts in the one in work
    bool m_typing;
    int m_pasteCharacters; // all characters of the text being pasted
    int m_selections;
    int m_lastRequestMs;
    qint64 m_lastFullLogMs; // when a full queue was last logged, or -1
};

} // namespace flyingfish
