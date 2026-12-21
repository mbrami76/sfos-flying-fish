// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-FUNC-002: the layout override and its restore, against settings held in memory.
#include <cstdio>
#include <map>
#include <string>

#include "layoutoverride.h"
#include "orientation.h"

using namespace flyingfish::layout;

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

typedef std::map<int, std::string> Values;

struct Fake : Settings {
    Values value, saved;
    bool refuseValue = false;
    bool refuseSaved = false;
    int writes = 0;
    // A variant fits only the layout it was chosen for; false once another combination was seen.
    std::string variantLayout;
    bool alwaysValid = true;

    void check()
    {
        const std::string l = value.count(Layout) ? value[Layout] : kDefault[Layout];
        if (value.count(Variant) && !value[Variant].empty() && l != variantLayout) alwaysValid = false;
    }

    static bool get(const Values &m, Setting s, std::string *out)
    {
        const Values::const_iterator i = m.find(s);
        if (i == m.end()) return false;
        *out = i->second;
        return true;
    }
    bool read(Setting s, std::string *v) override { return get(value, s, v); }
    void write(Setting s, const std::string &v) override { ++writes; if (!refuseValue) value[s] = v; check(); }
    void unset(Setting s) override { ++writes; if (!refuseValue) value.erase(s); check(); }
    bool readSaved(Setting s, std::string *v) override { return get(saved, s, v); }
    void writeSaved(Setting s, const std::string &v) override { if (!refuseSaved) saved[s] = v; }
    void removeSaved(Setting s) override { saved.erase(s); }
    void sync() override {}
};

// Applies over the given values, expects "us" alone, restores and expects them back.
static void roundTrip(const Values &before, Applied expected)
{
    Fake f;
    f.value = before;
    f.variantLayout = f.value.count(Layout) ? f.value[Layout] : kDefault[Layout];
    CHECK(apply(f) == expected);
    for (int i = 0; i < kSettings; ++i) {
        std::string v = kDefault[i];
        f.read(Setting(i), &v);
        CHECK(v == kWanted[i]);
    }
    CHECK(apply(f) == Applied::Unchanged);
    restore(f);
    CHECK(f.value == before);
    CHECK(f.saved.empty());
    CHECK(f.alwaysValid); // between any two writes
}

namespace orientation = flyingfish::orientation;

// REQ-FUNC-004: the orientation override and its restore.
struct Turn : orientation::Settings {
    std::map<orientation::Key, std::string> keys;
    bool stored = true; // whether the records can be written
    bool read(orientation::Key k, std::string *v) override
    {
        if (!keys.count(k)) return false;
        *v = keys[k];
        return true;
    }
    void write(orientation::Key k, const std::string &v) override
    {
        if (stored || k == orientation::Value) keys[k] = v;
    }
    void unset(orientation::Key k) override { keys.erase(k); }
    std::string now() { return keys.count(orientation::Value) ? keys[orientation::Value] : "-"; }
};

static void testOrientation()
{
    Turn a; // not set before
    CHECK(orientation::apply(a, "landscape") && a.now() == "landscape");
    CHECK(orientation::apply(a, "portrait") && a.now() == "portrait");
    orientation::restore(a);
    CHECK(a.keys.empty());

    Turn b; // the user's own value comes back after two choices
    b.keys[orientation::Value] = "dynamic";
    orientation::apply(b, "portrait");
    orientation::apply(b, "landscape");
    orientation::restore(b);
    CHECK(b.now() == "dynamic" && b.keys.size() == 1);
    orientation::restore(b);
    CHECK(b.now() == "dynamic");

    Turn c; // changed on the phone meanwhile: left alone, and recorded anew by the next choice
    c.keys[orientation::Value] = "dynamic";
    orientation::apply(c, "landscape");
    c.keys[orientation::Value] = "portrait";
    orientation::restore(c);
    CHECK(c.now() == "portrait" && c.keys.size() == 1);
    orientation::apply(c, "landscape");
    c.keys[orientation::Value] = "landscape-inverted";
    orientation::apply(c, "portrait");
    orientation::restore(c);
    CHECK(c.now() == "landscape-inverted");

    Turn d; // no record, no change
    d.stored = false;
    CHECK(!orientation::apply(d, "landscape") && d.keys.empty());
}

int main()
{
    testOrientation();
    roundTrip({}, Applied::Unchanged);
    roundTrip({{Layout, "us"}}, Applied::Unchanged);
    roundTrip({{Layout, "de"}}, Applied::Changed);
    roundTrip({{Layout, "de,us"}, {Variant, "nodeadkeys"}, {Options, "ctrl:swapcaps"}}, Applied::Changed);
    roundTrip({{Layout, ""}}, Applied::Changed);
    roundTrip({{Variant, "intl"}}, Applied::Changed);

    // nothing is written when nothing has to change
    Fake plain;
    apply(plain);
    restore(plain);
    CHECK(plain.writes == 0);

    // a run that ended without restore(): the record stays through the next apply()
    Fake crashed;
    crashed.value = {{Layout, "it"}};
    apply(crashed);
    CHECK(apply(crashed) == Applied::Unchanged);
    restore(crashed);
    CHECK(crashed.value == (Values{{Layout, "it"}}));

    // changed by the user while the override applies: recorded anew
    Fake changed;
    changed.value = {{Layout, "it"}};
    apply(changed);
    changed.value[Layout] = "fr";
    CHECK(apply(changed) == Applied::Changed);
    restore(changed);
    CHECK(changed.value == (Values{{Layout, "fr"}}));

    // a new layout chosen by the user does not get the old variant, typed since or not
    for (int typed = 0; typed < 2; ++typed) {
        Fake v;
        v.value = {{Layout, "de"}, {Variant, "nodeadkeys"}};
        apply(v);
        v.value[Layout] = "fr";
        if (typed) apply(v);
        restore(v);
        CHECK(v.value == (Values{{Layout, "fr"}, {Variant, ""}}));
        CHECK(v.saved.empty());
    }

    // ended between two writes: the variant was cleared, the layout not yet set
    Fake half;
    half.value = {{Layout, "de"}, {Variant, ""}};
    half.saved = {{Layout, "=de"}, {Variant, "=nodeadkeys"}};
    restore(half);
    CHECK(half.value == (Values{{Layout, "de"}, {Variant, "nodeadkeys"}}));

    // changed by the user and not typed since: left alone
    Fake left;
    left.value = {{Layout, "it"}};
    apply(left);
    left.value[Layout] = "fr";
    restore(left);
    CHECK(left.value == (Values{{Layout, "fr"}}));
    CHECK(left.saved.empty());

    Fake noWrite;
    noWrite.value = {{Layout, "de"}};
    noWrite.refuseValue = true;
    CHECK(apply(noWrite) == Applied::Failed);

    // without a record the user's value is not touched
    Fake noRecord;
    noRecord.value = {{Layout, "de"}};
    noRecord.refuseSaved = true;
    CHECK(apply(noRecord) == Applied::Failed);
    CHECK(noRecord.value == (Values{{Layout, "de"}}));
    CHECK(noRecord.writes == 0);

    std::printf("Totals: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
