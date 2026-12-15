#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

using Filter = juce::dsp::IIR::Filter<float>;
using Coefs  = juce::dsp::IIR::ArrayCoefficients<float>;

static float db(float d) { return juce::Decibels::decibelsToGain(d); }

static void setup(Filter& f, const std::array<float, 6>& c) { *f.coefficients = c; f.reset(); }

template <size_t N>
static float run(std::array<Filter, N>& chain, float x)
{
    for (auto& f : chain) x = f.processSample(x);
    return x;
}

class Editor : public juce::AudioProcessorEditor
{
public:
    Editor(juce::AudioProcessor& proc, juce::AudioProcessorValueTreeState& state) : AudioProcessorEditor(proc)
    {
        const char* ids[]   = { "input", "blend", "bass", "treble", "comp", "master" };
        const char* names[] = { "INPUT", "B-15 / 360", "BASS", "TREBLE", "COMP BLEND", "MASTER" };
        for (size_t i = 0; i < 6; ++i)
        {
            knobs[i].setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            knobs[i].setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            knobs[i].setPopupDisplayEnabled(true, true, this);
            addAndMakeVisible(knobs[i]);
            labels[i].setText(names[i], juce::dontSendNotification);
            labels[i].setJustificationType(juce::Justification::centred);
            addAndMakeVisible(labels[i]);
            links[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(state, ids[i], knobs[i]);
        }
        setSize(600, 170);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff1c1a18));
        g.setColour(juce::Colour(0xffe8d9b0));
        g.setFont(20.0f);
        g.drawText("BASS BLEND", 0, 8, getWidth(), 28, juce::Justification::centred);
    }

    void resized() override
    {
        for (int i = 0; i < 6; ++i)
        {
            knobs[(size_t) i].setBounds(i * 100 + 10, 45, 80, 80);
            labels[(size_t) i].setBounds(i * 100, 130, 100, 24);
        }
    }

private:
    std::array<juce::Slider, 6> knobs;
    std::array<juce::Label, 6> labels;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 6> links;
};

class BassBlend : public juce::AudioProcessor
{
public:
    BassBlend()
        : AudioProcessor(BusesProperties()
              .withInput("Input", juce::AudioChannelSet::stereo(), true)
              .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          apvts(*this, nullptr, "state", createLayout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout layout;
        auto add = [&](const char* id, const char* name, float lo, float hi, float def)
        {
            layout.add(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID{ id, 1 }, name, juce::NormalisableRange<float>(lo, hi, 0.01f), def));
        };
        add("input",  "Input",         -12.0f, 24.0f, 0.0f);
        add("blend",  "Blend B15-360",   0.0f,  1.0f, 0.5f);
        add("bass",   "Bass",          -12.0f, 12.0f, 0.0f);
        add("treble", "Treble",        -12.0f, 12.0f, 0.0f);
        add("comp",   "Comp Blend",      0.0f,  1.0f, 0.5f);
        add("master", "Master",        -24.0f, 12.0f, 0.0f);
        return layout;
    }

    bool isBusesLayoutSupported(const BusesLayout& l) const override
    {
        const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
        return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
            && (in == out || in == juce::AudioChannelSet::mono());
    }

