#include "Analysis.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace ig {

namespace {
constexpr double kPi = 3.14159265358979323846;

int pow2Floor(int n) { int p = 1; while (p * 2 <= n) p *= 2; return p; }

const std::vector<double>& window(char type, int N)
{
    thread_local std::map<std::pair<char, int>, std::vector<double>> cache;
    auto& w = cache[{ type, N }];
    if ((int) w.size() != N) {
        w.resize((size_t) N);
        for (int i = 0; i < N; ++i) {
            const double x = 2 * kPi * i / (N - 1);
            w[(size_t) i] = type == 'h' ? 0.5 - 0.5 * std::cos(x)
                                        : 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
        }
    }
    return w;
}

// re = x, im = o ile tek karmaşık FFT'den iki kanalın güç spektrumunu ayırır
void splitPower(const std::vector<double>& re, const std::vector<double>& im, int N, std::vector<double>& PX, std::vector<double>& PO)
{
    PX.assign((size_t) N / 2, 0.0);
    PO.assign((size_t) N / 2, 0.0);
    for (int k = 1; k < N / 2; ++k) {
        const double zr = re[(size_t) k], zi = im[(size_t) k], yr = re[(size_t) (N - k)], yi = im[(size_t) (N - k)];
        const double xr = (zr + yr) / 2, xi = (zi - yi) / 2, orr = (zi + yi) / 2, oi = (yr - zr) / 2;
        PX[(size_t) k] = xr * xr + xi * xi;
        PO[(size_t) k] = orr * orr + oi * oi;
    }
}

double median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (long) v.size() / 2, v.end());
    return v[v.size() / 2];
}

struct Harm { std::vector<double> AL, AR; double phase = 0; };

// Blackman-Harris pencereli blok DFT'leri; wow yüzünden kayan frekansı her blokta yeniden bulur.
Harm harmonics(const float* L, const float* R, int n, double fs, double f0, int H, int maxBlocks)
{
    const int Nb = std::min(n, (int) std::lround(fs * 0.3));
    const auto& w = window('b', Nb);
    double sw = 0;
    for (double v : w) sw += v;
    const int nB = std::max(1, std::min(maxBlocks, (n - Nb) / (Nb / 2) + 1));
    std::vector<double> pL((size_t) H + 1, 0.0), pR((size_t) H + 1, 0.0);
    double cr = 0, ci = 0;

    auto logMag = [&](int a, double f) {
        const double om = 2 * kPi * f / fs, c1 = std::cos(om), s1 = std::sin(om);
        // iki kanalın gücü ayrı toplanır: ters fazlı (dikey) sinyalde L+R sıfırlanırdı
        double pr = 1, pi = 0, xr = 0, xi = 0, yr = 0, yi = 0;
        for (int i = 0; i < Nb; ++i) {
            const double ww = w[(size_t) i], l = L[a + i] * ww, r = R[a + i] * ww;
            xr += l * pr; xi -= l * pi; yr += r * pr; yi -= r * pi;
            const double t = pr * c1 - pi * s1; pi = pr * s1 + pi * c1; pr = t;
        }
        return std::log(xr * xr + xi * xi + yr * yr + yi * yi + 1e-30);
    };

    for (int b = 0; b < nB; ++b) {
        const int a = nB > 1 ? (int) ((long long) b * (n - Nb) / (nB - 1)) : 0;
        double fb = f0;
        for (int it = 0; it < 2; ++it) {
            const double d = 0.5 * fs / Nb, m1 = logMag(a, fb - d), m0 = logMag(a, fb), m2 = logMag(a, fb + d), den = m1 - 2 * m0 + m2;
            if (den < 0) fb += std::clamp(0.5 * (m1 - m2) / den * d, -d, d);
        }
        for (int h = 1; h <= H; ++h) {
            const double fh = h * fb;
            if (fh > 0.48 * fs) break;
            const double om = 2 * kPi * fh / fs, c1 = std::cos(om), s1 = std::sin(om);
            double pr = 1, pi = 0, xr = 0, xi = 0, yr = 0, yi = 0;
            for (int i = 0; i < Nb; ++i) {
                const double ww = w[(size_t) i], l = L[a + i] * ww, r = R[a + i] * ww;
                xr += l * pr; xi -= l * pi; yr += r * pr; yi -= r * pi;
                const double t = pr * c1 - pi * s1; pi = pr * s1 + pi * c1; pr = t;
            }
            pL[(size_t) h] += xr * xr + xi * xi;
            pR[(size_t) h] += yr * yr + yi * yi;
            if (h == 1) { cr += yr * xr + yi * xi; ci += yi * xr - yr * xi; }
        }
    }
    Harm out;
    const double k = 4 / (sw * sw * nB);
    for (int h = 0; h <= H; ++h) {
        out.AL.push_back(std::sqrt(pL[(size_t) h] * k));
        out.AR.push_back(std::sqrt(pR[(size_t) h] * k));
    }
    out.phase = std::atan2(ci, cr) * 180 / kPi;
    return out;
}

