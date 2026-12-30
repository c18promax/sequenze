#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>
#include "FullScreen.h"

@interface SequenzeGreenButton : NSObject
{
@public
    std::function<void()> action;
}
- (void) pressed: (id) sender;
- (void) screensChanged: (NSNotification*) n;
@end

namespace fullscreen
{
static SequenzeGreenButton* target = nil;
static NSWindow* covered = nil;
static NSRect frameBefore;
static NSWindowStyleMask maskBefore;
static NSRect smallFrame = { { 0, 0 }, { 0, 0 } };

static NSWindow* windowOf (juce::Component& c)
{
    auto* peer = c.getPeer();
    return peer != nullptr ? [(NSView*) peer->getNativeHandle() window] : nil;
}

static void hookGreenButton (NSWindow* w)
{
    // not the system's full screen, neither from the button nor from the Window menu
    [w setCollectionBehavior: NSWindowCollectionBehaviorFullScreenNone | NSWindowCollectionBehaviorManaged];
    if (NSButton* b = [w standardWindowButton: NSWindowZoomButton])
    {
        [b setTarget: target];
        [b setAction: @selector (pressed:)];
        [b setEnabled: YES];
    }
}

void attach (juce::Component& c, std::function<void()> onGreenButton)
{
    if (target == nil)
    {
        target = [[SequenzeGreenButton alloc] init];
        [[NSNotificationCenter defaultCenter] addObserver: target selector: @selector (screensChanged:)
                                                     name: NSApplicationDidChangeScreenParametersNotification object: nil];
    }
    target->action = std::move (onGreenButton);
    if (NSWindow* w = windowOf (c)) hookGreenButton (w);
}

// macOS and JUCE both keep windows below the menu bar and above a smallest size: not this one while it covers the screen
static NSRect (*constrainBefore) (id, SEL, NSRect, NSScreen*) = nullptr;
static NSRect constrainNow (id self, SEL sel, NSRect r, NSScreen* s) { return self == covered ? r : constrainBefore (self, sel, r, s); }

static void letItCover (NSWindow* w)
{
    if (constrainBefore != nullptr) return;
    const SEL sel = @selector (constrainFrameRect:toScreen:);
    Method m = class_getInstanceMethod ([w class], sel);
    constrainBefore = (NSRect (*) (id, SEL, NSRect, NSScreen*)) method_getImplementation (m);
    class_replaceMethod ([w class], sel, (IMP) constrainNow, method_getTypeEncoding (m));
}

static void fit (NSWindow* w)
{
    NSScreen* s = [w screen] != nil ? [w screen] : [NSScreen mainScreen];
    if (s != nil) [w setFrame: [s frame] display: YES];
}

static NSRect roomFor (NSWindow* w)
{
    NSScreen* s = [w screen] != nil ? [w screen] : [NSScreen mainScreen];
    return s != nil ? [s visibleFrame] : [w frame];
}

bool isFilled (juce::Component& c)
{
    NSWindow* w = windowOf (c);
    if (w == nil || w == covered) return false;
    const NSRect f = [w frame], r = roomFor (w);
    // (a window made as big as it goes by hand, or by macOS with its small margins, counts too)
    return NSWidth (f) >= NSWidth (r) - 24.0 && NSHeight (f) >= NSHeight (r) - 24.0;
}

void fill (juce::Component& c, bool on)
{
    NSWindow* w = windowOf (c);
    if (w == nil || w == covered) return;
    if (on)
    {
        if (! isFilled (c)) smallFrame = [w frame];
        [w setFrame: roomFor (w) display: YES];
        return;
    }
    NSRect r = smallFrame;
    if (NSWidth (r) < 1.0) // never seen smaller: four fifths of the room, in the middle
    {
        const NSRect room = roomFor (w);
        r = NSInsetRect (room, NSWidth (room) * 0.1, NSHeight (room) * 0.1);
    }
    [w setFrame: r display: YES];
}

bool cover (juce::Component& c, bool on)
{
    NSWindow* w = windowOf (c);
    if (w == nil || on == (covered != nil)) return covered != nil;
    NSResponder* first = [w firstResponder];
    if (on)
    {
        if ([w isMiniaturized]) [w deminiaturize: nil];
        frameBefore = [w frame];
        maskBefore = [w styleMask];
        covered = w;
        letItCover (w);
        [NSApp setPresentationOptions: NSApplicationPresentationAutoHideMenuBar | NSApplicationPresentationAutoHideDock];
        [w setStyleMask: NSWindowStyleMaskBorderless];
        [w setHasShadow: NO];
        fit (w);
    }
    else
    {
        covered = nil;
        [NSApp setPresentationOptions: NSApplicationPresentationDefault];
        [w setStyleMask: maskBefore];
        [w setHasShadow: YES];
        [w setTitle: @PBC_APP_NAME];
        [w setFrame: frameBefore display: YES];
        hookGreenButton (w); // the style made new buttons
    }
    [w makeKeyAndOrderFront: nil];
    if (on) dispatch_async (dispatch_get_main_queue(), ^{ if (covered != nil) fit (covered); }); // once more when the menu bar is away
    if (first != nil) [w makeFirstResponder: first];
    return covered != nil;
}

void refit (juce::Component& c)
{
    if (NSWindow* w = windowOf (c); w != nil && w == covered) fit (w);
}

void setIcon (juce::Component&, const juce::Image& icon)
{
    juce::MemoryOutputStream png;
    juce::PNGImageFormat().writeImageToStream (icon, png);
    if (NSImage* image = [[NSImage alloc] initWithData: [NSData dataWithBytes: png.getData() length: png.getDataSize()]])
    {
        [NSApp setApplicationIconImage: image];
        [image release];
    }
}

float notchHeight (juce::Component& c)
{
    if (@available (macOS 12.0, *))
        if (NSWindow* w = windowOf (c))
            if (NSScreen* s = [w screen]) return (float) [s safeAreaInsets].top;
    return 0.0f;
}

juce::String menuText()
{
    juce::String out;
    for (NSMenuItem* top in [[NSApp mainMenu] itemArray])
    {
        out << "MENU " << juce::String::fromUTF8 ([[top title] UTF8String]) << "\n";
        for (NSMenuItem* i in [[top submenu] itemArray])
        {
            const auto mods = [i keyEquivalentModifierMask];
            out << "MENU    " << ([i isSeparatorItem] ? juce::String ("--") : juce::String::fromUTF8 ([[i title] UTF8String])) << ([i isEnabled] ? "" : "  (spenta)") << ([i state] == NSControlStateValueOn ? "  (spunta)" : "");
            if ([[i keyEquivalent] length] > 0)
                out << "  [" << (mods & NSEventModifierFlagControl ? "ctrl " : "") << (mods & NSEventModifierFlagOption ? "alt " : "") << (mods & NSEventModifierFlagShift ? "shift " : "")
                    << (mods & NSEventModifierFlagCommand ? "cmd " : "") << juce::String::fromUTF8 ([[i keyEquivalent] UTF8String]) << "]";
            out << "\n";
        }
    }
    return out;
}

static void screensChanged() { if (covered != nil) fit (covered); }
}

@implementation SequenzeGreenButton
- (void) pressed: (id) sender { juce::ignoreUnused (sender); if (action) action(); }
- (void) screensChanged: (NSNotification*) n { juce::ignoreUnused (n); fullscreen::screensChanged(); }
@end
