// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-COMP-001, REQ-SEC-006
// Network-facing part. It has no device rights.
#include <QtCore/QCoreApplication>
#include <QtCore/QSocketNotifier>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

#include "server.h"
#include "tls.h"
#include "version.h"

namespace {

int stopPipe[2];

void requestStop(int)
{
    const char byte = 0;
    if (write(stopPipe[1], &byte, 1) < 0) _exit(0);
}

// The page is read once: the served bytes cannot change while the program runs.
bool loadPages(const std::string &folder, std::vector<Page> *pages)
{
    // In the order of the resources of the request parser.
    static const struct { const char *file; const char *type; } files[] = {
        {"index.html", "text/html; charset=utf-8"}, {"style.css", "text/css; charset=utf-8"},
        {"app.js", "text/javascript; charset=utf-8"},
    };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        std::ostringstream body;
        // The scripts go out as one: a browser fetches a page's files at once, and with one more
        // tab open that many connections pass the limit per address.
        std::vector<std::string> parts(1, files[i].file);
        if (parts[0] == "app.js") parts.insert(parts.begin(), {"protocol.js", "input.js"});
        for (size_t p = 0; p < parts.size(); ++p) {
            std::ifstream file((folder + "/" + parts[p]).c_str(), std::ios::binary);
            if (!file || !(body << file.rdbuf())) return false;
        }
        Page page = {files[i].type, body.str()};
        pages->push_back(page);
    }
    return true;
}

int fail(const std::string &why)
{
    std::fprintf(stderr, "sfos-flying-fish-net: %s\n", why.c_str());
    return 1;
}

} // namespace

int main(int argc, char **argv)
{
    umask(077);
    QCoreApplication app(argc, argv);
    std::fprintf(stderr, "sfos-flying-fish-net %s\n", flyingfish::version());

    Settings settings;
    std::string error = settings.read(argc, argv);
    if (!error.empty()) return fail(error);
    std::vector<Page> pages;
    if (!loadPages(settings.webDir, &pages)) return fail("cannot read the page files");
    SSL_CTX *tls = createTlsContext(settings.certDir, settings.publicDir, &error);
    if (!tls) return fail(error);

    std::signal(SIGPIPE, SIG_IGN);
    if (pipe(stopPipe) != 0) return fail("cannot make a pipe");
    QSocketNotifier stop(stopPipe[0], QSocketNotifier::Read);
    QObject::connect(&stop, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    std::signal(SIGTERM, requestStop);
    std::signal(SIGINT, requestStop);

    Server server(settings, tls, pages);
    if (!server.start()) return fail("cannot listen");
    const int result = app.exec();
    if (result) return fail("cannot listen");
    std::fprintf(stderr, "server-stopped\n");
    return result;
}
