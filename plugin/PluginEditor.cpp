#include "PluginEditor.h"
#include "Text.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace {
const juce::Colour cBg(0xff121315), cPanel(0xff1b1d20), cBorder(0xff2c2f34), cInk(0xffececea), cMut(0xff9a9ea5),
    cL(0xffe5432a), cR(0xff14a9bd), cOk(0xff3fcf86), cWarn(0xfff0a040), cBad(0xffff6b5a), cGrid(0xff26292d);

juce::Font F(float size, bool bold = false) { return juce::Font(juce::FontOptions(size).withStyle(bold ? "Bold" : "Regular")); }

juce::String num(double v, int d)
{
    if (!std::isfinite(v)) return TR("—");
    const double r = std::round(v * std::pow(10.0, d)) / std::pow(10.0, d);
    return (r < 0 ? TR("−") : juce::String()) + juce::String(std::abs(r), d).replaceCharacter('.', ',');
}
juce::String snum(double v, int d)
{
    if (!std::isfinite(v)) return TR("—");
    const double r = std::round(v * std::pow(10.0, d)) / std::pow(10.0, d);
    return (r > 0 ? "+" : "") + num(r, d);
}
juce::String angle(double v)
{
    if (!std::isfinite(v)) return TR("—");
    long r = std::lround(v);
    if (r <= -180) r += 360;
    return juce::String(r) + TR("°");
}
// Son kayıttan beri kaçıncı çalınış olduğuna göre parça numarası (5–8 sırayla çalındığı varsayılır)
juce::String trackName(int ch, int idx)
{
    if (idx == 1 || idx == 2) return juce::String((ch == 0 ? 5 : 6) + 2 * (idx - 1)) + TR(". parça");
    return juce::String(idx) + TR(". çalınış");
}
juce::String khz(double f) { return f >= 1000 ? num(f / 1000, f < 10000 ? 1 : 0) + "k" : juce::String((int) f); }

