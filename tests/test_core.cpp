// Çekirdek testleri: bilinen değerlerle üretilmiş sentetik test plağı sinyalleri
#include "Analysis.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const char* what, double got, double want)
{
    std::printf("%s %-42s got %9.4f  want %9.4f\n", ok ? "ok  " : "FAIL", what, got, want);
    if (!ok) ++failures;
}
void near(const char* what, double got, double want, double tol) { check(std::fabs(got - want) <= tol, what, got, want); }

constexpr double kPi = 3.14159265358979323846;

// Wow (0,555 Hz) ve flutter (6 Hz) içeren ton; tek kanal ya da iki kanal
void tone(std::vector<float>& L, std::vector<float>& R, double fs, double secs, double f, int ch, double amp,
          double h2L, double h2R, double xtDb, double xtSign, double hiL = 0, double hiR = 0, double speed = 1.003)
{
    const int n = (int) (secs * fs);
    L.assign((size_t) n, 0); R.assign((size_t) n, 0);
    double ph = 0;
    const double xg = std::pow(10.0, xtDb / 20) * xtSign;
    unsigned seed = 1;
    for (int i = 0; i < n; ++i) {
        const double t = i / fs;
        const double fi = f * speed * (1 + 0.001 * std::sin(2 * kPi * 0.555 * t) + 0.0003 * std::sin(2 * kPi * 6 * t));
        ph += 2 * kPi * fi / fs;
        const double fu = std::sin(ph);
        double vl = fu + h2L * std::sin(2 * ph) + 0.002 * std::sin(3 * ph);
        double vr = fu + h2R * std::sin(2 * ph) + 0.002 * std::sin(3 * ph);
        for (int k = 4; k <= 15; ++k) {
            if (hiL > 0) vl += hiL / std::sqrt(12.0) * std::sin(k * ph);
            if (hiR > 0) vr += hiR / std::sqrt(12.0) * std::sin(k * ph);
        }
        seed = seed * 1103515245u + 12345u;
        const double nz = ((seed >> 8) / 16777216.0 - 0.5) * 6e-4;
        if (ch == ig::Left) { L[(size_t) i] = (float) (amp * vl + nz); R[(size_t) i] = (float) (amp * fu * xg - nz); }
        else if (ch == ig::Right) { R[(size_t) i] = (float) (amp * vr + nz); L[(size_t) i] = (float) (amp * fu * xg - nz); }
        else { L[(size_t) i] = (float) (amp * vl + nz); R[(size_t) i] = (float) (amp * vr - nz); }
    }
}
} // namespace

