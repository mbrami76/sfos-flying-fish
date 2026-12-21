// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002, REQ-FUNC-003, REQ-SEC-006: text checks, queue, paste window and ASCII mode.
#include <cstdio>
#include <string>

#include "textlogic.h"

using namespace flyingfish::text;
using namespace flyingfish::protocol;

static int g_passed = 0;
static int g_failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (cond) {                                                       \
            ++g_passed;                                                   \
        } else {                                                          \
            ++g_failed;                                                   \
            std::printf("FAIL!  : line %d: %s\n", __LINE__, #cond);       \
        }                                                                 \
    } while (0)

// "perch" e-acute, space, Greek alpha, space, one emoji: 3 characters outside ASCII.
static const char *const kMixed = "perch\xc3\xa9 \xce\xb1 \xf0\x9f\x98\x80";

static void testValidation()
{
    CHECK(validText("a"));
    CHECK(validText(" ~"));
    CHECK(validText(kMixed));
    CHECK(validText(std::string(4096, 'a')));
    CHECK(validText("\xc2\xa0"));       // no-break space, the first one after the C1 controls
    CHECK(!validText(""));
    CHECK(!validText(std::string(4097, 'a')));
    CHECK(!validText("a\nb"));
    CHECK(!validText("\t"));
    CHECK(!validText(std::string("a\0b", 3)));
    CHECK(!validText("\x7f"));
    CHECK(!validText("\xc2\x80"));
    CHECK(!validText("\xc2\x9f"));
    CHECK(!validText("\xc3"));          // cut off
    CHECK(!validText("\x80"));          // continuation alone
    CHECK(!validText("\xc0\xaf"));      // overlong
    CHECK(!validText("\xed\xa0\x80"));  // surrogate
    CHECK(!validText("\xf4\x90\x80\x80")); // above U+10FFFF

    std::string ascii;
    CHECK(splitAscii("abc", &ascii) == 0 && ascii == "abc");
    CHECK(splitAscii(kMixed, &ascii) == 3 && ascii == "perch  ");
    CHECK(splitAscii("\xce\xb1\xce\xb2", &ascii) == 2 && ascii.empty());
    std::string greek;
    for (int i = 0; i < 2048; ++i) greek += "\xce\xb1";
    CHECK(splitAscii(greek, &ascii) == 2048);
}

static std::string utf8(uint32_t code)
{
    std::string out;
    if (code < 0x800) {
        out += char(0xC0 | code >> 6);
    } else {
        out += char(0xE0 | code >> 12);
        out += char(0x80 | (code >> 6 & 0x3F));
    }
    return out + char(0x80 | (code & 0x3F));
}

static std::string repeated(const std::string &what, size_t times)
{
    std::string out;
    for (size_t i = 0; i < times; ++i) out += what;
    return out;
}

// The forced ASCII step of one text.
static Step ascii(const std::string &text)
{
    Logic l;
    l.setForceAscii(true);
    CHECK(l.submit(text) == Refusal::None);
    return l.next();
}