void panel(juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
{
    g.setColour(cPanel);
    g.fillRoundedRectangle(r.toFloat(), 10.f);
    g.setColour(cBorder);
    g.drawRoundedRectangle(r.toFloat().reduced(0.5f), 10.f, 1.f);
    g.setColour(cInk);
    g.setFont(F(15.f, true));
    g.drawText(title, r.reduced(14, 10).removeFromTop(20), juce::Justification::centredLeft);
}

juce::Colour quality(double v, double good, double ok, bool lowerIsBetter = true)
{
    if (!std::isfinite(v)) return cMut;
    if (!lowerIsBetter) v = -v, good = -good, ok = -ok;
    return v <= good ? cOk : v <= ok ? cWarn : cBad;
}

struct Series { std::vector<std::pair<double, double>> pts; juce::Colour col; bool dots = false; bool dashed = false; std::vector<double> err = {}; };

// Basit çizgi grafiği: ızgara, eksen etiketleri ve seriler
void plot(juce::Graphics& g, juce::Rectangle<int> area, bool xlog, double x0, double x1, double y0, double y1,
          const std::vector<Series>& series, const juce::String& yUnit, int yTicks, double vline = std::numeric_limits<double>::quiet_NaN(),
          std::function<juce::String(double)> xLabel = nullptr, std::vector<double> xTicks = {})
{
    auto a = area.toFloat();
    a.removeFromLeft(40.f); a.removeFromBottom(18.f); a.removeFromTop(4.f); a.removeFromRight(6.f);
    auto tx = [&](double v) { return xlog ? std::log10(v) : v; };
    auto X = [&](double v) { return a.getX() + (float) ((tx(v) - tx(x0)) / (tx(x1) - tx(x0))) * a.getWidth(); };
    auto Y = [&](double v) { return a.getY() + (float) (1 - (std::clamp(v, y0, y1) - y0) / (y1 - y0)) * a.getHeight(); };
    g.setFont(F(11.f));
    const double step = (y1 - y0) / yTicks;
    for (int i = 0; i <= yTicks; ++i) {
        const double v = y0 + i * step;
        g.setColour(cGrid);
        g.drawHorizontalLine((int) Y(v), a.getX(), a.getRight());
        g.setColour(cMut);
        g.drawText(num(v, step < 1 ? 1 : 0), juce::Rectangle<float>(area.toFloat().getX(), Y(v) - 7, 36, 14), juce::Justification::centredRight);
    }
    g.setColour(cMut);
    g.drawText(yUnit, juce::Rectangle<float>(a.getX() + 4, a.getY(), 60, 14), juce::Justification::centredLeft);
    for (double v : xTicks) {
        if (v < x0 || v > x1) continue;
        g.setColour(cGrid);
        g.drawVerticalLine((int) X(v), a.getY(), a.getBottom());
        g.setColour(cMut);
        g.drawText(xLabel ? xLabel(v) : num(v, 0), juce::Rectangle<float>(X(v) - 30, a.getBottom() + 2, 60, 14), juce::Justification::centred);
    }
    if (std::isfinite(vline) && vline >= x0 && vline <= x1) {
        g.setColour(cInk.withAlpha(0.7f));
        const float dl[] = { 4.f, 4.f };
        g.drawDashedLine(juce::Line<float>(X(vline), a.getY(), X(vline), a.getBottom()), dl, 2, 1.f);
    }
    g.saveState();
    g.reduceClipRegion(a.expanded(4).toNearestInt());
    for (auto& s : series) {
        juce::Path p;
        bool open = false;
        for (auto [x, y] : s.pts) {
            if (!std::isfinite(y) || x < x0 || x > x1) { open = false; continue; }
            const float px = X(x), py = Y(y);
            if (!open) p.startNewSubPath(px, py); else p.lineTo(px, py);
            open = true;
        }
        g.setColour(s.col);
        if (s.dashed) {
            juce::Path d;
            const float dl[] = { 5.f, 4.f };
            juce::PathStrokeType(1.5f).createDashedStroke(d, p, dl, 2);
            g.fillPath(d);
        } else g.strokePath(p, juce::PathStrokeType(2.f, juce::PathStrokeType::curved));
        if (s.dots)
            for (size_t i = 0; i < s.pts.size(); ++i) {
                const auto [x, y] = s.pts[i];
                if (!std::isfinite(y)) continue;
                if (i < s.err.size() && s.err[i] > 0) {   // ortalamanın ± dağılımı
                    const float px = X(x), ya = Y(y - s.err[i]), yb = Y(y + s.err[i]);
                    g.drawLine(px, ya, px, yb, 1.5f);
                    g.drawLine(px - 4, ya, px + 4, ya, 1.f);
                    g.drawLine(px - 4, yb, px + 4, yb, 1.f);
                }
                g.fillEllipse(X(x) - 4, Y(y) - 4, 8, 8);
            }
    }
    g.restoreState();
}

void styleButton(juce::TextButton& b, const juce::String& text)
{
    b.setButtonText(text);
    b.setColour(juce::TextButton::buttonColourId, cBg);
    b.setColour(juce::TextButton::buttonOnColourId, cInk);
    b.setColour(juce::TextButton::textColourOffId, cInk);
    b.setColour(juce::TextButton::textColourOnId, cBg);
    b.setColour(juce::ComboBox::outlineColourId, cBorder);
}
} // namespace

IgneEditor::IgneEditor(IgneProcessor& p) : AudioProcessorEditor(&p), proc(p)
{
    styleButton(bHistVta, TR("VTA · H2"));
    styleButton(bHistAz, TR("Azimut · sızıntı"));
    styleButton(bSerVta, TR("VTA"));
    styleButton(bSerAz, TR("Azimut"));
    styleButton(bSave, TR("Noktayı kaydet"));
    styleButton(bUndo, TR("Son noktayı sil"));
    styleButton(bClearSeries, TR("Seriyi temizle"));
    styleButton(bClearTracks, TR("Temizle"));
    styleButton(bClearSweeps, TR("Temizle"));
    styleButton(bResetAvg, TR("Ortalamayı sıfırla"));
    bSave.setColour(juce::TextButton::buttonColourId, cL);

    bHistVta.onClick = [this] { setHistKind(0); };
    bHistAz.onClick = [this] { setHistKind(1); };
    bSerVta.onClick = [this] { setSeriesKind(0); };
    bSerAz.onClick = [this] { setSeriesKind(1); };
    bSave.onClick = [this] { saveSeriesPoint(); };
    bUndo.onClick = [this] { proc.removeLastSeriesPoint(seriesKind); };
    bClearSeries.onClick = [this] { proc.clearSeries(seriesKind); };
    bClearTracks.onClick = [this] { proc.clearTracks(); };
    bClearSweeps.onClick = [this] { proc.clearSweeps(); };
    bResetAvg.onClick = [this] { proc.resetAverages(); };

    value.setInputRestrictions(8, "0123456789.,-");
    value.setJustification(juce::Justification::centredLeft);
    value.setFont(F(16.f));
    value.setColour(juce::TextEditor::backgroundColourId, cBg);
    value.setColour(juce::TextEditor::textColourId, cInk);
    value.setColour(juce::TextEditor::outlineColourId, cBorder);
    value.setColour(juce::TextEditor::focusedOutlineColourId, cR);
    value.setTextToShowWhenEmpty(TR("örn. 4,2"), cMut);
    value.onReturnKey = [this] { saveSeriesPoint(); };

    for (auto* c : std::initializer_list<juce::Component*> { &bHistVta, &bHistAz, &bSerVta, &bSerAz, &bSave, &bUndo, &bClearSeries, &bClearTracks, &bClearSweeps, &bResetAvg, &value })
        addAndMakeVisible(c);
    setHistKind(0);
    setSeriesKind(0);
    setSize(1040, 712);
    startTimerHz(10);
}

