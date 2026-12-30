#pragma once
// The kit: the same JSON the page keeps (eight sounds, their pattern, master), and the 24 knobs on it.
#include <juce_core/juce_core.h>
#include <memory>
#include "Drum.h"

namespace kit
{
using juce::String;
using juce::var;
using Names = std::shared_ptr<const juce::StringArray>;

constexpr const char* keys = "kshocptr";
enum Curve { line, logarithm, square, waveList, materials, types };
struct Knob { const char* key; const char* name; double lo, hi; Curve curve; int steps; const char* show; };

// page by page as on the S88: Source, Character, Matter, Filter
constexpr int numKnobs = 24;
const Knob knobs[numKnobs] = {
    { "wave", "Position", 0, 2, line, 0, "2" }, { "pitch", "Pitch", -12, 12, line, 0, "+" }, { "mod", "Bend", 0, 2, line, 0, "1" }, { "decay", "Decay", .3, 3, logarithm, 0, "1" },
    { "atk", "Attack", 0, .3, square, 0, "ms" }, { "fm", "FM", 0, 1, line, 0, "%" }, { "rm", "RM", 0, 1, line, 0, "%" }, { "noise", "Noise", 0, 1, line, 0, "%" },
    { "wt", "Wave", 0, 1, waveList, 0, "" }, { "vol", "Volume", 0, 1.5, line, 0, "10" }, { "drive", "Dist", .5, 2.5, line, 0, "1" }, { "bright", "Tone", 1000, 16000, logarithm, 0, "Hz" },
    { "punch", "Punch", 0, 1, line, 0, "%" }, { "crush", "Crush", 0, 1, line, 0, "%" }, { "chorus", "Chorus", 0, 1, line, 0, "%" }, { "pan", "Pan", -1, 1, line, 0, "LR" },
    { "mat", "Material", 0, 8, materials, 9, "" }, { "res", "Reso", 0, 1, line, 0, "%" }, { "string", "String", 0, 1, line, 0, "%" }, { "mal", "Mallet", 0, 1, line, 0, "%" },
    { "ft", "Type", 0, 3, types, 4, "" }, { "cut", "Cutoff", 150, 16000, logarithm, 0, "Hz" }, { "env", "Env", -1, 1, line, 0, "+%" }, { "q", "Q", .5, 9, square, 0, "1" } };

// an element that may not be there
inline var item (const var& list, int i) { auto* a = list.getArray(); return a != nullptr ? (*a)[i] : var(); }

inline double toPos (const Knob& k, double v)
{
    double x = (v - k.lo) / (k.hi - k.lo);
    if (k.curve == logarithm) x = std::log (std::max (1e-9, v) / k.lo) / std::log (k.hi / k.lo);
    x = juce::jlimit (0.0, 1.0, x);
    return k.curve == square ? std::sqrt (x) : x;
}
inline double fromPos (const Knob& k, double x)
{
    x = juce::jlimit (0.0, 1.0, x);
    const double v = k.curve == logarithm ? k.lo * std::pow (k.hi / k.lo, x) : k.lo + (k.hi - k.lo) * (k.curve == square ? x * x : x);
    return drum::jround (v * 1000) / 1000;
}

constexpr int typeOf[4] = { 0, 1, 2, 6 };   // low, band, high pass, vowel
inline bool typeAllowed (int ft, int mat) { return ft < 3 || (ft == 6 && (mat == 0 || mat == 1 || mat == 7)); }

inline String text (int i, float x, const Names& names)
{
    const auto& k = knobs[i];
    if (k.curve == waveList) return (*names)[juce::roundToInt (x * (float) (names->size() - 1))].fromLastOccurrenceOf ("/", false, false);
    if (k.curve == materials) return juce::StringArray { "Original", "Skin", "Wood", "Metal", "Glass", "Bell", "Plate", "Tube", "Stone" } [juce::roundToInt (x * 8)];
    if (k.curve == types) return juce::StringArray { "Low pass", "Band pass", "High pass", "Vowel" } [juce::roundToInt (x * 3)];
    const double v = fromPos (k, x);
    const String s (k.show);
    const int c = juce::roundToInt (v * 100);
    if (s == "+") { const double r = drum::jround (v * 10) / 10; return (r > 0 ? "+" : "") + (r == std::floor (r) ? String ((int) r) : String (r, 1)); }
    if (s == "ms") return String (juce::roundToInt (v * 1000)) + " ms";
    if (s == "%") return String (c) + "%";
    if (s == "+%") return (c > 0 ? "+" : "") + String (c) + "%";
    if (s == "LR") return c == 0 ? String ("C") : (c < 0 ? "L" : "R") + String (std::abs (c));
    if (s == "10") return String (v / k.hi * 10, 1);
    if (s == "Hz") return v >= 1000 ? String (v / 1000, 1) + " k" : String (juce::roundToInt (v));
    return String (v, s == "1" ? 1 : 2);
}

struct Sound
{
    drum::Params base;
    double baseGain = 1;
    std::array<bool, 16> on {};
    std::array<drum::Params, 16> steps;
    std::array<double, 16> gain {};
};
struct Plan { std::array<Sound, 8> sounds; };

inline std::string keyOf (int k, const drum::Params& p)
{
    std::string s (1, keys[k]);
    for (double v : { p.wave, p.pitch, p.mod, p.decay, p.atk, p.fm, p.rm, p.noise, p.drive, p.bright, p.punch, p.crush, p.chorus, p.pan, p.res, p.string, p.mal, p.cut, p.env, p.q, p.level, p.note })
        s.append ((const char*) &v, sizeof v);
    return s + (char) ('0' + p.mat) + (char) ('0' + p.ft) + p.wt + "|";
}

class Kit
{
public:
    Kit()
    {
        auto* s = new juce::DynamicObject();
        root = var (s);
        for (auto* n : { "P", "B", "seq", "vel", "mod", "mute", "solo" }) s->setProperty (n, var (new juce::DynamicObject()));
        const char* pattern[8] = { "x.....x.x.....x.", "....x.......x..g", "xxgx.xgxxxgx.xx.", "..............x.", "............x...", "...x......x..g..", "................", "................" };
        for (int k = 0; k < 8; ++k)
        {
            const auto& b = drum::base (keys[k]);
            const auto id = key (k);
            auto* p = new juce::DynamicObject();
            for (auto& [n, v] : std::initializer_list<std::pair<const char*, double>> {
                     { "uamt", .65 }, { "atk", 0 }, { "vol", 1 }, { "uni", 1 }, { "det", .2 }, { "blend", .6 }, { "phase", 0 }, { "rand", 0 }, { "wave", (double) b.wav }, { "pitch", 0 },
                     { "decay", 1 }, { "mod", 1 }, { "fm", 0 }, { "rm", 0 }, { "noise", b.noise }, { "res", b.res }, { "drive", 1 }, { "bright", 7500 }, { "punch", 0 }, { "crush", 0 },
                     { "space", 0 }, { "chorus", 0 }, { "pan", 0 }, { "mat", 0 }, { "string", 0 }, { "grain", 0 }, { "ft", 0 }, { "hit", 0 }, { "mal", .5 }, { "cut", 16000 }, { "env", 0 }, { "q", .7 }, { "level", b.level } })
                p->setProperty (n, v);
            object ("P")->setProperty (id, var (p));
            juce::Array<var> row;
            for (int i = 0; i < 16; ++i) row.add (pattern[k][i] == 'x' ? 1 : pattern[k][i] == 'g' ? 3 : 0);
            object ("seq")->setProperty (id, row);
            object ("mod")->setProperty (id, var (new juce::DynamicObject()));
        }
        root.getDynamicObject()->removeProperty ("B");   // the page makes its own
    }

