#include "PluginEditor.h"

namespace
{
    namespace C
    {
        const juce::Colour bg       { 0xff14161a };
        const juce::Colour panel    { 0xff1c1f24 };
        const juce::Colour panelEdge{ 0xff2a2e35 };
        const juce::Colour text     { 0xffd8dde3 };
        const juce::Colour dim      { 0xff8a939e };
        const juce::Colour faint    { 0xff4a515b };
        const juce::Colour teal     { 0xff4fd1c5 };
        const juce::Colour green    { 0xff5cb86a };
        const juce::Colour yellow   { 0xffd9c64a };
        const juce::Colour orange   { 0xffe8923a };
        const juce::Colour red      { 0xffe5534b };
        const juce::Colour amber    { 0xfff2b84b };
        const juce::Colour vuFace   { 0xfff1e4c3 };
        const juce::Colour vuInk    { 0xff2b2620 };
    }

    juce::Font fnt (float h, bool bold = false)
    {
        return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
    }
    juce::String U (const char* s) { return juce::String::fromUTF8 (s); }

    juce::String fmtDb (float v, int dec = 1, float floorDb = -99.0f)
    {
        if (v <= floorDb) return U ("−∞");
        return (v > 0.0f ? "+" : "") + juce::String (v, dec);
    }

    // PPM scale: -60..-18 dB uses lower 40 %, -18..+3 dB upper 60 %
    float ppmPos (float db)
    {
        if (db <= -60.0f) return 0.0f;
        if (db <= -18.0f) return 0.4f * (db + 60.0f) / 42.0f;
        return juce::jmin (1.0f, 0.4f + 0.6f * (db + 18.0f) / 21.0f);
    }

    float vuPos (float vu)   // authentic VU scale: linear in voltage, -20..+3 VU
    {
        const float lo = std::pow (10.0f, -20.0f / 20.0f), hi = std::pow (10.0f, 3.0f / 20.0f);
        const float v = std::pow (10.0f, juce::jlimit (-25.0f, 4.0f, vu) / 20.0f);
        return (v - lo) / (hi - lo);
    }
}

//==============================================================================
SettingsPanel::SettingsPanel (juce::AudioProcessorValueTreeState& state, std::function<void()> onClose)
    : apvts (state)
{
    labels = { U ("0 VU reference (dBFS)"), U ("Peak hold"), U ("Peak release (dB/s)"),
               U ("Clip / over ceiling (dBFS)"), U ("Korelace"), U ("DIM útlum") };

    for (auto* s : { &vuRef, &release, &ceiling }) setupSlider (*s);
    aVuRef   = std::make_unique<SA> (apvts, PID::vuRef, vuRef);
    aRelease = std::make_unique<SA> (apvts, PID::peakRelease, release);
    aCeiling = std::make_unique<SA> (apvts, PID::ceiling, ceiling);

    setupCombo (hold, PID::peakHold);
    setupCombo (corrMode, PID::corrMode);
    setupCombo (dimLevel, PID::dimLevel);
    aHold = std::make_unique<CA> (apvts, PID::peakHold, hold);
    aCorr = std::make_unique<CA> (apvts, PID::corrMode, corrMode);
    aDim  = std::make_unique<CA> (apvts, PID::dimLevel, dimLevel);

    renderSafe.setButtonText (U ("Při exportu (offline render) monitor sekci obejít"));
    renderSafe.setColour (juce::ToggleButton::textColourId, C::text);
    renderSafe.setColour (juce::ToggleButton::tickColourId, C::teal);
    addAndMakeVisible (renderSafe);
    aRender = std::make_unique<BA> (apvts, PID::renderSafe, renderSafe);

    closeBtn.onClick = std::move (onClose);
    addAndMakeVisible (closeBtn);
}

void SettingsPanel::setupSlider (juce::Slider& s)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 20);
    s.setColour (juce::Slider::trackColourId, C::teal.withAlpha (0.6f));
    s.setColour (juce::Slider::thumbColourId, C::teal);
    s.setColour (juce::Slider::textBoxOutlineColourId, C::panelEdge);
    addAndMakeVisible (s);
}

void SettingsPanel::setupCombo (juce::ComboBox& c, const char* paramId)
{
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (paramId)))
        c.addItemList (p->choices, 1);
    addAndMakeVisible (c);
}

void SettingsPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xf0181b20));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (C::teal.withAlpha (0.5f));
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);

    g.setColour (C::text);
    g.setFont (fnt (14.0f, true));
    g.drawText (U ("NASTAVENÍ"), 14, 8, 200, 20, juce::Justification::centredLeft);

    g.setFont (fnt (12.5f));
    g.setColour (C::dim);
    for (int i = 0; i < labels.size(); ++i)
        g.drawText (labels[i], 14, 40 + i * 34, 150, 24, juce::Justification::centredLeft);
}

