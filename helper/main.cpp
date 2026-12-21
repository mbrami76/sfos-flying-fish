// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-003, REQ-SEC-006
// Privileged part: screen capture and input behind a password. It has no network socket.
//
// sfos-flying-fish-helper [--config FILE] [--link-socket PATH] [--link-group GROUP]
//                         [--net-uid N] [--net-gid N] [--interfaces LIST] [--public-dir DIR]
//                         [--uinput-group NAME] [--start-now]
// Started by the system bus it serves the control interface; the server runs only after Start,
// and the process ends when it was stopped and unused for a while. --start-now is for tests only:
// no control interface; it starts the server
// at once and writes the password to standard output if that is a pipe or a terminal, never a
// file; SIGUSR1 then stops the server and SIGUSR2 starts it again.
#include <QtCore/QSocketNotifier>
#include <QtGui/QGuiApplication>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "busservice.h"
#include "control.h"
#include "eventlog.h"
#include "privileges.h"
#include "settings.h"
#include "text.h"
#include "version.h"

using namespace flyingfish;

namespace {

const int kDisplayAttempts = 10; // one second apart
const char kDefaultWayland[] = "/run/display/wayland-0";

int g_signals[2];

void onSignal(int sig)
{
    const char c = char(sig);
    if (write(g_signals[1], &c, 1) < 0) { /* full: a signal is already waiting */ }
}

bool isSocket(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISSOCK(st.st_mode);
}

int missing(const char *what)
{
    std::fprintf(stderr, "environment-missing: %s\n", what);
    return 1;
}

// What the modules need from the environment. The keyboard layout is read and written through
// the settings of HOME over the session bus: with another HOME it would do nothing, silently.
int checkEnvironment()
{
    struct stat st;
    const char *home = std::getenv("HOME");
    if (!home || stat(home, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid())
        return missing("HOME (the home folder of the user this runs as)");
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    if (!runtime || stat(runtime, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid())
        return missing("XDG_RUNTIME_DIR");
    if (!std::getenv("WAYLAND_DISPLAY")) {
        if (!isSocket(kDefaultWayland)) return missing("WAYLAND_DISPLAY");
        setenv("WAYLAND_DISPLAY", kDefaultWayland, 1);
    }
    if (!std::getenv("DBUS_SESSION_BUS_ADDRESS")) {
        const std::string bus = std::string(runtime) + "/dbus/user_bus_socket";
        if (!isSocket(bus)) return missing("DBUS_SESSION_BUS_ADDRESS (session bus)");
        setenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + bus).c_str(), 1);
    }
    return 0;
}

// REQ-SEC-002: for tests only. A regular file or a log socket never gets the password.
void showPassword(const Control &control)
{
    struct stat st;
    if (fstat(STDOUT_FILENO, &st) != 0 || (!S_ISFIFO(st.st_mode) && !isatty(STDOUT_FILENO))) return;
    char text[auth::kShownChars + 2];
    if (!control.password(text)) return;
    text[auth::kShownChars] = '\n';
    if (write(STDOUT_FILENO, text, auth::kShownChars + 1) < 0) { /* nobody reads */ }
    auth::wipe(text, sizeof text);
}

} // namespace

int main(int argc, char **argv)
{
    umask(077);
    std::fprintf(stderr, "sfos-flying-fish-helper %s\n", version());

    Settings settings;
    const std::string error = settings.read(argc, argv);
    if (!error.empty()) {
        std::fprintf(stderr, "sfos-flying-fish-helper: %s\n", error.c_str());
        return 1;
    }
    // REQ-SEC-006: first of all, while there is one thread.
    if (const int step = dropPrivileges(settings.uinputGroup)) {
        char line[96];
        protocol::formatLogLine(protocol::LogEvent::PrivilegesFailed, 0, uint32_t(step), 0, line, sizeof line);
        std::fprintf(stderr, "%s\n", line);
        return 1;
    }
    // REQ-SEC-002: no core file and no debugger of the same user gets at the password. Set after
    // the change of rights, which resets it.
    prctl(PR_SET_DUMPABLE, 0);
    // Nothing waits for a socket that an earlier crash left behind.
    Link::removeStale(settings.link.path);
    if (const int status = checkEnvironment()) return status;
    // Qt ends the process when there is no display, so it is waited for first.
    for (int i = 1; !Text::displayAvailable(); ++i) {
        if (i == kDisplayAttempts) return missing("a Wayland display that answers");
        sleep(1);
    }
    setenv("QT_QPA_PLATFORM", "wayland", 1);
    QGuiApplication app(argc, argv);

    // Before any module: input puts these back after its own handling of a signal.
    std::signal(SIGPIPE, SIG_IGN);
    if (pipe2(g_signals, O_NONBLOCK | O_CLOEXEC) != 0) return 1;
    std::signal(SIGTERM, onSignal);
    std::signal(SIGINT, onSignal);

    Control control(settings.link);
    QSocketNotifier signals_(g_signals[0], QSocketNotifier::Read);
    QObject::connect(&signals_, &QSocketNotifier::activated, &app, [&]() {
        char c = 0;
        if (read(g_signals[0], &c, 1) != 1) return;
        if (c == SIGUSR1) {
            control.stop();
        } else if (c == SIGUSR2) {
            if (control.start()) showPassword(control);
        } else {
            control.stop(control::StopShuttingDown);
            app.quit();
        }
    });
    if (settings.startNow) {
        std::signal(SIGUSR1, onSignal);
        std::signal(SIGUSR2, onSignal);
        if (!control.start()) return 1;
        showPassword(control);
        return app.exec();
    }
    Service service(control, settings);
    if (!service.start()) {
        std::fprintf(stderr, "sfos-flying-fish-helper: cannot take the name on the system bus\n");
        return 1;
    }
    return app.exec();
}