double thd(const std::vector<double>& A)
{
    double s = 0;
    for (size_t h = 2; h < A.size(); ++h) s += A[h] * A[h];
    return A[1] > 0 ? std::sqrt(s) / A[1] * 100 : 0;
}

struct Demod { double f0 = 0; bool ok = false; double rms = 0, pk = 0; std::vector<WowPeak> peaks; };

// Karesel demodülasyon: hassas frekans + hız sapması (wow & flutter)
Demod demod(const float* x, int n, double fs, double fg, bool withWow)
{
    Demod out;
    const int m = fg > 600 ? 2 : 1;
    const int Lw = std::max(8, (int) std::lround(fs / fg * m)), hop = std::max(1, Lw / 2);
    if (n < Lw * 8) return out;
    const double om = 2 * kPi * fg / fs;
    std::vector<float> I((size_t) n), Q((size_t) n);
    for (int i = 0; i < n; ++i) { const double p = om * i; I[(size_t) i] = (float) (x[i] * std::cos(p)); Q[(size_t) i] = (float) (-x[i] * std::sin(p)); }
    const int K = (n - Lw) / hop + 1;
    std::vector<double> ph((size_t) K), am((size_t) K);
    const double dt = (double) hop / fs;
    for (int k = 0; k < K; ++k) {
        double a = 0, b = 0;
        for (int i = k * hop; i < k * hop + Lw; ++i) { a += I[(size_t) i]; b += Q[(size_t) i]; }
        ph[(size_t) k] = std::atan2(b, a);
        am[(size_t) k] = std::hypot(a, b);
    }
    for (int k = 1; k < K; ++k) {
        double d = ph[(size_t) k] - ph[(size_t) k - 1];
        d -= 2 * kPi * std::round(d / (2 * kPi));
        ph[(size_t) k] = ph[(size_t) k - 1] + d;
    }
    const double md = median(am);
    auto ok = [&](int k) { return am[(size_t) k] > 0.3 * md; };
    double sx = 0, sy = 0, sxx = 0, sxy = 0; int c = 0;
    for (int k = 0; k < K; ++k)
        if (ok(k)) { const double t = k * dt; sx += t; sy += ph[(size_t) k]; sxx += t * t; sxy += t * ph[(size_t) k]; ++c; }
    if (c < 8) return out;
    const double b = (c * sxy - sx * sy) / (c * sxx - sx * sx), a = (sy - b * sx) / c;
    out.f0 = fg + b / (2 * kPi);
    out.ok = true;
    if (!withWow) return out;

    std::vector<double> dev((size_t) K - 1, 0.0);
    for (int k = 0; k < K - 1; ++k) {
        if (!ok(k) || !ok(k + 1)) continue;
        const double r1 = ph[(size_t) k] - (a + b * k * dt), r2 = ph[(size_t) k + 1] - (a + b * (k + 1) * dt);
        dev[(size_t) k] = (r2 - r1) / (2 * kPi * dt) / out.f0 * 100;
    }
    // 0,2 Hz yüksek geçiren + 200 Hz alçak geçiren
    const double rate = 1 / dt, hi = std::min(200.0, rate * 0.4);
    const double rh = 1 / (2 * kPi * 0.2), ah = rh / (rh + dt), rl = 1 / (2 * kPi * hi), bl = dt / (rl + dt);
    std::vector<double> y(dev.size());
    double hp = 0, px = dev.empty() ? 0 : dev[0], lp = 0;
    for (size_t i = 0; i < dev.size(); ++i) { hp = ah * (hp + dev[i] - px); px = dev[i]; lp += bl * (hp - lp); y[i] = lp; }
    const size_t st = std::min(y.size(), (size_t) std::lround(rate));
    double ss = 0; std::vector<double> av;
    for (size_t k = st; k < y.size(); ++k) { ss += y[k] * y[k]; av.push_back(std::fabs(y[k])); }
    if (av.size() < 16) return out;
    std::sort(av.begin(), av.end());
    out.rms = std::sqrt(ss / (double) av.size());
    out.pk = av[(size_t) (av.size() * 0.95)];

    const int zn = (int) (y.size() - st);
    int N = 64; while (N < zn && N < 131072) N *= 2;
    const int wn = std::min(zn, N);
    const auto& hw = window('h', wn);
    std::vector<double> re((size_t) N, 0.0), im((size_t) N, 0.0);
    double swh = 0;
    for (int i = 0; i < wn; ++i) { re[(size_t) i] = y[st + (size_t) i] * hw[(size_t) i]; swh += hw[(size_t) i]; }
    fft(re, im);
    std::vector<std::pair<double, double>> spec;
    for (int k = 1; k < N / 2; ++k) {
        const double f = k * rate / N;
        if (f > 25) break;
        spec.push_back({ f, 2 * std::hypot(re[(size_t) k], im[(size_t) k]) / swh });
    }
    for (size_t i = 1; i + 1 < spec.size(); ++i) {
        const auto [f, v] = spec[i];
        if (f >= 0.3 && v > spec[i - 1].second && v >= spec[i + 1].second && v > 0.003) out.peaks.push_back({ f, v });
    }
    std::sort(out.peaks.begin(), out.peaks.end(), [](auto& p, auto& q) { return p.amp > q.amp; });
    if (out.peaks.size() > 3) out.peaks.resize(3);
    return out;
}
} // namespace