IgneEditor::~IgneEditor() { stopTimer(); }

void IgneEditor::setHistKind(int k) { histKind = k; bHistVta.setToggleState(k == 0, juce::dontSendNotification); bHistAz.setToggleState(k == 1, juce::dontSendNotification); repaint(); }
void IgneEditor::setSeriesKind(int k) { seriesKind = k; bSerVta.setToggleState(k == 0, juce::dontSendNotification); bSerAz.setToggleState(k == 1, juce::dontSendNotification); repaint(); }

void IgneEditor::saveSeriesPoint()
{
    const auto t = value.getText().trim().replaceCharacter(',', '.');
    const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    messageUntil = now + 8;
    if (t.isEmpty() || !t.containsAnyOf("0123456789")) { message = TR("Önce ayar değerini yaz."); repaint(); return; }
    juce::String why;
    if (proc.addSeriesPoint(seriesKind, t.getDoubleValue(), why)) {
        message = why == "both" ? TR("5. ve 6. parçaların ortalaması kaydedildi. Ayarı değiştir, aynı parçaları yeniden çal.")
                : why == "left" ? TR("Yalnızca sol kanal (5. parça) kaydedildi; sağ ton yeterince çalmadı.")
                                : TR("Yalnızca sağ kanal (6. parça) kaydedildi; sol ton yeterince çalmadı.");
        value.clear();
    } else message = why == "short" ? TR("Ölçüm çok kısa: tonu en az 5 sn çal.") : TR("Önce 1 kHz parçalarını (5 ve 6) çal.");
    repaint();
}

void IgneEditor::timerCallback()
{
    s = proc.snapshot();
    repaint();
}

void IgneEditor::resized()
{
    auto r = getLocalBounds().reduced(16, 12);
    rTop = r.removeFromTop(52);
    r.removeFromTop(10);
    auto row1 = r.removeFromTop(318);
    r.removeFromTop(12);
    auto row2 = r;
    rLive = row1.removeFromLeft(330); row1.removeFromLeft(12);
    rSeries = row1.removeFromRight(300); row1.removeFromRight(12);
    rHist = row1;
    rTracks = row2.removeFromLeft(420); row2.removeFromLeft(12);
    rFreq = row2;

    auto hb = rHist.reduced(14, 10).removeFromTop(26);
    bHistAz.setBounds(hb.removeFromRight(116)); hb.removeFromRight(6);
    bHistVta.setBounds(hb.removeFromRight(84));

    auto sr = rSeries.reduced(14, 10);
    sr.removeFromTop(24);
    auto t = sr.removeFromTop(28);
    bSerVta.setBounds(t.removeFromLeft(80)); t.removeFromLeft(6); bSerAz.setBounds(t.removeFromLeft(80));
    sr.removeFromTop(24);
    auto v = sr.removeFromTop(32);
    value.setBounds(v.removeFromLeft(96)); v.removeFromLeft(8); bSave.setBounds(v);
    auto bottom = rSeries.reduced(14, 10).removeFromBottom(26);
    bUndo.setBounds(bottom.removeFromLeft(bottom.getWidth() / 2 - 3)); bottom.removeFromLeft(6); bClearSeries.setBounds(bottom);

    bResetAvg.setBounds(rLive.reduced(14, 10).removeFromTop(24).removeFromRight(124));
    bClearTracks.setBounds(rTracks.reduced(14, 10).removeFromTop(24).removeFromRight(80));
    bClearSweeps.setBounds(rFreq.reduced(14, 10).removeFromTop(24).removeFromRight(80));
}

void IgneEditor::paint(juce::Graphics& g)
{
    g.fillAll(cBg);
    paintTop(g);
    paintLive(g, rLive);
    paintHistory(g, rHist);
    paintSeries(g, rSeries);
    paintTracks(g, rTracks);
    paintFreq(g, rFreq);
}

