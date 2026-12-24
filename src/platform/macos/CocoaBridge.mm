#import <AppKit/AppKit.h>
#include "platform/NativeView.h"
#include <Cocoa_Window.hxx>
#include <cmath>

namespace rcv {
namespace {
NSView* nativeView(WId id) {
    NSCAssert([NSThread isMainThread], @"AppKit requires main thread");
    NSView* view = reinterpret_cast<NSView*>(id);
    return [view isKindOfClass:NSView.class] && view.window ? view : nil;
}

QSize pixels(NSView* view) {
    if (!view) return {};
    NSRect rect = [view convertRectToBacking:view.bounds];
    return {int(std::lround(rect.size.width)), int(std::lround(rect.size.height))};
}

// Qt owns the native child. OCCT owns the GL context and swaps its buffers.
// Keep OCCT's projection and selection grid in the drawable's backing pixels.
class RetinaWindow final : public Cocoa_Window {
public:
    explicit RetinaWindow(NSView* view) : Cocoa_Window(view) {}
    void Size(int& width, int& height) const override {
        const auto size = pixels(HView());
        width = size.width();
        height = size.height();
    }
    double DevicePixelRatio() const override { return HView().window.backingScaleFactor; }
};
}

Handle(Aspect_Window) wrapView(WId id) {
    NSView* view = nativeView(id);
    if (pixels(view).isEmpty()) return {};
    view.wantsBestResolutionOpenGLSurface = YES;
    return new RetinaWindow(view);
}

QSize backingSize(WId id) { return pixels(nativeView(id)); }

// Keep a user-requested conversion classified as such if its window is
// covered. Allow both display and system idle sleep. The active request
// releases the token on completion, failure, cancellation or window close.
class ImportActivity {
public:
    ImportActivity() : token_([[NSProcessInfo.processInfo
        beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep
        reason:@"Open STEP document"] retain]) {}
    ImportActivity(const ImportActivity&) = delete;
    ~ImportActivity() {
        [NSProcessInfo.processInfo endActivity:token_];
        [token_ release];
    }
private:
    id<NSObject> token_;
};

std::shared_ptr<ImportActivity> beginStepActivity() {
    return std::make_shared<ImportActivity>();
}
}
