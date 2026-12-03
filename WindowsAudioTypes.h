#pragma once
#include <QtGlobal>
#if defined(Q_OS_WIN)
#include <string>
#include <vector>
#include <optional>
#include <windows.h>

namespace WindowsAudio
{

enum class AudioBoolStatus
{
    Unsupported,
    Unknown,
    Disabled,
    Enabled
};

struct AudioDeviceInfo
{
    std::wstring endpointId;
    std::wstring endpointFriendlyName;
    std::wstring deviceName;
    std::wstring adapterInterfaceName;
    bool isCapture = false;
    bool isDefault = false;
    DWORD state = 0;
};

struct OperationResult
{
    bool ok = false;
    HRESULT hr = S_OK;
    std::wstring message;
};

const wchar_t* toString(AudioBoolStatus status);

} // namespace WindowsAudio
#endif