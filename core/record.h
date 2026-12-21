// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006: reassembly of the length-prefixed records of the Unix socket. The announced
// length is checked before a single byte of the message is stored, so a hostile peer cannot
// make the receiver allocate or buffer more than the limit.
#pragma once

#include <cstddef>
#include <cstdint>

namespace flyingfish {
namespace protocol {

// Writes u32 length + message into out; returns the bytes written, or 0 when it does not fit,
// the message is empty or longer than 0xFFFFFFFF.
size_t appendRecord(const uint8_t *message, size_t size, uint8_t *out, size_t capacity);

enum class RecordResult : uint8_t {
    NeedMore,   // all input consumed, no complete record yet
    Record,     // message() and size() hold one record
    TooLarge,   // announced length above the limit: the link must be closed
    EmptyRecord // announced length 0: the link must be closed
};

class RecordReader {
public:
    // The only allocation, made once; its size is the highest limit that setLimit may select.
    explicit RecordReader(size_t capacity);
    ~RecordReader();

    bool ok() const { return m_buffer != 0; }

    // Largest record accepted from now on (clamped to the capacity). It applies to records whose
    // length bytes are not complete yet, so the new limit takes effect at the next record.
    void setLimit(size_t limit);

    // Consumes input until one record is complete, an error occurs or the input is used up.
    // consumed tells how many bytes were taken; call again with the rest after a Record. The
    // record of the previous Record result stays valid until the next call. After an error
    // every further call returns the same error.
    RecordResult push(const uint8_t *data, size_t size, size_t *consumed);

    const uint8_t *message() const { return m_buffer; }
    size_t size() const { return m_messageSize; }
    // Overwrites the last record, for one that carried a password.
    void wipe();

    // The length of the last header that was read, for reporting one that is refused.
    size_t announced() const;

    // Bytes of message currently held (0 while a header is incomplete or after an error).
    size_t buffered() const { return m_filled; }

private:
    RecordReader(const RecordReader &);
    RecordReader &operator=(const RecordReader &);

    uint8_t *m_buffer;
    size_t m_capacity;
    size_t m_limit;
    uint8_t m_header[4];
    size_t m_headerFill;
    size_t m_expected;
    size_t m_filled;
    size_t m_messageSize;
    bool m_complete;
    RecordResult m_failed;
    bool m_hasFailed;
};

} // namespace protocol
} // namespace flyingfish
