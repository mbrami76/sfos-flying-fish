// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-SEC-006
#include "record.h"

#include <cstring>
#include <new>

namespace flyingfish {
namespace protocol {

size_t appendRecord(const uint8_t *message, size_t size, uint8_t *out, size_t capacity)
{
    if (!message || !out || size == 0 || size > 0xFFFFFFFFu || capacity < 4 || size > capacity - 4)
        return 0;
    const uint32_t n = uint32_t(size);
    out[0] = uint8_t(n >> 24);
    out[1] = uint8_t(n >> 16);
    out[2] = uint8_t(n >> 8);
    out[3] = uint8_t(n);
    std::memcpy(out + 4, message, size);
    return size + 4;
}

RecordReader::RecordReader(size_t capacity)
    : m_buffer(capacity ? new (std::nothrow) uint8_t[capacity] : 0), m_capacity(m_buffer ? capacity : 0),
      m_limit(m_capacity), m_headerFill(0), m_expected(0), m_filled(0), m_messageSize(0), m_complete(false),
      m_failed(RecordResult::NeedMore), m_hasFailed(false)
{
    std::memset(m_header, 0, sizeof m_header);
}

RecordReader::~RecordReader() { delete[] m_buffer; }

void RecordReader::setLimit(size_t limit) { m_limit = limit < m_capacity ? limit : m_capacity; }

size_t RecordReader::announced() const
{
    if (m_headerFill < 4) return 0;
    return (size_t(m_header[0]) << 24) | (size_t(m_header[1]) << 16) | (size_t(m_header[2]) << 8) | m_header[3];
}

void RecordReader::wipe()
{
    volatile uint8_t *p = m_buffer;
    for (size_t i = 0; i < m_messageSize; ++i) p[i] = 0;
}

RecordResult RecordReader::push(const uint8_t *data, size_t size, size_t *consumed)
{
    size_t used = 0;
    if (consumed) *consumed = 0;
    if (m_hasFailed) return m_failed;
    if (!m_buffer) { m_hasFailed = true; m_failed = RecordResult::TooLarge; return m_failed; }
    if (m_complete) { // the previous record has been handed out
        m_complete = false;
        m_headerFill = m_filled = m_messageSize = 0;
    }
    if (!data) size = 0;
    while (used < size) {
        if (m_headerFill < 4) {
            m_header[m_headerFill++] = data[used++];
            if (m_headerFill < 4) continue;
            const uint32_t n = (uint32_t(m_header[0]) << 24) | (uint32_t(m_header[1]) << 16)
                    | (uint32_t(m_header[2]) << 8) | m_header[3];
            // Checked here, before any byte of the message is stored.
            if (n == 0) { m_hasFailed = true; m_failed = RecordResult::EmptyRecord; break; }
            if (n > m_limit) { m_hasFailed = true; m_failed = RecordResult::TooLarge; break; }
            m_expected = n;
            m_filled = 0;
            continue;
        }
        size_t take = m_expected - m_filled;
        if (take > size - used) take = size - used;
        std::memcpy(m_buffer + m_filled, data + used, take);
        m_filled += take;
        used += take;
        if (m_filled == m_expected) {
            m_messageSize = m_expected;
            m_complete = true;
            if (consumed) *consumed = used;
            return RecordResult::Record;
        }
    }
    if (consumed) *consumed = used;
    if (m_hasFailed) { m_filled = 0; return m_failed; }
    return RecordResult::NeedMore;
}

} // namespace protocol
} // namespace flyingfish
