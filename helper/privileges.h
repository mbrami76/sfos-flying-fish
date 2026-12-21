// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006: cuts the process down to the rights it needs. The service starts as the device
// user, whose groups include more than that, with the two capabilities needed to change them.
#pragma once

#include <string>

namespace flyingfish {

// Call before any thread is made: capabilities belong to a thread. Leaves the effective group
// and at most uinputGroup, and no capability. Returns 0, or the number of the step that failed;
// the process must then end.
//   1 group unknown, 2 groups not set, 3 bounding set, 4 capabilities, 5 a group too many
int dropPrivileges(const std::string &uinputGroup);

} // namespace flyingfish