double toDb(double amp) { return 20 * std::log10(std::max(amp, 1e-12)); }

void fft(std::vector<double>& re, std::vector<double>& im)
{
    const int n = (int) re.size();
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[(size_t) i], re[(size_t) j]); std::swap(im[(size_t) i], im[(size_t) j]); }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double a = -2 * kPi / len, wr = std::cos(a), wi = std::sin(a);
        const int h = len >> 1;
        for (int i = 0; i < n; i += len) {
            double cr = 1, ci = 0;
            for (int k = 0; k < h; ++k) {
                const size_t p = (size_t) (i + k), q = p + (size_t) h;
                const double tr = re[q] * cr - im[q] * ci, ti = re[q] * ci + im[q] * cr;
                re[q] = re[p] - tr; im[q] = im[p] - ti; re[p] += tr; im[p] += ti;
                const double t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
            }
        }
    }
}

Detection detect(const float* L, const float* R, int n, double fs)
{
    Detection d;
    if (n < 256) return d;
    double ss = 0;
    for (int i = 0; i < n; ++i) ss += (double) L[i] * L[i] + (double) R[i] * R[i];
    d.levelDb = 10 * std::log10(ss / (2.0 * n) + 1e-20);
    if (d.levelDb < -55) return d;
    const int N = std::min(pow2Floor(n), 32768), off = n - N;
    const auto& w = window('h', N);
    std::vector<double> re((size_t) N), im((size_t) N), PX, PO;
    for (int i = 0; i < N; ++i) { re[(size_t) i] = L[off + i] * w[(size_t) i]; im[(size_t) i] = R[off + i] * w[(size_t) i]; }
    fft(re, im);
    splitPower(re, im, N, PX, PO);
    int bk = 2; double best = -1;
    const int lo = std::max(2, (int) std::ceil(20.0 * N / fs)), hi = (int) (0.45 * N);
    for (int k = lo; k < hi; ++k) if (PX[(size_t) k] + PO[(size_t) k] > best) { best = PX[(size_t) k] + PO[(size_t) k]; bk = k; }
    auto P = [&](int k) { return std::log(PX[(size_t) k] + PO[(size_t) k] + 1e-30); };
    const double a1 = P(bk - 1), a2 = P(bk), a3 = P(bk + 1), den = a1 - 2 * a2 + a3;
    const double delta = den < 0 ? 0.5 * (a1 - a3) / den : 0;
    d.freq = (bk + delta) * fs / N;
    double sx = 0, so = 0;
    for (int k = std::max(1, bk - 3); k <= std::min(N / 2 - 1, bk + 3); ++k) { sx += PX[(size_t) k]; so += PO[(size_t) k]; }
    d.chDiffDb = 10 * std::log10((sx + 1e-30) / (so + 1e-30));
    d.channel = d.chDiffDb > 12 ? Left : d.chDiffDb < -12 ? Right : Both;
    {
        double lr = 0, ll = 0, rr = 0;
        for (int i = 0; i < n; ++i) { lr += (double) L[i] * R[i]; ll += (double) L[i] * L[i]; rr += (double) R[i] * R[i]; }
        d.corr = lr / std::sqrt(ll * rr + 1e-30);
    }
    if (d.freq > 40 && d.freq < 100) {
        const int a = (int) (2500.0 * N / fs), b = std::min((int) (8000.0 * N / fs), N / 2 - 2);
        int k2 = -1; double p2 = 0;
        for (int k = a; k < b; ++k) if (PX[(size_t) k] + PO[(size_t) k] > p2) { p2 = PX[(size_t) k] + PO[(size_t) k]; k2 = k; }
        if (k2 > 0) {
            const double b1 = P(k2 - 1), b2 = P(k2), b3 = P(k2 + 1), dn = b1 - 2 * b2 + b3;
            d.f2 = (k2 + (dn < 0 ? 0.5 * (b1 - b3) / dn : 0)) * fs / N;
            double s1 = 0, s2 = 0;
            for (int k = bk - 3; k <= bk + 3; ++k) s1 += PX[(size_t) k] + PO[(size_t) k];
            for (int k = k2 - 3; k <= k2 + 3; ++k) s2 += PX[(size_t) k] + PO[(size_t) k];
            d.f2RelDb = 10 * std::log10((s2 + 1e-30) / (s1 + 1e-30));
        }
    }
    d.signal = true;
    return d;
}