    void prepareToPlay(double sampleRate, int blockSize) override
    {
        sr = sampleRate;
        const double hi = sampleRate * 4.0;   // nadprobkowanie x4
        maxBlock = juce::jmax(1, blockSize);
        os.initProcessing((size_t) maxBlock);
        os.reset();
        setLatencySamples((int) os.getLatencyInSamples());

        // Kanal 1: B-15 (filtry po nasyceniu)
        setup(b15[0], Coefs::makeHighPass(hi, 35.0f, 0.707f));
        setup(b15[1], Coefs::makeLowShelf(hi, 110.0f, 0.707f, db(5.0f)));
        setup(b15[2], Coefs::makePeakFilter(hi, 80.0f, 1.0f, db(3.0f)));
        setup(b15[3], Coefs::makePeakFilter(hi, 500.0f, 0.7f, db(-5.0f)));
        setup(b15[4], Coefs::makeLowPass(hi, 3500.0f, 0.707f));

        // Kanal 2: styl Acoustic 360
        setup(pre360[0],  Coefs::makeHighPass(hi, 60.0f, 0.707f));
        setup(pre360[1],  Coefs::makePeakFilter(hi, 600.0f, 0.7f, db(6.0f)));
        setup(post360[0], Coefs::makePeakFilter(hi, 250.0f, 1.0f, db(2.0f)));
        setup(post360[1], Coefs::makePeakFilter(hi, 900.0f, 1.2f, db(3.0f)));
        setup(post360[2], Coefs::makeLowPass(hi, 2800.0f, 0.54f));
        setup(post360[3], Coefs::makeLowPass(hi, 2800.0f, 1.31f));

        setup(bassF,   Coefs::makeLowShelf(sr, 100.0f, 0.707f, db(value("bass"))));
        setup(trebleF, Coefs::makeHighShelf(sr, 2000.0f, 0.707f, db(value("treble"))));

        inGain.reset(hi, 0.02);  inGain.setCurrentAndTargetValue(db(value("input")));
        blend.reset(hi, 0.02);   blend.setCurrentAndTargetValue(value("blend"));
        comp.reset(sr, 0.02);    comp.setCurrentAndTargetValue(value("comp"));
        master.reset(sr, 0.02);  master.setCurrentAndTargetValue(db(value("master")));

        // Kompresor: atak 30 ms (przepuszcza uderzenie), powrot 150 ms
        attack  = std::exp(-1.0f / (0.030f * (float) sr));
        release = std::exp(-1.0f / (0.150f * (float) sr));
        env = 0.0f;
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        inGain.setTargetValue(db(value("input")));
        blend.setTargetValue(value("blend"));
        comp.setTargetValue(value("comp"));
        master.setTargetValue(db(value("master")));
        *bassF.coefficients   = Coefs::makeLowShelf(sr, 100.0f, 0.707f, db(value("bass")));
        *trebleF.coefficients = Coefs::makeHighShelf(sr, 2000.0f, 0.707f, db(value("treble")));

        juce::dsp::AudioBlock<float> block(buffer);
        auto mono = block.getSingleChannelBlock(0);
        for (size_t start = 0; start < mono.getNumSamples(); start += (size_t) maxBlock)
        {
            auto part = mono.getSubBlock(start, juce::jmin((size_t) maxBlock, mono.getNumSamples() - start));
            auto up = os.processSamplesUp(part);
            auto* d = up.getChannelPointer(0);
            for (size_t i = 0; i < up.getNumSamples(); ++i)
            {
                const float x = d[i] * inGain.getNextValue();
                d[i] = amp(x, blend.getNextValue());
            }
            os.processSamplesDown(part);
        }

        const float threshold = -24.0f, slope = 1.0f - 1.0f / 6.0f, makeup = 9.0f;
        auto* out = buffer.getWritePointer(0);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float dry = trebleF.processSample(bassF.processSample(out[i]));
            const float level = std::abs(dry);
            env = level + (level > env ? attack : release) * (env - level);
            const float over = juce::jmax(0.0f, juce::Decibels::gainToDecibels(env) - threshold);
            const float wet = std::tanh(dry * db(makeup - over * slope));
            out[i] = (dry + comp.getNextValue() * (wet - dry)) * master.getNextValue();
        }
        for (int ch = 1; ch < getTotalNumOutputChannels(); ++ch)
            buffer.copyFrom(ch, 0, buffer, 0, 0, buffer.getNumSamples());
    }

    juce::AudioProcessorEditor* createEditor() override { return new Editor(*this, apvts); }
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "BassBlend"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void releaseResources() override {}

    void getStateInformation(juce::MemoryBlock& dest) override
    {
        if (auto xml = apvts.copyState().createXml()) copyXmlToBinary(*xml, dest);
    }
    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size)) apvts.replaceState(juce::ValueTree::fromXml(*xml));
    }

    juce::AudioProcessorValueTreeState apvts;

private:
    float value(const char* id) { return apvts.getRawParameterValue(id)->load(); }

    float amp(float x, float mix)
    {
        // B-15: lagodne, asymetryczne nasycenie lampowe
        const float bias = 0.2f, tb = std::tanh(bias);
        float a = (std::tanh(1.2f * x + bias) - tb) / (1.2f * (1.0f - tb * tb));
        a = run(b15, a) * 0.708f;

        // 360: wypchniety srodek -> mocniejsze przesterowanie
        float b = run(pre360, x);
        b = 1.3f * std::tanh(3.0f * b) / 3.0f;
        b = run(post360, b) * 0.631f;

        return a + mix * (b - a);
    }

    juce::dsp::Oversampling<float> os { 1, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true };
    std::array<Filter, 5> b15;
    std::array<Filter, 2> pre360;
    std::array<Filter, 4> post360;
    Filter bassF, trebleF;
    juce::SmoothedValue<float> inGain, blend, comp, master;
    double sr = 44100.0;
    int maxBlock = 512;
    float env = 0.0f, attack = 0.0f, release = 0.0f;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new BassBlend(); }
