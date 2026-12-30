#include "SettingsView.h"
#include "Ltc.h"
#include "MainComponent.h"
#include "Click.h"

namespace
{
// ---------------------------------------------------------------------------------------------
// A form: titles, rows (label + control) and short notes, one under the other
// ---------------------------------------------------------------------------------------------
class Form : public juce::Component
{
public:
    static constexpr int labelW = 170, margin = 24, rowH = 36;

    void title (const juce::String& text) { items.push_back ({ Kind::Title, text, nullptr, 0, 38 }); }
    void row (const juce::String& label, juce::Component& c, int width = 0, int height = rowH) // 0 = as wide as the page
    {
        addAndMakeVisible (c);
        items.push_back ({ Kind::Row, label, &c, width, height });
    }
    void note (const juce::String& text, int lines = 1) { items.push_back ({ Kind::Note, text, nullptr, 0, 6 + lines * 17 }); }
    void clearItems() { items.clear(); }

    virtual int layout (int width)
    {
        int y = margin - 10;
        for (auto& it : items)
        {
            it.y = y;
            if (it.kind == Kind::Row && it.c != nullptr)
            {
                const int w = it.width > 0 ? it.width : width - margin * 2 - labelW;
                it.c->setBounds (margin + labelW, y + 4, juce::jmin (w, width - margin * 2 - labelW), it.h - 8);
            }
            y += it.h;
        }
        return y + margin;
    }

    void paint (juce::Graphics& g) override
    {
        for (const auto& it : items)
        {
            if (it.kind == Kind::Title)
            {
                g.setColour (ui::col::text);
                g.setFont (ui::font (14.0f, true));
                g.drawText (it.text, margin, it.y + 8, getWidth() - margin * 2, it.h - 8, juce::Justification::centredLeft, false);
            }
            else if (it.kind == Kind::Row)
            {
                g.setColour (it.c != nullptr && ! it.c->isEnabled() ? ui::col::textFaint : ui::col::textDim);
                g.setFont (ui::font (13.0f));
                g.drawText (it.text, margin, it.y, labelW - 12, it.h, juce::Justification::centredLeft, true);
            }
            else
            {
                g.setColour (ui::col::textFaint.interpolatedWith (ui::col::textDim, 0.6f));
                g.setFont (ui::font (12.0f));
                g.drawFittedText (it.text, margin + labelW, it.y, getWidth() - margin * 2 - labelW, it.h - 4, juce::Justification::topLeft, 6, 1.0f);
            }
        }
    }

private:
    enum class Kind { Title, Row, Note };
    struct Item { Kind kind; juce::String text; juce::Component* c; int width, h, y = 0; };
    std::vector<Item> items;
};

void styleSlider (juce::Slider& s, double min, double max, double step, double value, const juce::String& suffix = {})
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, suffix.isEmpty() ? 44 : 78, 22);
    s.setRange (min, max, step);
    s.setTextValueSuffix (suffix);
    s.setValue (value, juce::dontSendNotification);
    s.setColour (juce::Slider::trackColourId, ui::col::accent);
    s.setColour (juce::Slider::thumbColourId, ui::col::text);
    s.setColour (juce::Slider::backgroundColourId, ui::solid (ui::col::raised));
    s.setColour (juce::Slider::textBoxTextColourId, ui::col::textDim);
    s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
}

void styleEditor (juce::TextEditor& e, const juce::String& text)
{
    e.setIndents (10, 6);
    e.setSelectAllWhenFocused (true);
    e.setFont (ui::font (14.0f));
    e.setText (text, false);
}

// ---------------------------------------------------------------------------------------------
// The pages of the settings
// ---------------------------------------------------------------------------------------------
struct Page : public Form
{
    explicit Page (MainComponent& o) : owner (o) {}
    virtual void refresh() {} // four times a second while the page is open
    MainComponent& owner;
};
} // namespace

// (outside the anonymous namespace: MainComponent's friend)
class SettingsView : public juce::Component, private juce::Timer, private juce::ChangeListener
{
public:
    SettingsView (MainComponent& o, SettingsPage first) : owner (o)
    {
        static const char* const names[] = { "Audio", "Click e guida", "Pad", "MIDI e timecode", "Controllo", "Aspetto", "Libreria", "Voce",
           #if PBC_FREE_PITCH
            "Cloud",
           #endif
        };
        for (int i = 0; i < (int) std::size (names); ++i)
        {
            auto* b = tabs.add (new ui::IconButton (ui::IconButton::Icon::None, names[i]));
            b->setBare (true);
            b->setFontSize (13.0f);
            b->setAlignLeft (true);
            b->onClick = [this, i] { open ((SettingsPage) i); };
            addAndMakeVisible (b);
        }
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        owner.deviceManager.addChangeListener (this);
        setSize (740, 560);
        open (first);
        startTimerHz (4);
    }
    ~SettingsView() override { if (alive != nullptr) owner.deviceManager.removeChangeListener (this); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (ui::solid (ui::col::bg));
        g.setColour (ui::solid (ui::col::panel));
        g.fillRect (0, 0, sideW, getHeight());
    }

    void resized() override
    {
        int y = 16;
        for (auto* t : tabs)
        {
            t->setBounds (10, y, sideW - 20, 34);
            y += 38;
        }
        viewport.setBounds (sideW, 0, getWidth() - sideW, getHeight());
        layoutPage();
    }

private:
    static constexpr int sideW = 176;

    void open (SettingsPage p)
    {
        current = p;
        for (int i = 0; i < tabs.size(); ++i)
            tabs[i]->setOn (i == (int) p);
        viewport.setViewedComponent (nullptr, false);
        page = make (p);
        viewport.setViewedComponent (page.get(), false);
        layoutPage();
    }

    void layoutPage()
    {
        if (page == nullptr) return;
        const int w = viewport.getWidth() - viewport.getScrollBarThickness();
        page->setSize (w, juce::jmax (viewport.getHeight(), page->layout (w)));
        page->repaint();
    }

