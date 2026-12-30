#include "FullScreen.h"
#include "MainComponent.h"
#include "MenuBar.h"
#include <juce_gui_basics/juce_gui_basics.h>
#if JUCE_MAC || JUCE_LINUX
 #include <sys/resource.h>
#endif

class PlaybackApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return PBC_APP_NAME; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String& commandLine) override
    {
       #if JUCE_MAC || JUCE_LINUX
        // a Mac app may keep 256 files open: a song of 44 tracks with the next one ready is not far from it
        rlimit limit {};
        if (getrlimit (RLIMIT_NOFILE, &limit) == 0 && limit.rlim_cur < 4096)
        {
            limit.rlim_cur = limit.rlim_max == RLIM_INFINITY ? (rlim_t) 4096 : juce::jmin ((rlim_t) 4096, limit.rlim_max);
            setrlimit (RLIMIT_NOFILE, &limit);
        }
       #endif
        juce::Desktop::getInstance().setScreenSaverEnabled (false); // no display sleep during a service
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        // the lines that JUCE itself puts in the Mac's app menu
        juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (
            "language: Italian\n\"Services\" = \"Servizi\"\n\"Hide\" = \"Nascondi\"\n\"Hide Others\" = \"Nascondi altre\"\n\"Show All\" = \"Mostra tutte\"\n\"Quit\" = \"Esci da\"\n", false));
        window = std::make_unique<MainWindow> (getApplicationName());
        openFile (commandLine);
    }
    void anotherInstanceStarted (const juce::String& commandLine) override { openFile (commandLine); } // on the Mac also a file opened from the Finder

    void shutdown() override
    {
        window.reset(); // saves the current song
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }
    void systemRequestedQuit() override { quit(); }

private:
    void openFile (const juce::String& commandLine)
    {
        const auto path = commandLine.trim().unquoted();
        if (! path.endsWithIgnoreCase (".sequenza") || ! juce::File::isAbsolutePath (path) || window == nullptr) return;
        if (auto* mc = dynamic_cast<MainComponent*> (window->getContentComponent()))
            mc->openSidecar (juce::File (path));
    }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name, juce::Colour (0xff1c1e21), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (MainComponent::minWidth, MainComponent::minHeight, 4000, 3000);
            auto w = getWidth(), h = getHeight();
            if (const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) // zoomed in: never larger than the screen
            {
                w = juce::jmin (w, d->userArea.getWidth());
                h = juce::jmin (h, d->userArea.getHeight() - 28);
            }
            centreWithSize (w, h);
            setVisible (true);

            auto* mc = dynamic_cast<MainComponent*> (getContentComponent());
            mc->onFullScreen = [this] { coverScreen (! covering); };
            mc->onLookChanged = [this] { updateIcon(); if (covering) { fullscreen::refit (*this); updateNotch(); } };
            updateIcon();
            mc->onFillScreen = [this] { fullscreen::fill (*this, ! fullscreen::isFilled (*this)); };
            mc->isScreenFilled = [this] { return fullscreen::isFilled (*this); };
            fullscreen::attach (*this, [this] { greenButton(); });
            menuBar = std::make_unique<MenuBar> (*mc, *this, [this] { coverScreen (! covering); });
            menuBar->attach();
           #if PBC_SELFTEST
            selfTest();
           #endif
        }

        // two steps: first as big as it can be with menu bar and Dock in sight, then the whole screen
        void greenButton()
        {
            if (! covering && ! fullscreen::isFilled (*this)) fullscreen::fill (*this, true);
            else coverScreen (! covering);
        }

        void coverScreen (bool on)
        {
            covering = fullscreen::cover (*this, on);
            setBackgroundColour (covering ? juce::Colours::black : juce::Colour (0xff1c1e21));
            updateNotch();
            if (auto* mc = dynamic_cast<MainComponent*> (getContentComponent()))
            {
                mc->coveringScreen = covering;
                mc->grabKeyboardFocus();
            }
        }

        void updateIcon()
        {
            if (iconOf == (int) ui::currentSkin) return;
            iconOf = (int) ui::currentSkin;
            fullscreen::setIcon (*this, ui::appIcon (ui::currentSkin, 512));
        }

        // The skins with the title on the left have nothing in the middle at the top: they go up to the edge.
        // The others have the transport there: they start below the notch.
        void updateNotch()
        {
            const float scale = juce::Desktop::getInstance().getGlobalScaleFactor();
            const float notch = testNotch >= 0.0f ? testNotch : fullscreen::notchHeight (*this);
            const int now = covering && ! ui::board() ? (int) std::ceil (notch / scale) : 0;
            if (now == notchInset) return;
            notchInset = now;
            resized();
        }
        juce::BorderSize<int> getContentComponentBorder() const override
        {
            auto b = DocumentWindow::getContentComponentBorder();
            b.setTop (b.getTop() + notchInset);
            return b;
        }

       #if PBC_SELFTEST
        void selfTest()
        {
            auto say = [this] (const juce::String& what)
            {
                const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds());
                auto* c = getContentComponent();
                std::printf ("PROVA %s | finestra %s | schermo %s | contenuto %s\n", what.toRawUTF8(), getScreenBounds().toString().toRawUTF8(),
                             d != nullptr ? d->totalArea.toString().toRawUTF8() : "?", c->getScreenBounds().toString().toRawUTF8());
                std::fflush (stdout);
                juce::ChildProcess p;
                p.start ("screencapture -x " + juce::File::getCurrentWorkingDirectory().getChildFile (what + ".png").getFullPathName());
                p.waitForProcessToFinish (5000);
            };
            auto skin = [this] (int s) { auto* mc = dynamic_cast<MainComponent*> (getContentComponent()); mc->setSkin (s); };
            const std::vector<std::pair<int, std::function<void()>>> steps {
                { 2500, [] { std::printf ("%s", fullscreen::menuText().toRawUTF8()); std::fflush (stdout); } }, { 3000, [=] { skin (3); } }, { 4000, [=] { say ("1-finestra"); } },
                { 5000, [=, this] { greenButton(); } }, { 6500, [=] { say ("2-riempita"); } },
                { 7000, [=, this] { greenButton(); } }, { 9000, [=] { say ("3-tutto-schermo"); } },
                { 9500, [=, this] { testNotch = 38.0f; skin (2); } }, { 11000, [=] { say ("4-skin-vecchia-notch"); } },
                { 11500, [=, this] { skin (4); coverScreen (false); } }, { 13500, [=] { say ("5-tornata-riempita"); } },
                { 14000, [=, this] { fullscreen::fill (*this, false); } }, { 15500, [=] { say ("6-finestra-di-prima"); } },
                { 16000, [=, this] { coverScreen (true); } }, { 18000, [=] { say ("7-dal-menu"); } },
                { 18500, [=, this] { coverScreen (false); } }, { 20500, [=] { say ("8-finestra-di-prima"); } },
                { 21000, [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); } } };
            for (const auto& [ms, f] : steps) juce::Timer::callAfterDelay (ms, f);
        }
       #endif

        ~MainWindow() override { menuBar.reset(); } // before what it looks at

        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

    private:
        std::unique_ptr<MenuBar> menuBar;
        bool covering = false;
        int iconOf = -1;
        int notchInset = 0;
        float testNotch = -1.0f;
    };

    ui::LookAndFeel lookAndFeel;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (PlaybackApplication)