void SettingsPanel::resized()
{
    const int x = 168, w = getWidth() - x - 14;
    juce::Component* rows[] = { &vuRef, &hold, &release, &ceiling, &corrMode, &dimLevel };
    for (int i = 0; i < 6; ++i)
        rows[i]->setBounds (x, 40 + i * 34, w, 24);
    renderSafe.setBounds (10, 40 + 6 * 34, getWidth() - 20, 24);
    closeBtn.setBounds (getWidth() - 74, getHeight() - 34, 60, 24);
}

//==============================================================================
MixScopeAudioProcessorEditor::MixScopeAudioProcessorEditor (MixScopeAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p),
      settingsPanel (p.apvts, [this] { settingsPanel.setVisible (false); })
{
    setLookAndFeel (&lnf);
    auto& lf = lnf;
    lf.setColour (juce::ComboBox::backgroundColourId, C::panel);
    lf.setColour (juce::ComboBox::outlineColourId, C::panelEdge);
    lf.setColour (juce::ComboBox::textColourId, C::text);
    lf.setColour (juce::PopupMenu::backgroundColourId, C::panel);
    lf.setColour (juce::Slider::textBoxTextColourId, C::text);

    auto setupToggle = [this] (juce::TextButton& b, juce::Colour on)
    {
        b.setClickingTogglesState (true);
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff262a31));
        b.setColour (juce::TextButton::buttonOnColourId, on);
        b.setColour (juce::TextButton::textColourOffId, C::text);
        b.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        addAndMakeVisible (b);
    };
    setupToggle (monoBtn, C::teal);
    setupToggle (dimBtn, C::amber);
    setupToggle (muteBtn, C::red);
    setupToggle (lowBtn, C::orange);
    setupToggle (sideBtn, C::orange);
    setupToggle (refBtn, juce::Colour (0xff8fa8ff));
    setupToggle (matchBtn, juce::Colour (0xff8fa8ff));

    auto& s = proc.apvts;
    aMono  = std::make_unique<BA> (s, PID::mono, monoBtn);
    aDim   = std::make_unique<BA> (s, PID::dim, dimBtn);
    aMute  = std::make_unique<BA> (s, PID::mute, muteBtn);
    aLow   = std::make_unique<BA> (s, PID::lowSolo, lowBtn);
    aSide  = std::make_unique<BA> (s, PID::sideSolo, sideBtn);
    aRef   = std::make_unique<BA> (s, PID::ref, refBtn);
    aMatch = std::make_unique<BA> (s, PID::gainMatch, matchBtn);

    monoBtn.setTooltip ("Mono sum (L+R)/2");
    lowBtn.setTooltip ("Low-end check: poslech pod nastavenou frekvenci");
    sideBtn.setTooltip ("Side only: poslech rozdílu (L-R)/2");
    refBtn.setTooltip ("Reference A/B: poslech sidechain vstupu 'Reference'");
    matchBtn.setTooltip ("Gain match referencí podle short-term LUFS");

    for (auto* sl : { &lowFreqSlider, &refTrimSlider })
    {
        sl->setSliderStyle (juce::Slider::LinearHorizontal);
        sl->setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 20);
        sl->setColour (juce::Slider::trackColourId, C::faint);
        sl->setColour (juce::Slider::thumbColourId, C::text);
        sl->setColour (juce::Slider::textBoxOutlineColourId, C::panelEdge);
        addAndMakeVisible (*sl);
    }
    aLowFreq = std::make_unique<SA> (s, PID::lowFreq, lowFreqSlider);
    aRefTrim = std::make_unique<SA> (s, PID::refTrim, refTrimSlider);
    lowFreqSlider.setTextValueSuffix (" Hz");
    refTrimSlider.setTextValueSuffix (" dB");

    for (auto* b : { &settingsBtn, &resetLoudBtn })
    {
        b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff262a31));
        b->setColour (juce::TextButton::textColourOffId, C::dim);
        addAndMakeVisible (*b);
    }
    settingsBtn.onClick = [this] { settingsPanel.setVisible (! settingsPanel.isVisible()); settingsPanel.toFront (false); };
    resetLoudBtn.onClick = [this] { proc.requestLoudnessReset(); };
    resetLoudBtn.setTooltip ("Reset Integrated / LRA");

    addChildComponent (settingsPanel);

    gonioImage = juce::Image (juce::Image::ARGB, kGonioSize, kGonioSize, true);
    gonioAccum.assign ((size_t) (kGonioSize * kGonioSize), 0.0f);
    fifoBuf.assign ((size_t) mixscope::GonioFifo::kSize * 2, 0.0f);

    setSize (1040, 640);
    startTimerHz (30);
}

MixScopeAudioProcessorEditor::~MixScopeAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

