// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-006
#include "text.h"

#include <QtCore/QStringList>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

#include <wayland-client.h>

#include <cstdio>

#include "eventlog.h"

namespace flyingfish {

namespace {

// Programs that watch the clipboard ask for a new selection at once; only later requests can
// come from the paste. Ctrl+V waits until no request came for this long, at most kSettleMaxMs.
const int kSettleMs = 100;
const int kSettleMaxMs = 1000;
// A field may ask more than once for one paste. The text is taken back this long after the
// last request, so that no request is answered with nothing.
const int kLingerMs = 200;

const char kPlain[] = "text/plain";
const char kPlainUtf8[] = "text/plain;charset=utf-8";

void logEvent(protocol::LogEvent event, uint32_t first = 0, uint32_t second = 0)
{
    char line[96];
    protocol::formatLogLine(event, 0, first, second, line, sizeof line);
    std::fprintf(stderr, "%s\n", line);
}

bool onWayland()
{
    return qobject_cast<QGuiApplication *>(QCoreApplication::instance())
        && QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

} // namespace

// The clipboard content of one paste. It reports each time the text is asked for.
class Text::Selection : public QMimeData {
public:
    Selection(Text *owner, const QByteArray &utf8) : m_owner(owner), m_utf8(utf8) {}

    QStringList formats() const
    {
        return QStringList() << QLatin1String(kPlain) << QLatin1String(kPlainUtf8);
    }

    bool hasFormat(const QString &format) const { return formats().contains(format); }

