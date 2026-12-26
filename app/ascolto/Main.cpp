#include "Ascolto.h"

class ListenApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Sequenze Ascolto"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return false; }
    void initialise (const juce::String&) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&look);
        window = std::make_unique<Window>();
    }
    void shutdown() override { window.reset(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window : public juce::DocumentWindow
    {
        Window() : DocumentWindow ("Sequenze Ascolto", juce::Colour (0xff1c1e21), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new ascolto::View(), true);
            setResizable (true, true);
            setResizeLimits (860, 460, 3000, 2400);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    ui::LookAndFeel look;
    std::unique_ptr<Window> window;
};
START_JUCE_APPLICATION (ListenApplication)
