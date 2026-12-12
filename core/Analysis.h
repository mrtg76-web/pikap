// İğne — test plağı ölçüm çekirdeği (JUCE'tan bağımsız)
#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace ig {

// Kanal: 0 = sol, 1 = sağ, 2 = ikisi birden (yanal / mono)
enum Channel { Left = 0, Right = 1, Both = 2 };

// Kısa bir pencerede baskın frekans, kanal ve seviye
struct Detection {
    bool signal = false;     // sessizlik değil
    double freq = 0;         // baskın frekans (Hz)
    int channel = Both;      // tek kanal mı iki kanal mı
    double levelDb = -200;   // pencerenin RMS seviyesi (dBFS)
    double chDiffDb = 0;     // sol − sağ seviye farkı, baskın frekansta (dB)
};
Detection detect(const float* L, const float* R, int n, double fs);

struct WowPeak { double freq = 0, amp = 0; };

struct ToneResult {
    bool valid = false;
    double f0 = 0;              // ölçülen frekans
    double speedPct = 0;        // nominal frekansa göre sapma (%)
    bool hasWow = false;
    double wowRms = 0, wowPk = 0;  // ağırlıksız (%)
    std::vector<WowPeak> wowPeaks;
    double lvL = -200, lvR = -200;      // temel bileşen seviyesi (dBFS)
    double h2L = 0, h2R = 0;            // 2. harmonik (%)
    double thdL = 0, thdR = 0;          // THD 2..H (%)
    double xtDb = -200;         // tek kanal tonlarında karşı kanala sızıntı (dB)
    double xtPhase = 0;         // sızıntının sürülen kanala göre fazı (derece)
};
// n örnekli pencereyi analiz eder. channel: sürülen kanal (Both ise sızıntı hesaplanmaz).
// harmonics: hesaplanacak en yüksek harmonik. nominal: 1000 ya da 315 (0 = hız hesaplanmaz).
ToneResult analyzeTone(const float* L, const float* R, int n, double fs, double fGuess,
                       int channel, int harmonics, double nominal, bool withWow);

// Frekans taramasını parça parça işleyip 1/12 oktavlık yanıt ve sızıntı eğrisi biriktirir.
class SweepAccumulator {
public:
    static constexpr int kBins = 12 * 7;   // 1 kHz'in 1 oktav altından 6 oktav üstüne
    static constexpr int kBinOffset = 12;  // bin 12 = 1 kHz
    void reset();
    // Sürülen kanalı ve yeni örnekleri ver; içeride yarı örtüşmeli çerçevelerle işlenir.
    void process(const float* L, const float* R, int n, double fs, int drivenChannel);
    double lastFreq() const { return lastF; }
    struct Point { double freq, respDb, xtDb; };
    // 1 kHz'e göre normalize edilmiş eğri (1 kHz görülmediyse boş)
    std::vector<Point> curve() const;
private:
    std::vector<float> bufL, bufR;
    std::array<double, kBins> sumResp {}, sumXt {};
    std::array<int, kBins> cnt {};
    double lastF = 0, rate = 0.15, prevPeak = 0;
    int driven = Left;
    void frame(const float* x, const float* o, int N, double fs);
};

struct Parabola { bool ok = false; double a = 0, b = 0, c = 0; double vertex() const { return -b / (2 * a); } };
Parabola fitParabola(const std::vector<std::pair<double, double>>& pts);

// Yardımcılar (testlerde de kullanılır)
void fft(std::vector<double>& re, std::vector<double>& im);
double toDb(double amp);

} // namespace ig