static void testTransliteration()
{
    // Every code point of the table, U+00C0 to U+017F, in order; '*' marks one without plain form.
    const char *const expected =
        "A A A A A A AE C E E E E I I I I * N O O O O O * O U U U U Y * ss "
        "a a a a a a ae c e e e e i i i i * n o o o o o * o u u u u y * y "
        "A a A a A a C c C c C c C c D d D d E e E e E e E e E e G g G g "
        "G g G g H h H h I i I i I i I i I * * * J j K k * L l L l L l L "
        "l L l N n N n N n * * * O o O o O o OE oe R r R r R r S s S s S s "
        "S s T t T t T t U u U u U u U u U u U u W w Y y Y Z z Z z Z z *";
    std::string got;
    for (uint32_t code = 0xC0; code < 0x180; ++code) {
        const std::string one = utf8(code), to = transliterate(one);
        if (code > 0xC0) got += ' ';
        got += to == one ? std::string("*") : to;
        CHECK(to.size() <= one.size());
    }
    CHECK(got == expected);
    const struct { uint32_t code; const char *to; } signs[] = {
        {0xA0, " "}, {0xAB, "\""}, {0xBB, "\""}, {0x2018, "'"}, {0x2019, "'"}, {0x201A, "'"},
        {0x201B, "'"}, {0x201C, "\""}, {0x201D, "\""}, {0x201E, "\""}, {0x201F, "\""},
        {0x2039, "'"}, {0x203A, "'"}, {0x2013, "-"}, {0x2014, "-"}, {0x2026, "..."}};
    for (const auto &s : signs) CHECK(transliterate(utf8(s.code)) == s.to);
    // Not converted: left out and counted.
    for (uint32_t code : {0xA9u, 0xB0u, 0xD0u, 0xDEu, 0x180u, 0x301u, 0x3B1u, 0x20ACu, 0x202Fu}) {
        CHECK(transliterate(utf8(code)) == utf8(code));
        const Step s = ascii("a" + utf8(code) + "b");
        CHECK(s.data == "ab" && s.rejected == 1);
    }
    CHECK(ascii("\xf0\x9f\x98\x80").rejected == 1);

    const struct { const char *from, *to; } sentences[] = {
        {u8"Perch\u00e9 la citt\u00e0 \u00e8 cos\u00ec? Pi\u00f9 di cos\u00ec non si pu\u00f2.",
         "Perche la citta e cosi? Piu di cosi non si puo."},
        {u8"\u00ab\u00a0\u00c7a va, gar\u00e7on\u00a0? L\u2019\u0153uvre est tr\u00e8s \u00e2g\u00e9e\u2026\u00a0\u00bb",
         "\" Ca va, garcon ? L'oeuvre est tres agee... \""},
        {u8"\u201eGr\u00fc\u00dfe aus K\u00f6ln\u201c \u2013 \u00dcber \u00c4pfel.", "\"Grusse aus Koln\" - Uber Apfel."},
        {u8"\u00bfD\u00f3nde est\u00e1 el ni\u00f1o? \u00a1Ma\u00f1ana!", "Donde esta el nino? Manana!"}};
    for (const auto &s : sentences) {
        const Step step = ascii(s.from);
        CHECK(step.data == s.to);
        // Only the inverted marks of the Spanish sentence are left out.
        CHECK(step.rejected == (std::string(s.to).compare(0, 5, "Donde") ? 0u : 2u));
    }
    const std::string plainText = "Abc 123 !?@#\\ \"'`~";
    CHECK(transliterate(plainText) == plainText && ascii(plainText).data == plainText);

    // The longest texts: two characters for one, three for one, and nothing longer than a text.
    CHECK(ascii(repeated(u8"\u00df", 2048)).data == std::string(4096, 's'));
    CHECK(ascii(repeated(u8"\u2026", 1365)).data == std::string(4095, '.'));
    CHECK(ascii(repeated(u8"\u00e9", 2048)).data == std::string(2048, 'e'));
    Logic l;
    l.setForceAscii(true);
    CHECK(l.submit(repeated(u8"\u00df", 2049)) == Refusal::Invalid);
    CHECK(l.submit(u8"\u00e9\n") == Refusal::Invalid);
    CHECK(l.submit(u8"\u00e9\u0085") == Refusal::Invalid);
    CHECK(l.submit("\xc3\xa9\xed\xa0\x80") == Refusal::Invalid);
    // Joined while they wait, the output stays within one text.
    CHECK(l.submit("a") == Refusal::None);
    l.next();
    for (int i = 0; i < 2; ++i) CHECK(l.submit(repeated(u8"\u00df", 1024)) == Refusal::None);
    CHECK(l.waiting() == 1);
    l.finish();
    CHECK(l.next().data.size() == 4096);
}

static void testKindAndQueue()
{
    Logic l;
    CHECK(l.mode() == TextUnicode && l.reason() == ReasonNone);
    CHECK(l.next().kind == Step::Idle);
    CHECK(l.submit("abc") == Refusal::None);
    Step s = l.next();
    CHECK(s.kind == Step::Keys && s.data == "abc" && s.rejected == 0 && s.texts == 1);
    CHECK(l.next().kind == Step::Idle);
    // Texts that wait are joined, so that bunched key presses are not lost.
    for (size_t i = 0; i < 80; ++i) CHECK(l.submit(std::string(1, char('0' + i % 10))) == Refusal::None);
    CHECK(l.waiting() == 1);
    l.finish();
    s = l.next();
    CHECK(s.kind == Step::Keys && s.data.size() == 80 && s.data.compare(0, 12, "012345678901") == 0);
    // The caller counts one end for each text it gave, joined or not.
    CHECK(s.texts == 80);
    // ASCII and other texts stay apart: one in work and eight waiting.
    const std::string plain = "a", other = "\xC3\xA9";
    for (size_t i = 0; i < kMaxWaiting; ++i) CHECK(l.submit(i % 2 ? other : plain) == Refusal::None);
    CHECK(l.submit(plain) == Refusal::QueueFull);
    CHECK(l.submit("a\n") == Refusal::Invalid);
    CHECK(l.waiting() == kMaxWaiting);
    l.clear();
    // No text grows past the size limit of one.
    const std::string half(3000, 'x');
    CHECK(l.submit(half) == Refusal::None);
    l.next();
    CHECK(l.submit(half) == Refusal::None && l.submit(half) == Refusal::None);
    CHECK(l.waiting() == 2);
    l.clear();
    // Nothing in work yet: one more fits, the one that starts next.
    Logic idle;
    for (size_t i = 0; i < kMaxWaiting + 1; ++i) CHECK(idle.submit(i % 2 ? other : plain) == Refusal::None);
    CHECK(idle.submit(other) == Refusal::QueueFull);
    idle.next();
    idle.submit("b");
    idle.clear();
    CHECK(!idle.busy() && idle.waiting() == 0 && idle.next().kind == Step::Idle);
}