void IgneEditor::paintTop(juce::Graphics& g)
{
    auto r = rTop;
    g.setColour(cInk);
    g.setFont(F(28.f, true));
    g.drawText(TR("İğne"), r.removeFromLeft(80), juce::Justification::centredLeft);
    g.setColour(cMut);
    g.setFont(F(13.f));
    g.drawText(TR("test plağı ölçümü"), r.removeFromLeft(130).withTrimmedTop(10), juce::Justification::centredLeft);

    // giriş göstergeleri
    auto meters = r.removeFromRight(170).reduced(0, 12);
    for (int c = 0; c < 2; ++c) {
        auto m = meters.removeFromTop(meters.getHeight() / (2 - c)).reduced(0, 2);
        const float pk = c == 0 ? proc.peakL.load() : proc.peakR.load();
        const double dbv = 20 * std::log10(std::max(pk, 1e-6f));
        g.setColour(cMut); g.setFont(F(11.f));
        g.drawText(c == 0 ? TR("Sol") : TR("Sağ"), m.removeFromLeft(28), juce::Justification::centredLeft);
        auto bar = m.removeFromLeft(100).toFloat().reduced(0, 3);
        g.setColour(cPanel); g.fillRoundedRectangle(bar, 3.f);
        const float frac = (float) std::clamp((dbv + 60) / 60, 0.0, 1.0);
        g.setColour(dbv > -1 ? cBad : (c == 0 ? cL : cR));
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * frac), 3.f);
        g.setColour(cMut);
        g.drawText(num(dbv, 0), m, juce::Justification::centredRight);
    }

    // durum
    juce::String st;
    const juce::String side = s.channel == ig::Left ? TR("sol kanal") : s.channel == ig::Right ? TR("sağ kanal") : TR("iki kanal");
    switch (s.mode) {
        case IgneProcessor::Ref: st = TR("1 kHz referans tonu · ") + side; break;
        case IgneProcessor::Track: st = TR("315 Hz izleme testi"); break;
        case IgneProcessor::Sweep: st = TR("Frekans taraması · ") + side + TR(" · ") + khz(s.sweepNow > 0 ? s.sweepNow : s.freq) + "Hz"; break;
        case IgneProcessor::Other: st = TR("Tanınmayan sinyal · ") + num(s.freq, 0) + " Hz"; break;
        default: st = s.sampleRate > 0 ? TR("Sinyal yok") : TR("Ses bekleniyor");
    }
    g.setColour(s.mode == IgneProcessor::None ? cMut : cInk);
    g.setFont(F(15.f, true));
    g.drawText(st, r.reduced(16, 0), juce::Justification::centredRight);
}