int main()
{
    const double fs = 96000;
    std::vector<float> L, R;

    // 1 kHz sol: hız +%0,3, sızıntı −26 dB (aynı faz), H2 %0,9
    tone(L, R, fs, 8, 1000, ig::Left, 0.25, 0.009, 0.009, -26, 1);
    auto d = ig::detect(L.data() + L.size() - 19200, R.data() + R.size() - 19200, 19200, fs);
    check(d.signal && d.channel == ig::Left, "detect: sol kanal", d.chDiffDb, 26);
    near("detect: frekans", d.freq, 1003, 3);
    auto r = ig::analyzeTone(L.data(), R.data(), (int) L.size(), fs, d.freq, ig::Left, 10, 1000, true);
    near("1k sol: hiz %", r.speedPct, 0.3, 0.005);
    near("1k sol: sizinti dB", r.xtDb, -26, 0.2);
    near("1k sol: sizinti faz", r.xtPhase, 0, 3);
    near("1k sol: H2 %", r.h2L, 0.9, 0.03);
    near("1k sol: THD %", r.thdL, std::sqrt(0.81 + 0.04), 0.04);
    near("1k sol: seviye dBFS", r.lvL, 20 * std::log10(0.25), 0.1);
    near("1k sol: wow RMS %", r.wowRms, 0.074, 0.012);
    check(!r.wowPeaks.empty() && std::fabs(r.wowPeaks[0].freq - 0.555) < 0.15, "1k sol: wow tepe 0,555 Hz", r.wowPeaks.empty() ? 0 : r.wowPeaks[0].freq, 0.555);

    // 1 kHz sağ: sızıntı −22 dB, ters faz
    tone(L, R, fs, 3, 1000, ig::Right, 0.24, 0.0, 0.011, -22, -1);
    r = ig::analyzeTone(L.data(), R.data(), (int) L.size(), fs, 1003, ig::Right, 10, 1000, false);
    near("1k sag: sizinti dB", r.xtDb, -22, 0.2);
    near("1k sag: sizinti faz", std::fabs(r.xtPhase), 180, 3);
    near("1k sag: H2 %", r.h2R, 1.1, 0.03);

    // 315 Hz izleme: sağ kanalda yüksek harmonikler (%9)
    tone(L, R, fs, 3, 315, ig::Both, 0.2, 0.003, 0.003, -200, 1, 0.0, 0.09);
    d = ig::detect(L.data(), R.data(), 19200, fs);
    check(d.channel == ig::Both, "detect: iki kanal", d.chDiffDb, 0);
    r = ig::analyzeTone(L.data(), R.data(), (int) L.size(), fs, d.freq, ig::Both, 20, 315, false);
    near("315: THD sol %", r.thdL, std::sqrt(0.09 + 0.04), 0.05);
    near("315: THD sag %", r.thdR, std::sqrt(0.09 + 0.04 + 81), 0.3);
    near("315: hiz %", r.speedPct, 0.3, 0.01);

    // Tarama: 800 Hz – 40 kHz, 28 sn; 15 kHz üstünde −1 dB/5 kHz düşüş; sızıntı −28 dB
    {
        const double dur = 28, f1 = 800, f2 = 40000, k = std::log(f2 / f1) / dur;
        const int n = (int) (dur * fs);
        std::vector<float> sL((size_t) n), sR((size_t) n);
        for (int i = 0; i < n; ++i) {
            const double t = i / fs, f = f1 * std::exp(k * t), ph = 2 * kPi * f1 * (std::exp(k * t) - 1) / k;
            const double g = f > 15000 ? -(f - 15000) / 5000 : 0;
            const double v = 0.2 * std::pow(10.0, g / 20) * std::sin(ph);
            sL[(size_t) i] = (float) v; sR[(size_t) i] = (float) (v * std::pow(10.0, -28 / 20.0));
        }
        ig::SweepAccumulator acc;
        acc.reset();
        for (int i = 0; i < n; i += 4800) acc.process(sL.data() + i, sR.data() + i, std::min(4800, n - i), fs, ig::Left);
        const auto c = acc.curve();
        auto at = [&](double f) { for (auto& p : c) if (std::fabs(std::log2(p.freq / f)) < 0.05) return p; return ig::SweepAccumulator::Point { 0, 99, 99 }; };
        near("tarama: 5 kHz yanit dB", at(5000).respDb, 0, 0.3);
        near("tarama: 20 kHz yanit dB", at(20000).respDb, -1, 0.4);
        near("tarama: 30 kHz yanit dB", at(30000).respDb, -3, 0.5);
        near("tarama: 10 kHz sizinti dB", at(10000).xtDb, -28, 0.5);
        check(c.size() >= 66, "tarama: nokta sayisi (800 Hz–40 kHz)", (double) c.size(), 69);
    }

    // IMD: 60 Hz + 4 kHz (4:1), 4 kHz genliği m ile modüle (yan bantlar m/2) -> IMD = m/2·√2
    auto imdSig = [&](double secs, double m, double sign) {
        const int n = (int) (secs * fs);
        L.assign((size_t) n, 0); R.assign((size_t) n, 0);
        double p1 = 0, p2 = 0;
        for (int i = 0; i < n; ++i) {
            const double t = i / fs, sp = 1 + 0.001 * std::sin(2 * kPi * 0.555 * t);
            p1 += 2 * kPi * 60 * sp / fs; p2 += 2 * kPi * 4000 * sp / fs;
            const double v = 0.2 * std::sin(p1) + 0.05 * (1 + m * std::sin(p1)) * std::sin(p2);
            L[(size_t) i] = (float) v; R[(size_t) i] = (float) (sign * v * 0.97);
        }
    };
    imdSig(3, 0.02, 1);
    d = ig::detect(L.data() + L.size() - 19200, R.data() + R.size() - 19200, 19200, fs);
    near("imd detect: f1", d.freq, 60, 1.5);
    near("imd detect: f2", d.f2, 4000, 10);
    near("imd detect: f2 seviye", d.f2RelDb, -12, 1);
    check(d.corr > 0.9, "imd detect: yanal (korelasyon +)", d.corr, 1);
    {
        const int n = (int) (1.5 * fs);
        auto m = ig::analyzeImd(L.data() + L.size() - n, R.data() + R.size() - n, n, fs, d.freq, d.f2);
        check(m.valid, "imd yanal: gecerli", 0, 0);
        near("imd yanal: sol %", m.imdL, 1.414, 0.05);
        near("imd yanal: sag %", m.imdR, 1.414, 0.05);
        near("imd yanal: oran dB", m.ratioDb, 12, 0.5);
        check(!m.vertical, "imd yanal: dikey degil", m.imdVert, 0);
    }
    imdSig(3, 0.008, -1);
    d = ig::detect(L.data() + L.size() - 19200, R.data() + R.size() - 19200, 19200, fs);
    check(d.corr < -0.9, "imd detect: dikey (korelasyon -)", d.corr, -1);
    {
        const int n = (int) (1.5 * fs);
        auto m = ig::analyzeImd(L.data() + L.size() - n, R.data() + R.size() - n, n, fs, d.freq, d.f2);
        check(m.vertical, "imd dikey: dikey", m.imdVert, 0);
        near("imd dikey: dikey bilesen %", m.imdVert, 0.566, 0.03);
        near("imd dikey: sol %", m.imdL, 0.566, 0.03);
    }

    // Dikey 1 kHz: kanallar ters fazlı, H2 %1,2
    tone(L, R, fs, 4, 1000, ig::Both, 0.2, 0.012, 0.012, -200, 1);
    for (auto& v : R) v = -v;
    d = ig::detect(L.data() + L.size() - 19200, R.data() + R.size() - 19200, 19200, fs);
    check(d.channel == ig::Both && d.corr < -0.9, "dikey 1k: iki kanal, ters faz", d.corr, -1);
    r = ig::analyzeTone(L.data(), R.data(), (int) L.size(), fs, d.freq, ig::Both, 10, 1000, false);
    near("dikey 1k: H2 sol %", r.h2L, 1.2, 0.03);
    near("dikey 1k: H2 sag %", r.h2R, 1.2, 0.03);

    // Parabol
    auto p = ig::fitParabola({ { 0, 1.05 }, { 3, 0.575 }, { 6, 0.875 } });
    near("parabol tepe", p.vertex(), 3.33, 0.05);

    std::printf("%s (%d hata)\n", failures ? "BASARISIZ" : "TAMAM", failures);
    return failures ? 1 : 0;
}
