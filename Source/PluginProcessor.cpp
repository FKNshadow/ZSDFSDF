#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

// MiniFx: Distortion -> Delay -> Reverb -> Output gain
class MiniFx : public juce::AudioProcessor
{
public:
    MiniFx()
        : AudioProcessor(BusesProperties()
                             .withInput("Input", juce::AudioChannelSet::stereo(), true)
                             .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          apvts(*this, nullptr, "STATE", createLayout())
    {
    }

    const juce::String getName() const override { return "MiniFx"; }

    void prepareToPlay(double sr, int blockSize) override
    {
        sampleRate = sr;
        juce::dsp::ProcessSpec spec{ sr, (juce::uint32) blockSize, 2 };
        delay.prepare(spec);
        delay.reset();
        reverb.prepare(spec);
        reverb.reset();
        smoothDelay.reset(sr, 0.05);
        smoothDelay.setCurrentAndTargetValue(0.3f * (float) sr);
    }

    void releaseResources() override {}

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        return layouts.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
            && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;

        const float drive    = get("drive");
        const float distMix  = get("dist_mix");
        const float delayMs  = get("delay_ms");
        const float feedback = get("delay_fb");
        const float delayMix = get("delay_mix");
        const float roomSize = get("rev_size");
        const float damping  = get("rev_damp");
        const float revMix   = get("rev_mix");
        const float outGain  = juce::Decibels::decibelsToGain(get("out_db"));

        const float g    = 1.0f + drive * 30.0f;
        const float norm = 1.0f / std::tanh(g);
        const int numCh  = juce::jmin(2, buffer.getNumChannels());

        smoothDelay.setTargetValue(juce::jlimit(1.0f, 380000.0f, delayMs * 0.001f * (float) sampleRate));

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float dSamp = smoothDelay.getNextValue();

            for (int ch = 0; ch < numCh; ++ch)
            {
                float* data = buffer.getWritePointer(ch);
                const float dry = data[i];

                // distortion (tanh waveshaper)
                const float x = dry + (std::tanh(dry * g) * norm - dry) * distMix;

                // delay with feedback
                const float echo = delay.popSample(ch, dSamp);
                delay.pushSample(ch, x + echo * feedback);

                data[i] = x + echo * delayMix;
            }
        }

        // reverb
        juce::dsp::Reverb::Parameters rp;
        rp.roomSize = roomSize;
        rp.damping  = damping;
        // juce::Reverb scales dry by 2x and wet by 3x internally, so 0.5 / 0.33 give unity gain
        rp.wetLevel = revMix * 0.33f;
        rp.dryLevel = (1.0f - revMix) * 0.5f;
        rp.width    = 1.0f;
        reverb.setParameters(rp);

        juce::dsp::AudioBlock<float> block(buffer);
        juce::dsp::ProcessContextReplacing<float> ctx(block);
        reverb.process(ctx);

        buffer.applyGain(outGain);
    }

    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorValueTreeState& getState() { return apvts; }
    bool hasEditor() const override { return true; }

    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& dest) override
    {
        if (auto xml = apvts.copyState().createXml())
            copyXmlToBinary(*xml, dest);
    }

    void setStateInformation(const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(apvts.state.getType()))
                apvts.replaceState(juce::ValueTree::fromXml(*xml));
    }

private:
    float get(const char* id) const { return apvts.getRawParameterValue(id)->load(); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        auto add = [&](const char* id, const char* name, float lo, float hi, float def)
        {
            l.add(std::make_unique<juce::AudioParameterFloat>(
                juce::ParameterID{ id, 1 }, name, juce::NormalisableRange<float>(lo, hi), def));
        };
        add("drive",     "Drive",           0.0f, 1.0f,    0.2f);
        add("dist_mix",  "Distortion Mix",  0.0f, 1.0f,    0.0f);
        add("delay_ms",  "Delay Time (ms)", 1.0f, 1000.0f, 350.0f);
        add("delay_fb",  "Delay Feedback",  0.0f, 0.95f,   0.35f);
        add("delay_mix", "Delay Mix",       0.0f, 1.0f,    0.0f);
        add("rev_size",  "Reverb Size",     0.0f, 1.0f,    0.6f);
        add("rev_damp",  "Reverb Damping",  0.0f, 1.0f,    0.5f);
        add("rev_mix",   "Reverb Mix",      0.0f, 1.0f,    0.0f);
        add("out_db",    "Output (dB)",    -24.0f, 12.0f,  0.0f);
        return l;
    }

    juce::AudioProcessorValueTreeState apvts;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> delay{ 384000 };
    juce::dsp::Reverb reverb;
    juce::SmoothedValue<float> smoothDelay;
    double sampleRate = 44100.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MiniFx)
};