void IgneEditor::paintLive(juce::Graphics& g, juce::Rectangle<int> area)
{
    panel(g, area, TR("Canlı · 1 kHz (5–8)"));
    auto r = area.reduced(14, 10);
    r.removeFromTop(30);
    auto cols = r.removeFromTop(186);
    const int cw = cols.getWidth() / 2;
    for (int c = 0; c < 2; ++c) {
        auto col = cols.removeFromLeft(cw).reduced(c == 0 ? 0 : 6, 0);
        const bool have = c == 0 ? s.haveL : s.haveR;
        const auto& t = c == 0 ? s.refL : s.refR;
        const auto& pl = c == 0 ? s.playL : s.playR;
        const double age = s.now - (c == 0 ? s.timeL : s.timeR);
        const bool live = have && age < 1.5;
        const bool avg = pl.n > 0;
        g.setColour(c == 0 ? cL : cR);
        g.fillRect(col.getX(), col.getY() + 6, 10, 3);
        g.setColour(cMut); g.setFont(F(12.f));
        g.drawText(c == 0 ? TR("Sol kanal tonu") : TR("Sağ kanal tonu"), col.removeFromTop(16).withTrimmedLeft(16), juce::Justification::centredLeft);
        if (!have) { g.drawText(TR("ölçüm yok"), col.removeFromTop(28), juce::Justification::centredLeft); continue; }
        {
            juce::String info = avg ? trackName(c, pl.idx) + TR(" · ") + juce::String((int) pl.secs()) + TR(" sn ort.") : juce::String();
            if (!live) info = TR("son ölçüm ") + juce::String((int) age) + TR(" sn önce");
            g.setColour(live && avg && pl.n < IgneProcessor::kMinAvg ? cWarn : cMut);
            g.drawText(info, col.removeFromTop(16), juce::Justification::centredLeft);
        }
        auto big = [&](const juce::String& label, const juce::String& v, juce::Colour colour, const juce::String& sub) {
            g.setColour(cMut); g.setFont(F(12.f));
            g.drawText(label, col.removeFromTop(16), juce::Justification::centredLeft);
            g.setColour(live ? colour : colour.withAlpha(0.45f)); g.setFont(F(26.f, true));
            g.drawText(v, col.removeFromTop(30), juce::Justification::centredLeft);
            g.setColour(cMut); g.setFont(F(12.f));
            g.drawText(sub, col.removeFromTop(16), juce::Justification::centredLeft);
        };
        const double xt = avg ? pl.meanX() : t.xtDb, h2 = avg ? pl.meanH() : (c == 0 ? t.h2L : t.h2R);
        big(TR("Karşı kanala sızıntı"), num(xt, 1) + " dB", quality(xt, -25, -20),
            TR("faz ") + angle(t.xtPhase) + (avg && pl.n > 1 ? TR(" · ±") + num(pl.sdX(), 1) + " dB" : juce::String()));
        big(avg ? TR("2. harmonik · ortalama") : TR("2. harmonik"), num(h2, 2) + " %", quality(h2, 1, 2),
            avg && pl.n > 1 ? TR("aralık ") + num(pl.mnH, 2) + TR("–") + num(pl.mxH, 2) + " %" : TR("anlık"));
    }
    // faz yorumu
    g.setFont(F(12.f));
    if (s.haveL && s.haveR) {
        double dph = std::fmod(std::abs(s.refL.xtPhase - s.refR.xtPhase) + 360.0, 360.0);
        if (dph > 180) dph = 360 - dph;
        g.setColour(cMut);
        g.drawFittedText(dph > 120 ? TR("Sızıntı fazları zıt: ana neden azimut, ayarla düzelir.")
                                   : TR("Sızıntı fazları aynı yönde: büyük kısmı kafanın kendisinden."),
                         r.removeFromTop(30), juce::Justification::topLeft, 2);
    } else r.removeFromTop(30);
    // hız ve wow
    r.removeFromTop(4);
    g.setColour(cBorder); g.drawHorizontalLine(r.getY(), (float) r.getX(), (float) r.getRight());
    r.removeFromTop(8);
    auto half = r.removeFromLeft(r.getWidth() / 2);
    g.setColour(cMut); g.setFont(F(12.f));
    g.drawText(TR("Hız"), half.removeFromTop(16), juce::Justification::centredLeft);
    g.drawText(TR("Wow & flutter (ağırlıksız)"), r.removeFromTop(16), juce::Justification::centredLeft);
    g.setFont(F(20.f, true));
    const double sp = s.haveWow ? s.wow.speedPct : (s.haveL ? s.refL.speedPct : s.haveR ? s.refR.speedPct : std::numeric_limits<double>::quiet_NaN());
    g.setColour(quality(std::abs(sp), 0.3, 1));
    g.drawText(snum(sp, 2) + " %", half.removeFromTop(26), juce::Justification::centredLeft);
    g.setColour(s.haveWow ? quality(s.wow.wowRms, 0.1, 0.2) : cMut);
    g.drawText(s.haveWow ? num(s.wow.wowRms, 3) + " %" : TR("—"), r.removeFromTop(26), juce::Justification::centredLeft);
    g.setColour(cMut); g.setFont(F(11.f));
    if (s.haveWow && !s.wow.wowPeaks.empty())
        g.drawText(TR("en büyük bileşen ") + num(s.wow.wowPeaks[0].freq, 2) + " Hz", r.removeFromTop(14), juce::Justification::centredLeft);
    else
        g.drawText(TR("tonun 4 sn sürmesi gerekir"), r.removeFromTop(14), juce::Justification::centredLeft);
}

