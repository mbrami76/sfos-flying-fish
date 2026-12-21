// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-PROC-001: the version reaches the programs.
#include <cstdio>
#include <cstring>

#include "version.h"

int main()
{
    const bool ok = std::strlen(flyingfish::version()) > 0;
    if (!ok)
        std::printf("FAIL!  : empty version\n");
    std::printf("Totals: %d passed, %d failed\n", ok ? 1 : 0, ok ? 0 : 1);
    return ok ? 0 : 1;
}