    bool parse (const String& text, bool keepPattern = false)
    {
        const var v = juce::JSON::parse (text);
        if (! v["P"].isObject() || ! v["seq"].isObject()) return false;
        if (keepPattern) for (auto* n : { "seq", "vel" }) v.getDynamicObject()->setProperty (n, root[n]);
        root = v;
        return true;
    }
    String json() const { return juce::JSON::toString (root, true); }
    String small (int sound, int revision) const
    {
        auto* o = new juce::DynamicObject();
        const var v (o);
        for (auto* n : { "P", "seq", "vel" }) o->setProperty (n, root[n]);
        o->setProperty ("sound", sound);
        o->setProperty ("rev", revision);
        return juce::JSON::toString (v, true);
    }
    double master() const { return number (root["master"], 1); }

    double knob (int k, int i, const Names& names = {}) const
    {
        const auto& n = knobs[i];
        const var p = sound (k);
        if (n.curve == waveList)
        {
            if (names == nullptr || names->size() < 2) return 0;
            return (double) juce::jmax (0, names->indexOf (p["wt"].toString())) / (names->size() - 1);
        }
        const double v = number (p[n.key], String (n.key) == "q" ? .7 : String (n.key) == "cut" ? 16000 : String (n.key) == "vol" ? 1 : juce::jlimit (n.lo, n.hi, 0.0));
        if (n.curve == types) return (v == 6 ? 3 : juce::jlimit (0.0, 2.0, v)) / 3.0;
        return toPos (n, v);
    }