void IgneEditor::paintHistory(juce::Graphics& g, juce::Rectangle<int> area)
{
    panel(g, area, TR("Geçmiş"));
    auto r = area.reduced(14, 10);
    r.removeFromTop(34);
    const double span = 120, t1 = s.now, t0 = t1 - span;
    std::vector<std::pair<double, double>> a, b;
    double lo = 1e9, hi = -1e9;
    for (auto& h : s.hist) {
        if (h.t < t0) continue;
        const double va = histKind == 0 ? h.h2L : h.xtL, vb = histKind == 0 ? h.h2R : h.xtR;
        if (std::isfinite(va)) { a.push_back({ h.t - t1, va }); lo = std::min(lo, va); hi = std::max(hi, va); }
        if (std::isfinite(vb)) { b.push_back({ h.t - t1, vb }); lo = std::min(lo, vb); hi = std::max(hi, vb); }
    }
    double y0, y1;
    if (histKind == 0) { y0 = 0; y1 = std::max(0.8, std::ceil((hi > -1e8 ? hi : 1) * 1.3 / 0.4) * 0.4); }
    else { y0 = lo < 1e8 ? std::floor((lo - 3) / 5) * 5 : -40; y1 = hi > -1e8 ? std::ceil((hi + 3) / 5) * 5 : -10; if (y1 - y0 < 10) y1 = y0 + 10; }
    auto plotArea = r.removeFromTop(r.getHeight() - 40);
    plot(g, plotArea, false, -span, 0, y0, y1, { { a, cL, false }, { b, cR, false } }, histKind == 0 ? "%" : "dB", 4,
         std::numeric_limits<double>::quiet_NaN(), [](double v) { return std::abs(v) < 1e-9 ? TR("şimdi") : num(v, 0) + " sn"; }, { -120, -90, -60, -30, 0 });
    g.setColour(cMut); g.setFont(F(12.f));
    g.drawFittedText(histKind == 0 ? TR("1 kHz parçası çalarken kuleyi yavaşça çevir; 2. harmoniğin en düşük olduğu nokta aranır.")
                                   : TR("1 kHz parçası çalarken azimutu çevir; iki sızıntının eşit ve en düşük olduğu nokta aranır."),
                     r, juce::Justification::centredLeft, 2);
}

void IgneEditor::paintSeries(juce::Graphics& g, juce::Rectangle<int> area)
{
    panel(g, area, TR("Seri"));
    auto r = area.reduced(14, 10);
    r.removeFromTop(24 + 28);
    g.setColour(cMut); g.setFont(F(12.f));
    g.drawText(seriesKind == 0 ? TR("Kule yüksekliği (mm)") : TR("Azimut ayarı"), r.removeFromTop(24), juce::Justification::bottomLeft);
    r.removeFromTop(32 + 6);
    r.removeFromBottom(32);
    const auto& pts = s.series[seriesKind];
    // nokta listesi + grafik
    std::vector<std::pair<double, double>> pa, pb, avg;
    std::vector<double> ea, eb;
    for (auto& p : pts) {
        ea.push_back(seriesKind == 0 ? p.sdH2L : p.sdXtLR);
        eb.push_back(seriesKind == 0 ? p.sdH2R : p.sdXtRL);
        if (seriesKind == 0) {
            pa.push_back({ p.x, p.h2L }); pb.push_back({ p.x, p.h2R });
            const double m = std::isfinite(p.h2L) && std::isfinite(p.h2R) ? 0.5 * (p.h2L + p.h2R) : std::isfinite(p.h2L) ? p.h2L : p.h2R;
            avg.push_back({ p.x, m });
        } else {
            pa.push_back({ p.x, p.xtLR }); pb.push_back({ p.x, p.xtRL });
            double sum = 0; int n = 0;
            for (double v : { p.xtLR, p.xtRL }) if (std::isfinite(v)) { sum += std::pow(10.0, v / 10); ++n; }
            avg.push_back({ p.x, n ? 10 * std::log10(sum / n) : std::numeric_limits<double>::quiet_NaN() });
        }
    }
    juce::String result;
    double best = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::pair<double, double>> fitPts;
    for (auto& q : avg) if (std::isfinite(q.second)) fitPts.push_back(q);
    if (fitPts.size() >= 3) {
        const auto fp = ig::fitParabola(fitPts);
        const double xa = fitPts.front().first, xb = fitPts.back().first, span = xb - xa;
        if (fp.ok && fp.a > 0) {
            best = fp.vertex();
            if (best < xa - 0.2 * span || best > xb + 0.2 * span) result = TR("En iyi nokta ölçülen aralığın dışında (") + num(best, 2) + TR("); o yönde ölçüm ekle.");
            else result = TR("En iyi nokta ≈ ") + num(best, seriesKind == 0 ? 1 : 2) + (seriesKind == 0 ? " mm" : "");
        } else result = TR("Eğri bir minimum göstermiyor; aralığı genişlet.");
    } else result = juce::String(TR("En az 3 nokta gerekli (")) + juce::String((int) fitPts.size()) + "/3)";

    if (pts.size() >= 2) {
        auto pr = r.removeFromTop(118);
        double lo = 1e9, hi = -1e9;
        for (size_t i = 0; i < pa.size(); ++i) if (std::isfinite(pa[i].second)) { lo = std::min(lo, pa[i].second - ea[i]); hi = std::max(hi, pa[i].second + ea[i]); }
        for (size_t i = 0; i < pb.size(); ++i) if (std::isfinite(pb[i].second)) { lo = std::min(lo, pb[i].second - eb[i]); hi = std::max(hi, pb[i].second + eb[i]); }
        const double xa = pts.front().x, xb = pts.back().x, pad = std::max(0.1, (xb - xa) * 0.15);
        double y0 = seriesKind == 0 ? 0 : std::floor((lo - 2) / 5) * 5, y1 = seriesKind == 0 ? std::max(0.6, std::ceil(hi * 1.25 / 0.3) * 0.3) : std::ceil((hi + 2) / 5) * 5;
        if (y1 - y0 < 1e-6) y1 = y0 + 1;
        std::vector<std::pair<double, double>> curve;
        if (fitPts.size() >= 3) {
            const auto fp = ig::fitParabola(fitPts);
            if (fp.ok) for (int i = 0; i <= 40; ++i) { const double x = xa - pad + (xb - xa + 2 * pad) * i / 40; curve.push_back({ x, fp.a * x * x + fp.b * x + fp.c }); }
        }
        plot(g, pr, false, xa - pad, xb + pad, y0, y1, { { curve, cInk.withAlpha(0.6f), false, true }, { pa, cL, true, false, ea }, { pb, cR, true, false, eb } },
             seriesKind == 0 ? "%" : "dB", 3, best, [](double v) { return num(v, 1); }, { xa, xb });
    }
    g.setColour(std::isfinite(best) ? cInk : cMut); g.setFont(F(14.f, std::isfinite(best)));
    g.drawFittedText(result, r.removeFromTop(36), juce::Justification::centredLeft, 2);
    g.setColour(cMut); g.setFont(F(12.f));
    if (messageUntil > juce::Time::getMillisecondCounterHiRes() / 1000.0)
        g.drawFittedText(message, r.removeFromTop(32), juce::Justification::topLeft, 2);
    else if (pts.empty())
        g.drawFittedText(TR("Her ayarda 5. ve 6. parçaları baştan sona çal, ayar değerini yaz, kaydet. Ortalama kaydedilir."), r.removeFromTop(32), juce::Justification::topLeft, 2);
    else {
        juce::String last;
        for (size_t i = pts.size() > 3 ? pts.size() - 3 : 0; i < pts.size(); ++i) {
            const auto& p = pts[i];
            last << num(p.x, 2) << ": " << (seriesKind == 0 ? num(p.h2L, 2) + " / " + num(p.h2R, 2) + " %" : num(p.xtLR, 1) + " / " + num(p.xtRL, 1) + " dB") << "   ";
        }
        g.drawFittedText(last, r.removeFromTop(32), juce::Justification::topLeft, 2);
    }
}