// ---------------------------------------------------------------------------
// UI: red and white, rotary knobs, Valhalla-inspired panels
// ---------------------------------------------------------------------------
namespace
{
    const juce::Colour kRed     (0xffb3171f);
    const juce::Colour kDarkRed (0xff8f1018);
    const juce::Colour kDeepRed (0xff5a0a10);
    const juce::Colour kWhite   (0xfff7f1ec);

    class KnobLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos,
                              float startAngle, float endAngle, juce::Slider&) override
        {
            auto bounds = juce::Rectangle<float>((float) x, (float) y, (float) w, (float) h).reduced(6.0f);
            const float r = juce::jmin(bounds.getWidth(), bounds.getHeight()) * 0.5f;
            const auto c = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);
            const juce::PathStrokeType stroke(3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

            juce::Path track;
            track.addCentredArc(c.x, c.y, r, r, 0.0f, startAngle, endAngle, true);
            g.setColour(kDeepRed);
            g.strokePath(track, stroke);

            if (pos > 0.0f)
            {
                juce::Path value;
                value.addCentredArc(c.x, c.y, r, r, 0.0f, startAngle, angle, true);
                g.setColour(kWhite);
                g.strokePath(value, stroke);
            }

            const float kr = r * 0.74f;
            g.setColour(kWhite);
            g.fillEllipse(c.x - kr, c.y - kr, kr * 2.0f, kr * 2.0f);
            g.setColour(kDeepRed.withAlpha(0.5f));
            g.drawEllipse(c.x - kr, c.y - kr, kr * 2.0f, kr * 2.0f, 1.5f);

            juce::Path pointer;
            pointer.addRoundedRectangle(-2.0f, -kr + 4.0f, 4.0f, kr * 0.45f, 2.0f);
            g.setColour(kRed);
            g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(c.x, c.y));
        }

        KnobLookAndFeel()
        {
            // Pick the first geometric font that is already installed (nothing to download)
            const auto installed = juce::Font::findAllTypefaceNames();
            const char* candidates[] = { "Futura", "Century Gothic", "Bahnschrift", "Segoe UI" };
            for (auto* c : candidates)
                if (installed.contains(c)) { typefaceName = c; break; }

            setColour(juce::PopupMenu::backgroundColourId, kDarkRed);
            setColour(juce::PopupMenu::textColourId, kWhite);
            setColour(juce::PopupMenu::highlightedBackgroundColourId, kWhite.withAlpha(0.2f));
            setColour(juce::PopupMenu::highlightedTextColourId, kWhite);
        }

        juce::Font font(float h) const
        {
            return juce::Font(juce::FontOptions(typefaceName, h, juce::Font::plain));
        }

        juce::Font getLabelFont(juce::Label&) override { return font(14.0f); }
        juce::Font getComboBoxFont(juce::ComboBox&) override { return font(15.0f); }
        juce::Font getPopupMenuFont() override { return font(15.0f); }
        juce::Font getTextButtonFont(juce::TextButton&, int) override { return font(14.0f); }

        juce::String typefaceName { "Segoe UI" };
    };
}

class MiniFxEditor : public juce::AudioProcessorEditor
{
public:
    explicit MiniFxEditor(MiniFx& p) : AudioProcessorEditor(&p), proc(p)
    {
        setSize(860, 250);

        beginSection("DISTORTION");
        addKnob("drive",     "DRIVE");
        addKnob("dist_mix",  "MIX");

        beginSection("DELAY");
        addKnob("delay_ms",  "TIME ms");
        addKnob("delay_fb",  "FEEDBACK");
        addKnob("delay_mix", "MIX");

        beginSection("REVERB");
        addKnob("rev_size",  "SIZE");
        addKnob("rev_damp",  "DAMPING");
        addKnob("rev_mix",   "MIX");

        beginSection("OUTPUT");
        addKnob("out_db",    "GAIN dB");

        presetBox.setEditableText(true);
        presetBox.setJustificationType(juce::Justification::centredLeft);
        presetBox.setLookAndFeel(&laf);
        presetBox.setColour(juce::ComboBox::backgroundColourId, kDarkRed);
        presetBox.setColour(juce::ComboBox::textColourId, kWhite);
        presetBox.setColour(juce::ComboBox::outlineColourId, kWhite.withAlpha(0.35f));
        presetBox.setColour(juce::ComboBox::arrowColourId, kWhite);
        presetBox.setColour(juce::ComboBox::focusedOutlineColourId, kWhite);
        addAndMakeVisible(presetBox);
        refreshPresetList();
        presetBox.setText("Init", juce::dontSendNotification);
        presetBox.onChange = [this]
        {
            const int id = presetBox.getSelectedId();
            if (id >= 1000)
                loadUserPreset(userFiles[id - 1000]);
            else if (id > 0)
                applyFactory(id - 1);
        };

        saveButton.onClick   = [this] { saveCurrentPreset(); };
        deleteButton.onClick = [this] { deleteCurrentPreset(); };
        styleButton(saveButton);
        styleButton(deleteButton);

        resized();
    }