    // Qt may keep this object after the clipboard has moved on; the text must not stay in it.
    void wipe()
    {
        m_utf8.fill('\0');
        m_utf8.clear();
    }

protected:
    QVariant retrieveData(const QString &format, QVariant::Type type) const
    {
        if (!hasFormat(format)) return QVariant();
        if (m_owner) m_owner->requested();
        if (type == QVariant::String) return QString::fromUtf8(m_utf8);
        return m_utf8;
    }

private:
    QPointer<Text> m_owner;
    QByteArray m_utf8;
};

bool Text::displayAvailable()
{
    wl_display *display = wl_display_connect(0);
    if (!display) return false;
    wl_display_disconnect(display);
    return true;
}

Text::Text(Input *input, QObject *parent)
    : QObject(parent), m_input(input), m_offeredAt(0), m_sentAt(0), m_rejected(0), m_texts(0), m_typing(false),
      m_pasteCharacters(0), m_selections(0), m_lastRequestMs(-1), m_lastFullLogMs(-1)
{
    m_clock.start();
    QTimer *timers[] = { &m_settle, &m_window, &m_linger, &m_next };
    for (int i = 0; i < 4; ++i) timers[i]->setSingleShot(true);
    m_window.setTimerType(Qt::PreciseTimer);
    connect(&m_settle, SIGNAL(timeout()), this, SLOT(sendPaste()));
    connect(&m_window, SIGNAL(timeout()), this, SLOT(onPasteTimeout()));
    connect(&m_linger, SIGNAL(timeout()), this, SLOT(onRequestsOver()));
    connect(&m_next, SIGNAL(timeout()), this, SLOT(pump()));
    connect(input, SIGNAL(pasted()), this, SLOT(onPasted()));
    connect(input, SIGNAL(pasteFailed()), this, SLOT(onPasteFailed()));
    connect(input, SIGNAL(textDone()), this, SLOT(onTextDone()));
    connect(input, SIGNAL(textRefused(int)), this, SLOT(onTextRefused(int)));
    connect(input, SIGNAL(released()), this, SLOT(reset()));
    connect(input, SIGNAL(failed(int)), this, SLOT(reset()));
}

Text::~Text()
{
    clearClipboard();
}

void Text::announceMode()
{
    logEvent(protocol::LogEvent::TextModeChanged, uint32_t(mode()), uint32_t(reason()));
    emit modeChanged(mode(), reason());
}

void Text::setForceAscii(bool force)
{
    if (m_logic.setForceAscii(force)) announceMode();
}

void Text::resetPasteRefused()
{
    if (m_logic.resetRefused()) announceMode();
}

bool Text::refuse(text::Refusal refusal)
{
    // A full queue is reported at most once a second, however fast the texts keep coming.
    const qint64 now = m_clock.elapsed();
    if (refusal != text::Refusal::QueueFull || m_lastFullLogMs < 0 || now - m_lastFullLogMs >= 1000) {
        if (refusal == text::Refusal::QueueFull) m_lastFullLogMs = now;
        logEvent(protocol::LogEvent::TextRefused, uint32_t(refusal));
    }
    return false;
}

bool Text::type(const QByteArray &utf8)
{
    // REQ-FUNC-002: without a display nothing is typed, and no mode is guessed.
    if (!onWayland()) {
        refuse(text::Refusal::Unavailable);
        emit failed(NoDisplay);
        return false;
    }
    if (!m_input || !m_input->isOpen()) return refuse(text::Refusal::Unavailable);
    const text::Refusal refusal = m_logic.submit(std::string(utf8.constData(), size_t(utf8.size())));
    if (refusal != text::Refusal::None) return refuse(refusal);
    pump();
    return true;
}

// Starts the oldest waiting text, if none is in work.
void Text::pump()
{
    const text::Step step = m_logic.next();
    if (step.kind != text::Step::Idle) m_texts = int(step.texts);
    if (step.kind == text::Step::Keys) {
        startKeys(step);
    } else if (step.kind == text::Step::Paste) {
        std::string ascii;
        const size_t others = text::splitAscii(step.data, &ascii);
        m_pasteCharacters = int(others + ascii.size());
        if (!offer(step.data)) {
            m_logic.clear();
            refuse(text::Refusal::Unavailable);
            emit failed(NoDisplay);
            return;
        }
        m_offeredAt = m_clock.elapsed();
        m_settle.start(kSettleMs);
    }
}

void Text::startKeys(const text::Step &step)
{
    m_rejected = int(step.rejected);
    if (!step.data.empty()) {
        if (m_input && m_input->typeAscii(QByteArray(step.data.data(), int(step.data.size())))) {
            m_typing = true;
            return;
        }
        m_rejected += int(step.data.size());
    }
    complete();
}

// REQ-FUNC-002: a new selection for every paste; a second paste of the same one would not ask.
bool Text::offer(const std::string &utf8)
{
    Selection *selection = new Selection(this, QByteArray(utf8.data(), int(utf8.size())));
    QGuiApplication::clipboard()->setMimeData(selection);
    // Without an input device of the compositor Qt drops the request without a sign.
    if (QGuiApplication::clipboard()->mimeData() != selection) {
        delete selection;
        return false;
    }
    m_selection = selection;
    ++m_selections;
    return true;
}

bool Text::selectionIsOurs() const
{
    return m_selection && onWayland() && QGuiApplication::clipboard()->ownsClipboard();
}

// The compositor also drops the selection when this process ends, however it ends.
void Text::clearClipboard()
{
    m_linger.stop();
    if (!m_selection) return;
    static_cast<Selection *>(m_selection.data())->wipe();
    // A selection that another program has set meanwhile is theirs: leave it.
    if (selectionIsOurs()) QGuiApplication::clipboard()->clear();
    m_selection = 0;
}

// Called while Qt is serving the request: nothing may be changed here but the timers.
void Text::requested()
{
    const qint64 now = m_clock.elapsed();
    if (m_settle.isActive()) {
        if (now - m_offeredAt + kSettleMs <= kSettleMaxMs) m_settle.start(kSettleMs);
        return;
    }
    const bool first = !m_logic.pasteTaken();
    if (!m_logic.dataRequested(uint64_t(now))) return;
    if (first) {
        m_lastRequestMs = int(now - m_sentAt);
        m_window.stop();
    }
    m_linger.start(kLingerMs);
}

void Text::sendPaste()
{
    // Ctrl+V would paste what another program has put there meanwhile.
    if (!selectionIsOurs() || !m_input || !m_input->paste()) onPasteFailed();
}

void Text::onPasted()
{
    if (!m_logic.busy()) return;
    m_sentAt = m_clock.elapsed();
    m_logic.pasteSent(uint64_t(m_sentAt));
    m_window.start(int(text::kPasteWindowMs) + 1);
}

void Text::onPasteFailed()
{
    if (!m_logic.busy()) return;
    // Nothing was sent, which says nothing about the field: the mode stays.
    clearClipboard();
    m_rejected = m_pasteCharacters;
    complete();
}

void Text::onPasteTimeout()
{
    text::Step step;
    const uint64_t now = uint64_t(m_clock.elapsed());
    if (!m_logic.timeout(now, &step)) {
        // A timer may fire a little early.
        if (m_logic.busy() && !m_logic.pasteTaken()) m_window.start(10);
        return;
    }
    clearClipboard();
    // A forced mode was announced when it was set.
    if (m_logic.reason() == protocol::ReasonPasteRefused) announceMode();
    startKeys(step);
}

void Text::onRequestsOver()
{
    clearClipboard();
    complete();
}

void Text::onTextDone()
{
    if (!m_typing) return;
    m_typing = false;
    complete();
}

void Text::onTextRefused(int characters)
{
    if (!m_typing) return;
    m_typing = false;
    m_rejected += characters;
    complete();
}

// The current text is finished.
void Text::complete()
{
    const int count = m_rejected;
    const int texts = m_texts; // a done() below may start the next one
    m_rejected = 0;
    m_logic.finish();
    if (m_logic.waiting()) m_next.start(0);
    if (count > 0) {
        logEvent(protocol::LogEvent::TextRejected, uint32_t(count));
        emit rejected(count);
    }
    // REQ-FUNC-002: one for each text given, or the keys behind them would wait for ever.
    for (int i = 0; i < texts; ++i) emit done();
}

void Text::reset()
{
    m_settle.stop();
    m_window.stop();
    m_next.stop();
    m_logic.clear();
    m_typing = false;
    m_rejected = 0;
    clearClipboard();
}

void Text::releaseAll()
{
    if (m_input) m_input->releaseAll(); // reset() follows through released()
    else reset();
}

} // namespace flyingfish