void IgneEditor::paintTracks(juce::Graphics& g, juce::Rectangle<int> area)
{
    panel(g, area, TR("İzleme · 315 Hz (9–14)"));
    auto r = area.reduced(14, 10);
    r.removeFromTop(32);
    auto rows = s.tracks;
    std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.level < b.level; });
    const bool named = rows.size() == 6;
    const int c1 = 80, c2 = 110, c3 = 100;
    auto header = r.removeFromTop(20);
    g.setColour(cMut); g.setFont(F(12.f));
    g.drawText(TR("Seviye"), header.removeFromLeft(c1), juce::Justification::centredLeft);
    g.drawText(TR("Çıkış"), header.removeFromLeft(c2), juce::Justification::centredRight);
    g.drawText(TR("THD sol"), header.removeFromLeft(c3), juce::Justification::centredRight);
    g.drawText(TR("THD sağ"), header.removeFromLeft(c3), juce::Justification::centredRight);
    if (rows.empty()) {
        g.drawFittedText(TR("9–14. parçaları sırayla çal; her seviye tabloya kendiliğinden eklenir."), r.removeFromTop(40), juce::Justification::centredLeft, 2);
        return;
    }
    int failL = 1000, failR = 1000;
    double atL = 0, atR = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& t = rows[i];
        auto row = r.removeFromTop(24);
        g.setColour(cBorder); g.drawHorizontalLine(row.getY(), (float) row.getX(), (float) row.getRight());
        const int um = named ? 50 + 10 * (int) i : 0;
        g.setColour(cInk); g.setFont(F(13.f));
        g.drawText(named ? juce::String(um) + TR(" µm") : "#" + juce::String((int) i + 1), row.removeFromLeft(c1), juce::Justification::centredLeft);
        g.drawText(num(t.level, 1) + " dBFS", row.removeFromLeft(c2), juce::Justification::centredRight);
        g.setColour(t.thdL > 3 ? cBad : cInk);
        g.drawText(num(t.thdL, 2) + " %", row.removeFromLeft(c3), juce::Justification::centredRight);
        g.setColour(t.thdR > 3 ? cBad : cInk);
        g.drawText(num(t.thdR, 2) + " %", row.removeFromLeft(c3), juce::Justification::centredRight);
        if (t.thdL > 3 && failL == 1000) { failL = (int) i; atL = t.thdL; atR = t.thdR; }
        if (t.thdR > 3 && failR == 1000) { failR = (int) i; if (failL != failR) { atL = t.thdL; atR = t.thdR; } }
    }
    r.removeFromTop(8);
    juce::String adv;
    if (failL == 1000 && failR == 1000) adv = TR("Hiçbir seviyede izleme bozulması yok (THD < %3).");
    else if (failR < failL || (failR == failL && atR > 1.5 * atL)) adv = TR("Sağ kanal önce bozuluyor: genel kurala göre anti-skating'i biraz artır.");
    else if (failL < failR || (failL == failR && atL > 1.5 * atR)) adv = TR("Sol kanal önce bozuluyor: genel kurala göre anti-skating'i biraz azalt.");
    else adv = TR("İki kanal birlikte bozuluyor: anti-skating dengeli; baskı kuvvetini kontrol et.");
    g.setColour(cInk); g.setFont(F(13.f, true));
    g.drawFittedText(adv, r.removeFromTop(36), juce::Justification::topLeft, 2);
    g.setColour(cMut); g.setFont(F(11.f));
    g.drawFittedText(TR("THD 2.–20. harmonik. Cadenza Bronze izleme kabiliyeti: 80 µm."), r.removeFromTop(16), juce::Justification::topLeft, 1);
}

