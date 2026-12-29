#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
using namespace juce;

struct AeroMax : AudioProcessor
{
    AudioProcessorValueTreeState params;
    dsp::Oversampling<float> os { 2, 2, dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true };
    SmoothedValue<float> juiceS, widthS, outS;
    std::vector<float> delay;
    size_t pos = 0;
    float env = 0, lim = 1, lpS = 0, lpM = 0, atk = 0, rel = 0, limRel = 0, hp = 0;
    int maxBlock = 512;

    AeroMax() : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo())
                                                 .withOutput ("Out", AudioChannelSet::stereo())),
                params (*this, nullptr, "STATE", layout()) {}

    static AudioProcessorValueTreeState::ParameterLayout layout()
    {
        auto p = [] (const char* id, const char* name, float lo, float hi, float def)
        { return std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name,
                                                        NormalisableRange<float> (lo, hi, 0.1f), def); };
        return { p ("juice", "Juice", 0, 100, 35), p ("width", "Width", 0, 100, 30),
                 p ("out", "Output", -12, 0, -0.5f) };
    }
    float get (const char* id) { return params.getRawParameterValue (id)->load(); }

    void prepareToPlay (double sr, int block) override
    {
        maxBlock = jmax (1, block);
        os.initProcessing ((size_t) maxBlock);
        os.reset();
        setLatencySamples (roundToInt (os.getLatencyInSamples()));
        for (auto* s : { &juiceS, &widthS, &outS }) s->reset (sr, 0.05);
        juiceS.setCurrentAndTargetValue (get ("juice") / 100);
        widthS.setCurrentAndTargetValue (get ("width") / 100);
        outS.setCurrentAndTargetValue (Decibels::decibelsToGain (get ("out")));
        delay.assign ((size_t) (sr * 0.012), 0.0f);
        pos = 0; env = lpS = lpM = 0; lim = 1;
        auto coef = [sr] (double seconds) { return (float) std::exp (-1.0 / (sr * seconds)); };
        atk = coef (0.015); rel = coef (0.12); limRel = coef (0.08);
        hp = 1.0f - (float) std::exp (-MathConstants<double>::twoPi * 180.0 / sr);
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainInputChannelSet() == AudioChannelSet::stereo()
            && l.getMainOutputChannelSet() == AudioChannelSet::stereo();
    }

    void processBlock (AudioBuffer<float>& buffer, MidiBuffer&) override
    {
        ScopedNoDenormals noDenormals;
        juiceS.setTargetValue (get ("juice") / 100);
        widthS.setTargetValue (get ("width") / 100);
        outS.setTargetValue (Decibels::decibelsToGain (get ("out")));
        dsp::AudioBlock<float> all (buffer);

        for (int start = 0; start < buffer.getNumSamples(); start += maxBlock)
        {
            const int n = jmin (maxBlock, buffer.getNumSamples() - start);
            auto block = all.getSubBlock ((size_t) start, (size_t) n);

            // 4x oversampled soft saturation
            const float a0 = juiceS.getCurrentValue(), a1 = juiceS.skip (n);
            auto up = os.processSamplesUp (block);
            const auto len = up.getNumSamples();
            for (size_t ch = 0; ch < 2; ++ch)
            {
                auto* d = up.getChannelPointer (ch);
                for (size_t i = 0; i < len; ++i)
                {
                    const float a = a0 + (a1 - a0) * (float) i / (float) len;
                    const float drive = 1.0f + 2.5f * a;
                    d[i] += a * (0.8f * std::tanh (drive * d[i]) / std::tanh (drive) - d[i]);
                }
            }
            os.processSamplesDown (block);

            auto* l = block.getChannelPointer (0);
            auto* r = block.getChannelPointer (1);
            const float juiceStep = (a1 - a0) / (float) n;
            for (int i = 0; i < n; ++i)
            {
                const float a = a0 + juiceStep * (float) i, w = widthS.getNextValue();
                // glue compression with make-up gain
                const float peak = jmax (std::abs (l[i]), std::abs (r[i]));
                env = peak + (peak > env ? atk : rel) * (env - peak);
                const float over = jmax (0.0f, Decibels::gainToDecibels (env) + 18.0f);
                const float g = Decibels::decibelsToGain (a * (8.0f - 0.5f * over));
                float m = 0.5f * (l[i] + r[i]) * g, s = 0.5f * (l[i] - r[i]) * g;
                // widen above ~180 Hz; the added part cancels cleanly in mono
                lpS += hp * (s - lpS);
                lpM += hp * (m - lpM);
                const float late = delay[pos];
                delay[pos] = m - lpM;
                pos = (pos + 1) % delay.size();
                s += w * (s - lpS) + 0.35f * w * late;
                // stereo-linked peak limiter
                float L = m + s, R = m - s;
                const float top = jmax (std::abs (L), std::abs (R));
                const float need = top > 0.98f ? 0.98f / top : 1.0f;
                lim = need < lim ? need : need + limRel * (lim - need);
                const float out = outS.getNextValue() * lim;
                l[i] = L * out;
                r[i] = R * out;
            }
        }
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "AeroMax"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.02; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    void getStateInformation (MemoryBlock& data) override
    {
        if (auto xml = params.copyState().createXml()) copyXmlToBinary (*xml, data);
    }
    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size)) params.replaceState (ValueTree::fromXml (*xml));
    }
};

