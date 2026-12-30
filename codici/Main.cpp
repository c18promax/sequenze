// "Sequenze Codici": the codes for Sequenze Libera. Only for the one who gives them.
#include "Office.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace
{
const juce::Colour black (0xff000000), row (0xff161615), line (0xff2e2e2c), white (0xfff4f3ef), grey (0xff9a9a94), yellow (0xfff2cc3a), red (0xffe5484d);
juce::Font font (float s, bool bold = false) { auto f = juce::Font (juce::FontOptions (s)); return bold ? f.boldened() : f; }
juce::String dateOf (int day) { return juce::Time ((juce::int64) day * 86400000 + 43200000).formatted ("%d/%m/%Y"); }

struct Look : juce::LookAndFeel_V4
{
    Look()
    {
        setColour (juce::ResizableWindow::backgroundColourId, black);
        setColour (juce::TextButton::buttonColourId, juce::Colour (0xff242422)); setColour (juce::TextButton::textColourOffId, white);
        setColour (juce::TextButton::buttonOnColourId, yellow); setColour (juce::TextButton::textColourOnId, black);
        setColour (juce::TextEditor::backgroundColourId, row); setColour (juce::TextEditor::textColourId, white); setColour (juce::TextEditor::outlineColourId, line); setColour (juce::TextEditor::focusedOutlineColourId, yellow);
        setColour (juce::ComboBox::backgroundColourId, row); setColour (juce::ComboBox::outlineColourId, line); setColour (juce::Label::textColourId, white);
        setColour (juce::PopupMenu::backgroundColourId, row); setColour (juce::PopupMenu::highlightedBackgroundColourId, yellow); setColour (juce::PopupMenu::highlightedTextColourId, black);
        setColour (juce::AlertWindow::backgroundColourId, row); setColour (juce::AlertWindow::outlineColourId, line);
    }
    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down) override
    {
        g.setColour (c.brighter (down ? 0.2f : over ? 0.08f : 0.0f).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.4f));
        g.fillRoundedRectangle (b.getLocalBounds().toFloat(), 8.0f);
    }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font (15.0f, true); }
};

