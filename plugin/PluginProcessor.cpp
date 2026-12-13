#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <limits>

IgneProcessor::IgneProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread("Igne analiz")
{
    startThread(juce::Thread::Priority::low);
}

IgneProcessor::~IgneProcessor() { stopThread(3000); }

bool IgneProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    return in == out && (in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
}

void IgneProcessor::prepareToPlay(double sampleRate, int)
{
    const juce::ScopedLock sl(ringLock);
    if (std::abs(sampleRate - rate.load()) > 1 || ringSize == 0) {
        ringSize = (int) (sampleRate * 14);
        ringL.assign((size_t) ringSize, 0.f);
        ringR.assign((size_t) ringSize, 0.f);
        written = 0;
        rate = sampleRate;
        const juce::ScopedLock s2(stateLock);
        st.sampleRate = sampleRate;
        curKey = -1;
        accL.reset(); accR.reset();
    }
}

void IgneProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (ringSize <= 0 || n <= 0) return;
    const float* l = buffer.getReadPointer(0);
    const float* r = buffer.getNumChannels() > 1 ? buffer.getReadPointer(1) : l;
    const juce::int64 w = written.load(std::memory_order_relaxed);
    float pl = 0, pr = 0;
    for (int i = 0; i < n; ++i) {
        const auto idx = (size_t) ((w + i) % ringSize);
        ringL[idx] = l[i]; ringR[idx] = r[i];
        pl = std::max(pl, std::abs(l[i])); pr = std::max(pr, std::abs(r[i]));
    }
    written.store(w + n, std::memory_order_release);
    peakL = std::max(pl, peakL.load() * 0.9f);
    peakR = std::max(pr, peakR.load() * 0.9f);
    // ses değiştirilmeden geçer
}

void IgneProcessor::readLast(juce::int64 end, int n, std::vector<float>& L, std::vector<float>& R) const
{
    L.resize((size_t) n); R.resize((size_t) n);
    const juce::int64 s = end - n;
    for (int i = 0; i < n; ++i) {
        const auto idx = (size_t) (((s + i) % ringSize + ringSize) % ringSize);
        L[(size_t) i] = ringL[idx]; R[(size_t) i] = ringR[idx];
    }
}

void IgneProcessor::run()
{
    while (!threadShouldExit()) {
        wait(200);
        if (threadShouldExit()) break;
        tick();
    }
}

