// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002: paints the password from its holder, one character at a time, so that it is never a
// string of the user interface.
#pragma once

#include <QtGui/QColor>
#include <QtQuick/QQuickPaintedItem>

#include "client.h"

namespace flyingfish {

class PasswordItem : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(flyingfish::Client *client READ client WRITE setClient NOTIFY clientChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)

public:
    explicit PasswordItem(QQuickItem *parent = 0) : QQuickPaintedItem(parent), m_client(0) {}

    Client *client() const { return m_client; }
    void setClient(Client *client);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);
    void paint(QPainter *painter);

signals:
    void clientChanged();
    void colorChanged();

private slots:
    void repaint() { update(); }

private:
    Client *m_client;
    QColor m_color;
};

} // namespace flyingfish