bool MixScopeAudioProcessorEditor::param (const char* id) const
{
    return proc.apvts.getRawParameterValue (id)->load() > 0.5f;
}

juce::StringArray MixScopeAudioProcessorEditor::activeMonitorFunctions() const
{
    juce::StringArray a;
    if (param (PID::mute))     a.add ("MUTE");
    if (param (PID::dim))      a.add ("DIM");
    if (param (PID::mono))     a.add ("MONO");
    if (param (PID::lowSolo))  a.add ("LOW");
    if (param (PID::sideSolo)) a.add ("SIDE");
    if (param (PID::ref))      a.add ("REF");
    return a;
}

//==============================================================================
void MixScopeAudioProcessorEditor::resized()
{
    rLoudPanel   = { 10, 48, 520, 470 };
    rStereoPanel = { 540, 48, 490, 470 };
    rMonPanel    = { 10, 526, 1020, 104 };

    rVuL  = { 22, 78, 246, 150 };
    rVuR  = { 276, 78, 246, 150 };
    rPpm  = { 22, 240, 240, 268 };
    rLoud = { 272, 240, 250, 268 };

    rGonio = { 552, 78, kGonioSize, kGonioSize };
    rStats = { 814, 78, 206, kGonioSize };
    rBars  = { 552, 340, 468, 168 };

    const int by = 552, bh = 48, bw = 84;
    monoBtn.setBounds (24, by, bw, bh);
    dimBtn.setBounds  (114, by, bw, bh);
    muteBtn.setBounds (204, by, bw, bh);

    lowBtn.setBounds  (318, by, bw, bh);
    sideBtn.setBounds (408, by, bw, bh);
    lowFreqSlider.setBounds (498, by + 12, 170, 24);

    refBtn.setBounds   (690, by, bw, bh);
    matchBtn.setBounds (780, by, bw, bh);
    refTrimSlider.setBounds (870, by + 12, 150, 24);

    rMonStatus = { 24, 604, 996, 20 };

    settingsBtn.setBounds (940, 10, 90, 24);
    resetLoudBtn.setBounds (rLoud.getRight() - 64, rLoud.getBottom() - 24, 64, 22);
    settingsPanel.setBounds (660, 42, 370, 300);
}

void MixScopeAudioProcessorEditor::mouseDown (const juce::MouseEvent& e)
{
    if (rPpm.contains (e.getPosition()))
        proc.getMeter().requestPeakReset();
}

//==============================================================================
void MixScopeAudioProcessorEditor::timerCallback()
{
    updateGonio();

    const auto& s = proc.getMeter().snapshot();
    const float k = 0.35f;
    corrDisp  += (s.correlation.load() - corrDisp) * k;
    balDisp   += (s.balance.load() - balDisp) * k;
    widthDisp += (s.width.load() - widthDisp) * k;

    repaint();
}

void MixScopeAudioProcessorEditor::updateGonio()
{
    const int n = proc.getMeter().gonio().pop (fifoBuf.data(), (int) mixscope::GonioFifo::kSize);

    for (auto& v : gonioAccum) v *= 0.80f;

    if (n > 0)
    {
        double ms = 0;
        for (int i = 0; i < n; ++i)
            ms += 0.5 * ((double) fifoBuf[(size_t) (2 * i)] * fifoBuf[(size_t) (2 * i)]
                       + (double) fifoBuf[(size_t) (2 * i + 1)] * fifoBuf[(size_t) (2 * i + 1)]);
        const float rms = (float) std::sqrt (ms / n);
        if (rms > 1.0e-4f)
        {
            const float target = juce::jlimit (1.0f, 16.0f, 0.22f / rms);
            gonioScale += (target - gonioScale) * 0.08f;
        }

        const float half = kGonioSize * 0.5f - 2.0f;
        const float c = kGonioSize * 0.5f;
        const float k = 0.70710678f * gonioScale * half;
        const float add = juce::jlimit (0.05f, 0.5f, 600.0f / (float) n);
        for (int i = 0; i < n; ++i)
        {
            const float l = fifoBuf[(size_t) (2 * i)], r = fifoBuf[(size_t) (2 * i + 1)];
            const int x = (int) (c + (r - l) * k);
            const int y = (int) (c - (l + r) * k);
            if (x >= 0 && y >= 0 && x < kGonioSize && y < kGonioSize)
            {
                auto& a = gonioAccum[(size_t) (y * kGonioSize + x)];
                a = juce::jmin (1.5f, a + add);
            }
        }
    }

    juce::Image::BitmapData bd (gonioImage, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < kGonioSize; ++y)
        for (int x = 0; x < kGonioSize; ++x)
        {
            const float v = gonioAccum[(size_t) (y * kGonioSize + x)];
            const float a = juce::jmin (1.0f, v);
            const float w = juce::jlimit (0.0f, 1.0f, v - 0.7f);   // hot spots turn white
            bd.setPixelColour (x, y, juce::Colour::fromFloatRGBA (0.31f + 0.69f * w, 0.82f + 0.18f * w, 0.77f + 0.23f * w, a));
        }
}

