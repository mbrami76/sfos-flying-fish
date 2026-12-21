// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-002, REQ-SEC-005, REQ-SEC-006: every protocol limit in one place, so that the
// receiving side never trusts a size that the sender announces.
#pragma once

#include <cstddef>
#include <cstdint>

namespace flyingfish {
namespace protocol {

const uint8_t kProtocolVersion = 1;

// Largest whole message (type byte included) a receiver accepts, per direction and state.
const size_t kMaxPreAuthMessage = 64;           // only AUTH and link-only types arrive before the password check
const size_t kMaxPageToHelperMessage = 8 * 1024;
const size_t kMaxHelperToPageMessage = 2 * 1024 * 1024;

const size_t kMaxPasswordBytes = 32;
const size_t kMaxTextBytes = 4096;
const size_t kMaxPeerAddressBytes = 46;
const uint8_t kMaxContact = 10;

// Only constants for now; enforced by the privileged part.
const unsigned kAuthTimeoutSeconds = 10;
const unsigned kMaxInputMessagesPerSecond = 2000;

} // namespace protocol
} // namespace flyingfish
