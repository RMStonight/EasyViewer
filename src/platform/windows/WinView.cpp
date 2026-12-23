// Standard_Macro.hxx defines NOUSER and NOKERNEL before including windows.h.
// Request the Win32 declarations needed by the bridge first.
#include <windows.h>
#include <WNT_Window.hxx>
#include "platform/NativeView.h"

namespace rcv {
QSize backingSize(WId id) {
    // Qt 6 is per-monitor DPI aware. GetClientRect and WNT_Window::Size
    // return the same physical pixels, including at fractional scales.
    const auto hwnd = reinterpret_cast<HWND>(id);
    RECT rect{};
    if (!hwnd || ::GetWindowThreadProcessId(hwnd, nullptr) != ::GetCurrentThreadId()
              || !::GetClientRect(hwnd, &rect)) return {};
    return {int(rect.right - rect.left), int(rect.bottom - rect.top)};
}

Handle(Aspect_Window) wrapView(WId id) {
    if (backingSize(id).isEmpty()) return {};
    // The foreign-handle constructor leaves both visibility and destruction
    // of the HWND to Qt. OCCT creates the WGL context in V3d_View::SetWindow.
    return new WNT_Window(reinterpret_cast<HWND>(id));
}
}