//==============================================================================
void MixScopeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (C::bg);
    drawHeader (g);

    drawPanel (g, rLoudPanel, U ("HLASITOST  ·  VU  ·  PPM  ·  LUFS"));
    drawPanel (g, rStereoPanel, U ("STEREO & FÁZE"));
    drawPanel (g, rMonPanel, U ("MONITOR (jen poslech)"));

    const auto& s = proc.getMeter().snapshot();
    drawVU (g, rVuL, s.vu[0].load(), "L");
    drawVU (g, rVuR, s.vu[1].load(), "R");
    drawPPM (g, rPpm);
    drawLoudness (g, rLoud);
    drawGonio (g, rGonio);
    drawStereoStats (g, rStats);
    drawStereoBars (g, rBars);
    drawMonitorStatus (g, rMonStatus);

    // panel separators in monitor strip
    g.setColour (C::panelEdge);
    g.drawVerticalLine (304, 552.0f, 600.0f);
    g.drawVerticalLine (678, 552.0f, 600.0f);

    // amber frame while any monitor function changes the output
    if (! activeMonitorFunctions().isEmpty() && ! proc.renderBypassActive.load())
    {
        g.setColour (C::amber);
        g.drawRect (getLocalBounds(), 3);
    }
}

void MixScopeAudioProcessorEditor::drawHeader (juce::Graphics& g)
{
    g.setColour (C::text);
    g.setFont (fnt (19.0f, true));
    g.drawText ("MIXSCOPE", 16, 8, 120, 26, juce::Justification::centredLeft);
    g.setColour (C::teal);
    g.setFont (fnt (19.0f));
    g.drawText ("MONITOR", 124, 8, 100, 26, juce::Justification::centredLeft);

    const auto active = activeMonitorFunctions();
    juce::Rectangle<int> banner (330, 9, 590, 24);

    if (proc.renderBypassActive.load())
    {
        g.setColour (C::teal.withAlpha (0.18f));
        g.fillRoundedRectangle (banner.toFloat(), 5.0f);
        g.setColour (C::teal);
        g.setFont (fnt (13.0f, true));
        g.drawText (U ("RENDER — monitor sekce obejita, export je čistý"), banner, juce::Justification::centred);
    }
    else if (! active.isEmpty())
    {
        g.setColour (C::amber.withAlpha (0.2f));
        g.fillRoundedRectangle (banner.toFloat(), 5.0f);
        g.setColour (C::amber);
        g.setFont (fnt (13.0f, true));
        g.drawText (U ("MONITOR AKTIVNÍ: ") + active.joinIntoString (" · ")
                        + (param (PID::renderSafe) ? U ("  (při offline exportu se obejde)") : U ("  — POZOR NA EXPORT!")),
                    banner, juce::Justification::centred);
    }
    else
    {
        g.setColour (C::faint);
        g.setFont (fnt (12.0f));
        g.drawText (U ("výstup = vstup (bit-transparentní)  ·  latence 0 vzorků"), banner, juce::Justification::centred);
    }
}

void MixScopeAudioProcessorEditor::drawPanel (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
{
    g.setColour (C::panel);
    g.fillRoundedRectangle (r.toFloat(), 8.0f);
    g.setColour (C::panelEdge);
    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 8.0f, 1.0f);
    g.setColour (C::dim);
    g.setFont (fnt (11.5f, true));
    g.drawText (title, r.getX() + 12, r.getY() + 6, r.getWidth() - 24, 18, juce::Justification::centredLeft);
}