void IgneProcessor::tick()
{
    const juce::ScopedLock rl(ringLock);
    const double sr = rate.load();
    if (sr <= 0 || ringSize <= 0) return;
    const juce::int64 w = written.load(std::memory_order_acquire);
    const int nDet = (int) (sr * 0.2);
    if (w < nDet) return;
    const juce::int64 maxBack = ringSize - (juce::int64) (sr * 1.0);   // yazılan bölgeye yaklaşma
    const double now = (double) w / sr;

    readLast(w, nDet, tmpL, tmpR);
    const auto d = ig::detect(tmpL.data(), tmpR.data(), nDet, sr);

    // --- sinyal türü
    int mode = None, ch = d.channel;
    if (d.signal) {
        freqHist.push_back(d.freq);
        while (freqHist.size() > 3) freqHist.pop_front();
        const bool rising = freqHist.size() == 3 && freqHist[2] > freqHist[1] * 1.008 && freqHist[1] > freqHist[0] * 1.008;
        const bool stillSweep = curKey / 10 == Sweep && d.freq > lastSweepF * 0.98 && freqHist.size() >= 2 && freqHist.back() >= freqHist[freqHist.size() - 2] * 0.995;
        const bool stable = freqHist.size() >= 2 && std::abs(freqHist.back() / freqHist[freqHist.size() - 2] - 1) < 0.01;
        if (rising || stillSweep) { mode = Sweep; ch = rising && curKey / 10 != Sweep ? (d.chDiffDb >= 0 ? ig::Left : ig::Right) : sweepCh; lastSweepF = d.freq; }
        else if (!stable) mode = Other;
        else if (d.freq > 900 && d.freq < 1100 && d.channel != ig::Both) mode = Ref;
        else if (d.freq > 900 && d.freq < 1100 && d.corr < -0.5) mode = Vert;
        else if (d.freq > 900 && d.freq < 1100 && d.corr > 0.5) mode = Mono;
        else if (d.freq > 2900 && d.freq < 3400 && d.channel == ig::Both) mode = WowTone;
        else if (d.freq > 280 && d.freq < 350 && d.channel == ig::Both) mode = Track;
        else if (d.freq > 50 && d.freq < 70 && d.f2 > 3500 && d.f2 < 4500 && d.f2RelDb > -20 && d.f2RelDb < -4) { mode = Imd; f2Guess = d.f2; }
        else mode = Other;
    } else {
        freqHist.clear();
    }

    const int key = mode * 10 + (mode == Sweep ? ch : d.channel);
    if (key != curKey) {
        curKey = key;
        ++segId;
        segStart = w - nDet;
        if (mode == Sweep) {
            sweepCh = ch;
            auto& acc = ch == ig::Right ? accR : accL;
            if (d.freq < 1500) acc.reset();   // taramanın başı: eğriyi sıfırla
            sweepFed = std::max<juce::int64>(0, w - (juce::int64) (sr * 0.8));
        }
    }
    const double segSecs = (double) (w - segStart) / sr;

    ig::ToneResult toneNow, wowNow, vertNow;
    ig::ImdResult imdNow;
    bool gotTone = false, gotWow = false, gotVert = false, gotImd = false, clipped = false;
    TrackEntry tr {};
    bool gotTrack = false;
    // pencerede tam ölçeğe yaklaşan örnek varsa ses kartı kırpıyor: ölçümü kaydetme
    auto clipCheck = [&](int n) {
        float m = 0;
        for (int i = 0; i < n; ++i) m = std::max(m, std::max(std::abs(tmpL[(size_t) i]), std::abs(tmpR[(size_t) i])));
        if (m >= 0.97f) clipped = true;
        return m < 0.97f;
    };
    {
        // her durumda son 0,2 sn'yi kırpmaya karşı denetle (uyarı için)
        float m = 0;
        readLast(w, nDet, tmpL, tmpR);
        for (int i = 0; i < nDet; ++i) m = std::max(m, std::max(std::abs(tmpL[(size_t) i]), std::abs(tmpR[(size_t) i])));
        if (m >= 0.97f) clipped = true;
    }
    auto wowFrom = [&](double nominal) {
        if (segSecs > 3.5 && now - lastWowAt > 1.0) {
            const int nw = (int) std::min<double>((double) maxBack, sr * std::min(10.0, segSecs - 0.4));
            readLast(w, nw, tmpL, tmpR);
            if (!clipCheck(nw)) return;
            wowNow = ig::analyzeTone(tmpL.data(), tmpR.data(), nw, sr, d.freq, mode == Ref ? d.channel : ig::Left, 3, nominal, true);
            gotWow = wowNow.valid && wowNow.hasWow;
            lastWowAt = now;
        }
    };

    if ((mode == Vert || mode == Imd) && segSecs > 1.2) {
        const int n = (int) (sr * std::min(1.5, segSecs - 0.4));
        readLast(w, n, tmpL, tmpR);
        if (clipCheck(n)) {
            if (mode == Vert) {
                vertNow = ig::analyzeTone(tmpL.data(), tmpR.data(), n, sr, d.freq, ig::Both, 10, 1000, false);
                gotVert = vertNow.valid;
            } else {
                imdNow = ig::analyzeImd(tmpL.data(), tmpR.data(), n, sr, d.freq, f2Guess);
                gotImd = imdNow.valid;
            }
        }
    } else if ((mode == WowTone || mode == Mono) && segSecs > 1.2) {
        wowFrom(mode == WowTone ? 3150 : 1000);
    } else if (mode == Ref && segSecs > 1.2) {
        const int n = (int) (sr * std::min(1.5, segSecs - 0.4));
        readLast(w, n, tmpL, tmpR);
        if (clipCheck(n)) {
            toneNow = ig::analyzeTone(tmpL.data(), tmpR.data(), n, sr, d.freq, d.channel, 10, 1000, false);
            gotTone = toneNow.valid;
        }
        wowFrom(1000);
    } else if (mode == Track && segSecs > 1.5) {
        // 1,5 sn: hem ayrı seviyeli parçalar hem de sürekli yükselen genlik taraması için
        const int n = (int) (sr * std::min(1.5, segSecs - 0.4));
        readLast(w, n, tmpL, tmpR);
        if (clipCheck(n)) {
            const auto r = ig::analyzeTone(tmpL.data(), tmpR.data(), n, sr, d.freq, ig::Both, 20, 315, false);
            if (r.valid) { tr = { segId, 0.5 * (r.lvL + r.lvR), r.thdL, r.thdR, r.speedPct }; gotTrack = true; }
        }
    } else if (mode == Sweep) {
        const juce::int64 from = std::max(sweepFed, w - maxBack);
        const int n = (int) (w - from);
        if (n > 0) {
            readLast(w, n, tmpL, tmpR);
            (sweepCh == ig::Right ? accR : accL).process(tmpL.data(), tmpR.data(), n, sr, sweepCh);
            sweepFed = w;
        }
    }

    const juce::ScopedLock sl(stateLock);
    st.mode = mode; st.channel = mode == Sweep ? sweepCh : d.channel; st.freq = d.freq; st.levelDb = d.levelDb;
    st.now = now; st.segSecs = segSecs;
    if (clipped) st.clipAt = now;
    // ölçüt başına çalınış ortalaması (H = sol, X = sağ)
    auto feed = [&](Play& cur, Play& first, double h, double x) {
        if (cur.n == 0 || now - cur.last > 2.5) { const int idx = cur.idx + 1; cur = Play {}; cur.idx = idx; }
        cur.add(h, x, now);
        if (cur.idx == 1) first = cur;
    };
    if (gotVert) {
        st.vert = vertNow; st.haveVert = true; st.timeVert = now; st.liveKind = LiveVert;
        feed(st.playVert, st.firstVert, vertNow.h2L, vertNow.h2R);
    }
    if (gotImd) {
        st.imd = imdNow; st.haveImd = true; st.timeImd = now; st.liveKind = LiveImd;
        feed(st.playImd, st.firstImd, imdNow.imdL, imdNow.imdR);
    }
    if (gotTone) {
        st.liveKind = LiveRef;
        if (d.channel == ig::Left) { st.refL = toneNow; st.haveL = true; st.timeL = now; }
        else { st.refR = toneNow; st.haveR = true; st.timeR = now; }
        const float nan = std::numeric_limits<float>::quiet_NaN();
        HistPt h { now, nan, nan, nan, nan };
        if (d.channel == ig::Left) { h.xtL = (float) toneNow.xtDb; h.h2L = (float) toneNow.h2L; }
        else { h.xtR = (float) toneNow.xtDb; h.h2R = (float) toneNow.h2R; }
        st.hist.push_back(h);
        // çalınış ortalaması: sessizlik (>2,5 sn) ya da araya diğer kanal girerse yeni çalınış başlar
        const bool left = d.channel == ig::Left;
        auto& cur = left ? st.playL : st.playR;
        const auto& other = left ? st.playR : st.playL;
        if (cur.n == 0 || now - cur.last > 2.5 || other.last > cur.last) {
            const int idx = ++(left ? st.countL : st.countR);
            cur = Play {};
            cur.idx = idx;
        }
        cur.add(left ? toneNow.h2L : toneNow.h2R, toneNow.xtDb, now);
        if (cur.idx == 1) (left ? st.firstL : st.firstR) = cur;
        while (st.hist.size() > 1500) st.hist.erase(st.hist.begin());
    }
    if (gotWow) { st.wow = wowNow; st.haveWow = true; }
    if (gotTrack) {
        // aynı parçada seviye ±1,5 dB içindeyse o satırı güncelle; genlik taramasında seviye
        // yükseldikçe yeni satır açılır. Başka parçadan aynı seviyede eski satır varsa silinir.
        bool found = false;
        for (auto& e : st.tracks)
            if (e.seg == tr.seg && std::abs(e.base - tr.level) < 1.5) { const double b = e.base; e = tr; e.base = b; found = true; }
        if (!found) {
            tr.base = tr.level;
            for (auto it = st.tracks.begin(); it != st.tracks.end();)
                it = it->seg != tr.seg && std::abs(it->level - tr.level) < 0.6 ? st.tracks.erase(it) : it + 1;
            st.tracks.push_back(tr);
            while (st.tracks.size() > 12) st.tracks.erase(st.tracks.begin());
        }
    }
    if (mode == Sweep) {
        st.sweepNow = (sweepCh == ig::Right ? accR : accL).lastFreq();
        (sweepCh == ig::Right ? st.sweepR : st.sweepL) = (sweepCh == ig::Right ? accR : accL).curve();
    }
}

