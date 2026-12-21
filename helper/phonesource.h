// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-005, REQ-SEC-006: what the phone overview reads, all of it open to the device user.
#pragma once

#include "status.h"

namespace flyingfish {

class PhoneSource : public status::Source {
public:
    bool read(const std::string &path, std::string *content) override;
    bool list(const std::string &path, std::vector<std::string> *names) override;
    bool space(const std::string &path, uint64_t *freeBytes, uint64_t *totalBytes) override;
    bool exists(const std::string &path) override;
    std::vector<status::InterfaceAddress> addresses() override;
};

} // namespace flyingfish
