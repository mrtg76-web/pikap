#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

#include "Analysis.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <deque>
#include <vector>

// Test plağı sinyalini canlı ölçen, sesi değiştirmeden geçiren efekt.
class IgneProcessor : public juce::AudioProcessor, private juce::Thread {
public:
    enum Mode { None = 0, Ref, Track, Sweep, Other, Vert, Imd, WowTone, Mono };
    enum Plate { Ortofon = 0, Uatlp = 1 };
    enum LiveKind { LiveRef = 0, LiveVert = 1, LiveImd = 2 };
    enum SeriesKind { Vta = 0, Azimuth = 1 };

    struct HistPt { double t; float xtL, xtR, h2L, h2R; };
    struct TrackEntry { int seg; double level, thdL, thdR, speed; double base = 0; };   // base: satırın ilk seviyesi
    struct SeriesPt {
        double x, h2L, h2R, xtLR, xtRL;
        double sdH2L = 0, sdH2R = 0, sdXtLR = 0, sdXtRL = 0;   // ortalamanın dağılımı
        double secsL = 0, secsR = 0;                            // ortalamaya giren süre
        // VTA için ek ölçütler (yoksa NaN)
        double vH2L = std::numeric_limits<double>::quiet_NaN(), vH2R = std::numeric_limits<double>::quiet_NaN();
        double sdVL = 0, sdVR = 0;
        double imdL = std::numeric_limits<double>::quiet_NaN(), imdR = std::numeric_limits<double>::quiet_NaN();
        double sdIL = 0, sdIR = 0;
    };

    // Bir 1 kHz parçasının bir kez çalınması boyunca biriken ortalama
    struct Play {
        int n = 0, idx = 0;            // idx: son kayıttan beri bu kanalın kaçıncı çalınışı
        double t0 = 0, last = -1e9;
        double sH = 0, sH2 = 0, mnH = 1e9, mxH = -1e9;
        double sX = 0, sX2 = 0, mnX = 1e9, mxX = -1e9;
        void add(double h, double x, double t)
        {
            if (n == 0) t0 = t;
            ++n; last = t;
            sH += h; sH2 += h * h; mnH = std::min(mnH, h); mxH = std::max(mxH, h);
            sX += x; sX2 += x * x; mnX = std::min(mnX, x); mxX = std::max(mxX, x);
        }
        double meanH() const { return n ? sH / n : std::numeric_limits<double>::quiet_NaN(); }
        double meanX() const { return n ? sX / n : std::numeric_limits<double>::quiet_NaN(); }
        double sdH() const { return n > 1 ? std::sqrt(std::max(0.0, sH2 / n - meanH() * meanH())) : 0; }
        double sdX() const { return n > 1 ? std::sqrt(std::max(0.0, sX2 / n - meanX() * meanX())) : 0; }
        double secs() const { return n ? last - t0 + 0.2 : 0; }
    };
    static constexpr int kMinAvg = 15;   // ≈3 sn: seri noktası için en az ölçüm

    // Arayüzün her karede kopyaladığı durum
    struct Snapshot {
        int mode = None, channel = ig::Both;
        double freq = 0, levelDb = -200, now = 0, segSecs = 0;
        bool haveL = false, haveR = false;
        ig::ToneResult refL, refR;     // son 1,5 sn
        double timeL = -1e9, timeR = -1e9;
        bool haveWow = false;
        ig::ToneResult wow;            // uzun pencere (hız, wow & flutter)
        std::vector<HistPt> hist;
        std::vector<TrackEntry> tracks;
        std::vector<ig::SweepAccumulator::Point> sweepL, sweepR;
        double sweepNow = 0;
        std::vector<SeriesPt> series[2];
        int plate = Ortofon;
        int liveKind = LiveRef;
        double clipAt = -1e9;          // son kırpılma zamanı
        bool haveVert = false, haveImd = false;
        ig::ToneResult vert;           // dikey 1 kHz, son pencere
        ig::ImdResult imd;             // IMD, son pencere
        double timeVert = -1e9, timeImd = -1e9;
        Play playVert, playImd, firstVert, firstImd;   // H = sol, X = sağ
        Play playL, playR;             // şu anki (ya da son) çalınış
        Play firstL, firstR;           // son kayıttan beri ilk çalınış (seri bunu kullanır)
        int countL = 0, countR = 0;
        double sampleRate = 0;
    };

    IgneProcessor();
    ~IgneProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Igne"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& dest) override;
    void setStateInformation(const void* data, int size) override;

    Snapshot snapshot() const;
    std::atomic<float> peakL { 0 }, peakR { 0 };

    // Arayüz komutları
    bool addSeriesPoint(int kind, double x, juce::String& why);
    void removeLastSeriesPoint(int kind);
    void resetAverages();
    void setPlate(int p);
    void clearSeries(int kind);
    void clearTracks();
    void clearSweeps();

    // Test aracı için: analiz adımını elle çalıştırır
    void runAnalysisNow() { tick(); }

private:
    void run() override;
    void tick();
    void resetAveragesLocked();
    void readLast(juce::int64 end, int n, std::vector<float>& L, std::vector<float>& R) const;

    // Halka tampon: ses iş parçacığı yazar, analiz iş parçacığı okur
    std::vector<float> ringL, ringR;
    int ringSize = 0;
    std::atomic<juce::int64> written { 0 };
    std::atomic<double> rate { 0 };
    juce::CriticalSection ringLock;   // yalnızca yeniden boyutlandırmada

    // Analiz durumu (yalnızca analiz iş parçacığı)
    int curKey = -1, segId = 0, sweepCh = ig::Left;
    juce::int64 segStart = 0, sweepFed = 0;
    std::deque<double> freqHist;
    double lastSweepF = 0, lastWowAt = -1e9, f2Guess = 0;
    std::vector<float> tmpL, tmpR;

    mutable juce::CriticalSection stateLock;
    Snapshot st;
    ig::SweepAccumulator accL, accR;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(IgneProcessor)
};