IgneProcessor::Snapshot IgneProcessor::snapshot() const
{
    const juce::ScopedLock sl(stateLock);
    return st;
}

bool IgneProcessor::addSeriesPoint(int kind, double x, juce::String& why)
{
    const juce::ScopedLock sl(stateLock);
    const bool okL = st.firstL.n >= kMinAvg, okR = st.firstR.n >= kMinAvg;
    const bool okV = kind == Vta && st.firstVert.n >= kMinAvg, okI = kind == Vta && st.firstImd.n >= kMinAvg;
    if (!okL && !okR && !okV && !okI) {
        const int any = st.firstL.n + st.firstR.n + (kind == Vta ? st.firstVert.n + st.firstImd.n : 0);
        why = any > 0 ? "short" : "none";
        return false;
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto& a = st.firstL; const auto& b = st.firstR;
    SeriesPt p { x, okL ? a.meanH() : nan, okR ? b.meanH() : nan, okL ? a.meanX() : nan, okR ? b.meanX() : nan,
                 okL ? a.sdH() : 0, okR ? b.sdH() : 0, okL ? a.sdX() : 0, okR ? b.sdX() : 0,
                 okL ? a.secs() : 0, okR ? b.secs() : 0 };
    if (okV) { p.vH2L = st.firstVert.meanH(); p.vH2R = st.firstVert.meanX(); p.sdVL = st.firstVert.sdH(); p.sdVR = st.firstVert.sdX(); }
    if (okI) { p.imdL = st.firstImd.meanH(); p.imdR = st.firstImd.meanX(); p.sdIL = st.firstImd.sdH(); p.sdIR = st.firstImd.sdX(); }
    auto& s = st.series[kind & 1];
    s.erase(std::remove_if(s.begin(), s.end(), [&](const SeriesPt& q) { return std::abs(q.x - x) < 1e-9; }), s.end());
    s.push_back(p);
    std::sort(s.begin(), s.end(), [](const SeriesPt& u, const SeriesPt& v) { return u.x < v.x; });
    juce::StringArray parts;
    if (okI) parts.add("imd");
    if (okV) parts.add("vert");
    if (okL) parts.add("left");
    if (okR) parts.add("right");
    why = parts.joinIntoString(",");
    st.haveL = st.haveR = false;
    resetAveragesLocked();
    return true;
}

void IgneProcessor::resetAveragesLocked()
{
    st.playL = st.playR = st.firstL = st.firstR = Play {};
    st.playVert = st.playImd = st.firstVert = st.firstImd = Play {};
    st.countL = st.countR = 0;
}

void IgneProcessor::resetAverages()
{
    const juce::ScopedLock sl(stateLock);
    resetAveragesLocked();
}

void IgneProcessor::setPlate(int p)
{
    const juce::ScopedLock sl(stateLock);
    st.plate = p == Uatlp ? Uatlp : Ortofon;
}

void IgneProcessor::removeLastSeriesPoint(int kind)
{
    const juce::ScopedLock sl(stateLock);
    auto& s = st.series[kind & 1];
    if (!s.empty()) s.pop_back();
}
void IgneProcessor::clearSeries(int kind) { const juce::ScopedLock sl(stateLock); st.series[kind & 1].clear(); }
void IgneProcessor::clearTracks() { const juce::ScopedLock sl(stateLock); st.tracks.clear(); }
void IgneProcessor::clearSweeps()
{
    const juce::ScopedLock rl(ringLock);
    const juce::ScopedLock sl(stateLock);
    st.sweepL.clear(); st.sweepR.clear();
    accL.reset(); accR.reset();
}

void IgneProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    juce::XmlElement root("Igne");
    const juce::ScopedLock sl(stateLock);
    root.setAttribute("plate", st.plate);
    for (int k = 0; k < 2; ++k)
        for (auto& p : st.series[k]) {
            auto* e = root.createNewChildElement("Pt");
            e->setAttribute("k", k); e->setAttribute("x", p.x);
            e->setAttribute("h2L", p.h2L); e->setAttribute("h2R", p.h2R);
            e->setAttribute("xtLR", p.xtLR); e->setAttribute("xtRL", p.xtRL);
            e->setAttribute("sL", p.sdH2L); e->setAttribute("sR", p.sdH2R);
            e->setAttribute("sxL", p.sdXtLR); e->setAttribute("sxR", p.sdXtRL);
            e->setAttribute("tL", p.secsL); e->setAttribute("tR", p.secsR);
            e->setAttribute("vL", p.vH2L); e->setAttribute("vR", p.vH2R); e->setAttribute("svL", p.sdVL); e->setAttribute("svR", p.sdVR);
            e->setAttribute("iL", p.imdL); e->setAttribute("iR", p.imdR); e->setAttribute("siL", p.sdIL); e->setAttribute("siR", p.sdIR);
        }
    for (auto& t : st.tracks) {
        auto* e = root.createNewChildElement("Tr");
        e->setAttribute("lv", t.level); e->setAttribute("L", t.thdL); e->setAttribute("R", t.thdR);
    }
    copyXmlToBinary(root, dest);
}

