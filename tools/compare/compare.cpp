// Reads the cases that page.js took from the page and renders them again with Source/Drum.h.
#include "../../Source/Drum.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <chrono>
int main (int, char** argv)
{
    std::ifstream in (argv[1]); std::string line, dir = argv[2]; double worst = 0; int n = 0, bad = 0; double ms = 0;
    std::map<std::string, std::unique_ptr<drum::Table>> tables;
    drum::GetTable get = [&] (const std::string& s) { auto& t = tables[s]; if (! t) t = std::make_unique<drum::Table> (drum::builtIn (s)); return t.get(); };
    while (std::getline (in, line))
    {
        std::istringstream f (line); std::string k; double sr; drum::Params p; int id;
        f >> id >> k >> sr >> p.wt >> p.wave >> p.pitch >> p.mod >> p.decay >> p.atk >> p.fm >> p.rm >> p.noise >> p.drive >> p.bright >> p.punch >> p.crush >> p.chorus >> p.pan >> p.res >> p.string >> p.mal >> p.cut >> p.env >> p.q >> p.level >> p.note >> p.mat >> p.ft;
        const auto t0 = std::chrono::steady_clock::now();
        drum::Synth s { sr, get }; const auto r = s.render (k[0], p);
        ms += std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        std::ifstream w (dir + "/" + std::to_string (id) + ".f32", std::ios::binary); std::vector<float> ref (r[0].size() * 2 + 2);
        w.read ((char*) ref.data(), (std::streamsize) (ref.size() * 4)); const auto got = (size_t) w.gcount() / 4;
        double e = got == r[0].size() * 2 ? 0 : 9, pk = 1e-9;
        if (e == 0) for (size_t i = 0; i < r[0].size(); ++i) for (int c = 0; c < 2; ++c) { const double a = ref[i + (size_t) c * r[0].size()]; pk = std::max (pk, std::abs (a)); e = std::max (e, std::abs (a - r[(size_t) c][i])); }
        e /= pk; worst = std::max (worst, e); ++n;
        if (e > .001) { ++bad; if (bad < 12) std::cout << "case " << id << " sound " << k << " differs by " << e << " (" << got / 2 << " / " << r[0].size() << ")  " << line << "\n"; }
    }
    std::cout << n << " cases, " << bad << " differ, worst " << worst << " of peak, " << ms / n << " ms per hit\n";
    return bad ? 1 : 0;
}