//==============================================================================
void MixScopeAudioProcessorEditor::drawVU (juce::Graphics& g, juce::Rectangle<int> area, float vuDb, const juce::String& label)
{
    auto r = area.toFloat();
    g.setColour (C::vuFace);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (juce::Colour (0xff0d0e10));
    g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.5f);

    const float cx = r.getCentreX();
    const float cy = r.getBottom() + 34.0f;               // pivot below the face
    const float rad = r.getHeight() + 2.0f;
    const float a0 = juce::degreesToRadians (-46.0f), a1 = juce::degreesToRadians (46.0f);
    auto angleFor = [&] (float vu) { return a0 + (a1 - a0) * vuPos (vu); };
    auto pt = [&] (float ang, float rr) { return juce::Point<float> (cx + rr * std::sin (ang), cy - rr * std::cos (ang)); };

    g.saveState();
    g.reduceClipRegion (area.reduced (2));

    // scale arc: black up to 0 VU, red above
    juce::Path arcBlack, arcRed;
    arcBlack.addCentredArc (cx, cy, rad - 30, rad - 30, 0.0f, a0, angleFor (0.0f), true);
    arcRed.addCentredArc (cx, cy, rad - 30, rad - 30, 0.0f, angleFor (0.0f), a1, true);
    g.setColour (C::vuInk);
    g.strokePath (arcBlack, juce::PathStrokeType (1.5f));
    g.setColour (juce::Colour (0xffc0392b));
    g.strokePath (arcRed, juce::PathStrokeType (5.0f));

    const float marks[] = { -20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3 };
    g.setFont (fnt (11.0f, true));
    for (float m : marks)
    {
        const float ang = angleFor (m);
        const bool major = (m == -20 || m == -10 || m == -7 || m == -5 || m == -3 || m == 0 || m == 3);
        g.setColour (m > 0 ? juce::Colour (0xffc0392b) : C::vuInk);
        g.drawLine (juce::Line<float> (pt (ang, rad - 30), pt (ang, rad - (major ? 40.0f : 36.0f))), 1.3f);
        if (major || m == -2 || m == -1 || m == 1 || m == 2)
        {
            const auto p = pt (ang, rad - 19);
            const juce::String t = m > 0 ? "+" + juce::String ((int) m) : juce::String ((int) std::abs (m));
            g.drawText (t, juce::Rectangle<float> (24, 14).withCentre (p), juce::Justification::centred);
        }
    }

    g.setColour (C::vuInk);
    g.setFont (fnt (20.0f, true));
    g.drawText ("VU", juce::Rectangle<float> (60, 24).withCentre ({ cx, r.getBottom() - 44 }), juce::Justification::centred);
    g.setFont (fnt (12.0f, true));
    g.drawText (label, (int) r.getX() + 8, (int) r.getY() + 6, 20, 16, juce::Justification::centredLeft);

    // needle
    const float ang = angleFor (vuDb);
    g.setColour (juce::Colour (0xff111111));
    g.drawLine (juce::Line<float> (pt (ang, 30.0f), pt (ang, rad - 24)), 1.6f);
    g.restoreState();

    // pivot cover + digital readout
    g.setColour (juce::Colour (0xff2a2622));
    g.fillRoundedRectangle (r.getX() + 1, r.getBottom() - 22, r.getWidth() - 2, 21, 5.0f);
    g.setColour (vuDb > 0.0f ? C::amber : C::text);
    g.setFont (fnt (12.5f, true));
    g.drawText (fmtDb (vuDb, 1, -40.0f) + " VU", area.withTop (area.getBottom() - 22), juce::Justification::centred);
}

