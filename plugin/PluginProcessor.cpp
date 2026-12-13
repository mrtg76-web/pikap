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
        else if (d.freq > 280 && d.freq < 350 && d.channel == ig::Both) mode = Track;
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

    ig::ToneResult toneNow, wowNow;
    bool gotTone = false, gotWow = false;
    TrackEntry tr {};
    bool gotTrack = false;

    if (mode == Ref && segSecs > 1.2) {
        const int n = (int) (sr * std::min(1.5, segSecs - 0.4));
        readLast(w, n, tmpL, tmpR);
        toneNow = ig::analyzeTone(tmpL.data(), tmpR.data(), n, sr, d.freq, d.channel, 10, 1000, false);
        gotTone = toneNow.valid;
        if (segSecs > 3.5 && now - lastWowAt > 1.0) {
            const int nw = (int) std::min<double>((double) maxBack, sr * std::min(10.0, segSecs - 0.4));
            readLast(w, nw, tmpL, tmpR);
            wowNow = ig::analyzeTone(tmpL.data(), tmpR.data(), nw, sr, d.freq, d.channel, 3, 1000, true);
            gotWow = wowNow.valid && wowNow.hasWow;
            lastWowAt = now;
        }
    } else if (mode == Track && segSecs > 1.5) {
        const int n = (int) (sr * std::min(3.0, segSecs - 0.4));
        readLast(w, n, tmpL, tmpR);
        const auto r = ig::analyzeTone(tmpL.data(), tmpR.data(), n, sr, d.freq, ig::Both, 20, 315, false);
        if (r.valid) { tr = { segId, 0.5 * (r.lvL + r.lvR), r.thdL, r.thdR, r.speedPct }; gotTrack = true; }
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
    if (gotTone) {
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
        bool found = false;
        for (auto& e : st.tracks) if (e.seg == tr.seg) { e = tr; found = true; }
        if (!found) {
            // aynı seviyede eski bir ölçüm varsa onu değiştir (parça yeniden çalındı)
            for (auto it = st.tracks.begin(); it != st.tracks.end();)
                it = std::abs(it->level - tr.level) < 0.6 ? st.tracks.erase(it) : it + 1;
            st.tracks.push_back(tr);
            while (st.tracks.size() > 10) st.tracks.erase(st.tracks.begin());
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
    if (!okL && !okR) {
        why = st.firstL.n + st.firstR.n > 0 ? "short" : "none";
        return false;
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto& a = st.firstL; const auto& b = st.firstR;
    SeriesPt p { x, okL ? a.meanH() : nan, okR ? b.meanH() : nan, okL ? a.meanX() : nan, okR ? b.meanX() : nan,
                 okL ? a.sdH() : 0, okR ? b.sdH() : 0, okL ? a.sdX() : 0, okR ? b.sdX() : 0,
                 okL ? a.secs() : 0, okR ? b.secs() : 0 };
    auto& s = st.series[kind & 1];
    s.erase(std::remove_if(s.begin(), s.end(), [&](const SeriesPt& q) { return std::abs(q.x - x) < 1e-9; }), s.end());
    s.push_back(p);
    std::sort(s.begin(), s.end(), [](const SeriesPt& u, const SeriesPt& v) { return u.x < v.x; });
    why = okL && okR ? "both" : okL ? "left" : "right";
    // bir sonraki ayar için ortalamaları sıfırla
    st.haveL = st.haveR = false;
    st.playL = st.playR = st.firstL = st.firstR = Play {};
    st.countL = st.countR = 0;
    return true;
}

void IgneProcessor::resetAverages()
{
    const juce::ScopedLock sl(stateLock);
    st.playL = st.playR = st.firstL = st.firstR = Play {};
    st.countL = st.countR = 0;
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
    for (int k = 0; k < 2; ++k)
        for (auto& p : st.series[k]) {
            auto* e = root.createNewChildElement("Pt");
            e->setAttribute("k", k); e->setAttribute("x", p.x);
            e->setAttribute("h2L", p.h2L); e->setAttribute("h2R", p.h2R);
            e->setAttribute("xtLR", p.xtLR); e->setAttribute("xtRL", p.xtRL);
            e->setAttribute("sL", p.sdH2L); e->setAttribute("sR", p.sdH2R);
            e->setAttribute("sxL", p.sdXtLR); e->setAttribute("sxR", p.sdXtRL);
            e->setAttribute("tL", p.secsL); e->setAttribute("tR", p.secsR);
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
    auto num = [](const juce::XmlElement* e, const char* a) {
        const auto s = e->getStringAttribute(a);
        return s.isEmpty() || s.containsIgnoreCase("nan") ? std::numeric_limits<double>::quiet_NaN() : s.getDoubleValue();
    };
    int seg = -1000;
    for (auto* e : xml->getChildIterator()) {
        if (e->hasTagName("Pt")) {
            auto z = [&](const char* a) { const double v = num(e, a); return std::isfinite(v) ? v : 0.0; };
            st.series[e->getIntAttribute("k") & 1].push_back({ num(e, "x"), num(e, "h2L"), num(e, "h2R"), num(e, "xtLR"), num(e, "xtRL"),
                                                               z("sL"), z("sR"), z("sxL"), z("sxR"), z("tL"), z("tR") });
        }
        else if (e->hasTagName("Tr"))
            st.tracks.push_back({ seg--, num(e, "lv"), num(e, "L"), num(e, "R"), 0 });
    }
}

juce::AudioProcessorEditor* IgneProcessor::createEditor() { return new IgneEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new IgneProcessor(); }
