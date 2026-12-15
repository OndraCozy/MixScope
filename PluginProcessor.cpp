#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    const float kHoldSeconds[] = { 0.0f, 0.5f, 1.0f, 2.0f, 3.0f, 5.0f, -1.0f };
    const float kDimDb[]       = { -6.0f, -10.0f, -20.0f, -30.0f };
}

MixScopeAudioProcessor::MixScopeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)
                          .withInput  ("Reference", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    auto raw = [this] (const char* id) { return apvts.getRawParameterValue (id); };
    pVuRef = raw (PID::vuRef);           pPeakHold = raw (PID::peakHold);
    pPeakRelease = raw (PID::peakRelease); pCeiling = raw (PID::ceiling);
    pCorrMode = raw (PID::corrMode);
    pMono = raw (PID::mono);   pDim = raw (PID::dim);   pMute = raw (PID::mute);
    pLow = raw (PID::lowSolo); pSide = raw (PID::sideSolo); pLowFreq = raw (PID::lowFreq);
    pDimLevel = raw (PID::dimLevel); pRef = raw (PID::ref);
    pGainMatch = raw (PID::gainMatch); pRefTrim = raw (PID::refTrim);
    pRenderSafe = raw (PID::renderSafe);
}

juce::AudioProcessorValueTreeState::ParameterLayout MixScopeAudioProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    auto dB = AudioParameterFloatAttributes().withLabel ("dB");

    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { PID::vuRef, 1 }, "0 VU Reference",
                    NormalisableRange<float> (-24.0f, -8.0f, 1.0f), -18.0f, AudioParameterFloatAttributes().withLabel ("dBFS")));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { PID::peakHold, 1 }, "Peak Hold",
                    StringArray { "Off", "0.5 s", "1 s", "2 s", "3 s", "5 s", "Infinite" }, 3));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { PID::peakRelease, 1 }, "Peak Release",
                    NormalisableRange<float> (3.0f, 60.0f, 0.5f), 20.0f, AudioParameterFloatAttributes().withLabel ("dB/s")));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { PID::ceiling, 1 }, "Clip Ceiling",
                    NormalisableRange<float> (-6.0f, 0.0f, 0.1f), 0.0f, AudioParameterFloatAttributes().withLabel ("dBFS")));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { PID::corrMode, 1 }, "Correlation Mode",
                    StringArray { "Energy 2LR/(L2+R2)", "Pearson" }, 0));

    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::mono, 1 }, "Mono", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::dim, 1 }, "Dim", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::mute, 1 }, "Mute", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::lowSolo, 1 }, "Low Check", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::sideSolo, 1 }, "Side Only", false));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { PID::lowFreq, 1 }, "Low Check Freq",
                    NormalisableRange<float> (60.0f, 250.0f, 1.0f), 120.0f, AudioParameterFloatAttributes().withLabel ("Hz")));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { PID::dimLevel, 1 }, "Dim Level",
                    StringArray { "-6 dB", "-10 dB", "-20 dB", "-30 dB" }, 2));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::ref, 1 }, "Reference A/B", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::gainMatch, 1 }, "Gain Match", true));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { PID::refTrim, 1 }, "Reference Trim",
                    NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f, dB));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { PID::renderSafe, 1 }, "Bypass Monitor On Render", true));
    return layout;
}

const juce::StringArray& MixScopeAudioProcessor::monitorParamIds()
{
    static const juce::StringArray ids { PID::mono, PID::dim, PID::mute, PID::lowSolo, PID::sideSolo, PID::ref };
    return ids;
}

bool MixScopeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainIn != mainOut) return false;
    if (mainOut != juce::AudioChannelSet::stereo() && mainOut != juce::AudioChannelSet::mono()) return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::stereo() && sc != juce::AudioChannelSet::mono())
            return false;
    }
    return true;
}

void MixScopeAudioProcessor::prepareToPlay (double sampleRate, int)
{
    sampleRateHz = sampleRate;
    meter.prepare (sampleRate);
    refLoudness.prepare (sampleRate);
    monitor.prepare (sampleRate);
    matchDb = 0.0;
    setLatencySamples (0);
}

void MixScopeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (n == 0) return;

    auto mainBuf = getBusBuffer (buffer, true, 0);
    const int numCh = mainBuf.getNumChannels();
    if (numCh == 0) return;

    // ---- meter settings ----
    meter.setVuReferenceDb (getF (pVuRef));
    meter.setPeakHoldSeconds (kHoldSeconds[juce::jlimit (0, 6, (int) getF (pPeakHold))]);
    meter.setPeakReleaseDbPerSec (getF (pPeakRelease));
    meter.setClipCeilingDb (getF (pCeiling));
    meter.setCorrelationMode ((int) getF (pCorrMode));

    float* L = mainBuf.getWritePointer (0);
    float* R = numCh > 1 ? mainBuf.getWritePointer (1) : nullptr;

    // ---- passive measurement branch (always the mix, pre-monitor) ----
    meter.process (L, R, n);

    // ---- reference (sidechain) ----
    const float* refL = nullptr;
    const float* refR = nullptr;
    if (getBusCount (true) > 1)
    {
        if (auto* scBus = getBus (true, 1); scBus != nullptr && scBus->isEnabled())
        {
            auto sc = getBusBuffer (buffer, true, 1);
            if (sc.getNumChannels() > 0)
            {
                refL = sc.getReadPointer (0);
                refR = sc.getNumChannels() > 1 ? sc.getReadPointer (1) : nullptr;
            }
        }
    }
    if (refResetFlag.exchange (false)) refLoudness.reset();
    if (refL != nullptr) refLoudness.process (refL, refR, n);
    refConnected.store (refL != nullptr);

    const float mixS = meter.snapshot().lufsS.load (std::memory_order_relaxed);
    const float refS = refL != nullptr ? refLoudness.getShortTerm() : mixscope::kFloorDb;
    refShortLufs.store (refS);

    if (getB (pGainMatch))
    {
        if (mixS > -60.0f && refS > -60.0f)
        {
            const double target = juce::jlimit (-24.0, 24.0, (double) (mixS - refS));
            const double a = 1.0 - std::exp (-(double) n / (sampleRateHz * 1.0));
            matchDb += (target - matchDb) * a;
        }
    }
    else
    {
        matchDb = 0.0;
    }
    const float refGain = (float) matchDb + getF (pRefTrim);
    refGainAppliedDb.store (refGain);

    // ---- monitor output branch ----
    mixscope::MonitorSettings s;
    s.mono = getB (pMono);  s.dim = getB (pDim);  s.mute = getB (pMute);
    s.low = getB (pLow);    s.side = getB (pSide); s.ref = getB (pRef);
    s.lowHz = getF (pLowFreq);
    s.dimDb = kDimDb[juce::jlimit (0, 3, (int) getF (pDimLevel))];
    s.refGainDb = refGain;

    const bool bypass = getB (pRenderSafe) && isNonRealtime();
    renderBypassActive.store (bypass);

    monitor.process (L, R, refL, refR, n, s, bypass);
}

void MixScopeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MixScopeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));

    // Safety: monitor switches never come back "on" when a project is reopened
    for (const auto& id : monitorParamIds())
        if (auto* p = apvts.getParameter (id))
            p->setValueNotifyingHost (0.0f);
}

juce::AudioProcessorEditor* MixScopeAudioProcessor::createEditor()
{
    return new MixScopeAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MixScopeAudioProcessor();
}