void MixScopeAudioProcessorEditor::drawPPM (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto& s = proc.getMeter().snapshot();
    const int top = area.getY() + 24, bottom = area.getBottom() - 6;
    const int scaleX = area.getX(), barW = 34;
    const int xL = scaleX + 34, xR = xL + barW + 6;
    const float h = (float) (bottom - top);
    auto yFor = [&] (float db) { return (float) bottom - h * ppmPos (db); };

    // scale
    g.setFont (fnt (10.5f));
    for (float m : { 3.0f, 0.0f, -3.0f, -6.0f, -9.0f, -12.0f, -18.0f, -30.0f, -40.0f, -60.0f })
    {
        const float y = yFor (m);
        g.setColour (C::faint);
        g.drawHorizontalLine ((int) y, (float) xL - 4, (float) xR + barW + 2);
        g.setColour (m >= 0 ? C::red : C::dim);
        g.drawText (m > 0 ? "+" + juce::String ((int) m) : juce::String ((int) m),
                    scaleX, (int) y - 7, 28, 14, juce::Justification::centredRight);
    }

    const float ceil = proc.apvts.getRawParameterValue (PID::ceiling)->load();

    auto drawBar = [&] (int x, int c)
    {
        g.setColour (juce::Colour (0xff101215));
        g.fillRect (x, top, barW, bottom - top);

        const float lvl = s.peak[c].load();
        const float yTop = yFor (lvl);
        struct Seg { float from, to; juce::Colour col; };
        const Seg segs[] = { { -200, -18, C::green }, { -18, -6, C::yellow }, { -6, 0, C::orange }, { 0, 10, C::red } };
        for (auto& sg : segs)
        {
            const float y0 = yFor (sg.from), y1 = juce::jmax (yFor (sg.to), yTop);
            if (y1 < y0) { g.setColour (sg.col); g.fillRect ((float) x + 1, y1, (float) barW - 2, y0 - y1); }
        }
        // RMS overlay (darker inner bar)
        const float yr = yFor (s.rms[c].load());
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRect ((float) x + barW * 0.35f, yr, barW * 0.3f, (float) bottom - yr);

        // peak hold
        const float hy = yFor (s.hold[c].load());
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.fillRect ((float) x + 1, hy - 1.0f, (float) barW - 2, 2.0f);
        // true peak marker
        const float ty = yFor (s.truePeak[c].load());
        g.setColour (C::teal);
        g.fillRect ((float) x + 1, ty - 0.5f, (float) barW - 2, 1.0f);

        // clip LED
        const bool clip = s.clip[c].load();
        g.setColour (clip ? C::red : juce::Colour (0xff3a1d1d));
        g.fillRoundedRectangle ((float) x, (float) area.getY(), (float) barW, 16.0f, 3.0f);
        g.setColour (clip ? juce::Colours::white : C::faint);
        g.setFont (fnt (10.0f, true));
        g.drawText (c == 0 ? "L" : "R", x, area.getY(), barW, 16, juce::Justification::centred);
    };
    drawBar (xL, 0);
    drawBar (xR, 1);

    // ceiling line
    g.setColour (C::red.withAlpha (0.6f));
    g.drawHorizontalLine ((int) yFor (ceil), (float) xL, (float) xR + barW);

    // readouts
    const int rx = xR + barW + 14, rw = area.getRight() - rx;
    auto row = [&] (int y, const juce::String& lbl, const juce::String& val, juce::Colour col)
    {
        g.setColour (C::dim);  g.setFont (fnt (10.5f, true));
        g.drawText (lbl, rx, y, rw, 14, juce::Justification::centredLeft);
        g.setColour (col);     g.setFont (fnt (15.0f, true));
        g.drawText (val, rx, y + 13, rw, 20, juce::Justification::centredLeft);
    };
    const float mxL = s.maxPeak[0].load(), mxR = s.maxPeak[1].load(), tpm = s.truePeakMax.load();
    row (area.getY(),       "PEAK MAX L", fmtDb (mxL) + " dB", s.clip[0].load() ? C::red : C::text);
    row (area.getY() + 40,  "PEAK MAX R", fmtDb (mxR) + " dB", s.clip[1].load() ? C::red : C::text);
    row (area.getY() + 80,  "TRUE PEAK MAX", fmtDb (tpm) + " dBTP", s.truePeakOver.load() ? C::red : C::text);
    row (area.getY() + 120, "PEAK  L / R", fmtDb (s.peak[0].load()) + " / " + fmtDb (s.peak[1].load()), C::text);
    row (area.getY() + 160, "RMS  L / R", fmtDb (s.rms[0].load()) + " / " + fmtDb (s.rms[1].load()), C::text);

    g.setColour (C::faint);
    g.setFont (fnt (10.0f));
    g.drawFittedText (U ("klik = reset\nbílá hold · tyrkys TP"),
                      rx, area.getBottom() - 30, rw, 28, juce::Justification::bottomLeft, 2);
}

void MixScopeAudioProcessorEditor::drawLoudness (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto& s = proc.getMeter().snapshot();
    g.setColour (juce::Colour (0xff17191d));
    g.fillRoundedRectangle (area.toFloat(), 6.0f);

    auto line = [&] (int y, const juce::String& lbl, const juce::String& val, const juce::String& unit,
                     juce::Colour col, float size)
    {
        g.setColour (C::dim); g.setFont (fnt (11.0f, true));
        g.drawText (lbl, area.getX() + 12, y, 120, (int) size + 4, juce::Justification::centredLeft);
        g.setColour (col); g.setFont (fnt (size, true));
        g.drawText (val, area.getX() + 110, y, 90, (int) size + 4, juce::Justification::centredRight);
        g.setColour (C::dim); g.setFont (fnt (11.0f));
        g.drawText (unit, area.getX() + 204, y, 44, (int) size + 4, juce::Justification::centredLeft);
    };

    const float I = s.lufsI.load();
    const bool hasI = I > -70.0f;
    int y = area.getY() + 8;
    line (y, "MOMENTARY", fmtDb (s.lufsM.load(), 1, -70.0f), "LUFS", C::text, 18.0f);   y += 28;
    line (y, "SHORT-TERM", fmtDb (s.lufsS.load(), 1, -70.0f), "LUFS", C::text, 18.0f);  y += 30;
    line (y, "INTEGRATED", hasI ? juce::String (I, 1) : U ("—"), "LUFS", C::teal, 26.0f); y += 38;
    line (y, "LRA", hasI ? juce::String (s.lra.load(), 1) : U ("—"), "LU", C::text, 16.0f); y += 26;
    line (y, "PLR", hasI ? juce::String (s.plr.load(), 1) : U ("—"), "dB", C::text, 16.0f); y += 26;

    // crest factor with "dynamics" bar
    const float cr = s.crest.load();
    line (y, "CREST (3 s)", juce::String (cr, 1), "dB", cr < 6.0f ? C::amber : C::text, 16.0f); y += 26;
    {
        auto bar = juce::Rectangle<float> ((float) area.getX() + 12, (float) y, (float) area.getWidth() - 24, 8.0f);
        g.setColour (juce::Colour (0xff101215)); g.fillRoundedRectangle (bar, 3.0f);
        const float f = juce::jlimit (0.0f, 1.0f, cr / 20.0f);
        g.setColour (cr < 6.0f ? C::amber : (cr < 9.0f ? C::yellow : C::green));
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * f), 3.0f);
        g.setColour (C::faint); g.setFont (fnt (9.5f));
        g.drawText (U ("zploštělé"), bar.translated (0, 9).withHeight (12).toNearestInt(), juce::Justification::centredLeft);
        g.drawText (U ("dynamické"), bar.translated (0, 9).withHeight (12).toNearestInt(), juce::Justification::centredRight);
    }
}