static void testPasteTaken()
{
    const uint64_t delays[] = {0, 1, 21, 499, 500};
    for (uint64_t delay : delays) {
        Logic l;
        l.submit(kMixed);
        Step s = l.next();
        CHECK(s.kind == Step::Paste && s.data == kMixed && s.rejected == 0);
        CHECK(!l.dataRequested(1000)); // the clipboard is read before Ctrl+V: shows nothing
        CHECK(!l.timeout(100000, &s)); // and no window runs yet
        l.pasteSent(2000);
        CHECK(!l.timeout(2000 + delay, &s));
        CHECK(l.dataRequested(2000 + delay));
        CHECK(l.pasteTaken());
        CHECK(l.dataRequested(9000)); // later requests of the same paste
        CHECK(!l.timeout(9000, &s));
        CHECK(l.mode() == TextUnicode);
        l.finish();
        CHECK(!l.pasteTaken() && !l.dataRequested(9001));
    }
}

static void testPasteRefused()
{
    Logic l;
    l.submit(kMixed);
    Step s = l.next();
    l.submit(kMixed);
    l.pasteSent(2000);
    CHECK(!l.timeout(2499, &s));
    CHECK(!l.timeout(2500, &s));
    CHECK(!l.dataRequested(2501)); // too late
    CHECK(l.timeout(2501, &s));
    CHECK(s.kind == Step::Keys && s.data == "perche  " && s.rejected == 2);
    CHECK(l.mode() == TextAscii && l.reason() == ReasonPasteRefused);
    CHECK(!l.timeout(3000, &s));
    CHECK(!l.dataRequested(3000));
    l.finish();
    // The next text is typed, without the clipboard, and the mode stays.
    s = l.next();
    CHECK(s.kind == Step::Keys && s.data == "perche  " && s.rejected == 2);
    l.finish();
    l.submit("\xce\xb1");
    s = l.next();
    CHECK(s.kind == Step::Keys && s.data.empty() && s.rejected == 1);
    l.clear();
    CHECK(l.reason() == ReasonPasteRefused);
}

static void testForced()
{
    Logic l;
    CHECK(l.setForceAscii(true));
    CHECK(!l.setForceAscii(true));
    CHECK(l.mode() == TextAscii && l.reason() == ReasonSetting);
    l.submit(kMixed);
    Step s = l.next();
    CHECK(s.kind == Step::Keys && s.data == "perche  " && s.rejected == 2);
    l.finish();
    CHECK(l.setForceAscii(false));
    CHECK(l.mode() == TextUnicode && l.reason() == ReasonNone);
    l.submit(kMixed);
    CHECK(l.next().kind == Step::Paste);
    // The setting changes while a paste is out, then the paste is refused.
    l.pasteSent(10);
    CHECK(l.setForceAscii(true));
    CHECK(l.timeout(1000, &s));
    CHECK(l.reason() == ReasonSetting);
    CHECK(l.setForceAscii(false));
    CHECK(l.reason() == ReasonPasteRefused);
}

static void testReset()
{
    Logic l;
    Step s;
    CHECK(!l.resetRefused()); // nothing was refused
    l.submit(kMixed);
    l.next();
    l.pasteSent(0);
    CHECK(l.timeout(501, &s));
    l.finish();
    CHECK(l.resetRefused());
    CHECK(!l.resetRefused());
    CHECK(l.mode() == TextUnicode && l.reason() == ReasonNone);
    l.submit(kMixed);
    CHECK(l.next().kind == Step::Paste);
    // Refused again: back to ASCII.
    l.pasteSent(1000);
    CHECK(l.timeout(1501, &s));
    CHECK(l.reason() == ReasonPasteRefused);
    // While forced nothing visible changes, but the refusal is forgotten.
    l.setForceAscii(true);
    CHECK(!l.resetRefused());
    CHECK(l.reason() == ReasonSetting);
    CHECK(l.setForceAscii(false));
    CHECK(l.reason() == ReasonNone);
}

int main()
{
    testValidation();
    testTransliteration();
    testKindAndQueue();
    testPasteTaken();
    testPasteRefused();
    testForced();
    testReset();
    std::printf("Totals: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