    void turn (int k, int i, double x, const Names& names)
    {
        auto* p = sound (k).getDynamicObject();
        if (p == nullptr) return;
        const auto& n = knobs[i];
        const int mat = (int) p->getProperty ("mat"), ft = (int) p->getProperty ("ft");
        if (n.curve == waveList) p->setProperty ("wt", (*names)[juce::roundToInt (x * (names->size() - 1))]);
        else if (n.curve == types)
        {
            int t = typeOf[juce::roundToInt (x * 3)];
            if (! typeAllowed (t, mat)) t = 2;   // no vowel on this material
            if (t != ft) { p->setProperty ("ft", t); p->setProperty ("cut", t == 0 ? 16000 : t == 1 ? 1200 : t == 2 ? 800 : 1550); }
        }
        else if (n.curve == materials)
        {
            const int m = juce::roundToInt (x * 8);
            if (m == mat) return;
            p->setProperty ("mat", m);
            if (m > 0 && number (p->getProperty ("res"), 0) < .3) p->setProperty ("res", .5);
            if (! typeAllowed (ft, m)) { p->setProperty ("ft", 0); p->setProperty ("cut", 16000); }
        }
        else p->setProperty (n.key, fromPos (n, x));
    }

    // the dice of the page: 0 Source, 1 Character, 2 Matter, 3 Filter, 4 the wave, 5 the pattern
    void dice (int k, int module, const Names& names)
    {
        auto* p = sound (k).getDynamicObject();
        if (p == nullptr) return;
        auto& R = juce::Random::getSystemRandom();
        auto r = [&R] (double a, double b) { return drum::jround ((a + R.nextDouble() * (b - a)) * 1000) / 1000; };
        auto some = [&] (double odds, double z) { return R.nextDouble() < odds ? r (.05, z) : 0.0; };
        auto logs = [&R] (double a, double b) { return drum::jround (a * std::pow (b / a, R.nextDouble())); };
        auto set = [p] (const char* n, const var& v) { p->setProperty (n, v); };
        const int mat = (int) p->getProperty ("mat"), ft = (int) p->getProperty ("ft");
        if (module == 0)
        {
            set ("pitch", root["note"].isVoid() ? r (-5, 5) : 0.0); set ("mod", r (.2, 1.8)); set ("decay", r (.5, 1.8)); set ("atk", some (.25, .04) > 0 ? r (.002, .04) : 0.0);
            set ("fm", some (.5, .5)); set ("rm", some (.35, .5)); set ("noise", r (0, k == 0 ? .3 : .8));   // Position belongs to the wave
        }
        else if (module == 1)   // Volume stays
        {
            set ("drive", r (.7, 2)); set ("bright", logs (3000, 16000)); set ("punch", r (0, .8)); set ("crush", some (.35, .5)); set ("chorus", some (.4, .7)); set ("pan", k == 0 ? 0.0 : r (-.4, .4));
        }
        else if (module == 2)
        {
            juce::Array<int> can;
            for (int m = 0; m < 9; ++m) if (m != mat && typeAllowed (ft, m)) can.add (m);
            const int m = can[R.nextInt (can.size())];
            set ("mat", m); set ("res", r (m > 0 ? .3 : 0, .8)); set ("string", some (.4, .6)); set ("mal", r (.1, .9));
        }
        else if (module == 3)
        {
            const int t = typeOf[R.nextInt (typeAllowed (6, mat) ? 4 : 3)];
            set ("ft", t); set ("cut", t == 0 ? logs (400, 16000) : t == 1 ? logs (300, 4000) : t == 2 ? logs (80, 1500) : logs (300, 6000)); set ("env", r (-.3, .7)); set ("q", r (.6, 5));
        }
        else if (module == 4)
        {
            juce::StringArray folders;   // each folder equally likely
            auto folder = [] (const String& n) { return n.contains ("/") ? n.upToFirstOccurrenceOf ("/", false, false) : String(); };
            for (auto& n : *names) folders.addIfNotAlreadyThere (folder (n));
            const String was = p->hasProperty ("wt") ? p->getProperty ("wt").toString() : String ("Basic");
            for (int tries = 0; tries < 8; ++tries)
            {
                const auto f = folders[R.nextInt (folders.size())];
                juce::StringArray l;
                for (auto& n : *names) if (folder (n) == f) l.add (n);
                const auto w = l[R.nextInt (l.size())];
                set ("wt", w);
                if (w != was) break;
            }
            set ("wave", r (0, 2));
        }
        else pattern (k);
    }

    void writeStep (int k, int step, double velocity)
    {
        const double v = juce::jlimit (.06, 1.0, drum::jround (velocity * 100) / 100);
        row ("seq", k).set (step, 1);
        row ("vel", k).set (step, v);
    }

