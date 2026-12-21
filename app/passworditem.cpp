// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002
#include "passworditem.h"

#include <QtGui/QFont>
#include <QtGui/QPainter>

namespace flyingfish {

void PasswordItem::setClient(Client *client)
{
    if (client == m_client) return;
    if (m_client) m_client->disconnect(this);
    m_client = client;
    if (m_client) connect(m_client, SIGNAL(secretChanged()), this, SLOT(repaint()));
    emit clientChanged();
    update();
}

void PasswordItem::setColor(const QColor &color)
{
    if (color == m_color) return;
    m_color = color;
    emit colorChanged();
    update();
}

void PasswordItem::paint(QPainter *painter)
{
    if (!m_client || m_client->secret().empty()) return;
    const appview::Secret &secret = m_client->secret();
    // The characters stay together also where the item is much wider than high.
    const qreal cell = qMin(width() / appview::Secret::kLength, height() * qreal(0.55));
    const qreal left = (width() - cell * appview::Secret::kLength) / 2;
    QFont font(QStringLiteral("monospace"));
    font.setStyleHint(QFont::TypeWriter);
    font.setBold(true);
    // A monospace character is about 0.6 of the size wide.
    font.setPixelSize(qMax(1, int(qMin(cell / 0.62, height() * 0.8))));
    painter->setFont(font);
    painter->setPen(m_color);
    for (size_t i = 0; i < secret.length(); ++i)
        painter->drawText(QRectF(left + i * cell, 0, cell, height()), Qt::AlignCenter,
                          QString(QLatin1Char(secret.at(i))));
}

} // namespace flyingfish
