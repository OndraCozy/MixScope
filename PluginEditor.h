#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

//==============================================================================
class SettingsPanel : public juce::Component
{
public:
    SettingsPanel (juce::AudioProcessorValueTreeState& state, std::function<void()> onClose);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using CA = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;

    void setupSlider (juce::Slider&);
    void setupCombo (juce::ComboBox&, const char* paramId);

    juce::AudioProcessorValueTreeState& apvts;
    juce::Slider vuRef, release, ceiling;
    juce::ComboBox hold, corrMode, dimLevel;
    juce::ToggleButton renderSafe;
    juce::TextButton closeBtn { "OK" };
    std::unique_ptr<SA> aVuRef, aRelease, aCeiling;
    std::unique_ptr<CA> aHold, aCorr, aDim;
    std::unique_ptr<BA> aRender;
    juce::StringArray labels;
};

//==============================================================================
class MixScopeAudioProcessorEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MixScopeAudioProcessorEditor (MixScopeAudioProcessor&);
    ~MixScopeAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void updateGonio();

    void drawHeader (juce::Graphics&);
    void drawPanel (juce::Graphics&, juce::Rectangle<int>, const juce::String& title);
    void drawVU (juce::Graphics&, juce::Rectangle<int>, float vuDb, const juce::String& label);
    void drawPPM (juce::Graphics&, juce::Rectangle<int>);
    void drawLoudness (juce::Graphics&, juce::Rectangle<int>);
    void drawGonio (juce::Graphics&, juce::Rectangle<int>);
    void drawStereoStats (juce::Graphics&, juce::Rectangle<int>);
    void drawStereoBars (juce::Graphics&, juce::Rectangle<int>);
    void drawMonitorStatus (juce::Graphics&, juce::Rectangle<int>);

    bool param (const char* id) const;
    juce::StringArray activeMonitorFunctions() const;

    MixScopeAudioProcessor& proc;
    juce::LookAndFeel_V4 lnf;
    juce::TooltipWindow tooltipWindow { this, 600 };

    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;

    juce::TextButton monoBtn { "MONO" }, dimBtn { "DIM" }, muteBtn { "MUTE" },
                     lowBtn { "LOW" }, sideBtn { "SIDE" }, refBtn { "REF" }, matchBtn { "MATCH" },
                     settingsBtn { "SETTINGS" }, resetLoudBtn { "RESET" };
    juce::Slider lowFreqSlider, refTrimSlider;
    std::unique_ptr<BA> aMono, aDim, aMute, aLow, aSide, aRef, aMatch;
    std::unique_ptr<SA> aLowFreq, aRefTrim;

    SettingsPanel settingsPanel;

    // goniometer
    static constexpr int kGonioSize = 250;
    juce::Image gonioImage;
    std::vector<float> gonioAccum, fifoBuf;
    float gonioScale = 4.0f;

    // UI-side smoothing for steadier numbers
    float corrDisp = 0.0f, balDisp = 0.0f, widthDisp = 0.0f;

    juce::Rectangle<int> rLoudPanel, rStereoPanel, rMonPanel, rVuL, rVuR, rPpm, rLoud,
                         rGonio, rStats, rBars, rMonStatus;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixScopeAudioProcessorEditor)
};