void IgneEditor::paintFreq(juce::Graphics& g, juce::Rectangle<int> area)
{
    panel(g, area, TR("Frekans yanıtı ve kanal ayrımı · tarama (1–4)"));
    auto r = area.reduced(14, 10);
    r.removeFromTop(30);
    auto toS = [](const std::vector<ig::SweepAccumulator::Point>& v, bool xt) {
        std::vector<std::pair<double, double>> o;
        for (auto& p : v) o.push_back({ p.freq, xt ? p.xtDb : p.respDb });
        return o;
    };
    double fmax = 20000, lo = -6, hi = 6;
    for (auto* v : { &s.sweepL, &s.sweepR })
        for (auto& p : *v) { fmax = std::max(fmax, p.freq); lo = std::min(lo, p.respDb); hi = std::max(hi, p.respDb); }
    lo = std::max(-18.0, std::floor(lo / 3) * 3); hi = std::min(18.0, std::ceil(hi / 3) * 3);
    const double vl = s.mode == IgneProcessor::Sweep ? s.sweepNow : std::numeric_limits<double>::quiet_NaN();
    const std::vector<double> ticks { 1000, 2000, 5000, 10000, 20000, 50000 };
    auto legend = r.removeFromBottom(18);
    const int h = r.getHeight() / 2;
    auto top = r.removeFromTop(h), bot = r;
    plot(g, top, true, 800, std::min(50000.0, fmax * 1.05), lo, hi, { { toS(s.sweepL, false), cL }, { toS(s.sweepR, false), cR } }, TR("yanıt dB"), (int) ((hi - lo) / 3), vl, [](double v) { return khz(v); }, ticks);
    plot(g, bot, true, 800, std::min(50000.0, fmax * 1.05), -50, 0, { { toS(s.sweepL, true), cL }, { toS(s.sweepR, true), cR } }, TR("sızıntı dB"), 5, vl, [](double v) { return khz(v); }, ticks);
    g.setFont(F(12.f));
    g.setColour(cL); g.fillRect(legend.getX() + 40, legend.getCentreY() - 1, 14, 3);
    g.setColour(cMut); g.drawText(TR("Sol tarama"), legend.withTrimmedLeft(60).removeFromLeft(90), juce::Justification::centredLeft);
    g.setColour(cR); g.fillRect(legend.getX() + 160, legend.getCentreY() - 1, 14, 3);
    g.setColour(cMut); g.drawText(TR("Sağ tarama"), legend.withTrimmedLeft(180).removeFromLeft(90), juce::Justification::centredLeft);
    if (s.sweepL.empty() && s.sweepR.empty())
        g.drawText(TR("1–4. parçaları çal; eğri tarama ilerledikçe çizilir."), legend.withTrimmedLeft(280), juce::Justification::centredLeft);
}
