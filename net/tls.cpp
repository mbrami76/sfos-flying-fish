// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-001, REQ-SEC-006
#include "tls.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool directory(const std::string &path, mode_t mode)
{
    if (mkdir(path.c_str(), mode) != 0 && errno != EEXIST) return false;
    struct stat s;
    // The mode is set outright: it must not depend on the file creation mask.
    return lstat(path.c_str(), &s) == 0 && S_ISDIR(s.st_mode) && s.st_uid == geteuid()
           && chmod(path.c_str(), mode) == 0;
}

// Replaces a file in one step, so that a half written one is never read.
bool writeFile(const std::string &path, const char *data, size_t size, mode_t mode)
{
    const std::string next = path + ".new";
    unlink(next.c_str());
    const int fd = open(next.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0) return false;
    bool ok = fchmod(fd, mode) == 0 && write(fd, data, size) == ssize_t(size) && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    return ok && rename(next.c_str(), path.c_str()) == 0;
}

bool addExtension(X509 *cert, int nid, const char *value)
{
    X509V3_CTX context;
    X509V3_set_ctx(&context, cert, cert, 0, 0, 0);
    X509_EXTENSION *extension = X509V3_EXT_conf_nid(0, &context, nid, const_cast<char *>(value));
    const bool ok = extension && X509_add_ext(cert, extension, -1) == 1;
    X509_EXTENSION_free(extension);
    return ok;
}

// ECDSA P-256, self-signed; key and certificate in one file.
bool generate(const std::string &path)
{
    EVP_PKEY *key = 0;
    EVP_PKEY_CTX *context = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, 0);
    bool ok = context && EVP_PKEY_keygen_init(context) == 1
              && EVP_PKEY_CTX_set_ec_paramgen_curve_nid(context, NID_X9_62_prime256v1) == 1
              && EVP_PKEY_keygen(context, &key) == 1;
    EVP_PKEY_CTX_free(context);
    X509 *cert = ok ? X509_new() : 0;
    BIGNUM *serial = BN_new();
    ok = cert && serial && X509_set_version(cert, 2) == 1
         && BN_rand(serial, 127, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY) == 1
         && BN_to_ASN1_INTEGER(serial, X509_get_serialNumber(cert))
         // A day back and twenty years ahead: the file is never renewed.
         && X509_gmtime_adj(X509_getm_notBefore(cert), -86400L)
         && X509_time_adj_ex(X509_getm_notAfter(cert), 7305, 0, 0) && X509_set_pubkey(cert, key) == 1;
    BN_free(serial);
    if (ok) {
        X509_NAME *name = X509_get_subject_name(cert);
        ok = X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                                        reinterpret_cast<const unsigned char *>("Flying Fish"), -1, -1, 0) == 1
             && X509_set_issuer_name(cert, name) == 1
             && addExtension(cert, NID_basic_constraints, "critical,CA:FALSE")
             && addExtension(cert, NID_key_usage, "critical,digitalSignature")
             && addExtension(cert, NID_ext_key_usage, "serverAuth")
             && X509_sign(cert, key, EVP_sha256()) > 0;
    }
    BIO *pem = ok ? BIO_new(BIO_s_mem()) : 0;
    ok = pem && PEM_write_bio_PrivateKey(pem, key, 0, 0, 0, 0, 0) == 1 && PEM_write_bio_X509(pem, cert) == 1;
    if (ok) {
        char *data = 0;
        const long size = BIO_get_mem_data(pem, &data);
        ok = writeFile(path, data, size_t(size), 0600);
    }
    BIO_free(pem);
    X509_free(cert);
    EVP_PKEY_free(key);
    return ok;
}

bool writeFingerprint(X509 *cert, const std::string &path)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned size = 0;
    if (X509_digest(cert, EVP_sha256(), digest, &size) != 1) return false;
    std::string text;
    for (unsigned i = 0; i < size; ++i) {
        char pair[4];
        std::snprintf(pair, sizeof pair, i ? ":%02X" : "%02X", digest[i]);
        text += pair;
    }
    text += '\n';
    return writeFile(path, text.data(), text.size(), 0644);
}

} // namespace

SSL_CTX *createTlsContext(const std::string &certDir, const std::string &publicDir, std::string *error)
{
    // The settings are all made here; no system configuration file is read.
    OPENSSL_init_ssl(OPENSSL_INIT_NO_LOAD_CONFIG, 0);
    const std::string identity = certDir + "/identity.pem";
    if (!directory(certDir, 0700)) return *error = "cannot use the certificate folder", nullptr;
    struct stat s;
    if (lstat(identity.c_str(), &s) != 0) {
        if (errno != ENOENT || !generate(identity)) return *error = "cannot make the certificate", nullptr;
    } else if (!S_ISREG(s.st_mode) || chmod(identity.c_str(), 0600) != 0) {
        return *error = "cannot use the key file", nullptr;
    }

    SSL_CTX *context = SSL_CTX_new(TLS_server_method());
    if (!context) return *error = "no TLS", nullptr;
    // An existing file that cannot be loaded is reported, never replaced.
    bool ok = SSL_CTX_use_certificate_file(context, identity.c_str(), SSL_FILETYPE_PEM) == 1
              && SSL_CTX_use_PrivateKey_file(context, identity.c_str(), SSL_FILETYPE_PEM) == 1
              && SSL_CTX_check_private_key(context) == 1;
    ok = ok && SSL_CTX_set_min_proto_version(context, TLS1_2_VERSION) == 1
         && SSL_CTX_set_cipher_list(context, "ECDHE-ECDSA-AES128-GCM-SHA256:"
                                             "ECDHE-ECDSA-AES256-GCM-SHA384:"
                                             "ECDHE-ECDSA-CHACHA20-POLY1305") == 1
         && SSL_CTX_set_ciphersuites(context, "TLS_AES_128_GCM_SHA256:TLS_AES_256_GCM_SHA384:"
                                              "TLS_CHACHA20_POLY1305_SHA256") == 1
         && SSL_CTX_set1_groups_list(context, "X25519:P-256:P-384") == 1;
    SSL_CTX_set_options(context, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION | SSL_OP_NO_TICKET
                                     | SSL_OP_CIPHER_SERVER_PREFERENCE);
    SSL_CTX_set_session_cache_mode(context, SSL_SESS_CACHE_OFF);
    SSL_CTX_set_num_tickets(context, 0);
    SSL_CTX_set_mode(context, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    if (ok) ok = directory(publicDir, 0755)
                 && writeFingerprint(SSL_CTX_get0_certificate(context), publicDir + "/fingerprint");
    if (!ok) {
        SSL_CTX_free(context);
        return *error = "cannot set up TLS or write the fingerprint", nullptr;
    }
    return context;
}
