// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-003: a signal to end leaves through the event loop, so that the server is stopped first.
#pragma once

#include <QtCore/QCoreApplication>

namespace flyingfish {

// SIGTERM, SIGHUP and SIGINT make the application quit.
bool quitOnSignals(QCoreApplication *application);

} // namespace flyingfish
