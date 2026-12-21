// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-006: the certificate of the phone and the TLS settings.
#pragma once

#include <openssl/ssl.h>
#include <string>

// Loads key and certificate from certDir, making both once if there are none, writes the
// fingerprint file into publicDir and returns the server context; null with error set.
SSL_CTX *createTlsContext(const std::string &certDir, const std::string &publicDir, std::string *error);