    void timerCallback() override { if (page != nullptr && alive != nullptr) page->refresh(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        if (current != SettingsPage::Audio) return;
        juce::Component::SafePointer<SettingsView> safe (this); // not while a box of the page is telling us its change
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr && safe->current == SettingsPage::Audio) safe->open (SettingsPage::Audio); });
    }

    std::unique_ptr<Page> make (SettingsPage p)
    {
        switch (p)
        {
            case SettingsPage::Click:   return std::make_unique<ClickPage> (owner);
            case SettingsPage::Pad:     return std::make_unique<PadPage> (owner);
            case SettingsPage::Midi:    return std::make_unique<MidiPage> (owner);
            case SettingsPage::Control: return std::make_unique<ControlPage> (owner);
            case SettingsPage::Look:    return std::make_unique<LookPage> (owner);
            case SettingsPage::Library: return std::make_unique<LibraryPage> (owner);
            case SettingsPage::Voice:   return std::make_unique<VoicePage> (owner);
            case SettingsPage::Cloud:
               #if PBC_FREE_PITCH
                return std::make_unique<CloudPage> (owner);
               #endif
            case SettingsPage::Audio:   break;
        }
        return std::make_unique<AudioPage> (owner);
    }

    // ---- audio: card, rate, buffer (classic powers of two) ----
    struct AudioPage : public Page
    {
        explicit AudioPage (MainComponent& o) : Page (o)
        {
            auto& dm = owner.deviceManager;
            const auto& types = dm.getAvailableDeviceTypes();
            for (int i = 0; i < types.size(); ++i)
                type.addItem (types[i]->getTypeName(), i + 1);
            type.setText (dm.getCurrentAudioDeviceType(), juce::dontSendNotification);
            if (auto* t = dm.getCurrentDeviceTypeObject())
            {
                const auto names = t->getDeviceNames (false);
                for (int i = 0; i < names.size(); ++i)
                    device.addItem (names[i], i + 1);
            }
            device.setText (dm.getAudioDeviceSetup().outputDeviceName, juce::dontSendNotification);
            if (auto* d = dm.getCurrentAudioDevice())
            {
                for (auto r : d->getAvailableSampleRates())
                    rate.addItem (juce::String ((int) r) + " Hz", (int) r);
                rate.setSelectedId ((int) d->getCurrentSampleRate(), juce::dontSendNotification);
                const auto sizes = d->getAvailableBufferSizes();
                for (int b : { 32, 64, 128, 256, 512, 1024, 2048 })
                    if (sizes.contains (b))
                        buffer.addItem (juce::String (b) + "  (" + juce::String (1000.0 * b / d->getCurrentSampleRate(), 1).replaceCharacter ('.', ',') + " ms)", b);
                buffer.setSelectedId (d->getCurrentBufferSizeSamples(), juce::dontSendNotification);
            }
            if (types.size() > 1) // Windows: ASIO / WASAPI...
                row ("Driver", type);
            row ("Scheda", device);
            row ("Frequenza", rate, 200);
            row ("Buffer", buffer, 200);
            note (problem.isNotEmpty() ? problem : juce::String ("Con MainStage: stessa frequenza nelle due app, buffer 512 o 1024."));
            title ("Mixer");
            row ("Una uscita mono per traccia", mono);
            row ("Fino all'uscita", lastOut, 200);
            note ("Vale per tutti i multitraccia. Le uscite cambiate a mano nel mixer restano.", ui::board() ? 2 : 1);
            title ("Controllo");
            row ("Diagnosi", diagnosis, 200);

            type.onChange = [this] { owner.deviceManager.setCurrentAudioDeviceType (type.getText(), true); };
            for (auto* c : { &device, &rate, &buffer })
                c->onChange = [this, c] { changed (c); };
            mono.setOn (owner.settings.monoPerTrack);
            mono.onChange = [this] (bool on)
            {
                owner.settings.monoPerTrack = on;
                owner.applyOutputs();
                owner.saveAppSettings();
            };
            lastOut.addItem ("Tutte", 1);
            for (int i = 3; i <= juce::jmax (18, owner.engine.getNumOutputChannels()); ++i) lastOut.addItem (juce::String (i), i);
            lastOut.setSelectedId (owner.settings.monoLastOutput > 2 ? owner.settings.monoLastOutput : 1, juce::dontSendNotification);
            lastOut.onChange = [this]
            {
                owner.settings.monoLastOutput = lastOut.getSelectedId() > 2 ? lastOut.getSelectedId() : 0;
                owner.applyOutputs();
                owner.saveAppSettings();
            };
            diagnosis.setText ("Mostra il file");
            diagnosis.onClick = [] { MainComponent::diagnosisFile().create(); MainComponent::diagnosisFile().revealToUser(); };
        }

        void changed (juce::ComboBox* c)
        {
            auto setup = owner.deviceManager.getAudioDeviceSetup();
            if (c == &device)
            {
                setup.outputDeviceName = device.getText();
                setup.useDefaultOutputChannels = true; // every output of the card
            }
            if (c == &rate && rate.getSelectedId() > 0)     setup.sampleRate = rate.getSelectedId();
            if (c == &buffer && buffer.getSelectedId() > 0) setup.bufferSize = buffer.getSelectedId();
            problem = owner.deviceManager.setAudioDeviceSetup (setup, true);
        }

        juce::ComboBox type, device, rate, buffer;
        juce::ComboBox lastOut;
        ui::Switch mono;
        ui::IconButton diagnosis;
        static inline juce::String problem; // told by the driver, shown when the page comes back
    };

    // ---- click and spoken guide ----
    struct ClickPage : public Page
    {
        explicit ClickPage (MainComponent& o) : Page (o)
        {
            auto& st = owner.settings;
            for (int i : pbc::clickSoundMenuOrder)
                sound.addItem (pbc::clickSoundName (i), i + 1);
            sound.setSelectedId (st.clickSound + 1, juce::dontSendNotification);
            row ("Suono", sound, 200);
            row ("Suddivisione", sub, 200);
            row ("Accento sull'uno", accentOn);
            row ("Tace con quello della base", autoOn);
            title ("Livelli");
            row ("Accento", accent);
            row ("1/4", quarter);
            row ("1/8", eighth);
            row ("1/16", sixteenth);
            title ("Volume uguale in ogni canzone");
            row ("Click e guida livellati", leveller);
            row ("Livello", target);
            title ("Guida");
            row ("Lingua", language, 200);
           #if PBC_FREE_PITCH
            row ("Voce", voice, 200);
           #else
            row ("Voce", kit);
           #endif
            row ("Riconoscimento", model);
            note ("Legge la guida delle basi e trova le parti della canzone.");

            sub.setSelected (st.clickSubdivision);
            accentOn.setOn (st.clickAccentOn);
            autoOn.setOn (st.clickAuto);
            styleSlider (accent, 0.0, 1.0, 0.01, st.clickAccent);
            styleSlider (quarter, 0.0, 1.0, 0.01, st.clickQuarter);
            styleSlider (eighth, 0.0, 1.0, 0.01, st.clickEighth > 0.0f ? st.clickEighth : 0.5);
            styleSlider (sixteenth, 0.0, 1.0, 0.01, st.clickSixteenth > 0.0f ? st.clickSixteenth : 0.35);
            styleSlider (target, -24.0, -12.0, 0.5, st.levellerTarget, " LUFS");
            leveller.setOn (st.levellerOn);
            language.addItem ("Automatica", 1);
            language.addItem ("Italiano", 2);
            language.addItem ("Inglese", 3);
            language.setSelectedId (st.guideLanguage == "it" ? 2 : st.guideLanguage == "en" ? 3 : 1, juce::dontSendNotification);

            auto apply = [this] { owner.applyClickLevels(); owner.saveAppSettings(); refreshEnabled(); };
            sound.onChange = [this, apply] { owner.settings.clickSound = sound.getSelectedId() - 1; apply(); };
            sub.onChange = [this, apply] (int i) { owner.settings.clickSubdivision = i; apply(); };
            accentOn.onChange = [this, apply] (bool on) { owner.settings.clickAccentOn = on; apply(); };
            autoOn.onChange = [this, apply] (bool on) { owner.settings.clickAuto = on; apply(); };
            accent.onValueChange = [this, apply] { owner.settings.clickAccent = (float) accent.getValue(); apply(); };
            quarter.onValueChange = [this, apply] { owner.settings.clickQuarter = (float) quarter.getValue(); apply(); };
            eighth.onValueChange = [this, apply] { owner.settings.clickEighth = juce::jmax (0.01f, (float) eighth.getValue()); apply(); };
            sixteenth.onValueChange = [this, apply] { owner.settings.clickSixteenth = juce::jmax (0.01f, (float) sixteenth.getValue()); apply(); };
            leveller.onChange = [this] (bool on) { owner.settings.levellerOn = on; owner.applyLeveller(); owner.saveAppSettings(); refreshEnabled(); };
            target.onValueChange = [this] { owner.settings.levellerTarget = (float) target.getValue(); owner.applyLeveller(); };
            language.onChange = [this]
            {
                const int id = language.getSelectedId();
                owner.settings.guideLanguage = id == 2 ? "it" : id == 3 ? "en" : "auto";
                owner.saveAppSettings();
            };
            kit.onClick = [this] { owner.chooseGuideKit(); };
           #if PBC_FREE_PITCH
            voice.addItem ("Inglese", 1);
            voice.addItem ("Italiano", 2);
            voice.addItem ("Cartella...", 3);
            voice.onChange = [this]
            {
                const int v = voice.getSelectedId() - 1;
                if (v == 2) owner.chooseGuideKit(); else owner.setGuideVoice (v);
                refresh();
            };
           #endif
            model.onClick = [this] { owner.downloadModel(); refresh(); };
            refreshEnabled();
            refresh();
        }
        void refreshEnabled()
        {
            eighth.setEnabled (owner.settings.clickSubdivision >= 1);
            sixteenth.setEnabled (owner.settings.clickSubdivision >= 2);
            accent.setEnabled (owner.settings.clickAccentOn);
            target.setEnabled (owner.settings.levellerOn);
            for (auto* s : { &accent, &eighth, &sixteenth, &target })
                s->setAlpha (s->isEnabled() ? 1.0f : 0.4f);
            repaint();
        }
        void refresh() override
        {
            const auto& e = owner.getEngine();
            kit.setText (e.hasGuideKit() ? e.guideKitFolder().getFileName() + "  (" + juce::String (e.guideKitCues().size()) + ")" : juce::String ("Scegli la cartella..."));
           #if PBC_FREE_PITCH
            voice.setSelectedId (owner.guideVoice() + 1, juce::dontSendNotification);
           #endif
            const bool there = GuideAnalyzer::defaultModelFile().existsAsFile();
            model.setText (! GuideAnalyzer::speechRecognitionAvailable() ? juce::String ("Non incluso")
                           : there ? juce::String ("Installato")
                           : owner.modelDownload != nullptr ? juce::String ("Download in corso...")
                                                            : "Scarica (" + juce::String (GuideAnalyzer::modelSizeMB) + " MB)");
            model.setEnabled (GuideAnalyzer::speechRecognitionAvailable() && ! there && owner.modelDownload == nullptr);
        }

        juce::ComboBox sound, language, voice;
        ui::Segmented sub { { "1/4", "1/8", "1/16" } };
        ui::Switch accentOn, autoOn, leveller;
        juce::Slider accent, quarter, eighth, sixteenth, target;
        ui::IconButton kit, model;
    };

    // ---- pads ----
    struct PadPage : public Page
    {
        explicit PadPage (MainComponent& o) : Page (o)
        {
            row ("Cartella", folder);
            note ("I tuoi pad: una cartella per tonalita' (C, C#, D...) con i suoni numerati (01, 02...). Senza cartella suona quello di Sequenze.");
            row ("Suono base", base);
            note ("Lo usano le canzoni che non ne scelgono uno.");
            folder.onClick = [this] { owner.choosePadFolder(); };
            base.onChange = [this]
            {
                owner.settings.padDefault = base.getSelectedId();
                owner.saveAppSettings();
                owner.applySongPad();
            };
            refresh();
        }
        void refresh() override
        {
            const juce::File f (owner.settings.padFolder);
            folder.setText (owner.settings.padFolder.isEmpty() ? juce::String ("Scegli...") : f.getFileName() + "  (" + juce::String ((int) owner.padSounds.size() - 1) + (owner.padSounds.size() == 2 ? " suono)" : " suoni)"));
            if ((int) owner.padSounds.size() == base.getNumItems() && base.getSelectedId() == owner.defaultPadSound()) return;
            base.clear (juce::dontSendNotification);
            for (const auto& [n, ps] : owner.padSounds)
                base.addItem (owner.padSoundName (n), n);
            base.setSelectedId (owner.defaultPadSound(), juce::dontSendNotification);
        }
        ui::IconButton folder;
        juce::ComboBox base;
    };

    // ---- MIDI clock and LTC ----
    struct MidiPage : public Page
    {
        explicit MidiPage (MainComponent& o) : Page (o)
        {
            auto& st = owner.settings;
            title ("MIDI Clock");
            if (MidiClock::virtualPortSupported())
            {
                row ("Porta \"" PBC_APP_NAME "\"", virtualPort);
                note ("Per MainStage e le altre app su questo computer.");
                virtualPort.setOn (st.midiClockVirtual);
                virtualPort.onChange = [this] (bool on) { owner.settings.midiClockVirtual = on; applyMidi(); };
            }
            for (const auto& d : juce::MidiOutput::getAvailableDevices())
            {
                if (d.name == PBC_APP_NAME) continue; // our own virtual port
                auto* s = outs.add (new ui::Switch());
                s->setOn (st.midiClockOuts.contains (d.identifier));
                s->onChange = [this, id = d.identifier] (bool on)
                {
                    if (on) owner.settings.midiClockOuts.addIfNotAlreadyThere (id); else owner.settings.midiClockOuts.removeString (id);
                    applyMidi();
                };
                row (d.name, *s);
            }
            if (outs.isEmpty())
                note ("Nessuna uscita MIDI collegata.");
            for (int b : { 32, 64, 128, 256, 512 })
                receiver.addItem (juce::String (b), b);
            receiver.setSelectedId (st.midiClockReceiverBuffer, juce::dontSendNotification);
            receiver.onChange = [this] { owner.settings.midiClockReceiverBuffer = receiver.getSelectedId(); owner.saveAppSettings(); };
            row ("Buffer di MainStage", receiver, 120);
            styleSlider (offset, -30.0, 30.0, 1.0, st.midiClockOffsetMs, " ms");
            offset.setDoubleClickReturnValue (true, 0.0);
            offset.onValueChange = [this] { owner.settings.midiClockOffsetMs = (int) offset.getValue(); };
            row ("Correzione", offset);
            note ("Lascia 0: si allinea da solo. + piu' tardi, - prima.");

            title ("Timecode (LTC)");
            ltc.addItem ("Spento", 1);
            for (int i = 1; i <= juce::jmax (2, owner.getEngine().getNumOutputChannels()); ++i)
                ltc.addItem ("Uscita " + juce::String (i), i + 1);
            ltc.setSelectedId (st.ltcChannel + 2, juce::dontSendNotification);
            fps.addItemList ({ "24 fps", "25 fps", "29.97 fps DF", "30 fps" }, 1);
            fps.setSelectedId (st.ltcRateIndex + 1, juce::dontSendNotification);
            row ("Uscita", ltc, 160);
            row ("Fotogrammi", fps, 160);
            fps.setEnabled (st.ltcChannel >= 0);
            ltc.onChange = [this] { owner.settings.ltcChannel = ltc.getSelectedId() - 2; fps.setEnabled (owner.settings.ltcChannel >= 0); repaint(); owner.applyLtcSettings(); owner.saveAppSettings(); };
            fps.onChange = [this] { owner.settings.ltcRateIndex = fps.getSelectedId() - 1; owner.applyLtcSettings(); owner.saveAppSettings(); };
        }
        void applyMidi() { owner.applyMidiClock(); owner.saveAppSettings(); }
        ui::Switch virtualPort;
        juce::OwnedArray<ui::Switch> outs;
        juce::ComboBox receiver, ltc, fps;
        juce::Slider offset;
    };

    // ---- the MIDI surface that commands the app ----
    struct ControlPage : public Page
    {
        explicit ControlPage (MainComponent& o) : Page (o)
        {
            row ("Superficie MIDI", surface);
            note ("Solo questa comanda Sequenze: le altre tastiere e pedaliere sono ignorate.");
            surface.onChange = [this]
            {
                const int i = surface.getSelectedId() - 2;
                if (i < 0) owner.chooseSurface ({}, {});
                else if (i < (int) shown.size() && shown[(size_t) i].identifier != owner.settings.surfaceId) owner.chooseSurface (shown[(size_t) i].identifier, shown[(size_t) i].name);
            };
            row ("Aggancio dei fader", pickUp);
            note ("Il volume si muove solo quando il fader fisico lo raggiunge: niente salti cambiando canzone.");
            pickUp.setOn (owner.settings.pickUp);
            pickUp.onChange = [this] (bool on) { owner.settings.pickUp = on; owner.saveAppSettings(); };
            row ("Assegnazioni", clear);
            note ("Si danno con i tasti Key e MIDI, in basso accanto a Menu.");
            clear.setText ("Cancella tutte");
            clear.onClick = [this]
            {
                juce::Component::SafePointer<ControlPage> safe (this);
                juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Cancellare tutte le assegnazioni?").withMessage ("Tasti e MIDI.")
                                                  .withButton ("Elimina").withButton ("Annulla").withAssociatedComponent (this), [safe] (int b)
                {
                    if (safe == nullptr || b != 1) return;
                    safe->owner.controls.all.clear();
                    safe->owner.saveAppSettings();
                    safe->owner.refreshMapMode();
                });
            };
            refresh();
        }
        void refresh() override
        {
            clear.setEnabled (! owner.controls.all.empty());
            auto now = juce::MidiInput::getAvailableDevices();
            juce::String key = owner.settings.surfaceId;
            for (const auto& d : now) key << "|" << d.identifier;
            if (key == lastKey && surface.getNumItems() > 0) return;
            lastKey = key;
            shown.assign (now.begin(), now.end());
            surface.clear (juce::dontSendNotification);
            surface.addItem ("Nessuna", 1);
            int picked = 1;
            for (size_t i = 0; i < shown.size(); ++i)
            {
                surface.addItem (shown[i].name, (int) i + 2);
                if (shown[i].identifier == owner.settings.surfaceId) picked = (int) i + 2;
            }
            if (picked == 1 && owner.settings.surfaceId.isNotEmpty()) // chosen, not plugged in now (or in another socket)
            {
                for (size_t i = 0; i < shown.size(); ++i) if (shown[i].name == owner.settings.surfaceName) { picked = (int) i + 2; break; }
                if (picked == 1)
                {
                    shown.push_back ({ owner.settings.surfaceName, owner.settings.surfaceId });
                    picked = (int) shown.size() + 1;
                    surface.addItem (owner.settings.surfaceName + "  (scollegata)", picked);
                }
            }
            surface.setSelectedId (picked, juce::dontSendNotification);
        }
        juce::ComboBox surface;
        ui::Switch pickUp;
        ui::IconButton clear;
        std::vector<juce::MidiDeviceInfo> shown;
        juce::String lastKey;
    };

    struct LookPage : public Page
    {
        explicit LookPage (MainComponent& o) : Page (o)
        {
            for (int k = 0; k < ui::skinCount; ++k) skin.addItem (ui::skinName ((ui::Skin) k), k + 1);
            skin.setSelectedId (owner.settings.skin + 1, juce::dontSendNotification);
            skin.onChange = [this]
            {
                // after the list has closed: it is drawn with the skin too
                juce::Component::SafePointer<LookPage> safe (this);
                juce::MessageManager::callAsync ([safe, i = skin.getSelectedId() - 1]
                {
                    if (safe == nullptr || i < 0) return;
                    safe->owner.settings.skin = i;
                    safe->owner.saveAppSettings();
                    safe->owner.setSkin (i);
                    safe->restyle();
                });
            };
            row ("Skin", skin, 160);
            for (int z : MainComponent::zoomSteps())
                if (MainComponent::zoomFits (z)) // only what fits this screen
                    zoom.addItem (juce::String (z) + "%", z);
            zoom.setSelectedId (owner.settings.zoom, juce::dontSendNotification);
            zoom.onChange = [this]
            {
                // after the list has closed: this window changes size too
                juce::Component::SafePointer<MainComponent> o2 (&owner);
                juce::MessageManager::callAsync ([o2, z = zoom.getSelectedId()] { if (o2 != nullptr && z > 0) { o2->setZoom (z); o2->saveAppSettings(); } });
            };
            row ("Zoom", zoom, 120);
            bold.setOn (owner.settings.boldText);
            bold.onChange = [this] (bool on) { owner.setBoldText (on); owner.saveAppSettings(); restyle(); };
            row ("Testi in grassetto", bold);
        }
        void restyle() { if (auto* top = getTopLevelComponent()) { top->sendLookAndFeelChange(); top->repaint(); } }
        juce::ComboBox skin, zoom;
        ui::Switch bold;
    };

    struct LibraryPage : public Page, private juce::Timer
    {
        explicit LibraryPage (MainComponent& o) : Page (o)
        {
            row ("Canzoni e scalette", folder, 220);
            folder.setText ("Apri la cartella");
            folder.onClick = [this] { owner.getLibrary().rootFolder().startAsProcess(); };
            row ("File spostati", relink, 220);
            relink.setText ("Cerca in una cartella...");
            relink.onClick = [this] { owner.chooseRelinkFolder(); };
            note ("Ritrova per nome le tracce di tutte le canzoni dopo un cambio di disco o di cartella.", 2);
            row (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX ? "Scaletta sul Mac" : "Scaletta sul computer", copies);
            copies.setOn (owner.settings.localCopies);
            copies.onChange = [this] (bool on)
            {
                owner.settings.localCopies = on;
                owner.saveAppSettings();
                if (! on) disk::Copies::get().clear();
                owner.updateCopies();
                refresh();
            };
            note ("Copia qui le canzoni della scaletta che stanno su un altro disco: partono subito, anche se lo dimentichi.", 2);
            row ("", state, 260);
            state.setBare (true);
            state.setAlignLeft (true);
            refresh();
            startTimer (1000);
        }
        void timerCallback() override { refresh(); }
        void refresh() override
        {
            const auto s = disk::Copies::get().state();
            const auto size = juce::File::descriptionOfSizeInBytes (s.bytes);
            state.setText (! owner.settings.localCopies ? juce::String ("Spenta")
                           : s.files == 0 ? juce::String ("Niente da copiare")
                           : s.done >= s.files ? "Pronta (" + size + ")"
                           : s.full ? juce::String (s.done) + " tracce su " + juce::String (s.files) + ": poco spazio"
                                    : juce::String (s.done) + " tracce su " + juce::String (s.files) + "...");
        }
        ui::Switch copies;
        ui::IconButton folder, relink, state;
    };

   #if PBC_FREE_PITCH
    struct CloudPage : public Page
    {
        struct Line : public juce::Component // one song, or one setlist
        {
            Line (CloudPage& p, const Shelf::Entry& e, bool setlist) : title (e.title), bytes (e.bytes), list (setlist)
            {
                for (auto* b : { &get, &away }) addAndMakeVisible (b);
                get.setText ("Scarica");
                away.setText ("Elimina");
                get.onClick = [this, &p] { if (auto* s = p.owner.shelf.get()) { if (list) s->fetchSetlist (title); else s->fetch (title); } p.refresh(); };
                away.onClick = [this, &p]
                {
                    auto* w = new ui::Dialog ("Elimino " + title + " dal cloud?", "Quello che e' su questo computer resta.", &p.owner);
                    w->addButton ("Elimina", 1);
                    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    juce::Component::SafePointer<MainComponent> o (&p.owner);
                    w->enterModalState (true, juce::ModalCallbackFunction::create ([o, t = title, l = list] (int r) { if (r == 1 && o != nullptr && o->shelf != nullptr) o->shelf->remove (t, l); }), true);
                };
            }
            void paint (juce::Graphics& g) override
            {
                g.setColour (ui::col::text); g.setFont (ui::font (14.0f));
                const int right = getWidth() - 190;
                g.drawText (title, 0, 0, right - 90, getHeight(), juce::Justification::centredLeft);
                g.setColour (ui::col::textDim); g.setFont (ui::font (13.0f));
                g.drawText (list ? juce::String ("scaletta") : juce::String (juce::roundToInt ((double) bytes / 1.0e6)) + " MB" + (here ? "  qui" : ""), right - 90, 0, 84, getHeight(), juce::Justification::centredRight);
            }
            void resized() override { auto r = getLocalBounds().reduced (0, 3); away.setBounds (r.removeFromRight (86)); r.removeFromRight (8); get.setBounds (r.removeFromRight (90)); }
            juce::String title; juce::int64 bytes; bool list, here = false;
            ui::IconButton get, away;
        };

        explicit CloudPage (MainComponent& o) : Page (o)
        {
            row ("Codice", code, 280);
            code.onClick = [this] { owner.askCode(); };
            title ("Libreria cloud");
            row ("Spazio", space, 280); space.setBare (true); space.setAlignLeft (true);
            row ("Questo brano", song, 280);
            row ("Questa scaletta", setlist, 280);
            row ("", doing); doing.setBare (true); doing.setAlignLeft (true);
            doing.onClick = [this] { if (owner.shelf != nullptr && owner.shelf->state().doing.isNotEmpty()) owner.shelf->cancel(); };
            song.setText ("Carica"); setlist.setText ("Carica");
            song.onClick = [this] { owner.syncCurrentSong(); if (owner.shelf != nullptr && ! owner.engine.getSong().isEmpty()) owner.shelf->send (owner.engine.getSong()); refresh(); };
            setlist.onClick = [this] { owner.syncCurrentSong(); owner.setlistToCloud(); refresh(); };
            if (owner.shelf != nullptr) owner.shelf->look();
            refresh();
        }
        int layout (int w) override
        {
            int y = Page::layout (w);
            for (auto* l : lines) { l->setBounds (28, y, w - 56, 38); y += 40; }
            return y + 20;
        }
        void refresh() override
        {
            const auto& p = owner.pass;
            code.setText (p.state() == permit::Pass::None ? juce::String ("Inserisci") : p.canPlay() ? p.code().name + ", ancora " + juce::String (p.daysLeft()) + " giorni"
                          : p.state() == permit::Pass::Expired ? juce::String ("Scaduto") : juce::String ("Non attivo"));
            const auto s = owner.shelf != nullptr ? owner.shelf->state() : Shelf::State();
            const bool on = owner.shelf != nullptr && s.known;
            auto gb = [] (juce::int64 b) { return juce::String ((double) b / 1.0e9, 1).replaceCharacter ('.', ','); };
            space.setText (owner.shelf == nullptr ? juce::String ("Serve un codice") : ! s.known ? (s.error.isNotEmpty() ? s.error : juce::String ("...")) : gb (s.used) + " di " + gb (s.room) + " GB");
            song.setEnabled (on && ! owner.engine.getSong().isEmpty()); setlist.setEnabled (on);
            doing.setText (s.doing.isNotEmpty() ? s.doing + "  " + juce::String (juce::roundToInt (s.progress * 100.0f)) + "%" + (s.waiting > 0 ? "  (+" + juce::String (s.waiting) + ")" : "") + "   Ferma"
                           : s.known ? s.error : juce::String());
            juce::String now;
            for (const auto* all : { &s.setlists, &s.songs }) for (const auto& e : *all) now << e.title << e.bytes << "|";
            if (now != shown)
            {
                shown = now;
                lines.clear();
                for (const auto& e : s.setlists) addAndMakeVisible (lines.add (new Line (*this, e, true)));
                for (const auto& e : s.songs) addAndMakeVisible (lines.add (new Line (*this, e, false)));
                if (getWidth() > 0) setSize (getWidth(), layout (getWidth()));
            }
            for (auto* l : lines)
                if (! l->list)
                    if (const bool h = owner.shelf != nullptr && owner.shelf->here (l->title); h != l->here) { l->here = h; l->repaint(); }
        }
        ui::IconButton code, space, song, setlist, doing;
        juce::OwnedArray<Line> lines;
        juce::String shown;
    };
   #endif

    struct VoicePage : public Page
    {
        struct Level : public juce::Component
        {
            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 8.0f);
                g.setColour (ui::solid (ui::col::raised));
                g.fillRoundedRectangle (r, 4.0f);
                const float db = juce::Decibels::gainToDecibels (value, -60.0f);
                g.setColour (db > -3.0f ? ui::col::warn : ui::col::accent);
                g.fillRoundedRectangle (r.withWidth (r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 4.0f);
            }
            float value = 0.0f;
        };

        explicit VoicePage (MainComponent& o) : Page (o)
        {
            auto& st = owner.settings;
            row ("Comandi a voce", on);
            on.setOn (st.voiceOn);
            on.onChange = [this] (bool b)
            {
                owner.settings.voiceOn = b;
                owner.saveAppSettings();
                if (! b) { owner.applyVoice(); fill(); return; }
                // the Mac asks for the microphone the first time
                juce::Component::SafePointer<VoicePage> safe (this);
                juce::Component::SafePointer<MainComponent> main (&owner);
                juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [safe, main] (bool)
                {
                    juce::MessageManager::callAsync ([safe, main] { if (main != nullptr) main->applyVoice(); if (safe != nullptr) safe->fill(); });
                });
            };
            row ("Modello", model, 220);
            model.onClick = [this] { owner.downloadModel(); refresh(); };
            row ("Microfono", mic);
            row ("Ingresso", channel, 220);
            row ("Livello", level);
            row ("Pedale MIDI", pedal, 220);
            pedal.onClick = [this] { if (owner.voice != nullptr) owner.voice->learnPedal(); refresh(); };
            row ("Salva le prove", save);
            save.setOn (st.voiceSave);
            save.onChange = [this] (bool b)
            {
                owner.settings.voiceSave = b;
                owner.saveAppSettings();
                if (owner.voice != nullptr) owner.voice->setRecordings (b ? MainComponent::voiceTakesFolder() : juce::File());
            };
            row ("", folder, 220);
            folder.setText ("Apri le prove");
            folder.onClick = [] { MainComponent::voiceTakesFolder().createDirectory(); MainComponent::voiceTakesFolder().startAsProcess(); };
            title ("Cosa dire");
            note ("Tieni premuto il pedale (o il tasto V), parla, lascia:", 1);
            note ("Vai al coro, vai alla seconda strofa, vai al bridge\nRipeti la parte, sfuma la musica, torna la musica\nFerma tutto, fai partire, prossima canzone", 4);
            mic.onChange = [this] { owner.settings.voiceMic = mic.getText(); owner.settings.voiceChannel = 0; owner.saveAppSettings(); owner.applyVoice(); fill(); };
            channel.onChange = [this] { owner.settings.voiceChannel = juce::jmax (0, channel.getSelectedId() - 1); owner.saveAppSettings(); owner.applyVoice(); refresh(); };
            fill();
        }
        void fill()
        {
            mic.clear (juce::dontSendNotification);
            channel.clear (juce::dontSendNotification);
            if (owner.voice != nullptr)
            {
                const auto names = VoiceInput::microphones();
                for (int i = 0; i < names.size(); ++i) mic.addItem (names[i], i + 1);
                mic.setSelectedId (juce::jmax (0, names.indexOf (owner.voice->deviceName())) + 1, juce::dontSendNotification);
                const auto ch = owner.voice->channels();
                for (int i = 0; i < ch.size(); ++i) channel.addItem (ch[i], i + 1);
                channel.setSelectedId (juce::jlimit (0, juce::jmax (0, ch.size() - 1), owner.settings.voiceChannel) + 1, juce::dontSendNotification);
            }
            refresh();
        }
        void refresh() override
        {
            const bool there = GuideAnalyzer::defaultModelFile().existsAsFile(), can = GuideAnalyzer::speechRecognitionAvailable();
            const bool active = owner.voice != nullptr;
            model.setText (! can ? "Non incluso in questa versione" : there ? "Pronto" : owner.modelDownload != nullptr ? "Download in corso..."
                                 : "Scarica (" + juce::String (GuideAnalyzer::modelSizeMB) + " MB)");
            model.setEnabled (can && ! there && owner.modelDownload == nullptr);
            for (juce::Component* c : { (juce::Component*) &mic, (juce::Component*) &channel, (juce::Component*) &pedal }) c->setEnabled (active);
            pedal.setText (active && owner.voice->isLearning() ? "Premi il pedale..." : owner.settings.voicePedal.isNotEmpty() ? owner.settings.voicePedal + "  (cambia)" : "Impara");
            if (active && ! owner.voice->isOpen()) mic.setTextWhenNothingSelected (owner.voiceError);
            level.value = active ? juce::jmax (owner.voice->takeLevel(), level.value * 0.5f) : 0.0f;
            level.repaint();
        }
        ui::Switch on, save;
        ui::IconButton model, pedal, folder;
        juce::ComboBox mic, channel;
        Level level;
    };

    MainComponent& owner;
    juce::Component::SafePointer<MainComponent> alive { &owner }; // the app can quit with this window open
    juce::OwnedArray<ui::IconButton> tabs;
    juce::Viewport viewport;
    std::unique_ptr<Page> page;
    SettingsPage current = SettingsPage::Audio;
};