class Panel : public juce::Component, private juce::Timer
{
public:
    Panel() : office (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Sequenze Codici").getChildFile ("codici.json"), server())
    {
        for (auto* e : { &keyId, &key, &name }) { addChildComponent (e); e->setFont (font (17.0f)); e->setIndents (10, 9); }
        keyId.setTextToShowWhenEmpty ("keyID", grey); key.setTextToShowWhenEmpty ("applicationKey", grey); key.setPasswordCharacter (0x2022);
        name.setTextToShowWhenEmpty ("Nome", grey);
        name.onReturnKey = [this] { make.onClick(); };
        for (int m : { 1, 3, 6, 12 }) months.addItem (juce::String (m) + (m == 1 ? " mese" : " mesi"), m);
        for (int g : { 1, 2, 5, 10 }) space.addItem (juce::String (g) + " GB", g);
        months.setSelectedId (3); space.setSelectedId (2);
        addChildComponent (months); addChildComponent (space);
        for (auto* b : { &connect, &make, &pub, &page }) { addChildComponent (b); }
        connect.setToggleState (true, juce::dontSendNotification); make.setToggleState (true, juce::dontSendNotification);
        page.onClick = [] { juce::URL ("https://secure.backblaze.com/app_keys.htm").launchInDefaultBrowser(); };
        connect.onClick = [this] { const auto a = keyId.getText(), b = key.getText(); run ([this, a, b] { return office.link (a, b); }, "Collegato"); key.clear(); };
        make.onClick = [this]
        {
            const auto n = name.getText(); const int d = daysOf (months.getSelectedId()); const double g = space.getSelectedId();
            run ([this, n, d, g] { return office.add (n, d, g); }, "Codice pronto: premi Copia"); name.clear();
        };
        pub.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (office.publicKey()); say ("Chiave pubblica copiata"); };
        view.setViewedComponent (&list, false); view.setScrollBarsShown (true, false); addChildComponent (view);
        setSize (760, 560);
        refresh();
    }
    ~Panel() override { if (worker.joinable()) worker.join(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (black);
        g.setColour (white); g.setFont (font (26.0f, true));
        g.drawText ("Codici", 28, 22, 300, 34, juce::Justification::centredLeft);
        g.setFont (font (15.0f)); g.setColour (wrong ? red : grey);
        g.drawText (busy ? juce::String ("Un momento...") : message, 28, getHeight() - 44, getWidth() - 56, 26, juce::Justification::centredLeft);
        if (! office.linked())
        {
            g.setColour (grey); g.setFont (font (16.0f));
            g.drawFittedText ("In Backblaze apri Application Keys e premi \"Generate New Master Application Key\".\nIncolla qui i due valori. Restano su questo computer.", 28, 74, getWidth() - 56, 52, juce::Justification::topLeft, 3);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (28, 0);
        pub.setBounds (getWidth() - 28 - 200, 22, 200, 34);
        const int y = 138;
        page.setBounds (28, y, 240, 38); keyId.setBounds (28, y + 54, getWidth() - 56, 40); key.setBounds (28, y + 104, getWidth() - 56, 40); connect.setBounds (28, y + 160, 160, 42);
        auto top = r.withY (74).withHeight (40);
        make.setBounds (top.removeFromRight (130)); top.removeFromRight (10);
        space.setBounds (top.removeFromRight (92)); top.removeFromRight (10); months.setBounds (top.removeFromRight (110)); top.removeFromRight (10); name.setBounds (top);
        view.setBounds (28, 130, getWidth() - 56, getHeight() - 130 - 54);
        layoutList();
    }

private:
    static juce::String server() { return juce::SystemStats::getEnvironmentVariable ("SEQUENZE_B2", "https://api.backblazeb2.com"); }
    static int daysOf (int m) { return m == 12 ? 365 : m * 31 - m / 3; } // 3 months: 92 days

    struct Row : juce::Component
    {
        Row (Panel& o, Person who) : owner (o), p (std::move (who))
        {
            for (auto* b : { &copy, &more, &stop }) addAndMakeVisible (b);
            copy.setEnabled (! p.blocked); stop.setEnabled (! p.blocked); more.setButtonText (p.blocked ? "Riattiva" : "Prolunga");
            copy.onClick = [this] { juce::SystemClipboard::copyTextToClipboard (p.text); owner.say ("Codice di " + p.name + " copiato"); };
            more.onClick = [this] { owner.sure ("Un codice nuovo per " + p.name + "?", "3 mesi da quando lo inserisce. Quello di prima smette di aprire il cloud.", [&o = owner, id = p.id] { o.run ([&o, id] { return o.office.renew (id, daysOf (3)); }, "Codice nuovo pronto: premi Copia"); }); };
            stop.onClick = [this] { owner.sure ("Blocco " + p.name + "?", "Il suo cloud si chiude subito e l'app si ferma alla prossima apertura con internet. I suoi brani restano.", [&o = owner, id = p.id] { o.run ([&o, id] { return o.office.block (id); }, "Bloccato"); }); };
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (row); g.fillRoundedRectangle (getLocalBounds().toFloat().withTrimmedBottom (8.0f), 10.0f);
            g.setColour (white); g.setFont (font (18.0f, true)); g.drawText (p.name, 16, 9, getWidth() - 340, 24, juce::Justification::centredLeft);
            const bool over = permit::today() > p.lastDay;
            g.setColour (p.blocked || over ? red : grey); g.setFont (font (14.0f));
            g.drawText (p.blocked ? juce::String ("Bloccato") : (over ? "Scaduto il " : "Al massimo fino al ") + dateOf (p.lastDay) + "    " + juce::String (p.gigabytes, 0) + " GB", 16, 33, getWidth() - 340, 20, juce::Justification::centredLeft);
        }
        void resized() override
        {
            auto r = getLocalBounds().withTrimmedBottom (8).reduced (12);
            stop.setBounds (r.removeFromRight (92)); r.removeFromRight (8); more.setBounds (r.removeFromRight (100)); r.removeFromRight (8); copy.setBounds (r.removeFromRight (88));
        }
        Panel& owner; Person p;
        juce::TextButton copy { "Copia" }, more { "Prolunga" }, stop { "Blocca" };
    };

    void sure (const juce::String& t, const juce::String& m, std::function<void()> yes)
    {
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::NoIcon).withTitle (t).withMessage (m).withButton ("Si'").withButton ("No").withAssociatedComponent (this),
                                      [yes] (int r) { if (r == 1) yes(); });
    }
    void say (const juce::String& m, bool bad = false) { message = m; wrong = bad; repaint(); }
    void run (std::function<juce::String()> what, const juce::String& done)
    {
        if (busy) return;
        if (worker.joinable()) worker.join();
        busy = true; ready = false; good = done; setEnabled (false); repaint();
        worker = std::thread ([this, what] { result = what(); ready = true; });
        startTimerHz (20);
    }
    void timerCallback() override
    {
        if (! ready) return;
        stopTimer(); worker.join(); busy = false; setEnabled (true);
        say (result.isEmpty() ? good : result, result.isNotEmpty());
        refresh();
    }
    void refresh()
    {
        const bool on = office.linked();
        for (auto* c : std::initializer_list<juce::Component*> { &keyId, &key, &connect, &page }) c->setVisible (! on);
        for (auto* c : std::initializer_list<juce::Component*> { &name, &months, &space, &make, &view, &pub }) c->setVisible (on);
        rows.clear();
        for (auto p = office.people().rbegin(); p != office.people().rend(); ++p) list.addAndMakeVisible (rows.add (new Row (*this, *p)));
        layoutList(); repaint();
    }
    void layoutList()
    {
        const int w = view.getWidth() - 12;
        list.setSize (juce::jmax (10, w), rows.size() * 74);
        for (int i = 0; i < rows.size(); ++i) rows[i]->setBounds (0, i * 74, w, 74);
    }

    Office office;
    juce::TextEditor keyId, key, name;
    juce::ComboBox months, space;
    juce::TextButton connect { "Collega" }, make { "Crea codice" }, pub { "Copia chiave pubblica" }, page { "Apri la pagina di Backblaze" };
    juce::Viewport view; juce::Component list; juce::OwnedArray<Row> rows;
    juce::String message, good, result; bool wrong = false, busy = false; std::atomic<bool> ready { false };
    std::thread worker;
};

class App : public juce::JUCEApplication
{
    const juce::String getApplicationName() override { return "Sequenze Codici"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }
    void initialise (const juce::String&) override { juce::LookAndFeel::setDefaultLookAndFeel (&look); window = std::make_unique<Window>(); }
    void shutdown() override { window.reset(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    struct Window : juce::DocumentWindow
    {
        Window() : DocumentWindow ("Sequenze Codici", black, DocumentWindow::closeButton | DocumentWindow::minimiseButton)
        {
            setUsingNativeTitleBar (true); setContentOwned (new Panel(), true); setResizable (true, false); setResizeLimits (640, 420, 1400, 1200);
            centreWithSize (getWidth(), getHeight()); setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    Look look;
    std::unique_ptr<Window> window;
};
} // namespace
START_JUCE_APPLICATION (App)