void IgneProcessor::setStateInformation(const void* data, int size)
{
    auto xml = getXmlFromBinary(data, size);
    if (!xml || !xml->hasTagName("Igne")) return;
    const juce::ScopedLock sl(stateLock);
    st.series[0].clear(); st.series[1].clear(); st.tracks.clear();
    st.plate = xml->getIntAttribute("plate", Ortofon) == Uatlp ? Uatlp : Ortofon;
    auto num = [](const juce::XmlElement* e, const char* a) {
        const auto s = e->getStringAttribute(a);
        return s.isEmpty() || s.containsIgnoreCase("nan") ? std::numeric_limits<double>::quiet_NaN() : s.getDoubleValue();
    };
    int seg = -1000;
    for (auto* e : xml->getChildIterator()) {
        if (e->hasTagName("Pt")) {
            auto z = [&](const char* a) { const double v = num(e, a); return std::isfinite(v) ? v : 0.0; };
            SeriesPt p { num(e, "x"), num(e, "h2L"), num(e, "h2R"), num(e, "xtLR"), num(e, "xtRL"),
                         z("sL"), z("sR"), z("sxL"), z("sxR"), z("tL"), z("tR") };
            p.vH2L = num(e, "vL"); p.vH2R = num(e, "vR"); p.sdVL = z("svL"); p.sdVR = z("svR");
            p.imdL = num(e, "iL"); p.imdR = num(e, "iR"); p.sdIL = z("siL"); p.sdIR = z("siR");
            st.series[e->getIntAttribute("k") & 1].push_back(p);
        }
        else if (e->hasTagName("Tr"))
            st.tracks.push_back({ seg--, num(e, "lv"), num(e, "L"), num(e, "R"), 0, num(e, "lv") });
    }
}

juce::AudioProcessorEditor* IgneProcessor::createEditor() { return new IgneEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new IgneProcessor(); }