// ---------------------------------------------------------------------------------------------
// This song
// ---------------------------------------------------------------------------------------------
class SongView : public juce::Component, private juce::Timer
{
public:
    explicit SongView (MainComponent& o) : owner (o)
    {
        const auto& song = owner.getEngine().getSong();
        const bool empty = song.isEmpty();
        for (auto* e : { &name, &key, &bpm, &first })
            styleEditor (*e, {});
        show();
        bpm.setInputRestrictions (7, "0123456789.,");
        first.setInputRestrictions (9, "0123456789.,");
        for (auto* e : { &name, &key, &bpm, &first })
        {
            e->onReturnKey = [this] { commit(); };
            e->onFocusLost = [this] { commit(); };
        }
        form.row ("Titolo", name);
        styleEditor (artist, {});
        styleEditor (album, {});
        artist.setText (juce::String (song.artist), false);
        album.setText (juce::String (song.album), false);
        for (auto* e : { &artist, &album })
        {
            e->onReturnKey = [this] { commit(); };
            e->onFocusLost = [this] { commit(); };
        }
        form.row ("Autore", artist);
        form.row ("Album", album);
        form.row ("", cover, 300, 84);
        cover.set (songinfo::cover (owner.library, song.cover));
        cover.onChange = [this]
        {
            if (songId != owner.currentSong()) return;
            owner.getEngine().songForEditing().cover = songinfo::saveCover (owner.library, cover.get());
            owner.syncCurrentSong();
        };
        form.row ("Tonalita' originale", key, 90);
        form.row ("BPM", bpm, 90);
        if (! empty)
            form.row ("Battuta 1 a (secondi)", first, 90);
        styleEditor (ltc, {});
        ltc.setInputRestrictions (11, "0123456789:;.");
        ltc.setText (juce::String (song.ltcStart), false);
        ltc.onReturnKey = [this] { commit(); };
        ltc.onFocusLost = [this] { commit(); };
        form.row ("Inizio LTC", ltc, 130);

        if (! empty)
        {
            form.title ("Altre tonalita'");
            form.row ("Suona in", version, 260);
            form.row ("Trasponi", semitones, 260);
            form.row ("", prepare, 260);
            form.row ("", addFiles, 260);
            form.row ("", remove, 260);
            form.note ("Si preparano prima: dal vivo suonano come file normali. Batteria, click e guida restano come sono.", 2);
            version.onChange = [this] { if (! owner.selectKeyVersion (version.getSelectedId() - 2)) refreshVersions(); };
            for (int st = -6; st <= 6; ++st)
                if (st != 0)
                    semitones.addItem ((st > 0 ? "+" : "") + juce::String (st) + (song.key.empty() ? juce::String() : "    " + juce::String (pbc::transposeKeyName (song.key, st))), st + 100);
            semitones.setSelectedId (102, juce::dontSendNotification);
            prepare.onClick = [this] { owner.startTranspose (semitones.getSelectedId() - 100); };
            addFiles.setText ("Aggiungi file in altra tonalita'...");
            addFiles.onClick = [this] { owner.addKeyVersionFromFiles(); };
            remove.setText ("Elimina le versioni trasposte");
            remove.onClick = [this] { owner.deleteGeneratedVersions(); };

            form.title ("Strumenti");
            form.row ("Griglia e parti", analyse, 260);
            analyse.onClick = [this] { owner.reanalyse(); };
            form.row ("Uscite", spread, 260);
            spread.setText ("Una uscita mono per traccia");
            spread.onClick = [this] { owner.spreadOutputs(); };
        }
        else
            form.title ("Strumenti");
        form.row ("Guida generata", guide);
        guide.setOn (song.generatedGuide);
        guide.onChange = [this] (bool) { owner.toggleGeneratedGuide(); };
        form.row ("Pad", pad, 260);
        pad.setText ("Un file solo per questa canzone...");
        pad.onClick = [this] { owner.choosePad(); };

        viewport.setViewedComponent (&form, false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);
        songId = owner.currentSong();
        refreshVersions();
        const int h = form.layout (532);
        setSize (540, juce::jmin (640, h));
        timerCallback();
        startTimerHz (4);
    }
    ~SongView() override { if (alive != nullptr) commit(); }