struct AeroLook : LookAndFeel_V4
{
    void drawRotarySlider (Graphics& g, int x, int y, int w, int h, float v,
                           float from, float to, Slider&) override
    {
        auto b = Rectangle<int> (x, y, w, h).toFloat();
        const float d = jmin (b.getWidth(), b.getHeight()) - 12.0f;
        auto k = b.withSizeKeepingCentre (d, d);
        Path arc;
        arc.addCentredArc (k.getCentreX(), k.getCentreY(), d / 2 + 3, d / 2 + 3, 0, from, from + v * (to - from), true);
        g.setColour (Colour (0xff7ed321));
        g.strokePath (arc, PathStrokeType (5.0f, PathStrokeType::curved, PathStrokeType::rounded));
        k = k.reduced (5);
        g.setGradientFill (ColourGradient (Colour (0xffe9fbff), k.getX(), k.getY(),
                                           Colour (0xff1483d6), k.getX(), k.getBottom(), false));
        g.fillEllipse (k);
        g.setColour (Colours::white.withAlpha (0.65f));
        g.fillEllipse (k.reduced (k.getWidth() * 0.16f, 3).withHeight (k.getHeight() * 0.38f));
        const float ang = from + v * (to - from);
        g.setColour (Colour (0xff06345c));
        g.drawLine ({ k.getCentre(), k.getCentre().getPointOnCircumference (k.getWidth() * 0.42f, ang) }, 4.0f);
    }
};

struct Editor : AudioProcessorEditor
{
    AeroLook look;
    Slider knobs[3];
    std::unique_ptr<SliderParameterAttachment> links[3];

    Editor (AeroMax& p) : AudioProcessorEditor (p)
    {
        const char* ids[] = { "juice", "width", "out" };
        for (int i = 0; i < 3; ++i)
        {
            auto& k = knobs[i];
            k.setLookAndFeel (&look);
            k.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (Slider::TextBoxBelow, false, 70, 20);
            k.setColour (Slider::textBoxTextColourId, Colour (0xff06345c));
            k.setColour (Slider::textBoxBackgroundColourId, Colours::white.withAlpha (0.75f));
            k.setColour (Slider::textBoxOutlineColourId, Colours::white);
            addAndMakeVisible (k);
            links[i] = std::make_unique<SliderParameterAttachment> (*p.params.getParameter (ids[i]), k);
        }
        setSize (480, 300);
    }
    ~Editor() override { for (auto& k : knobs) k.setLookAndFeel (nullptr); }

    void paint (Graphics& g) override
    {
        g.setGradientFill (ColourGradient (Colour (0xff0a6fd1), 0, 0, Colour (0xffc8f1ff), 0, 240, false));
        g.fillAll();
        Path hill;
        hill.startNewSubPath (0, 235);
        hill.cubicTo (130, 170, 280, 280, 480, 205);
        hill.lineTo (480, 300); hill.lineTo (0, 300); hill.closeSubPath();
        g.setGradientFill (ColourGradient (Colour (0xff9be23a), 0, 200, Colour (0xff2f8f1d), 0, 300, false));
        g.fillPath (hill);
        for (auto c : { Rectangle<float> (25, 62, 34, 34), Rectangle<float> (430, 30, 26, 26), Rectangle<float> (398, 250, 40, 40) })
        {
            g.setColour (Colours::white.withAlpha (0.25f)); g.fillEllipse (c);
            g.setColour (Colours::white.withAlpha (0.8f));  g.drawEllipse (c, 1.5f);
            g.fillEllipse (c.reduced (c.getWidth() * 0.32f).translated (-c.getWidth() * 0.15f, -c.getWidth() * 0.15f));
        }
        g.setColour (Colours::white.withAlpha (0.3f));
        g.fillRoundedRectangle (14, 100, 452, 168, 18);
        g.setColour (Colours::white);
        g.setFont (Font (FontOptions ("Trebuchet MS", 38.0f, Font::bold | Font::italic)));
        g.drawText ("AeroMax", 0, 30, 480, 48, Justification::centred);
        g.setColour (Colour (0xff06345c));
        g.setFont (Font (FontOptions ("Trebuchet MS", 17.0f, Font::bold)));
        const char* names[] = { "Juice", "Width", "Output" };
        for (int i = 0; i < 3; ++i) g.drawText (names[i], 20 + i * 150, 106, 140, 22, Justification::centred);
    }
    void resized() override
    {
        for (int i = 0; i < 3; ++i) knobs[i].setBounds (20 + i * 150, 128, 140, 132);
    }
};

AudioProcessorEditor* AeroMax::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AeroMax(); }
