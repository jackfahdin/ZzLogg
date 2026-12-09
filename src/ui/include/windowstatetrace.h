#pragma once

#include <QWidget>

#ifdef Q_OS_WIN
#include "log.h"

struct WindowStateTrace {
    void nativeMessage( const QWidget& window, const void* message );
    quintptr lastHwnd = 0;
    quintptr lastMonitor = 0;
    bool lastMatchesMonitor = false;
};

inline void logWindowAction( const QWidget& window, const char* action )
{
    LOG_INFO << "[window-state] hwnd=" << Qt::hex << window.internalWinId() << Qt::dec
             << " action=" << action << " qt=" << window.windowState();
}
#else
inline void logWindowAction( const QWidget&, const char* ) {}
#endif