    void paint (juce::Graphics& g) override { g.fillAll (ui::solid (ui::col::bg)); }
    void resized() override
    {
        viewport.setBounds (getLocalBounds());
        form.setSize (getWidth() - 8, juce::jmax (getHeight(), form.layout (getWidth() - 8)));
    }

private:
    // The fields show the song as it is now; only what was typed goes back into it (the analysis may finish,
    // or the tempo may change, while this window is open)
    void show()
    {
        const auto& s = owner.getEngine().getSong();
        const juce::String now[] = { juce::String (s.title), juce::String (s.key),
                                     juce::String (s.tempo.initialBpm(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."),
                                     juce::String (s.tempo.firstBarSeconds(), 3) };
        juce::TextEditor* const fields[] = { &name, &key, &bpm, &first };
        for (int i = 0; i < 4; ++i)
            if (fields[i]->getText() == shown[i] && now[i] != shown[i])
            {
                shown[i] = now[i];
                fields[i]->setText (now[i], false);
            }
    }

    void commit()
    {
        if (songId != owner.currentSong()) return; // another song meanwhile: its data is not ours to change
        auto& s = owner.getEngine().songForEditing();
        const auto t = name.getText().trim();
        if (name.getText() != shown[0] && t.isNotEmpty()) s.title = t.toStdString();
        s.artist = artist.getText().trim().toStdString();
        s.album = album.getText().trim().toStdString();
        const bool keyTyped = key.getText() != shown[1];
        if (keyTyped) s.key = key.getText().trim().toStdString();

        const bool bpmTyped = bpm.getText() != shown[2], firstTyped = first.getText() != shown[3];
        const double b = bpm.getText().replaceCharacter (',', '.').getDoubleValue();
        const double f = first.getText().replaceCharacter (',', '.').getDoubleValue();
        if ((bpmTyped && b > 0.0) || firstTyped)
        {
            const double newBpm = bpmTyped && b > 0.0 ? juce::jlimit (30.0, 300.0, b) : s.tempo.initialBpm();
            if (s.isEmpty())
                owner.setEmptySongBpm (newBpm, true);
            else if (! owner.getEngine().isPlaying())
                owner.applyTempo (newBpm, firstTyped ? juce::jmax (0.0, f) : s.tempo.firstBarSeconds());
        }
        if (pbc::Timecode tc; ltc.getText() != juce::String (s.ltcStart))
        {
            if (pbc::parseTimecode (ltc.getText().toStdString(), tc))
            {
                const auto text = pbc::timecodeText (tc);
                if (const auto* other = owner.library.songWithLtcStart (text, songId)) // one for each song
                    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle (juce::String (text) + " e' gia' di \"" + juce::String (other->song.title) + "\"")
                                                      .withButton ("OK").withAssociatedComponent (&owner), nullptr);
                else s.ltcStart = text;
            }
            ltc.setText (juce::String (s.ltcStart), false);
        }
        for (int i = 0; i < 4; ++i) // what is on screen is in the song now (or was not acceptable: shown again as it is)
            shown[i] = i == 0 ? name.getText() : i == 1 ? key.getText() : i == 2 ? bpm.getText() : first.getText();
        show();
        owner.syncCurrentSong();
        if (keyTyped) owner.applySongPad(); // the pad follows the key
        owner.repaint();
    }

    void refreshVersions()
    {
        const auto& song = owner.getEngine().getSong();
        version.clear (juce::dontSendNotification);
        version.addItem ("Originale" + (song.key.empty() ? juce::String() : "  (" + juce::String (song.key) + ")"), 1);
        for (size_t i = 0; i < song.versions.size(); ++i)
        {
            const auto& v = song.versions[i];
            version.addItem (juce::String (v.key) + (v.generated ? juce::String ("   ") + (v.semitones > 0 ? "+" : "") + juce::String (v.semitones) : juce::String ("   file")), (int) i + 2);
        }
        version.setSelectedId (song.activeVersion + 2, juce::dontSendNotification);
        lastCount = (int) song.versions.size();
        lastActive = song.activeVersion;
    }

    void timerCallback() override
    {
        if (alive == nullptr) return;
        if (songId != owner.currentSong()) // the song changed under the window
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>()) w->closeButtonPressed();
            return;
        }
        const auto& song = owner.getEngine().getSong();
        show();
        if ((int) song.versions.size() != lastCount || song.activeVersion != lastActive)
            refreshVersions();
        const bool playing = owner.getEngine().isPlaying(), busy = owner.isTransposing();
        prepare.setText (busy ? "In preparazione..." : "Prepara");
        prepare.setEnabled (! busy);
        version.setEnabled (! playing);
        bpm.setEnabled (! playing || song.isEmpty());
        first.setEnabled (! playing);
        bool any = false;
        for (const auto& v : song.versions) any = any || v.generated;
        remove.setEnabled (any && ! playing);
        analyse.setText (owner.isAnalysing() ? "Analisi in corso..." : "Rileggi da click e guida");
        analyse.setEnabled (! owner.isAnalysing());
    }

    MainComponent& owner;
    juce::Component::SafePointer<MainComponent> alive { &owner };
    juce::Viewport viewport;
    Form form;
    juce::TextEditor name, artist, album, key, bpm, first, ltc;
    songinfo::CoverWell cover;
    juce::ComboBox version, semitones;
    ui::IconButton prepare, addFiles, remove, analyse, spread, pad;
    ui::Switch guide;
    juce::String songId, shown[4];
    int lastCount = -1, lastActive = -2;
};

namespace
{
void launch (juce::Component* content, const juce::String& title, MainComponent& owner)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (content);
    o.dialogTitle = title;
    o.componentToCentreAround = &owner;
    o.dialogBackgroundColour = ui::solid (ui::col::bg);
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}
} // namespace

void showSettingsWindow (MainComponent& owner, SettingsPage page) { launch (new SettingsView (owner, page), "Impostazioni", owner); }
void showSongWindow (MainComponent& owner) { launch (new SongView (owner), "Canzone", owner); }
