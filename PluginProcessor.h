#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/MeterDSP.h"
#include "dsp/MonitorDSP.h"

namespace PID
{
    // metering settings
    inline constexpr const char* vuRef       = "vuRef";
    inline constexpr const char* peakHold    = "peakHold";
    inline constexpr const char* peakRelease = "peakRelease";
    inline constexpr const char* ceiling     = "ceiling";
    inline constexpr const char* corrMode    = "corrMode";
    // monitor section
    inline constexpr const char* mono        = "mono";
    inline constexpr const char* dim         = "dim";
    inline constexpr const char* mute        = "mute";
    inline constexpr const char* lowSolo     = "lowSolo";
    inline constexpr const char* sideSolo    = "sideSolo";
    inline constexpr const char* lowFreq     = "lowFreq";
    inline constexpr const char* dimLevel    = "dimLevel";
    inline constexpr const char* ref         = "ref";
    inline constexpr const char* gainMatch   = "gainMatch";
    inline constexpr const char* refTrim     = "refTrim";
    inline constexpr const char* renderSafe  = "renderSafe";
}

class MixScopeAudioProcessor : public juce::AudioProcessor
{
public:
    MixScopeAudioProcessor();
    ~MixScopeAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static const juce::StringArray& monitorParamIds();

    mixscope::MeterEngine& getMeter() noexcept { return meter; }
    void requestLoudnessReset() noexcept { meter.requestLoudnessReset(); refResetFlag.store (true); }

    juce::AudioProcessorValueTreeState apvts;

    // published to the editor
    std::atomic<float> refShortLufs { mixscope::kFloorDb };
    std::atomic<float> refGainAppliedDb { 0.0f };
    std::atomic<bool>  refConnected { false };
    std::atomic<bool>  renderBypassActive { false };

private:
    float getF (std::atomic<float>* p) const noexcept { return p->load (std::memory_order_relaxed); }
    bool  getB (std::atomic<float>* p) const noexcept { return p->load (std::memory_order_relaxed) > 0.5f; }

    mixscope::MeterEngine meter;
    mixscope::LoudnessMeter refLoudness;
    mixscope::MonitorProcessor monitor;

    std::atomic<float>* pVuRef = nullptr;  std::atomic<float>* pPeakHold = nullptr;
    std::atomic<float>* pPeakRelease = nullptr; std::atomic<float>* pCeiling = nullptr;
    std::atomic<float>* pCorrMode = nullptr;
    std::atomic<float>* pMono = nullptr;   std::atomic<float>* pDim = nullptr;
    std::atomic<float>* pMute = nullptr;   std::atomic<float>* pLow = nullptr;
    std::atomic<float>* pSide = nullptr;   std::atomic<float>* pLowFreq = nullptr;
    std::atomic<float>* pDimLevel = nullptr; std::atomic<float>* pRef = nullptr;
    std::atomic<float>* pGainMatch = nullptr; std::atomic<float>* pRefTrim = nullptr;
    std::atomic<float>* pRenderSafe = nullptr;

    std::atomic<bool> refResetFlag { false };
    double sampleRateHz = 48000.0;
    double matchDb = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixScopeAudioProcessor)
};
