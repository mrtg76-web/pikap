#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

#include "Analysis.h"

#include <atomic>
#include <deque>
#include <vector>

// Test plağı sinyalini canlı ölçen, sesi değiştirmeden geçiren efekt.
class IgneProcessor : public juce::AudioProcessor, private juce::Thread {
public:
    enum Mode { None = 0, Ref, Track, Sweep, Other };
    enum SeriesKind { Vta = 0, Azimuth = 1 };

    struct HistPt { double t; float xtL, xtR, h2L, h2R; };
    struct TrackEntry { int seg; double level, thdL, thdR, speed; };
    struct SeriesPt { double x, h2L, h2R, xtLR, xtRL; };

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
    void clearSeries(int kind);
    void clearTracks();
    void clearSweeps();

    // Test aracı için: analiz adımını elle çalıştırır
    void runAnalysisNow() { tick(); }

private:
    void run() override;
    void tick();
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
    double lastSweepF = 0, lastWowAt = -1e9;
    std::vector<float> tmpL, tmpR;

    mutable juce::CriticalSection stateLock;
    Snapshot st;
    ig::SweepAccumulator accL, accR;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(IgneProcessor)
};