ToneResult analyzeTone(const float* L, const float* R, int n, double fs, double fGuess,
                       int channel, int H, double nominal, bool withWow)
{
    ToneResult r;
    if (n < (int) (fs * 0.4) || fGuess <= 0) return r;
    const float* x = channel == Right ? R : L;
    const Demod dm = demod(x, std::min(n, (int) (fs * 60)), fs, fGuess, withWow);
    if (!dm.ok) return r;
    r.f0 = dm.f0;
    if (withWow && dm.rms > 0) { r.hasWow = dm.rms > 0; r.wowRms = dm.rms; r.wowPk = dm.pk; r.wowPeaks = dm.peaks; }
    const Harm hm = harmonics(L, R, n, fs, dm.f0, H, H > 10 ? 8 : 12);
    if (hm.AL[1] <= 0 || hm.AR[1] <= 0) return r;
    r.lvL = toDb(hm.AL[1]); r.lvR = toDb(hm.AR[1]);
    r.h2L = hm.AL[2] / hm.AL[1] * 100; r.h2R = hm.AR[2] / hm.AR[1] * 100;
    r.thdL = thd(hm.AL); r.thdR = thd(hm.AR);
    if (channel != Both) {
        const auto& D = channel == Left ? hm.AL : hm.AR;
        const auto& O = channel == Left ? hm.AR : hm.AL;
        r.xtDb = toDb(O[1] / D[1]);
        r.xtPhase = channel == Left ? hm.phase : -hm.phase;
    }
    if (nominal > 0) r.speedPct = (dm.f0 - nominal) / nominal * 100;
    r.valid = true;
    return r;
}

