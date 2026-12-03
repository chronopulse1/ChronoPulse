#pragma once
#include <QtGlobal>
#if defined(Q_OS_WIN)
#include "WindowsAudioTypes.h"

namespace WindowsAudio
{

class WindowsAudioApi
{
public:
    WindowsAudioApi();
    ~WindowsAudioApi();

    // Device listing and lookup.
    std::vector<AudioDeviceInfo> listAudioDevices(bool captureOnly = false) const;

    std::optional<AudioDeviceInfo>
    findMicByExactEndpointFriendlyName(const std::wstring& endpointFriendlyName) const;

    std::vector<AudioDeviceInfo>
    findMicBySubstring(const std::wstring& micSubstring,
                       const std::wstring& deviceSubstring = L"") const;

    std::optional<AudioDeviceInfo>
    findMicByEndpointId(const std::wstring& endpointId) const;

    // Convenience selection:
    // 1. exact endpoint-friendly-name first
    // 2. substring fallback only if no exact endpoint-friendly-name match exists
    std::optional<AudioDeviceInfo>
    findMicExactFriendlyNameThenSubstring(const std::wstring& micNameOrSubstring,
                                          const std::wstring& deviceSubstring = L"") const;

    // Microphone gain (implemented by the Windows endpoint-volume API).
    std::optional<float> getMicGainPercent(const std::wstring& endpointId) const;
    OperationResult setMicGainPercent(const std::wstring& endpointId, float percent) const;

    // Hardware AGC.
    AudioBoolStatus getAgcStatus(const std::wstring& endpointId) const;
    OperationResult setAgcStatus(const std::wstring& endpointId, bool enabled) const;

    // Windows endpoint "Enable audio enhancements" / system effects.
    // Availability follows the active Windows Fx store: either a recognized
    // master state or an active registered APO exposes the Off/default choice.
    bool hasAudioEnhancements(const std::wstring& endpointId) const;
    AudioBoolStatus getAudioEnhancementsStatus(const std::wstring& endpointId) const;
    std::wstring getAudioEnhancementsDebugString(const std::wstring& endpointId) const;
    OperationResult setAudioEnhancementsStatus(const std::wstring& endpointId, bool enabled) const;
};

} // namespace WindowsAudio
#endif