    ~MiniFxEditor() override
    {
        for (auto& k : knobs)
            k->slider.setLookAndFeel(nullptr);
        presetBox.setLookAndFeel(nullptr);
        saveButton.setLookAndFeel(nullptr);
        deleteButton.setLookAndFeel(nullptr);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(kRed);

        g.setColour(kWhite);
        g.setFont(laf.font(36.0f));
        g.drawText("MINIFX", 24, 10, 300, 48, juce::Justification::centredLeft);

        g.setColour(kWhite.withAlpha(0.35f));
        g.drawHorizontalLine(64, 16.0f, (float) getWidth() - 16.0f);

        for (auto& s : sections)
        {
            g.setColour(kDarkRed);
            g.fillRoundedRectangle(s.bounds.toFloat(), 10.0f);
            g.setColour(kWhite.withAlpha(0.35f));
            g.drawRoundedRectangle(s.bounds.toFloat().reduced(0.5f), 10.0f, 1.0f);
            g.setColour(kWhite);
            g.setFont(laf.font(16.0f));
            g.drawText(s.title, s.bounds.withHeight(34), juce::Justification::centred);
        }
    }

    void resized() override
    {
        juce::Rectangle<int> bar(getWidth() - 16 - 400, 18, 400, 32);
        deleteButton.setBounds(bar.removeFromRight(74));
        bar.removeFromRight(8);
        saveButton.setBounds(bar.removeFromRight(74));
        bar.removeFromRight(8);
        presetBox.setBounds(bar);

        if (knobs.empty())
            return;

        auto area = getLocalBounds().reduced(16, 0);
        area.removeFromTop(72);
        area.removeFromBottom(16);

        const int pad = 8, gap = 10, titleH = 34;
        const int nSec = (int) sections.size();
        const int cellW = (area.getWidth() - gap * (nSec - 1) - pad * 2 * nSec) / (int) knobs.size();

        int x = area.getX();
        for (auto& s : sections)
        {
            const int w = s.count * cellW + pad * 2;
            s.bounds = { x, area.getY(), w, area.getHeight() };

            auto inner = s.bounds.reduced(pad, 0).withTrimmedTop(titleH);
            for (int i = 0; i < s.count; ++i)
            {
                auto cell = inner.removeFromLeft(cellW);
                auto& k = *knobs[(size_t) (s.firstKnob + i)];
                k.caption.setBounds(cell.removeFromTop(20));
                k.slider.setBounds(cell);
            }
            x += w + gap;
        }
        repaint();
    }

private:
    struct Knob
    {
        juce::Slider slider;
        juce::Label caption;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    struct Section
    {
        juce::String title;
        int firstKnob = 0;
        int count = 0;
        juce::Rectangle<int> bounds;
    };

    void beginSection(const juce::String& title)
    {
        Section s;
        s.title = title;
        s.firstKnob = (int) knobs.size();
        sections.push_back(s);
    }

    void addKnob(const char* paramId, const juce::String& text)
    {
        auto k = std::make_unique<Knob>();

        k->slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 64, 18);
        k->slider.setRotaryParameters(juce::MathConstants<float>::pi * 1.2f,
                                      juce::MathConstants<float>::pi * 2.8f, true);
        k->slider.setLookAndFeel(&laf);
        k->slider.setColour(juce::Slider::textBoxTextColourId, kWhite);
        k->slider.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        k->slider.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        k->slider.setColour(juce::Slider::textBoxHighlightColourId, kWhite.withAlpha(0.3f));

        k->caption.setText(text, juce::dontSendNotification);
        k->caption.setJustificationType(juce::Justification::centred);
        k->caption.setFont(laf.font(13.0f));
        k->caption.setColour(juce::Label::textColourId, kWhite);

        k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            proc.getState(), paramId, k->slider);

        addAndMakeVisible(k->slider);
        addAndMakeVisible(k->caption);