// ---------------------------------------------------------------- IMD
ImdResult analyzeImd(const float* L, const float* R, int n, double fs, double f1g, double f2g)
{
    ImdResult r;
    if (n < (int) (fs * 0.5) || f1g <= 0 || f2g <= 0) return r;
    const int N = std::min(pow2Floor(n), 1 << 18), off = n - N;
    const auto& w = window('b', N);
    std::vector<double> re((size_t) N), im((size_t) N), PL, PR, PS, PD;
    for (int i = 0; i < N; ++i) { re[(size_t) i] = L[off + i] * w[(size_t) i]; im[(size_t) i] = R[off + i] * w[(size_t) i]; }
    fft(re, im);
    splitPower(re, im, N, PL, PR);
    for (int i = 0; i < N; ++i) {
        const double l = L[off + i], rr = R[off + i];
        re[(size_t) i] = 0.5 * (l + rr) * w[(size_t) i]; im[(size_t) i] = 0.5 * (l - rr) * w[(size_t) i];
    }
    fft(re, im);
    splitPower(re, im, N, PS, PD);
    const double bin = fs / N;
    std::vector<double> PT((size_t) N / 2);
    for (size_t k = 0; k < PT.size(); ++k) PT[k] = PL[k] + PR[k];
    // tepeyi tahminin çevresinde ara, parabol ile incelt
    auto peak = [&](double fg, double span) {
        const int a = std::max(2, (int) ((fg - span) / bin)), b = std::min((int) PT.size() - 2, (int) ((fg + span) / bin));
        int bk = a; for (int k = a; k <= b; ++k) if (PT[(size_t) k] > PT[(size_t) bk]) bk = k;
        const double a1 = std::log(PT[(size_t) bk - 1] + 1e-30), a2 = std::log(PT[(size_t) bk] + 1e-30), a3 = std::log(PT[(size_t) bk + 1] + 1e-30), den = a1 - 2 * a2 + a3;
        return (bk + (den < 0 ? 0.5 * (a1 - a3) / den : 0)) * bin;
    };
    r.f1 = peak(f1g, 8);
    r.f2 = peak(f2g, 60);
    if (r.f2 < 6 * r.f1) return r;
    // wow yüzünden yayılan tepeleri kapsayacak bant (± ~12 Hz)
    const double half = std::max(12.0, 6 * bin);
    auto band = [&](const std::vector<double>& P, double f) {
        const int a = std::max(1, (int) std::floor((f - half) / bin)), b = std::min((int) P.size() - 1, (int) std::ceil((f + half) / bin));
        double s = 0; for (int k = a; k <= b; ++k) s += P[(size_t) k];
        return s;
    };
    auto imd = [&](const std::vector<double>& P) {
        const double c = band(P, r.f2);
        double sb = 0;
        for (int k = 1; k <= 3; ++k) sb += band(P, r.f2 - k * r.f1) + band(P, r.f2 + k * r.f1);
        return c > 0 ? std::sqrt(sb / c) * 100 : 0.0;
    };
    double sw = 0; for (double v : w) sw += v;
    const double k = 4 / (sw * sw);
    const double cL = band(PL, r.f2), cR = band(PR, r.f2);
    if (cL <= 0 || cR <= 0) return r;
    r.lvL = toDb(std::sqrt(cL * k)); r.lvR = toDb(std::sqrt(cR * k));
    r.ratioDb = 10 * std::log10((band(PT, r.f1) + 1e-30) / (band(PT, r.f2) + 1e-30));
    r.imdL = imd(PL); r.imdR = imd(PR); r.imdLat = imd(PS); r.imdVert = imd(PD);
    r.vertical = band(PD, r.f2) > band(PS, r.f2);
    r.valid = true;
    return r;
}

// ---------------------------------------------------------------- tarama
void SweepAccumulator::reset()
{
    bufL.clear(); bufR.clear();
    sumResp.fill(0); sumXt.fill(0); cnt.fill(0);
    lastF = 0; prevPeak = 0; rate = 0.15;
}

void SweepAccumulator::process(const float* L, const float* R, int n, double fs, int drivenChannel)
{
    driven = drivenChannel == Right ? Right : Left;
    bufL.insert(bufL.end(), L, L + n);
    bufR.insert(bufR.end(), R, R + n);
    const int N = pow2Floor((int) (fs * 0.04)), hop = N / 2;
    size_t pos = 0;
    while (pos + (size_t) N <= bufL.size()) {
        const float* x = (driven == Left ? bufL.data() : bufR.data()) + pos;
        const float* o = (driven == Left ? bufR.data() : bufL.data()) + pos;
        frame(x, o, N, fs);
        pos += (size_t) hop;
    }
    bufL.erase(bufL.begin(), bufL.begin() + (long) pos);
    bufR.erase(bufR.begin(), bufR.begin() + (long) pos);
}

