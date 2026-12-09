#include "windowstatetrace.h"
#include <qt_windows.h>

namespace {
QRect rectFromEdges( const RECT& rect )
{
    return { int( rect.left ), int( rect.top ), int( rect.right - rect.left ),
             int( rect.bottom - rect.top ) };
}
}

void WindowStateTrace::nativeMessage( const QWidget& window, const void* message )
{
    const auto& msg = *static_cast<const MSG*>( message );
    const char* event = nullptr;
    switch ( msg.message ) {
    case WM_STYLECHANGED:
        if ( msg.wParam != static_cast<WPARAM>( GWL_STYLE ) ) return;
        event = "style-changed";
        break;
    case WM_WINDOWPOSCHANGED: event = "position-changed"; break;
    case WM_EXITSIZEMOVE: event = "end-move-resize"; break;
    case WM_SYSCOMMAND:
        switch ( msg.wParam & 0xfff0 ) {
        case SC_MAXIMIZE: event = "system-maximize"; break;
        case SC_RESTORE: event = "system-restore"; break;
        case SC_MINIMIZE: event = "system-minimize"; break;
        case SC_MOVE: event = "system-move"; break;
        case SC_SIZE: event = "system-size"; break;
        default: return;
        }
        break;
    default: return;
    }
    if ( !logging::needLogging( QtInfoMsg ) ) return;

    const auto monitor = MonitorFromWindow( msg.hwnd, MONITOR_DEFAULTTONEAREST );
    RECT frame{};
    MONITORINFO info{};
    info.cbSize = sizeof( info );
    if ( !GetWindowRect( msg.hwnd, &frame ) || !GetMonitorInfoW( monitor, &info ) ) return;

    const auto hwndId = reinterpret_cast<quintptr>( msg.hwnd );
    const auto monitorId = reinterpret_cast<quintptr>( monitor );
    const bool matches = EqualRect( &frame, &info.rcMonitor );
    if ( msg.message == WM_WINDOWPOSCHANGED && lastHwnd == hwndId &&
         lastMonitor == monitorId && lastMatchesMonitor == matches ) return;
    lastHwnd = hwndId;
    lastMonitor = monitorId;
    lastMatchesMonitor = matches;

    auto log = qInfo().nospace();
    log << "[window-state] hwnd=" << Qt::hex << hwndId << Qt::dec << " event=" << event;
    if ( msg.message == WM_STYLECHANGED ) {
        const auto& change = *reinterpret_cast<const STYLESTRUCT*>( msg.lParam );
        log << " oldStyle=0x" << Qt::hex << change.styleOld
            << " newStyle=0x" << change.styleNew << Qt::dec;
    }
    log << " style=0x" << Qt::hex << static_cast<DWORD>( GetWindowLongPtrW( msg.hwnd, GWL_STYLE ) )
        << Qt::dec << " qt=" << window.windowState() << " maximized=" << bool( IsZoomed( msg.hwnd ) )
        << " frame=" << rectFromEdges( frame ) << " monitor=" << rectFromEdges( info.rcMonitor )
        << " workArea=" << rectFromEdges( info.rcWork ) << " matchesMonitor=" << matches;
}