    Plan plan() const
    {
        Plan out;
        bool solo = false;
        for (int k = 0; k < 8; ++k) solo = solo || (bool) root["solo"][key (k)];
        for (int k = 0; k < 8; ++k)
        {
            const auto id = key (k);
            auto& s = out.sounds[(size_t) k];
            const bool heard = ! (bool) root["mute"][id] && (! solo || (bool) root["solo"][id]);
            s.base = params (k, -1, s.baseGain);
            for (int i = 0; i < 16; ++i)
            {
                const int c = (int) item (root["seq"][id], i);
                if (c == 0 || ! heard) continue;
                static const double old[4] = { 0, .8, 1, .35 };
                double g = 1;
                s.on[(size_t) i] = true;
                s.steps[(size_t) i] = params (k, i, g);
                s.gain[(size_t) i] = number (item (root["vel"][id], i), old[juce::jlimit (0, 3, c)]) * g;
            }
        }
        return out;
    }

private:
    static juce::Identifier key (int k) { return juce::Identifier (String::charToString ((juce::juce_wchar) keys[k])); }
    static double number (const var& v, double other) { return v.isDouble() || v.isInt() || v.isInt64() || v.isBool() ? (double) v : other; }
    juce::DynamicObject* object (const char* n) const { return root[n].getDynamicObject(); }
    var sound (int k) const { return root["P"][key (k)]; }

    juce::Array<var>& row (const char* what, int k)
    {
        if (object (what) == nullptr) root.getDynamicObject()->setProperty (what, var (new juce::DynamicObject()));
        auto* o = object (what);
        if (! o->getProperty (key (k)).isArray()) { juce::Array<var> a; a.insertMultiple (0, String (what) == "seq" ? var (0) : var(), 16); o->setProperty (key (k), a); }
        auto& a = *o->getProperty (key (k)).getArray();
        while (a.size() < 16) a.add (String (what) == "seq" ? var (0) : var());
        return a;
    }

    void pattern (int k)
    {
        auto odds = [k] (int i)
        {
            switch (keys[k])
            {
                case 'k': return i == 0 ? 1 : i % 4 == 0 ? .55 : i % 2 ? .08 : .2;
                case 's': return i == 4 || i == 12 ? .95 : i % 2 ? .1 : .04;
                case 'h': return i % 2 ? .45 : .8;
                case 'o': return i % 4 == 2 ? .3 : 0;
                case 'c': return i == 4 || i == 12 ? .3 : i % 2 ? .08 : .03;
                case 'p': return .12;
                case 't': return i > 11 ? .3 : .05;
                default:  return i % 4 ? .14 : .02;
            }
        };
        auto& R = juce::Random::getSystemRandom();
        for (int tries = 0; tries < 40; ++tries)   // never an empty pattern
        {
            int n = 0;
            for (int i = 0; i < 16; ++i)
            {
                const bool on = R.nextDouble() < odds (i);
                n += on;
                row ("seq", k).set (i, on ? 1 : 0);
                row ("vel", k).set (i, on ? var (drum::jround ((i % 4 == 0 ? .8 + R.nextDouble() * .2 : .3 + R.nextDouble() * .6) * 100) / 100) : var());
            }
            if (n > 1) break;
        }
    }

    // the settings of one step: what was recorded on it (mod) goes before the knob
    drum::Params params (int k, int step, double& volume) const
    {
        const var p = sound (k), m = root["mod"][key (k)];
        auto get = [&] (const char* n, double other)
        {
            if (step >= 0) if (const var v = item (m[n], step); ! v.isVoid()) return number (v, other);
            return number (p[n], other);
        };
        drum::Params q;
        q.wave = get ("wave", 0); q.pitch = get ("pitch", 0); q.mod = get ("mod", 1); q.decay = get ("decay", 1); q.atk = get ("atk", 0); q.fm = get ("fm", 0); q.rm = get ("rm", 0);
        q.noise = get ("noise", 0); q.drive = get ("drive", 1); q.bright = get ("bright", 7500); q.punch = get ("punch", 0); q.crush = get ("crush", 0); q.chorus = get ("chorus", 0);
        q.pan = get ("pan", 0); q.res = get ("res", 0); q.string = get ("string", 0); q.mal = get ("mal", .5); q.cut = get ("cut", 16000); q.env = get ("env", 0); q.q = get ("q", .7);
        q.level = number (p["level"], drum::base (keys[k]).level);
        q.mat = juce::jlimit (0, 8, (int) number (p["mat"], 0));
        const int t = (int) number (p["ft"], 0);
        q.ft = t == 1 || t == 2 || t == 6 ? t : 0;
        q.note = number (root["note"], -1);
        const auto w = p["wt"].toString();
        q.wt = w.isEmpty() ? "Basic" : w.toStdString();
        volume = get ("vol", 1);
        return q;
    }

    var root;
};
}
