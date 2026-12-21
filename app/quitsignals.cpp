// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-003
#include "quitsignals.h"

#include <QtCore/QSocketNotifier>

#include <csignal>
#include <fcntl.h>
#include <unistd.h>

namespace flyingfish {

namespace {

int g_pipe[2] = {-1, -1};

void onSignal(int)
{
    const char byte = 1;
    const ssize_t written = write(g_pipe[1], &byte, 1);
    (void)written;
}

} // namespace

bool quitOnSignals(QCoreApplication *application)
{
    if (pipe2(g_pipe, O_CLOEXEC | O_NONBLOCK) != 0) return false;
    QSocketNotifier *notifier = new QSocketNotifier(g_pipe[0], QSocketNotifier::Read, application);
    QObject::connect(notifier, SIGNAL(activated(int)), application, SLOT(quit()));
    struct sigaction action = {};
    action.sa_handler = onSignal;
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    return sigaction(SIGTERM, &action, 0) == 0 && sigaction(SIGHUP, &action, 0) == 0
        && sigaction(SIGINT, &action, 0) == 0;
}

} // namespace flyingfish