        sections.back().count++;
        knobs.push_back(std::move(k));
    }

    // ---- presets -------------------------------------------------------
    struct FactoryPreset { const char* name; float v[9]; };

    static const std::vector<FactoryPreset>& factoryPresets()
    {
        // order: drive, dist mix, delay ms, feedback, delay mix, rev size, rev damping, rev mix, out dB
        static const std::vector<FactoryPreset> presets = {
            { "Init",         { 0.2f,  0.0f,  350.0f, 0.35f, 0.0f,  0.6f,  0.5f,  0.0f,  0.0f } },
            { "Warm Crunch",  { 0.45f, 0.6f,  350.0f, 0.35f, 0.0f,  0.6f,  0.5f,  0.0f, -2.0f } },
            { "Slapback",     { 0.2f,  0.0f,  120.0f, 0.15f, 0.35f, 0.4f,  0.6f,  0.1f,  0.0f } },
            { "Dub Echo",     { 0.3f,  0.25f, 420.0f, 0.65f, 0.4f,  0.5f,  0.5f,  0.15f, 0.0f } },
            { "Big Hall",     { 0.2f,  0.0f,  350.0f, 0.3f,  0.0f,  0.9f,  0.35f, 0.45f, 0.0f } },
            { "Dream Space",  { 0.15f, 0.1f,  500.0f, 0.55f, 0.3f,  0.95f, 0.4f,  0.6f, -1.0f } }
        };
        return presets;
    }

    static const char* paramId(int i)
    {
        static const char* ids[9] = { "drive", "dist_mix", "delay_ms", "delay_fb", "delay_mix",
                                      "rev_size", "rev_damp", "rev_mix", "out_db" };
        return ids[i];
    }

    // user presets live in %APPDATA%\MiniFx\Presets
    static juce::File presetDir()
    {
        auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getChildFile("MiniFx").getChildFile("Presets");
        dir.createDirectory();
        return dir;
    }

    void applyFactory(int index)
    {
        const auto& p = factoryPresets()[(size_t) index];
        for (int i = 0; i < 9; ++i)
            if (auto* param = proc.getState().getParameter(paramId(i)))
                param->setValueNotifyingHost(param->convertTo0to1(p.v[i]));
    }

    void loadUserPreset(const juce::File& file)
    {
        if (auto xml = juce::XmlDocument::parse(file))
            if (xml->hasTagName(proc.getState().state.getType()))
                proc.getState().replaceState(juce::ValueTree::fromXml(*xml));
    }

    void refreshPresetList()
    {
        presetBox.clear(juce::dontSendNotification);

        const auto& f = factoryPresets();
        for (size_t i = 0; i < f.size(); ++i)
            presetBox.addItem(f[i].name, (int) i + 1);

        userFiles = presetDir().findChildFiles(juce::File::findFiles, false, "*.mfxpreset");
        juce::DefaultElementComparator<juce::File> cmp;
        userFiles.sort(cmp);

        if (! userFiles.isEmpty())
        {
            presetBox.addSeparator();
            for (int j = 0; j < userFiles.size(); ++j)
                presetBox.addItem(userFiles[j].getFileNameWithoutExtension(), 1000 + j);
        }
    }

    void saveCurrentPreset()
    {
        const auto name = juce::File::createLegalFileName(presetBox.getText().trim());
        if (name.isEmpty())
            return;

        if (auto xml = proc.getState().copyState().createXml())
            xml->writeTo(presetDir().getChildFile(name + ".mfxpreset"));

        refreshPresetList();
        presetBox.setText(name, juce::dontSendNotification);
    }

    void deleteCurrentPreset()
    {
        const auto name = juce::File::createLegalFileName(presetBox.getText().trim());
        auto file = presetDir().getChildFile(name + ".mfxpreset");
        if (name.isNotEmpty() && file.existsAsFile())
        {
            file.deleteFile();
            refreshPresetList();
            presetBox.setText("", juce::dontSendNotification);
        }
    }

    void styleButton(juce::TextButton& b)
    {
        b.setLookAndFeel(&laf);
        b.setColour(juce::TextButton::buttonColourId, kDarkRed);
        b.setColour(juce::TextButton::textColourOffId, kWhite);
        b.setColour(juce::TextButton::textColourOnId, kWhite);
        addAndMakeVisible(b);
    }

    MiniFx& proc;
    KnobLookAndFeel laf;
    std::vector<Section> sections;
    std::vector<std::unique_ptr<Knob>> knobs;
    juce::ComboBox presetBox;
    juce::TextButton saveButton { "SAVE" }, deleteButton { "DELETE" };
    juce::Array<juce::File> userFiles;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MiniFxEditor)
};

juce::AudioProcessorEditor* MiniFx::createEditor() { return new MiniFxEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MiniFx(); }