void SweepAccumulator::frame(const float* x, const float* o, int N, double fs)
{
    double e1 = 0, e2 = 0;
    for (int i = 0; i < N / 2; ++i) e1 += (double) x[i] * x[i];
    for (int i = N / 2; i < N; ++i) e2 += (double) x[i] * x[i];
    if ((e1 + e2) / N < 1e-6) return;           // −60 dBFS altı: tarama yok
    if (e1 < 0.5 * e2 || e2 < 0.5 * e1) return;  // taramanın başı ya da sonu: yarım çerçeve
    const auto& w = window('h', N);
    std::vector<double> re((size_t) N), im((size_t) N), PX, PO;
    for (int i = 0; i < N; ++i) { re[(size_t) i] = x[i] * w[(size_t) i]; im[(size_t) i] = o[i] * w[(size_t) i]; }
    fft(re, im);
    splitPower(re, im, N, PX, PO);
    const int lo = (int) std::ceil(500.0 * N / fs), hi = (int) (std::min(0.47 * fs, 52000.0) * N / fs);
    int bk = lo; double best = 0, tot = 0;
    for (int k = lo; k < hi; ++k) { tot += PX[(size_t) k]; if (PX[(size_t) k] > best) { best = PX[(size_t) k]; bk = k; } }
    if (best <= 0 || best < tot * 0.05) return;  // tepe yok: gürültü
    const double fPeak = bk * fs / N;
    if (prevPeak > 0 && fPeak > prevPeak) {
        const double r = std::log(fPeak / prevPeak) / (0.5 * N / fs);
        if (r > 0.01 && r < 3) rate = 0.8 * rate + 0.2 * r;
    }
    prevPeak = fPeak;
    if (lastF <= 0 && fPeak > 2000) return;          // taramalar alçaktan başlar
    if (lastF > 0 && fPeak > lastF * 1.5) return;    // ani sıçrama: gürültü
    if (lastF > 0 && fPeak < lastF * 1.0005) return;  // tarama ileri gitmiyor
    const int half = 4 + (int) std::ceil(0.5 * fPeak * rate * N * (double) N / (fs * fs));
    double sx = 0, so = 0, sk = 0;
    for (int k = std::max(1, bk - half); k <= std::min(N / 2 - 1, bk + half); ++k) { sx += PX[(size_t) k]; so += PO[(size_t) k]; sk += k * PX[(size_t) k]; }
    const double fc = sk / sx * fs / N;
    const int bin = (int) std::lround(12 * std::log2(fc / 1000)) + kBinOffset;
    if (bin < 0 || bin >= kBins) return;
    sumResp[(size_t) bin] += 10 * std::log10(sx);
    sumXt[(size_t) bin] += 10 * std::log10((so + 1e-30) / sx);
    cnt[(size_t) bin]++;
    lastF = fc;
}

std::vector<SweepAccumulator::Point> SweepAccumulator::curve() const
{
    std::vector<Point> out;
    // 1 kHz'e en yakın dolu bini referans al
    int ref = -1;
    for (int d = 0; d <= 2 && ref < 0; ++d)
        for (int s : { kBinOffset + d, kBinOffset - d })
            if (s >= 0 && s < kBins && cnt[(size_t) s] > 0) { ref = s; break; }
    if (ref < 0) return out;
    const double r0 = sumResp[(size_t) ref] / cnt[(size_t) ref];
    for (int b = 0; b < kBins; ++b)
        if (cnt[(size_t) b] > 0)
            out.push_back({ 1000 * std::pow(2.0, (b - kBinOffset) / 12.0), sumResp[(size_t) b] / cnt[(size_t) b] - r0, sumXt[(size_t) b] / cnt[(size_t) b] });
    return out;
}

Parabola fitParabola(const std::vector<std::pair<double, double>>& P)
{
    Parabola p;
    if (P.size() < 3) return p;
    double S[5] = {}, T[3] = {};
    for (auto [x, y] : P) {
        const double x2 = x * x;
        S[0] += 1; S[1] += x; S[2] += x2; S[3] += x2 * x; S[4] += x2 * x2;
        T[0] += y; T[1] += x * y; T[2] += x2 * y;
    }
    double M[3][4] = { { S[4], S[3], S[2], T[2] }, { S[3], S[2], S[1], T[1] }, { S[2], S[1], S[0], T[0] } };
    for (int i = 0; i < 3; ++i) {
        int piv = i;
        for (int r = i + 1; r < 3; ++r) if (std::fabs(M[r][i]) > std::fabs(M[piv][i])) piv = r;
        for (int c = 0; c < 4; ++c) std::swap(M[i][c], M[piv][c]);
        if (std::fabs(M[i][i]) < 1e-12) return p;
        for (int r = 0; r < 3; ++r)
            if (r != i) { const double k = M[r][i] / M[i][i]; for (int c = i; c < 4; ++c) M[r][c] -= k * M[i][c]; }
    }
    p.a = M[0][3] / M[0][0]; p.b = M[1][3] / M[1][1]; p.c = M[2][3] / M[2][2];
    p.ok = true;
    return p;
}

} // namespace ig