//==============================================================================
void MixScopeAudioProcessorEditor::drawGonio (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (juce::Colour (0xff0e1013));
    g.fillRect (r);

    const auto c = r.getCentre().toFloat();
    const float h = r.getWidth() * 0.5f;
    g.setColour (C::faint.withAlpha (0.6f));
    g.drawLine (c.x, (float) r.getY(), c.x, (float) r.getBottom(), 1.0f);              // M
    g.drawLine ((float) r.getX(), c.y, (float) r.getRight(), c.y, 1.0f);                // S
    g.setColour (C::faint.withAlpha (0.35f));
    g.drawLine (c.x - h, c.y - h, c.x + h, c.y + h, 1.0f);                              // L axis
    g.drawLine (c.x + h, c.y - h, c.x - h, c.y + h, 1.0f);                              // R axis
    g.drawEllipse (r.toFloat().reduced (h * 0.5f), 1.0f);

    g.drawImageAt (gonioImage, r.getX(), r.getY());

    g.setColour (C::dim);
    g.setFont (fnt (11.0f, true));
    g.drawText ("M", (int) c.x - 10, r.getY() + 2, 20, 14, juce::Justification::centred);
    g.drawText ("L", r.getX() + 4, r.getY() + 2, 14, 14, juce::Justification::centred);
    g.drawText ("R", r.getRight() - 18, r.getY() + 2, 14, 14, juce::Justification::centred);
    g.drawText ("+S", r.getX() + 2, (int) c.y - 16, 22, 14, juce::Justification::centredLeft);
    g.drawText ("-S", r.getRight() - 24, (int) c.y - 16, 22, 14, juce::Justification::centredRight);
    g.setColour (C::faint);
    g.setFont (fnt (10.0f));
    g.drawText ("x" + juce::String (gonioScale, 1), r.getRight() - 40, r.getBottom() - 16, 36, 14, juce::Justification::centredRight);
}

void MixScopeAudioProcessorEditor::drawStereoStats (juce::Graphics& g, juce::Rectangle<int> r)
{
    const auto& s = proc.getMeter().snapshot();
    const bool valid = s.correlationValid.load();

    g.setColour (C::dim); g.setFont (fnt (11.0f, true));
    g.drawText ("KORELACE", r.getX(), r.getY(), r.getWidth(), 16, juce::Justification::centredLeft);
    const juce::Colour cc = ! valid ? C::faint : (corrDisp < 0.0f ? C::red : (corrDisp < 0.3f ? C::yellow : C::green));
    g.setColour (cc); g.setFont (fnt (38.0f, true));
    g.drawText ((corrDisp >= 0 ? "+" : "") + juce::String (corrDisp, 2), r.getX(), r.getY() + 16, r.getWidth(), 44, juce::Justification::centredLeft);

    // balance in dB from energy ratio
    const float b = juce::jlimit (-0.999f, 0.999f, balDisp);
    const float balDb = 10.0f * std::log10 ((1.0f + b) / (1.0f - b));
    juce::String balTxt = std::abs (balDb) < 0.1f ? U ("střed") : (balDb < 0 ? "L " : "R ") + juce::String (std::abs (balDb), 1) + " dB";

    int y = r.getY() + 72;
    auto kv = [&] (const juce::String& k, const juce::String& v, juce::Colour col)
    {
        g.setColour (C::dim); g.setFont (fnt (11.0f, true));
        g.drawText (k, r.getX(), y, r.getWidth(), 14, juce::Justification::centredLeft);
        g.setColour (col); g.setFont (fnt (18.0f, true));
        g.drawText (v, r.getX(), y + 14, r.getWidth(), 22, juce::Justification::centredLeft);
        y += 44;
    };
    kv ("BALANCE (L/R energie)", valid ? balTxt : U ("—"), valid && std::abs (balDb) > 1.5f ? C::amber : C::text);
    kv (U ("ŠÍŘE (Side / M+S)"), valid ? juce::String (juce::roundToInt (widthDisp * 100.0f)) + " %" : U ("—"),
        widthDisp > 0.6f ? C::amber : C::text);

    // status message
    juce::String msg; juce::Colour col;
    if (! valid)                         { msg = U ("Ticho / signál pod −70 dBFS"); col = C::faint; }
    else if (s.phaseWarning.load())      { msg = U ("FÁZE: korelace dlouho < 0\nriziko úbytku v mono!"); col = C::red; }
    else if (corrDisp < 0.2f)            { msg = U ("Velmi široké — ověř v MONO"); col = C::amber; }
    else                                 { msg = U ("Mono kompatibilita OK"); col = C::green; }
    g.setColour (col.withAlpha (0.12f));
    g.fillRoundedRectangle ((float) r.getX(), (float) y + 4, (float) r.getWidth(), 42.0f, 5.0f);
    g.setColour (col); g.setFont (fnt (12.0f, true));
    g.drawFittedText (msg, r.getX() + 8, y + 4, r.getWidth() - 16, 42, juce::Justification::centredLeft, 2);
}

