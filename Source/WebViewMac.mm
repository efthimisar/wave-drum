#include <juce_gui_extra/juce_gui_extra.h>
#import <WebKit/WebKit.h>

// WKWebView fills itself with white until its page has drawn, which shows as a flash each time
// the window opens. Without its own background, the dark window behind it is seen instead.
void clearWebViewBackground (juce::Component& web)
{
    for (auto* child : web.getChildren())
        if (auto* holder = dynamic_cast<juce::NSViewComponent*> (child))
        {
            auto* view = (NSView*) holder->getView();
            if (! [view isKindOfClass: [WKWebView class]]) continue;
            @try { [view setValue: @NO forKey: @"drawsBackground"]; }
            @catch (NSException*) {} // a macOS without this setting: only the flash comes back
        }
}
