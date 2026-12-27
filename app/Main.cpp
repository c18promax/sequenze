#include "MainComponent.h"
#include <juce_gui_basics/juce_gui_basics.h>

class PlaybackApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Sequenze"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String& commandLine) override
    {
        juce::Desktop::getInstance().setScreenSaverEnabled (false); // no display sleep during a service
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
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
        }

        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    ui::LookAndFeel lookAndFeel;
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (PlaybackApplication)
