#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

class IgneEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit IgneEditor(IgneProcessor&);
    ~IgneEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;

    // Test aracı için: işlemciden yeni durumu hemen al
    void refreshNow() { timerCallback(); }

private:
    void timerCallback() override;
    void saveSeriesPoint();
    void setHistKind(int k);
    void setSeriesKind(int k);

    void paintTop(juce::Graphics&);
    void paintLive(juce::Graphics&, juce::Rectangle<int>);
    void paintLiveAlt(juce::Graphics&, juce::Rectangle<int>, juce::Rectangle<int>&);
    void paintSpeed(juce::Graphics&, juce::Rectangle<int>);
    void setMetric(int m);
    void paintHistory(juce::Graphics&, juce::Rectangle<int>);
    void paintSeries(juce::Graphics&, juce::Rectangle<int>);
    void paintTracks(juce::Graphics&, juce::Rectangle<int>);
    void paintFreq(juce::Graphics&, juce::Rectangle<int>);

    IgneProcessor& proc;
    IgneProcessor::Snapshot s;
    int histKind = 0, seriesKind = 0, metric = 0;   // metric: 0 H2 tek kanal, 1 H2 dikey, 2 IMD
    juce::String message;
    double messageUntil = 0;

    juce::TextButton bHistVta, bHistAz, bSerVta, bSerAz, bSave, bUndo, bClearSeries, bClearTracks, bClearSweeps, bResetAvg, bPlate, bMetric;
    juce::TextEditor value;
    juce::Rectangle<int> rTop, rLive, rHist, rSeries, rTracks, rFreq;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(IgneEditor)
};