void MixScopeAudioProcessorEditor::drawStereoBars (juce::Graphics& g, juce::Rectangle<int> r)
{
    const bool valid = proc.getMeter().snapshot().correlationValid.load();

    auto bipolar = [&] (int y, const juce::String& title, float v, const juce::String& lo, const juce::String& hi,
                        juce::Colour col, bool fromCentre)
    {
        g.setColour (C::dim); g.setFont (fnt (11.0f, true));
        g.drawText (title, r.getX(), y, r.getWidth(), 14, juce::Justification::centredLeft);
        auto bar = juce::Rectangle<float> ((float) r.getX(), (float) y + 18, (float) r.getWidth(), 16.0f);
        g.setColour (juce::Colour (0xff101215)); g.fillRoundedRectangle (bar, 4.0f);

        const float cx = bar.getCentreX();
        const float x = fromCentre ? cx + v * bar.getWidth() * 0.5f : bar.getX() + v * bar.getWidth();
        g.setColour (valid ? col : C::faint);
        if (fromCentre)
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (cx, x), bar.getY() + 2, juce::jmax (cx, x), bar.getBottom() - 2));
        else
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (bar.getX() + 2, bar.getY() + 2, x, bar.getBottom() - 2));

        g.setColour (C::faint);
        for (int i = 1; i < 4; ++i) g.drawVerticalLine ((int) (bar.getX() + bar.getWidth() * i / 4.0f), bar.getY(), bar.getBottom());
        g.setColour (C::text);
        g.fillRect (x - 1.0f, bar.getY() - 2, 2.0f, bar.getHeight() + 4);

        g.setColour (C::faint); g.setFont (fnt (10.0f));
        g.drawText (lo, (int) bar.getX(), (int) bar.getBottom() + 1, 120, 12, juce::Justification::centredLeft);
        g.drawText (hi, (int) bar.getRight() - 120, (int) bar.getBottom() + 1, 120, 12, juce::Justification::centredRight);
    };

    const juce::Colour corrCol = corrDisp < 0.0f ? C::red : (corrDisp < 0.3f ? C::yellow : C::green);
    bipolar (r.getY(),       U ("KORELACE  −1 … +1"), corrDisp, U ("−1 protifáze"), "+1 mono", corrCol, true);
    bipolar (r.getY() + 56,  "BALANCE  L … R", balDisp, "L", "R", C::teal, true);
    bipolar (r.getY() + 112, U ("STEREO ŠÍŘE"), widthDisp, "mono", "jen side", widthDisp > 0.6f ? C::amber : C::teal, false);
}

void MixScopeAudioProcessorEditor::drawMonitorStatus (juce::Graphics& g, juce::Rectangle<int> r)
{
    juce::String ref;
    if (! proc.refConnected.load())
        ref = U ("REF: sidechain 'Reference' není připojen (Studio One: Sidechain → pošli referenční stopu)");
    else
    {
        const float rs = proc.refShortLufs.load();
        ref = "REF: " + (rs > -70.0f ? juce::String (rs, 1) + " LUFS S" : U ("bez signálu"))
            + U ("  ·  aplikovaný gain ") + fmtDb (proc.refGainAppliedDb.load()) + " dB"
            + (param (PID::gainMatch) ? U (" (match)") : "");
    }
    g.setColour (C::dim);
    g.setFont (fnt (11.5f));
    g.drawText (U ("DIM ") + proc.apvts.getParameter (PID::dimLevel)->getCurrentValueAsText()
                    + U ("  ·  meterování vždy z mixu (před monitor sekcí)"),
                r.removeFromLeft (420), juce::Justification::centredLeft);
    g.drawText (ref, r, juce::Justification::centredRight);
}
