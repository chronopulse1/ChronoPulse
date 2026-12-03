#pragma once

/*
    SignalScopeVersion.h

    Public package version for the Signal Scope Displays library.

    Version policy:
        MAJOR changes when public API compatibility is broken.
        MINOR changes when features are added without breaking existing API.
        PATCH changes for fixes, cleanup, documentation, or internal changes.

    Current version:
        1.4.15
*/

#define SIGNALSCOPE_VERSION_MAJOR 1
#define SIGNALSCOPE_VERSION_MINOR 4
#define SIGNALSCOPE_VERSION_PATCH 15

#define SIGNALSCOPE_VERSION_STRING "1.4.15"

namespace signalscope {

inline constexpr int versionMajor() { return SIGNALSCOPE_VERSION_MAJOR; }
inline constexpr int versionMinor() { return SIGNALSCOPE_VERSION_MINOR; }
inline constexpr int versionPatch() { return SIGNALSCOPE_VERSION_PATCH; }
inline constexpr const char *versionString() { return SIGNALSCOPE_VERSION_STRING; }

} // namespace signalscope
