#pragma once
// The drum synthesizer: one hit of one sound, from its settings. Same maths, in the same order,
// as render() in UI/index.html used to do it (tools/compare checks the two against each other).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace drum
{
using Vec = std::vector<float>;
constexpr int WTN = 2048;
constexpr double PI = 3.14159265358979323846;
inline double jround (double x) { return std::floor (x + 0.5); }

// ---- wavetables ----
inline void fft (Vec& re, Vec& im)
{
    const int n = (int) re.size();
    for (int i = 1, j = 0; i < n; ++i)
    {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j |= b;
        if (i < j) { std::swap (re[(size_t) i], re[(size_t) j]); std::swap (im[(size_t) i], im[(size_t) j]); }
    }
    for (int l = 2; l <= n; l <<= 1)
    {
        const double a = -2 * PI / l, wr = std::cos (a), wi = std::sin (a);
        for (int i = 0; i < n; i += l)
        {
            double cr = 1, ci = 0;
            for (int j = 0; j < l / 2; ++j)
            {
                const size_t x = (size_t) (i + j), y = x + (size_t) (l / 2);
                const double vr = re[y] * cr - im[y] * ci, vi = re[y] * ci + im[y] * cr;
                re[y] = (float) (re[x] - vr); im[y] = (float) (im[x] - vi);
                re[x] = (float) (re[x] + vr); im[x] = (float) (im[x] + vi);
                const double t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
            }
        }
    }
}

using Frames = std::vector<Vec>;   // each WTN long

// each frame is kept at ten bandwidths, made when it is first used (render thread only)
struct Table
{
    Frames raw;
    double peak = 1e-6;
    std::vector<std::vector<Vec>> levels;

    explicit Table (Frames f) : raw (std::move (f)), levels (raw.size())
    {
        for (auto& r : raw) for (float v : r) peak = std::max (peak, (double) std::abs (v));
    }
    int size() const { return (int) raw.size(); }
    const std::vector<Vec>& frame (int i)
    {
        auto& m = levels[(size_t) i];
        if (m.empty())
        {
            Vec R (WTN), I (WTN);
            for (size_t k = 0; k < WTN; ++k) R[k] = (float) (raw[(size_t) i][k] / peak);
            fft (R, I);
            m.resize (10);
            for (int l = 0; l < 10; ++l)
            {
                Vec re (WTN), im (WTN);
                for (int h = 1; h <= std::min (1024 >> l, 1023); ++h)
                {
                    const auto a = (size_t) h, b = (size_t) (WTN - h);
                    re[a] = R[a]; im[a] = -I[a]; re[b] = R[b]; im[b] = -I[b];
                }
                fft (re, im);
                for (auto& v : re) v = (float) ((double) v / WTN);
                m[(size_t) l] = std::move (re);
            }
        }
        return m;
    }
};

inline bool isBuiltIn (const std::string& n) { return n == "Basic" || n == "Digital" || n == "Vocal" || n == "Metal"; }

inline Frames builtIn (const std::string& name)
{
    auto harm = [] (const std::function<double (int)>& fn)
    {
        Vec y (WTN);
        for (int h = 1; h <= 64; ++h)
        {
            const double a = fn (h);
            if (std::abs (a) < .002) continue;
            for (int i = 0; i < WTN; ++i) y[(size_t) i] = (float) (y[(size_t) i] + a * std::sin (6.283185307 * h * i / WTN));
        }
        return y;
    };
    Frames out;
    for (int f = 0; f < 16; ++f)
    {
        const double x = f / 15.0;
        if (name == "Digital")
        {
            const double d = .5 - .45 * x;
            out.push_back (harm ([=] (int h) { return std::sin (PI * h * d) / h * (h % (int) jround (1 + x * 3) == 0 ? 2.2 : 1); }));
        }
        else if (name == "Vocal")
        {
            static const double V[5][3] = { { 7, 11, 25 }, { 5, 18, 25 }, { 3, 23, 30 }, { 5, 9, 24 }, { 3, 7, 22 } }, g[3] = { 1, .7, .35 };
            const double q = x * 4; const int i = std::min (3, (int) q); const double t = q - i;
            out.push_back (harm ([=] (int h)
            {
                double s = 0;
                for (int j = 0; j < 3; ++j) { const double c = V[i][j] + (V[i + 1][j] - V[i][j]) * t; s += std::exp (-std::pow ((h - c) / 1.6, 2)) * g[j]; }
                return (1 / std::pow (h, .5)) * (.06 + s) * .5;
            }));
        }
        else if (name == "Metal")
        {
            static const int P[8] = { 1, 3, 7, 11, 17, 23, 31, 41 };
            out.push_back (harm ([=] (int h)
            {
                const int i = (int) (std::find (P, P + 8, h) - P);
                return i == 8 ? 0.0 : i == 0 ? 1 - .7 * x : std::exp (-std::pow ((i - 1 - x * 6) / 1.7, 2)) * .8;
            }));
        }
        else
        {
            Vec y (WTN);
            for (int i = 0; i < WTN; ++i)
            {
                const double q = 6.283185307 * i / WTN, s = std::sin (q), tr = .6366 * std::asin (s), w = x * 2;
                y[(size_t) i] = (float) (w < 1 ? (1 - w) * s + w * tr : (2 - w) * tr + (w - 1) * (std::fmod (q / PI + 1, 2) - 1));
            }
            out.push_back (y);
        }
    }
    return out;
}

// one file: a list of frames (up to 64), or empty if it cannot be read
inline Frames wavFrames (const uint8_t* d, size_t size)
{
    auto u16 = [d] (size_t o) { return (uint32_t) d[o] | (uint32_t) d[o + 1] << 8; };
    auto u32 = [&u16] (size_t o) { return u16 (o) | u16 (o + 2) << 16; };
    auto is = [d] (size_t o, const char* s) { return std::equal (s, s + 4, (const char*) d + o); };
    if (size < 12 || ! is (0, "RIFF") || ! is (8, "WAVE")) return {};
    uint32_t fmt = 0, ch = 0, bits = 0; size_t off = 0, len = 0; long fs = 0;
    for (size_t o = 12; o + 8 <= size;)
    {
        const size_t n = u32 (o + 4);
        if (is (o, "fmt ") && o + 24 <= size)
        {
            fmt = u16 (o + 8); ch = u16 (o + 10); bits = u16 (o + 22);
            if (fmt == 65534 && o + 34 <= size) fmt = u16 (o + 32);
        }
        else if (is (o, "data")) { off = o + 8; len = std::min (n, size - o - 8); }
        else if (is (o, "clm "))
        {
            const std::string s ((const char*) d + o + 8, std::min (n, size - o - 8));
            const auto p = s.find ("<!>");
            if (p != std::string::npos) fs = std::atol (s.c_str() + p + 3);
        }
        o += 8 + n + (n & 1);
    }
    const size_t B = bits / 8;
    if (B == 0 || ch == 0 || off == 0) return {};
    const long N = (long) (len / (B * ch));
    if (N < 1) return {};
    Vec x ((size_t) N);
    for (long i = 0; i < N; ++i)
    {
        const size_t p = off + (size_t) i * B * ch;
        double v = 0;
        if (fmt == 3 && B == 8) { double q; std::copy (d + p, d + p + 8, (uint8_t*) &q); v = q; }
        else if (fmt == 3)      { float q;  std::copy (d + p, d + p + 4, (uint8_t*) &q); v = q; }
        else if (B == 1) v = (d[p] - 128) / 128.0;
        else if (B == 2) v = (int16_t) u16 (p) / 32768.0;
        else if (B == 3) v = (double) ((int32_t) (d[p] | d[p + 1] << 8) + (int8_t) d[p + 2] * 65536) / 8388608.0;
        else v = (int32_t) u32 (p) / 2147483648.0;
        x[(size_t) i] = std::isfinite (v) ? (float) v : 0.0f;
    }
    if (fs <= 0 || fs > N) fs = N % 2048 == 0 ? 2048 : N <= 4096 ? N : 2048;
    const long n = std::max (1L, N / fs), m = std::min (64L, n);
    Frames out;
    for (long k = 0; k < m; ++k)
    {
        const long s = (m > 1 ? (long) jround ((double) k * (n - 1) / (m - 1)) : 0) * fs;
        Vec y (WTN); double dc = 0;
        for (int i = 0; i < WTN; ++i)
        {
            const double u = (double) i * fs / WTN; const long a = (long) u; const double r = u - a;
            y[(size_t) i] = (float) (x[(size_t) (s + a)] * (1 - r) + x[(size_t) (s + (a + 1) % fs)] * r);
            dc += y[(size_t) i];
        }
        dc /= WTN;
        for (auto& v : y) v = (float) (v - dc);
        out.push_back (std::move (y));
    }
    return out;
}

// as the page keeps them: 16 bit, loudest point at full scale
inline void normalise (Frames& f)
{
    double p = 1e-6;
    for (auto& y : f) for (float v : y) p = std::max (p, (double) std::abs (v));
    for (auto& y : f) for (auto& v : y) v = (float) (jround (v / p * 32767) / 32767);
}

// ---- one hit ----
struct Params
{
    double wave = 0, pitch = 0, mod = 1, decay = 1, atk = 0, fm = 0, rm = 0, noise = 0, drive = 1, bright = 7500, punch = 0, crush = 0,
           chorus = 0, pan = 0, res = 0, string = 0, mal = .5, cut = 16000, env = 0, q = .7, level = .5, note = -1;
    int mat = 0, ft = 0;
    std::string wt = "Basic";
};

struct Base { double f = 0; int wav = 0; char pm = 'd'; double amt = 0, rate = 0, od = 0, nf = 0, nq = 0; char nt = 'b'; double nd = 0, dist = 1, noise = 0, res = 0, level = 1; int mr = 0; double md = 0, mb = 0, mn = 0, mc = 0; };
inline const Base& base (char k)
{
    static const std::map<char, Base> B {
        { 'k', { 48, 0, 'd', 44, .012, .22, 3500, 1, 'b', .006, 1.6, .18, .25, 1, 1, .16, .3, .006, 2500 } },
        { 's', { 185, 1, 's', 9, 130, .065, 3200, .9, 'b', .08, 1.4, .62, .5, .75, 1, .07, .75, .01, 7000 } },
        { 'h', { 5200, 0, 'r', 14, 7000, .025, 9500, 1.5, 'h', .028, 1, .75, .4, .3, 2, .03, .85, .003, 12000 } },
        { 'o', { 5200, 0, 'r', 14, 7000, .15, 8500, 2, 'h', .2, 1, .75, .4, .28, 2, .18, .85, .003, 12000 } },
        { 'c', { 900, 0, 'd', 0, .03, .02, 1400, 2.5, 'b', .11, 1.3, .95, 0, .55, 1, .08, .6, .004, 5000 } },
        { 'p', { 400, 0, 'd', 0, 1, 1, 1000, 1, 'b', 1, 1, 0, 0, .55 } },   // the page forgot Dist here; it works now
        { 't', { 100, 0, 'd', 14, .05, .16, 900, 1, 'b', .02, 1.3, .06, .2, .8, 1, .14, .4, .005, 2500 } },
        { 'r', { 820, 1, 'd', 5, .004, .018, 2600, 3, 'b', .012, 1.5, .35, .3, .6, 2, .03, .7, .002, 6000 } } };
    return B.at (k);
}

using GetTable = std::function<Table* (const std::string&)>;   // never null: unknown names give Basic

struct Synth
{
    double sr; GetTable table;
    int64_t seed = 1; double mdec = 1; Table* wt = nullptr;

    double rnd() { seed = (seed * 16807) % 2147483647; return (double) seed / 2147483647.0 * 2 - 1; }
    Vec noise (double n) { Vec v ((size_t) std::max (0.0, n)); for (auto& x : v) x = (float) rnd(); return v; }

    static Vec& norm (Vec& y)
    {
        double m = 1e-9;
        for (float v : y) m = std::max (m, (double) std::abs (v));
        for (auto& v : y) v = (float) (v / m);
        return y;
    }
    static Vec norm (Vec&& y) { norm (y); return std::move (y); }

    enum Type { bp, hp, lp, eq };
    Vec biq (const Vec& x, Type t, double f, double q, double g = 0) const
    {
        const double w = 2 * PI * std::min (f, sr * .45) / sr, a = std::sin (w) / (2 * q), c = std::cos (w);
        double b0, b1, b2, A0, A1, A2;
        if (t == bp)      { b0 = a; b1 = 0; b2 = -a; A0 = 1 + a; A1 = -2 * c; A2 = 1 - a; }
        else if (t == hp) { b0 = (1 + c) / 2; b1 = -1 - c; b2 = (1 + c) / 2; A0 = 1 + a; A1 = -2 * c; A2 = 1 - a; }
        else if (t == lp) { b0 = (1 - c) / 2; b1 = 1 - c; b2 = (1 - c) / 2; A0 = 1 + a; A1 = -2 * c; A2 = 1 - a; }
        else              { const double k = std::pow (10, g / 40); b0 = 1 + a * k; b1 = -2 * c; b2 = 1 - a * k; A0 = 1 + a / k; A1 = -2 * c; A2 = 1 - a / k; }
        Vec y (x.size());
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double v = (b0 * x[i] + b1 * x1 + b2 * x2 - A1 * y1 - A2 * y2) / A0;
            x2 = x1; x1 = x[i]; y2 = y1; y1 = v; y[i] = (float) v;
        }
        return y;
    }

    static double at (const Vec& v, size_t i) { return i < v.size() ? v[i] : 0.0; }
    static Vec mixIn (const Vec& y, const Vec& x, double a)
    {
        Vec w (std::max (y.size(), x.size()));
        for (size_t i = 0; i < w.size(); ++i) w[i] = (float) ((1 - a) * at (y, i) + a * at (x, i));
        return w;
    }

    double tn (double f, const Params& p) const
    {
        return p.note < 0 ? f : 440 * std::pow (2, (jround ((12 * std::log2 (f / 440) + 69 - p.note) / 12) * 12 + p.note - 69) / 12);
    }

    double osc (const Params& p, double a, double f)
    {
        if (wt != nullptr)
        {
            const double x = std::max (0.0, std::min (1.0, p.wave / 2)) * (wt->size() - 1);
            const int n = (int) x, b = std::min (wt->size() - 1, n + 1); const double m = x - n;
            const int l = (int) std::max (0.0, std::min (9.0, std::ceil (std::log2 (1024 * f / (sr * .45)))));
            const double u = std::fmod (std::fmod (a / 6.283185307, 1) + 1, 1) * WTN;
            const auto i = (size_t) u % WTN, j = (i + 1) % WTN; const double r = u - (double) (size_t) u;
            const Vec& A = wt->frame (n)[(size_t) l]; const Vec& B = wt->frame (b)[(size_t) l];
            return (A[i] + ((double) A[j] - A[i]) * r) * (1 - m) + (B[i] + ((double) B[j] - B[i]) * r) * m;
        }
        const double s = std::sin (a), tr = .6366 * std::asin (s);
        return p.wave < 1 ? (1 - p.wave) * s + p.wave * tr
                          : (2 - p.wave) * tr + (p.wave - 1) * (std::fmod (std::fmod (a / PI, 2) + 2, 2) - 1);
    }

    Vec modal (double f, const std::vector<double>& ratios, double dec, double br, double nd, double cut)
    {
        dec *= mdec;
        const auto n = (size_t) (sr * std::min (1.5, dec * 5));
        Vec y (n);
        for (size_t h = 0; h < ratios.size(); ++h)
        {
            const double r = ratios[h], g = std::pow (br, (double) h), d = dec / (1 + .5 * (double) h);
            if (f * r > sr * .45) continue;
            for (size_t i = 0; i < n; ++i)
                y[i] = (float) (y[i] + g * std::sin (2 * PI * f * r * (double) i / sr) * std::exp (-(double) i / sr / d));
        }
        norm (y);
        const Vec z = biq (noise ((double) n), lp, cut, .7);
        for (size_t i = 0; i < n; ++i) y[i] = (float) (y[i] + .5 * z[i] * std::exp (-(double) i / sr / nd));
        return norm (std::move (y));
    }

    // Position on noise-heavy sounds: the harmonics of the chosen frame shape the whole hit
    Vec imprint (const Vec& y, char k, const Params& p)
    {
        const double amt = std::min (1.0, std::abs (p.wave - base (k).wav) * 1.4);
        if (amt < .01) return y;
        Table* T = wt != nullptr ? wt : table ("Basic");
        const double x = std::max (0.0, std::min (1.0, p.wave / 2)) * (T->size() - 1);
        const int a = (int) x, b = std::min (T->size() - 1, a + 1); const double m = x - a;
        Vec re (WTN), im (WTN);
        { const Vec& A = T->frame (a)[0]; const Vec& B = T->frame (b)[0]; for (size_t i = 0; i < WTN; ++i) re[i] = (float) (A[i] * (1 - m) + B[i] * m); }
        fft (re, im);
        Vec H (66); double top = 1e-9;
        for (size_t h = 1; h <= 64; ++h) { H[h] = (float) (std::hypot ((double) re[h], (double) im[h]) * std::sqrt ((double) h)); top = std::max (top, (double) H[h]); }
        const int N = 512, hop = 128;
        const double f0 = k == 'k' ? 60 : k == 's' ? 220 : k == 'h' || k == 'o' ? 900 : k == 'c' ? 320 : k == 'p' ? 220 : k == 't' ? 100 : 600;
        Vec G ((size_t) (N / 2 + 1));
        for (int i = 0; i <= N / 2; ++i)
        {
            const double h = i * sr / N / f0; const int j = (int) std::min (64.0, h);
            const double v = h < 1 ? H[1] * h : H[(size_t) j] + ((double) H[(size_t) std::min (65, j + 1)] - H[(size_t) j]) * (h - j);
            G[(size_t) i] = (float) (.05 + v / top);
        }
        const int n = (int) y.size();
        Vec o (y.size()), r (N), q (N), w (N);
        for (int i = 0; i < N; ++i) w[(size_t) i] = (float) (.5 - .5 * std::cos (6.283185307 * i / N));
        for (int s = -N + hop; s < n; s += hop)
        {
            for (int i = 0; i < N; ++i) { r[(size_t) i] = s + i >= 0 && s + i < n ? (float) ((double) y[(size_t) (s + i)] * w[(size_t) i]) : 0.0f; q[(size_t) i] = 0; }
            fft (r, q);
            for (int i = 0; i < N; ++i) { const double g = G[(size_t) (i <= N / 2 ? i : N - i)]; r[(size_t) i] = (float) (r[(size_t) i] * g); q[(size_t) i] = (float) (q[(size_t) i] * -g); }
            fft (r, q);
            for (int i = 0; i < N; ++i) if (s + i >= 0 && s + i < n) o[(size_t) (s + i)] = (float) (o[(size_t) (s + i)] + (double) r[(size_t) i] / N * w[(size_t) i] / 1.5);
        }
        double pa = 1e-9, pb = 0;
        for (float v : y) pb = std::max (pb, (double) std::abs (v));
        for (float v : o) pa = std::max (pa, (double) std::abs (v));
        for (size_t i = 0; i < y.size(); ++i) o[i] = (float) ((1 - amt) * y[i] + amt * o[i] * pb / pa);
        return o;
    }

    Vec filt (const Vec& x, const Params& p) const
    {
        auto F = [&] (size_t i) { return std::max (60.0, std::min (16000.0, p.cut * std::pow (2, p.env * 4 * std::exp (-(double) i / sr / .07)))); };
        if (p.ft == 6)   // vowel
        {
            static const double V[5][3] = { { 300, 870, 2240 }, { 500, 900, 2500 }, { 800, 1150, 2900 }, { 530, 1840, 2480 }, { 270, 2290, 3010 } }, gain[3] = { 1, .7, .35 };
            const double X = std::log (p.cut / 150) / std::log (16000.0 / 150), Q = 3 + p.q * 1.6;
            Vec o (x.size());
            struct Z { double x1 = 0, x2 = 0, y1 = 0, y2 = 0, c = 0, a = 0; } z[3];
            for (size_t i = 0; i < x.size(); ++i)
            {
                if (i % 32 == 0)
                {
                    const double v = std::max (0.0, std::min (3.999, (X + p.env * .5 * std::exp (-(double) i / sr / .07)) * 4)); const int n = (int) v; const double f = v - n;
                    for (int h = 0; h < 3; ++h) { const double w = 6.2832 * (V[n][h] + (V[n + 1][h] - V[n][h]) * f) / sr; z[h].a = std::sin (w) / (2 * Q); z[h].c = std::cos (w); }
                }
                for (int h = 0; h < 3; ++h)
                {
                    auto& s = z[h];
                    const double u = (s.a * x[i] - s.a * s.x2 + 2 * s.c * s.y1 - (1 - s.a) * s.y2) / (1 + s.a);
                    s.x2 = s.x1; s.x1 = x[i]; s.y2 = s.y1; s.y1 = u; o[i] = (float) (o[i] + u * gain[h]);
                }
            }
            return o;
        }
        Vec y (x.size());
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0, c = 0, a = 0, b0 = 0, b1 = 0, b2 = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double s = x[i];
            if (i % 16 == 0)
            {
                const double w = 6.2832 * std::min (F (i), sr * .45) / sr;
                a = std::sin (w) / (2 * (p.q < 1 ? p.q : std::pow (p.q, 1.45))); c = std::cos (w);
                if (p.ft == 1)      { b0 = a; b1 = 0; b2 = -a; }
                else if (p.ft == 2) { b0 = b2 = (1 + c) / 2; b1 = -1 - c; }
                else                { b0 = b2 = (1 - c) / 2; b1 = 1 - c; }
            }
            const double v = (b0 * s + b1 * x1 + b2 * x2 + 2 * c * y1 - (1 - a) * y2) / (1 + a);
            x2 = x1; x1 = s; y2 = y1; y1 = v; y[i] = (float) v;
        }
        return y;
    }

    static const std::vector<double>& ratios (int mat, int kind)
    {
        static const std::vector<double> M[9] = { {}, { 1, 1.59, 2.14, 2.3, 2.65, 2.92 }, { 1, 3.93, 9.2 }, { 1, 1.34, 1.79, 2.41, 2.93, 3.9 }, { 1, 2.32, 4.25, 6.63 },
                                                  { .5, 1, 1.19, 1.56, 2, 2.51, 3.01 }, { 1, 1.41, 2.23, 2.38, 3.17, 3.82, 4.5 }, { 1, 3, 5, 7, 9 }, { 1, 1.83, 3.4, 4.1 } },
                                         R[3] = { { 1, 2.76, 5.4 }, { 1, 1.59, 2.14, 2.3, 2.65, 2.92 }, { 1, 1.34, 1.79, 2.41, 2.93 } };
        return mat > 0 && mat < 9 ? M[mat] : R[kind];
    }
    Vec body (const Vec& y, const Params& p, double f, const Base& b, bool squared)
    {
        const double a = squared && p.mat == 0 ? p.res * p.res : p.res;
        return mixIn (y, modal (f, ratios (p.mat, b.mr), b.md * p.decay, b.mb, b.mn, b.mc), a);
    }

    Vec mono (char k, const Params& p)
    {
        static const double MD[9] = { 1, 1, 1, 1, 1, 1.8, 1.3, 1, .4 };
        mdec = MD[std::max (0, std::min (8, p.mat))];
        seed = (int64_t) k * 7919;
        wt = p.wt.empty() || p.wt == "Basic" ? nullptr : table (p.wt);
        const Base& b = base (k);
        const double pm = std::pow (2, p.pitch / 12), D = p.decay, top = 16000;
        Vec y;
        auto len = [this] (double s) { return (size_t) (sr * std::min (1.5, s)); };

        if (k == 'p')
        {
            const double d = .11 * D, F = tn (262, p) * pm; const size_t n = len (d * 5);
            const Vec z = biq (noise (std::floor (sr * .02)), bp, 2100 * pm, 2.2);
            double ph = 0, pm2 = 0; y.resize (n);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = (double) i / sr, f = std::min (top, F * std::pow (2, p.mod * (7 * std::exp (-t / .012) + 1.5 * std::exp (-t / .06)) / 12));
                ph += 2 * PI * f / sr; pm2 += 2 * PI * std::min (top, f * 1.41) / sr;
                const double idx = 2.4 * std::exp (-t / (d * .18)) + .25 * std::exp (-t / d) + p.fm * 12 * std::exp (-t / (d * .6)); // struck-wood FM: bright hit, pure ring
                double v = osc (p, ph + idx * std::sin (pm2), f) * std::exp (-t / d) + .22 * std::sin (ph * 2.76) * std::exp (-t / (d * .3));
                v = std::tanh (1.25 * v);
                y[i] = (float) (std::min (1.0, t / .0008) * ((1 - p.noise) * v + p.noise * at (z, i) * 3 * std::exp (-t / .006)) + at (z, i) * .35 * std::exp (-t / .0022));
            }
            y = biq (y, hp, 110, .7); norm (y);
            if (p.res > 0) y = mixIn (y, modal (tn (400, p) * pm, ratios (p.mat, 0), .12 * D, .55, .003, 6000), p.res);
        }
        else if (k == 'k')
        {
            const double od = .17 * D, hold = .022 * std::min (D, 1.5), F = tn (b.f, p) * pm; const size_t n = len (hold + od * 5);
            const Vec z = norm (biq (noise (std::floor (sr * .03)), bp, 3800 * pm, .8));
            double ph = 0; y.resize (n);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = (double) i / sr, f = std::min (top, F * std::pow (2, p.mod * (30 * std::exp (-t / .005) + 15 * std::exp (-t / .048)) / 12));
                ph += 2 * PI * f / sr; // fast click sweep, then slower "knock"
                const double env = t < hold ? 1 : std::exp (-(t - hold) / od), q = ph + p.fm * 14 * std::exp (-t / (od * .5)) * std::sin (ph * 1.5);
                double v = osc (p, q, f) * env; v = (std::tanh (1.5 * v + .28) - std::tanh (.28)) * .9; // uneven saturation: harmonics that small speakers can play
                y[i] = (float) (v + at (z, i) * p.noise * 2.2 * std::exp (-t / .004));
            }
            y = biq (biq (biq (y, hp, 26, .7), eq, 62, 1, 3.5), eq, 320, .9, -4.5); norm (y);
            if (p.res > 0) y = body (y, p, F, b, true);
        }
        else if (k == 's')
        {
            const double od = .055 * D, nd = .1 * D, F = tn (b.f, p) * pm; const size_t n = len (std::max (od, nd) * 5);
            const Vec N = noise ((double) n), lo = norm (biq (biq (N, hp, 1100 * pm, .7), lp, 5200 * pm, .8)), hi = norm (biq (biq (N, hp, 5200 * pm, .8), lp, 13000, .7)); // wires: a mid band and a fine top band
            double ph = 0, ph2 = 0; Vec O (n), W (n);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = (double) i / sr, bd = std::pow (2, p.mod * (11 * std::exp (-t / .008) + 3 * std::exp (-t / .04)) / 12), f = std::min (top, F * bd);
                ph += 2 * PI * f / sr; ph2 += 2 * PI * f * 1.78 / sr; // two modes of the drum head
                const double fm = p.fm * 14 * std::exp (-t / (od * .5)) * std::sin (ph * 1.5);
                O[i] = (float) (osc (p, ph + fm, f) * std::exp (-t / od) + .45 * osc (p, ph2 + fm, f * 1.78) * std::exp (-t / (od * .55)));
                W[i] = (float) (std::min (1.0, t / .0012) * (lo[i] * (.6 * std::exp (-t / (nd * .22)) + .4 * std::exp (-t / (nd * .8))) + hi[i] * .55 * (.5 * std::exp (-t / (nd * .12)) + .5 * std::exp (-t / nd))));
            }
            norm (O); y.resize (n);
            const Vec snap = biq (noise (std::floor (sr * .012)), bp, 2600 * pm, .9);
            for (size_t i = 0; i < n; ++i)
            {
                const double v = (1 - p.noise) * O[i] + p.noise * .55 * W[i] + at (snap, i) * .7 * std::exp (-(double) i / sr / .0025);
                y[i] = (float) (std::tanh (1.7 * v) * .93);
            }
            y = biq (biq (biq (y, hp, 95, .7), eq, 195, 1.2, 3), eq, 650, .9, -4); norm (y);
            if (p.res > 0) y = body (y, p, tn (190, p) * pm, b, true);
        }
        else if (k == 'c')
        {
            const double nd = .075 * D, F = tn (b.f, p) * pm; const size_t n = len (.032 + nd * 4.5);
            const Vec N = noise ((double) n), mid = norm (biq (biq (N, bp, 1150 * pm, 1.3), hp, 600 * pm, .7)), tp = norm (biq (biq (N, bp, 2600 * pm, 1.1), lp, 8500, .7)); // palms: a hollow mid and a softer snap
            static const double hits[4][2] = { { 0, .8 }, { .0093, .65 }, { .0207, .75 }, { .0312, 1 } };
            double ph = 0; Vec O (n); y.resize (n);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = (double) i / sr, f = std::min (top, F * std::pow (2, p.mod * 5 * std::exp (-t / .01) / 12)); ph += 2 * PI * f / sr;
                O[i] = (float) (osc (p, ph + p.fm * 14 * std::exp (-t * 30) * std::sin (ph * 1.5), f) * std::exp (-t / (.04 * D)));
                double e = 0;
                for (int h = 0; h < 4; ++h)
                {
                    const double u = t - hits[h][0]; if (u < 0) continue;
                    e += hits[h][1] * std::min (1.0, u / .0004) * (h < 3 ? std::exp (-u / .0032) : .55 * std::exp (-u / (nd * .3)) + .45 * std::exp (-u / nd));
                }
                y[i] = (float) std::tanh (1.5 * ((1 - p.noise) * O[i] + p.noise * (mid[i] * .75 + tp[i] * .45) * e));
            }
            y = biq (biq (y, hp, 420, .7), eq, 1100, 1, 2); norm (y);
            if (p.res > 0) y = body (y, p, tn (900, p) * pm, b, true);
        }
        else
        {
            const double od = b.od * D, nd = b.nd * D; const size_t n = len (std::max (od, nd) * 5);
            Vec O (n); double ph = 0, held = 0; const auto hold = (size_t) std::max (1.0, std::floor (sr / b.rate));
            for (size_t i = 0; i < n; ++i)
            {
                const double t = (double) i / sr; double st;
                if (b.pm == 'd') st = std::exp (-t / b.rate); else { if (i % hold == 0) held = rnd(); st = held; }
                const double f = std::min (top, tn (b.f, p) * pm * std::pow (2, st * b.amt * p.mod / 12));
                ph += 2 * PI * f / sr;
                O[i] = (float) (osc (p, ph + p.fm * 14 * std::exp (-t / (od * .5)) * std::sin (ph * 1.5), f) * std::exp (-t / od));
            }
            const Vec z = norm (biq (noise ((double) n), b.nt == 'h' ? hp : bp, b.nf * pm, b.nq));
            y.resize (n);
            for (size_t i = 0; i < n; ++i) y[i] = (float) ((1 - p.noise) * O[i] + p.noise * z[i] * std::exp (-(double) i / sr / nd));
            norm (y);
            if (p.res > 0) y = body (y, p, tn (k == 't' ? 100 : k == 'r' ? 820 : 3100, p) * pm, b, false);
        }

        if (k != 'k' && (k != 'p' || wt == nullptr)) y = imprint (y, k, p);
        if (p.rm > 0)
        {
            const double f0 = k == 'k' ? 48 : k == 's' ? 185 : k == 'h' || k == 'o' ? 1600 : k == 'c' ? 900 : k == 'p' ? 262 : k == 't' ? 100 : 820,
                         fr = f0 * 2.7 * std::pow (2, p.pitch / 12) * (tn (100, p) / 100);
            for (size_t i = 0; i < y.size(); ++i) y[i] = (float) (y[i] * (1 - p.rm + p.rm * 1.6 * std::sin (6.2832 * fr * (double) i / sr)));
            norm (y);
        }
        const double m = p.mal - .5;
        if (m < -.01)
        {
            const double f = 16000 * std::pow (2, m * 10); y = biq (biq (y, lp, f, .707), lp, f, .707);
            const double na = sr * .012 * -m; for (size_t i = 0; i < y.size() && (double) i < na; ++i) y[i] = (float) (y[i] * ((double) i / na));
            norm (y);
        }
        else if (m > .01)
        {
            const Vec c = biq (noise (std::floor (sr * .006)), hp, 2500, .7);
            for (size_t i = 0; i < c.size() && i < y.size(); ++i) y[i] = (float) (y[i] + c[i] * m * 8 * std::exp (-(double) i / sr / .0025));
            norm (y);
        }
        if (p.string > 0)
        {
            const double f0 = k == 'k' ? 55 : k == 's' ? 190 : k == 'h' || k == 'o' ? 1200 : k == 'c' ? 440 : k == 'p' ? 330 : k == 't' ? 110 : 660;
            const auto L = (size_t) std::max (2.0, jround (sr / (tn (f0, p) * std::pow (2, p.pitch / 12))));
            Vec d = noise ((double) L), x (len (.6 * p.decay)); const double fb = std::pow (.001, (double) L / (sr * .6 * p.decay));
            for (size_t i = 0, j = 0; i < x.size(); ++i, j = (j + 1) % L) { x[i] = d[j]; d[j] = (float) (((double) d[j] + d[(j + 1) % L]) * .5 * fb); }
            norm (y); y = mixIn (y, norm (x), p.string);
        }
        if (p.ft > 0 || p.cut < 15900 || p.env != 0) y = filt (y, p);
        norm (y);
        {
            const double d = p.drive < 1 ? 1 + (b.dist - 1) * (p.drive - .5) * 2 : b.dist * std::pow (8, p.drive - 1);
            if (d > 1) for (auto& v : y) v = (float) (std::tanh (v * d) / std::tanh (d));
        }
        y = biq (biq (y, lp, p.bright, .6), eq, 4500, .7, -3); norm (y);
        if (p.punch > 0)
        {
            for (size_t i = 0; i < y.size(); ++i) { const double t = (double) i / sr; y[i] = (float) (std::tanh (y[i] * (1 + p.punch * 10 * std::exp (-t / .022))) * (1 - .7 * p.punch * (1 - std::exp (-t / .035)))); }
            norm (y);
        }
        if (p.crush > 0)
        {
            const auto hd = (size_t) (1 + std::floor (p.crush * 14)); const double q = std::pow (2, 11 - p.crush * 8); double v = 0;
            for (size_t i = 0; i < y.size(); ++i) { if (i % hd == 0) v = jround (y[i] * q) / q; y[i] = (float) v; }
        }
        if (p.atk > 0)
        {
            auto peak = [&y] { double r = 0; for (float v : y) r = std::max (r, (double) std::abs (v)); return r; };
            const double a0 = peak(), N = sr * p.atk;
            for (size_t i = 0; i < y.size() && (double) i < N; ++i) y[i] = (float) (y[i] * ((double) i / N));
            const double a1 = peak(), g = std::min (8.0, a0 / (a1 > 0 ? a1 : 1)); for (auto& v : y) v = (float) (v * g); // short hits stay audible
        }
        const size_t n = y.size(); const double f = std::min ((double) n, std::floor (sr / 100));
        for (size_t i = 0; i < n; ++i) y[i] = (float) (y[i] * (p.level * .6 * std::min (1.0, (double) i / (sr * .0005)) * std::min (1.0, (double) (n - i) / f)));
        return y;
    }

    // chorus: two short, gently moving copies per side, left and right moving in opposite directions
    std::array<Vec, 2> chorus (const Vec& x) const
    {
        std::array<Vec, 2> r; const long len = (long) x.size() + (long) (sr * .018);
        auto get = [&x] (long i) { return i >= 0 && i < (long) x.size() ? (double) x[(size_t) i] : 0.0; };
        static const double C[2][4] = { { 7.3, 1.6, .83, 0 }, { 12.1, 2.1, .57, 1.9 } };
        for (int ch = 0; ch < 2; ++ch)
        {
            Vec o ((size_t) len);
            for (auto& c : C)
            {
                const double w = 6.2832 * c[2] / sr, d = c[0] + (ch ? .9 : 0), f = c[3] + ch * PI;
                for (long i = 0; i < len; ++i)
                {
                    const double q = (double) i - sr * (d + c[1] * std::sin (w * (double) i + f)) / 1000, fl = std::floor (q); const long j = (long) fl;
                    if (j < -1 || j > (long) x.size()) continue;
                    const double t = q - fl, y0 = get (j - 1), y1 = get (j), y2 = get (j + 1), y3 = get (j + 2);
                    o[(size_t) i] = (float) (o[(size_t) i] + .5 * (y1 + .5 * t * (y2 - y0 + t * (2 * y0 - 5 * y1 + 4 * y2 - y3 + t * (3 * (y1 - y2) + y3 - y0)))));
                }
            }
            r[(size_t) ch] = biq (biq (o, hp, 260, .707), lp, 11000, .707);
        }
        return r;
    }

    std::array<Vec, 2> render (char k, const Params& p)
    {
        const Vec y = mono (k, p); const size_t n = y.size();
        const double g = (p.pan + 1) * PI / 4; Vec m (n), s (n);
        for (size_t i = 0; i < n; ++i) { const double L = y[i] * std::cos (g), R = y[i] * std::sin (g); m[i] = (float) ((L + R) / 2); s[i] = (float) ((L - R) / 2); }
        // stereo width on every sound: two short echoes of the hit, opposite on left and right; lows stay centred and the mono sum is unchanged
        const auto d1 = (size_t) jround (sr * .011), d2 = (size_t) jround (sr * .019), len = n + d2; Vec M (len), W (len), A (len), B (len);
        std::copy (m.begin(), m.end(), M.begin());
        for (size_t i = 0; i < len; ++i) W[i] = (float) (at (s, i) + .48 * (i >= d1 ? M[i - d1] : 0) - .3 * (i >= d2 ? M[i - d2] : 0));
        const Vec hs = biq (biq (W, hp, 180, .707), hp, 180, .707); double p0 = 1e-9, p1 = 1e-9;
        for (size_t i = 0; i < len; ++i)
        {
            A[i] = (float) ((double) M[i] + hs[i]); B[i] = (float) ((double) M[i] - hs[i]);
            p0 = std::max (p0, std::abs (at (s, i)) + std::abs ((double) M[i])); p1 = std::max ({ p1, (double) std::abs (A[i]), (double) std::abs (B[i]) });
        }
        const double g2 = std::min (1.0, p0 / p1);
        if (p.chorus > 0)
        {
            const auto w = chorus (M); const double gd = 1 - .15 * p.chorus, gw = .9 * p.chorus; const size_t N = w[0].size(); Vec a (N), b (N); double pk = 0;
            for (size_t i = 0; i < N; ++i)
            {
                a[i] = (float) (at (A, i) * gd + w[0][i] * gw); b[i] = (float) (at (B, i) * gd + w[1][i] * gw);
                pk = std::max ({ pk, (double) std::abs (a[i]), (double) std::abs (b[i]) });
            }
            const double c = p1 * 1.1 / (pk > 0 ? pk : 1);
            if (c < 1) { for (auto& v : a) v = (float) (v * c); for (auto& v : b) v = (float) (v * c); }
            A = std::move (a); B = std::move (b);
        }
        for (auto& v : A) v = (float) (v * g2);
        for (auto& v : B) v = (float) (v * g2);
        return { std::move (A), std::move (B) };
    }
};
}
