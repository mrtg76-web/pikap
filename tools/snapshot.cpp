// Arayüz ekran görüntüsü aracı: sentetik test plağı sinyallerini işlemciden geçirip arayüzü PNG'ye çizer.
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>
#include <cstdio>

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double fs = 48000;

struct Gen {
    IgneProcessor& proc;
    double ph = 0, t = 0;
    int sinceTick = 0;
    // ch: 0 sol, 1 sağ, 2 ikisi; hi: yüksek harmonik (izleme bozulması)
    void tone(double secs, double f, int ch, double amp, double h2, double xt, double xs, double hiL = 0, double hiR = 0)
    {
        run(secs, [&](double&, double& l, double& r) {
            const double fi = f * 1.003 * (1 + 0.001 * std::sin(2 * kPi * 0.555 * t));
            ph += 2 * kPi * fi / fs;
            const double fu = std::sin(ph);
            const double hm = h2 * (1 + 0.18 * std::sin(2 * kPi * 0.555 * t));   // tur başına dalgalanma
            double vl = fu + hm * std::sin(2 * ph), vr = fu + hm * std::sin(2 * ph);
            for (int k = 3; k <= 12; ++k) { vl += hiL / 3.2 * std::sin(k * ph); vr += hiR / 3.2 * std::sin(k * ph); }
            const double g = std::pow(10.0, xt / 20) * xs;
            if (ch == 0) { l = amp * vl; r = amp * fu * g; }
            else if (ch == 1) { r = amp * vr; l = amp * fu * g; }
            else { l = amp * vl; r = amp * vr; }
        });
    }
    void sweep(double secs, int ch, double f1, double f2)
    {
        const double k = std::log(f2 / f1) / secs;
        double tt = 0;
        run(secs, [&](double&, double& l, double& r) {
            const double f = f1 * std::exp(k * tt), p = 2 * kPi * f1 * (std::exp(k * tt) - 1) / k;
            const double gdb = 1.5 * std::exp(-std::pow(std::log2(f / 17000) / 0.35, 2)) - (f > 20000 ? (f - 20000) / 4000 : 0);
            const double v = 0.2 * std::pow(10.0, gdb / 20) * std::sin(p);
            const double x = v * std::pow(10.0, (-30 + 10 * std::log10(f / 1000)) / 20);
            if (ch == 0) { l = v; r = x; } else { r = v; l = -x; }
            tt += 1 / fs;
        });
    }
    void silence(double secs) { run(secs, [](double&, double& l, double& r) { l = r = 0; }); }

    template <typename F> void run(double secs, F&& f)
    {
        const int n = (int) (secs * fs), block = 480;
        juce::AudioBuffer<float> buf(2, block);
        juce::MidiBuffer midi;
        juce::Random rnd(1);
        for (int i = 0; i < n; i += block) {
            for (int s = 0; s < block; ++s) {
                double dummy = 0, l = 0, r = 0;
                f(dummy, l, r);
                t += 1 / fs;
                buf.setSample(0, s, (float) (l + (rnd.nextFloat() - 0.5f) * 3e-4f));
                buf.setSample(1, s, (float) (r + (rnd.nextFloat() - 0.5f) * 3e-4f));
            }
            proc.processBlock(buf, midi);
            sinceTick += block;
            if (sinceTick >= (int) (fs * 0.2)) { proc.runAnalysisNow(); sinceTick = 0; }
        }
    }
};

void shot(IgneProcessor& proc, const juce::File& dir, const juce::String& name)
{
    std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
    if (auto* ie = dynamic_cast<IgneEditor*>(ed.get())) ie->refreshNow();
    auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
    auto file = dir.getChildFile(name + ".png");
    file.deleteFile();
    juce::FileOutputStream os(file);
    juce::PNGImageFormat().writeImageToStream(img, os);
    std::printf("wrote %s\n", file.getFullPathName().toRawUTF8());
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File outDir = argc > 1 ? juce::File(juce::String(argv[1])) : juce::File::getCurrentWorkingDirectory();
    outDir.createDirectory();

    IgneProcessor proc;
    proc.setPlayConfigDetails(2, 2, fs, 480);
    proc.prepareToPlay(fs, 480);
    Gen g { proc };

    shot(proc, outDir, "0-bos");

    // VTA serisi: üç kule yüksekliğinde sol ve sağ 1 kHz tonları
    const double settings[] = { 2.0, 5.0, 8.0 }, h2s[] = { 0.012, 0.006, 0.009 };
    for (int i = 0; i < 3; ++i) {
        g.tone(8, 1000, 0, 0.25, h2s[i], -24, 1);
        g.silence(1);
        g.tone(8, 1000, 1, 0.24, h2s[i] * 1.1, -27, -1);
        g.silence(1);
        juce::String why;
        const bool ok = proc.addSeriesPoint(IgneProcessor::Vta, settings[i], why);
        std::printf("seri %g: %s %s\n", settings[i], ok ? "ok" : "HATA", why.toRawUTF8());
    }
    // izleme parçaları
    for (int um = 50; um <= 100; um += 10) {
        g.tone(4, 315, 2, 0.0022 * um, 0.003, -200, 1, um >= 100 ? 0.03 : 0, um >= 90 ? 0.06 : 0);
        g.silence(1);
    }
    // taramalar
    g.sweep(20, 0, 800, 24000);
    g.silence(1);
    g.sweep(20, 1, 800, 24000);
    g.silence(1);
    // canlı durum: sol ton çalıyor
    g.tone(4, 1000, 0, 0.25, 0.007, -25, 1);
    g.silence(1);
    g.tone(12, 1000, 1, 0.24, 0.007, -26, -1);
    shot(proc, outDir, "1-dolu");
    return 0;
}
