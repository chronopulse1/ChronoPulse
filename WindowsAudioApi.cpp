#include <QtGlobal>
#if defined(Q_OS_WIN)
#include "WindowsAudioApi.h"

#ifndef UNICODE
#define UNICODE
#endif

#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <devicetopology.h>
#include <propsys.h>
#include <wrl/client.h>
#include <mmreg.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <set>
#include <sstream>

using Microsoft::WRL::ComPtr;

namespace WindowsAudio
{

// Local PROPERTYKEY definitions avoid PKEY_* unresolved linker problems
// with some MinGW/CMake setups.
//
// PKEY_Device_DeviceDesc:
//   {A45C254E-DF1C-4EFD-8020-67D146A850E0}, 2
//
// PKEY_Device_FriendlyName:
//   {A45C254E-DF1C-4EFD-8020-67D146A850E0}, 14
//
// PKEY_DeviceInterface_FriendlyName:
//   {026E516E-B814-414B-83CD-856D6FEF4822}, 2
//
// PKEY_AudioEndpoint_Disable_SysFx:
//   {1DA5D803-D492-4EDD-8C23-E0C0FFEE7F0E}, 5
//
static const PROPERTYKEY LOCAL_PKEY_Device_DeviceDesc =
{
    { 0xA45C254E, 0xDF1C, 0x4EFD, { 0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0 } },
    2
};

static const PROPERTYKEY LOCAL_PKEY_Device_FriendlyName =
{
    { 0xA45C254E, 0xDF1C, 0x4EFD, { 0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0 } },
    14
};

static const PROPERTYKEY LOCAL_PKEY_DeviceInterface_FriendlyName =
{
    { 0x026E516E, 0xB814, 0x414B, { 0x83, 0xCD, 0x85, 0x6D, 0x6F, 0xEF, 0x48, 0x22 } },
    2
};

static const PROPERTYKEY LOCAL_PKEY_AudioEndpoint_Disable_SysFx =
{
    { 0x1DA5D803, 0xD492, 0x4EDD, { 0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E } },
    5
};

// Property store holding the effect-pack binding for an endpoint.
//
// This GUID and property ID are NOT documented by Microsoft. They were derived
// empirically from eleven registry exports taken across three capture endpoints,
// three effect modes and three Voice Clarity sub-modes. The value is a string
// naming the software-device instance that supplies the endpoint's effects, for
// example:
//
//   SWD\DRIVERENUM\{96bedf2c-...}#VocaEffectPack&1&2e238634&0
//
// It exists as a top-level value in the Fx property store and is therefore
// reachable through getPropertyFromFxStore(), unlike the per-effect descriptor
// subkeys, which IPropertyStore cannot enumerate at all.
//
// It is used ONLY as an additional capability signal, never as state. It is not
// state-dependable: the same endpoint in the same mode was observed both with
// and without it. What held without exception across every export is the
// narrower relationship this code relies on - whenever the master value
// Disable_SysFx was absent, this value was present (7 of 7 such cases). That is
// exactly the gap it closes, because an absent master value is the condition
// under which the other capability signals also fail.
//
// Being undocumented, it may change or disappear in a future Windows release.
// Nothing depends on it: the Live-start enhancements write is unconditional, so
// a failure of this signal costs only the visibility of the user-facing
// selector before the first run, not enforcement.
static const GUID LOCAL_AUDIO_FX_EFFECT_PACK_GUID =
    { 0x9e6136e0, 0x57ab, 0x4949,
      { 0xb5, 0x7a, 0x36, 0x27, 0xbe, 0x14, 0x28, 0x55 } };

static const PROPERTYKEY LOCAL_AUDIO_FX_EFFECT_PACK_KEY =
    { LOCAL_AUDIO_FX_EFFECT_PACK_GUID, 100 };

// APO registration keys stored in the endpoint's FX property store. Their
// presence is the capability signal; Disable_SysFx is only the current state
// and may be absent while Windows uses Device Default Effects.
static constexpr GUID LOCAL_AUDIO_FX_PROPERTY_GUID =
{
    0xD04E05A6, 0x594B, 0x4FB6,
    { 0xA8, 0x0D, 0x01, 0xAF, 0x5E, 0xED, 0x7D, 0x1D }
};

// Each entry carries its documented PKEY name so that a diagnostic dump can
// report which specific registration an endpoint exposes. The name is used for
// logging only; detection continues to match on the PROPERTYKEY.
struct AudioFxRegistrationKey
{
    const wchar_t* name;
    PROPERTYKEY key;
};

static const std::array<AudioFxRegistrationKey, 8> LOCAL_AUDIO_FX_REGISTRATION_KEYS =
{{
    { L"PreMixEffectClsid",           { LOCAL_AUDIO_FX_PROPERTY_GUID, 1 } },
    { L"PostMixEffectClsid",          { LOCAL_AUDIO_FX_PROPERTY_GUID, 2 } },
    { L"StreamEffectClsid",           { LOCAL_AUDIO_FX_PROPERTY_GUID, 5 } },
    { L"ModeEffectClsid",             { LOCAL_AUDIO_FX_PROPERTY_GUID, 6 } },
    { L"EndpointEffectClsid",         { LOCAL_AUDIO_FX_PROPERTY_GUID, 7 } },
    { L"CompositeFX_StreamEffectClsid",   { LOCAL_AUDIO_FX_PROPERTY_GUID, 13 } },
    { L"CompositeFX_ModeEffectClsid",     { LOCAL_AUDIO_FX_PROPERTY_GUID, 14 } },
    { L"CompositeFX_EndpointEffectClsid", { LOCAL_AUDIO_FX_PROPERTY_GUID, 15 } }
}};

#ifndef ENDPOINT_SYSFX_ENABLED
#define ENDPOINT_SYSFX_ENABLED 0
#endif

#ifndef ENDPOINT_SYSFX_DISABLED
#define ENDPOINT_SYSFX_DISABLED 1
#endif

// Undocumented but widely used policy config COM interface.
//
// Why this is here:
//   The documented IMMDevice endpoint property store can expose
//   PKEY_AudioEndpoint_Disable_SysFx, but the Windows 11 UI "Audio enhancements"
//   setting is usually backed by the effects/Fx property store. IPolicyConfig
//   lets us read/write that Fx store by passing bFxStore = TRUE.
//
// This interface is intentionally used only for the audio-enhancements property.
// Gain uses the native IAudioEndpointVolume interface; AGC uses DeviceTopology.
struct DeviceShareMode;

struct IPolicyConfig : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(
        PCWSTR pszDeviceName,
        WAVEFORMATEX** ppFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(
        PCWSTR pszDeviceName,
        INT bDefault,
        WAVEFORMATEX** ppFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(
        PCWSTR pszDeviceName) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(
        PCWSTR pszDeviceName,
        WAVEFORMATEX* pEndpointFormat,
        WAVEFORMATEX* pMixFormat) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(
        PCWSTR pszDeviceName,
        INT bDefault,
        PINT64 pmftDefaultPeriod,
        PINT64 pmftMinimumPeriod) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(
        PCWSTR pszDeviceName,
        PINT64 pmftPeriod) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetShareMode(
        PCWSTR pszDeviceName,
        DeviceShareMode* pMode) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetShareMode(
        PCWSTR pszDeviceName,
        DeviceShareMode* pMode) = 0;

    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(
        PCWSTR pszDeviceName,
        BOOL bFxStore,
        const PROPERTYKEY& key,
        PROPVARIANT* pv) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(
        PCWSTR pszDeviceName,
        BOOL bFxStore,
        const PROPERTYKEY& key,
        PROPVARIANT* pv) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(
        PCWSTR pszDeviceName,
        ERole role) = 0;

    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(
        PCWSTR pszDeviceName,
        BOOL visible) = 0;
};

static const CLSID LOCAL_CLSID_PolicyConfig =
{
    0x870af99c, 0x171d, 0x4f9e,
    { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 }
};

static const IID LOCAL_IID_IPolicyConfig =
{
    0xf8679f50, 0x850a, 0x41cf,
    { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 }
};

static HRESULT createPolicyConfig(ComPtr<IPolicyConfig>& policyConfig)
{
    policyConfig.Reset();

    return CoCreateInstance(
        LOCAL_CLSID_PolicyConfig,
        nullptr,
        CLSCTX_INPROC_SERVER,
        LOCAL_IID_IPolicyConfig,
        reinterpret_cast<void**>(policyConfig.GetAddressOf()));
}

const wchar_t* toString(AudioBoolStatus status)
{
    switch (status)
    {
    case AudioBoolStatus::Unsupported: return L"Unsupported";
    case AudioBoolStatus::Unknown:     return L"Unknown";
    case AudioBoolStatus::Disabled:    return L"Disabled";
    case AudioBoolStatus::Enabled:     return L"Enabled";
    default:                           return L"Unknown";
    }
}

static std::wstring toLower(std::wstring s)
{
    std::transform(
        s.begin(),
        s.end(),
        s.begin(),
        [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });

    return s;
}

static bool equalsIgnoreCase(const std::wstring& a,
                             const std::wstring& b)
{
    return toLower(a) == toLower(b);
}

static bool containsIgnoreCase(const std::wstring& value,
                               const std::wstring& filter)
{
    if (filter.empty())
        return false;

    return toLower(value).find(toLower(filter)) != std::wstring::npos;
}

static bool propertyKeyEquals(const PROPERTYKEY& a,
                              const PROPERTYKEY& b)
{
    return IsEqualGUID(a.fmtid, b.fmtid) && a.pid == b.pid;
}

static std::wstring readStringProperty(IPropertyStore* props,
                                       const PROPERTYKEY& key)
{
    if (!props)
        return L"";

    PROPVARIANT value;
    PropVariantInit(&value);

    std::wstring result;

    HRESULT hr = props->GetValue(key, &value);
    if (SUCCEEDED(hr) && value.vt == VT_LPWSTR && value.pwszVal)
        result = value.pwszVal;

    PropVariantClear(&value);
    return result;
}

static std::wstring getDeviceId(IMMDevice* device)
{
    if (!device)
        return L"";

    LPWSTR id = nullptr;
    HRESULT hr = device->GetId(&id);

    std::wstring result;

    if (SUCCEEDED(hr) && id)
    {
        result = id;
        CoTaskMemFree(id);
    }

    return result;
}

static HRESULT createEnumerator(ComPtr<IMMDeviceEnumerator>& enumerator)
{
    return CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(enumerator.GetAddressOf()));
}

static std::optional<AudioDeviceInfo> readDeviceInfo(IMMDevice* device,
                                                     EDataFlow flow,
                                                     bool isDefault)
{
    if (!device)
        return std::nullopt;

    AudioDeviceInfo info;
    info.isCapture = (flow == eCapture);
    info.isDefault = isDefault;
    info.endpointId = getDeviceId(device);
    device->GetState(&info.state);

    ComPtr<IPropertyStore> props;
    HRESULT hr = device->OpenPropertyStore(STGM_READ, &props);
    if (SUCCEEDED(hr) && props)
    {
        info.endpointFriendlyName =
            readStringProperty(props.Get(), LOCAL_PKEY_Device_FriendlyName);

        info.deviceName =
            readStringProperty(props.Get(), LOCAL_PKEY_Device_DeviceDesc);

        info.adapterInterfaceName =
            readStringProperty(props.Get(), LOCAL_PKEY_DeviceInterface_FriendlyName);
    }

    return info;
}

static HRESULT openEndpointById(const std::wstring& endpointId,
                                ComPtr<IMMDevice>& device)
{
    device.Reset();

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = createEnumerator(enumerator);
    if (FAILED(hr))
        return hr;

    return enumerator->GetDevice(endpointId.c_str(), &device);
}

static HRESULT activateEndpointGain(const std::wstring& endpointId,
                                      ComPtr<IAudioEndpointVolume>& endpointGain)
{
    endpointGain.Reset();

    ComPtr<IMMDevice> device;
    HRESULT hr = openEndpointById(endpointId, device);
    if (FAILED(hr))
        return hr;

    return device->Activate(
        __uuidof(IAudioEndpointVolume),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(endpointGain.GetAddressOf()));
}

// Raw COM vtable wrapper for IAudioAutoGainControl.
//
// This avoids broken/misnamed MinGW/Wine-style devicetopology.h declarations.
struct RawIAudioAutoGainControlVtbl
{
    HRESULT (STDMETHODCALLTYPE* QueryInterface)(void* self, REFIID riid, void** ppv);
    ULONG   (STDMETHODCALLTYPE* AddRef)(void* self);
    ULONG   (STDMETHODCALLTYPE* Release)(void* self);
    HRESULT (STDMETHODCALLTYPE* GetEnabled)(void* self, BOOL* pbEnabled);
    HRESULT (STDMETHODCALLTYPE* SetEnabled)(void* self, BOOL bEnable, LPCGUID pguidEventContext);
};

struct RawIAudioAutoGainControl
{
    RawIAudioAutoGainControlVtbl* lpVtbl;
};

static HRESULT agcGetEnabled(IAudioAutoGainControl* agc,
                             BOOL* enabled)
{
    if (!agc || !enabled)
        return E_POINTER;

#if defined(__MINGW32__) || defined(__MINGW64__)
    auto* raw = reinterpret_cast<RawIAudioAutoGainControl*>(agc);

    if (!raw || !raw->lpVtbl || !raw->lpVtbl->GetEnabled)
        return E_POINTER;

    return raw->lpVtbl->GetEnabled(raw, enabled);
#else
    return agc->GetEnabled(enabled);
#endif
}

static HRESULT agcSetEnabled(IAudioAutoGainControl* agc,
                             BOOL enabled,
                             LPCGUID eventContext)
{
    if (!agc)
        return E_POINTER;

#if defined(__MINGW32__) || defined(__MINGW64__)
    auto* raw = reinterpret_cast<RawIAudioAutoGainControl*>(agc);

    if (!raw || !raw->lpVtbl || !raw->lpVtbl->SetEnabled)
        return E_POINTER;

    return raw->lpVtbl->SetEnabled(raw, enabled, eventContext);
#else
    return agc->SetEnabled(enabled, eventContext);
#endif
}

static std::wstring partVisitedKey(IPart* part)
{
    if (!part)
        return L"";

    LPWSTR globalId = nullptr;
    std::wstring result;

    HRESULT hr = part->GetGlobalId(&globalId);
    if (SUCCEEDED(hr) && globalId)
    {
        result = globalId;
        CoTaskMemFree(globalId);
    }

    if (!result.empty())
        return result;

    UINT localId = 0;
    part->GetLocalId(&localId);

    std::wstringstream ss;
    ss << L"local:" << localId;
    return ss.str();
}

static void collectAgcPartsFromPart(IPart* part,
                                    std::set<std::wstring>& visited,
                                    std::vector<ComPtr<IPart>>& outParts,
                                    int depth);

static void collectAgcPartsFromList(IPart* part,
                                    bool outgoing,
                                    std::set<std::wstring>& visited,
                                    std::vector<ComPtr<IPart>>& outParts,
                                    int depth)
{
    if (!part || depth > 64)
        return;

    ComPtr<IPartsList> partsList;
    HRESULT hr = outgoing
        ? part->EnumPartsOutgoing(&partsList)
        : part->EnumPartsIncoming(&partsList);

    if (FAILED(hr) || !partsList)
        return;

    UINT count = 0;
    if (FAILED(partsList->GetCount(&count)))
        return;

    for (UINT i = 0; i < count; ++i)
    {
        ComPtr<IPart> nextPart;
        if (SUCCEEDED(partsList->GetPart(i, &nextPart)) && nextPart)
        {
            collectAgcPartsFromPart(nextPart.Get(),
                                    visited,
                                    outParts,
                                    depth + 1);
        }
    }
}

static void collectAgcPartsFromPart(IPart* part,
                                    std::set<std::wstring>& visited,
                                    std::vector<ComPtr<IPart>>& outParts,
                                    int depth)
{
    if (!part || depth > 64)
        return;

    std::wstring key = partVisitedKey(part);
    if (!key.empty())
    {
        if (visited.find(key) != visited.end())
            return;

        visited.insert(key);
    }

    ComPtr<IAudioAutoGainControl> agc;
    HRESULT hr = part->Activate(
        CLSCTX_ALL,
        __uuidof(IAudioAutoGainControl),
        reinterpret_cast<void**>(agc.GetAddressOf()));

    if (SUCCEEDED(hr) && agc)
    {
        ComPtr<IPart> keepAlive = part;
        outParts.push_back(keepAlive);
    }

    collectAgcPartsFromList(part, true, visited, outParts, depth);
    collectAgcPartsFromList(part, false, visited, outParts, depth);
}

static HRESULT collectAgcPartsForEndpoint(const std::wstring& endpointId,
                                          std::vector<ComPtr<IPart>>& outParts)
{
    outParts.clear();

    ComPtr<IMMDevice> device;
    HRESULT hr = openEndpointById(endpointId, device);
    if (FAILED(hr))
        return hr;

    ComPtr<IDeviceTopology> topology;
    hr = device->Activate(
        __uuidof(IDeviceTopology),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(topology.GetAddressOf()));

    if (FAILED(hr))
        return hr;

    UINT connectorCount = 0;
    hr = topology->GetConnectorCount(&connectorCount);
    if (FAILED(hr))
        return hr;

    std::set<std::wstring> visited;

    for (UINT i = 0; i < connectorCount; ++i)
    {
        ComPtr<IConnector> endpointConnector;
        if (FAILED(topology->GetConnector(i, &endpointConnector)) || !endpointConnector)
            continue;

        ComPtr<IPart> endpointPart;
        if (SUCCEEDED(endpointConnector.As(&endpointPart)) && endpointPart)
        {
            collectAgcPartsFromPart(endpointPart.Get(), visited, outParts, 0);
        }

        ComPtr<IConnector> connectedConnector;
        if (SUCCEEDED(endpointConnector->GetConnectedTo(&connectedConnector)) &&
            connectedConnector)
        {
            ComPtr<IPart> connectedPart;
            if (SUCCEEDED(connectedConnector.As(&connectedPart)) && connectedPart)
            {
                collectAgcPartsFromPart(connectedPart.Get(), visited, outParts, 0);
            }
        }
    }

    return S_OK;
}

WindowsAudioApi::WindowsAudioApi() = default;
WindowsAudioApi::~WindowsAudioApi() = default;

std::vector<AudioDeviceInfo> WindowsAudioApi::listAudioDevices(bool captureOnly) const
{
    std::vector<AudioDeviceInfo> result;

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = createEnumerator(enumerator);
    if (FAILED(hr))
        return result;

    EDataFlow flows[] = { eRender, eCapture };

    for (EDataFlow flow : flows)
    {
        if (captureOnly && flow != eCapture)
            continue;

        ComPtr<IMMDeviceCollection> collection;
        hr = enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection);
        if (FAILED(hr) || !collection)
            continue;

        ComPtr<IMMDevice> defaultDevice;
        std::wstring defaultId;

        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &defaultDevice)) &&
            defaultDevice)
        {
            defaultId = getDeviceId(defaultDevice.Get());
        }

        UINT count = 0;
        if (FAILED(collection->GetCount(&count)))
            continue;

        for (UINT i = 0; i < count; ++i)
        {
            ComPtr<IMMDevice> device;
            if (FAILED(collection->Item(i, &device)) || !device)
                continue;

            const std::wstring id = getDeviceId(device.Get());
            bool isDefault = !defaultId.empty() && equalsIgnoreCase(id, defaultId);

            auto info = readDeviceInfo(device.Get(), flow, isDefault);
            if (info)
                result.push_back(*info);
        }
    }

    return result;
}

std::optional<AudioDeviceInfo>
WindowsAudioApi::findMicByExactEndpointFriendlyName(const std::wstring& endpointFriendlyName) const
{
    std::vector<AudioDeviceInfo> matches;

    for (const auto& d : listAudioDevices(true))
    {
        if (equalsIgnoreCase(d.endpointFriendlyName, endpointFriendlyName))
            matches.push_back(d);
    }

    if (matches.size() == 1)
        return matches.front();

    return std::nullopt;
}

std::vector<AudioDeviceInfo>
WindowsAudioApi::findMicBySubstring(const std::wstring& micSubstring,
                                    const std::wstring& deviceSubstring) const
{
    std::vector<AudioDeviceInfo> matches;

    for (const auto& d : listAudioDevices(true))
    {
        const bool micMatches =
            containsIgnoreCase(d.endpointFriendlyName, micSubstring) ||
            containsIgnoreCase(d.deviceName, micSubstring) ||
            containsIgnoreCase(d.adapterInterfaceName, micSubstring) ||
            containsIgnoreCase(d.endpointId, micSubstring);

        if (!micMatches)
            continue;

        if (!deviceSubstring.empty())
        {
            const bool deviceMatches =
                containsIgnoreCase(d.deviceName, deviceSubstring) ||
                containsIgnoreCase(d.adapterInterfaceName, deviceSubstring) ||
                containsIgnoreCase(d.endpointFriendlyName, deviceSubstring) ||
                containsIgnoreCase(d.endpointId, deviceSubstring);

            if (!deviceMatches)
                continue;
        }

        matches.push_back(d);
    }

    return matches;
}

std::optional<AudioDeviceInfo>
WindowsAudioApi::findMicByEndpointId(const std::wstring& endpointId) const
{
    for (const auto& d : listAudioDevices(true))
    {
        if (equalsIgnoreCase(d.endpointId, endpointId))
            return d;
    }

    return std::nullopt;
}

std::optional<AudioDeviceInfo>
WindowsAudioApi::findMicExactFriendlyNameThenSubstring(const std::wstring& micNameOrSubstring,
                                                       const std::wstring& deviceSubstring) const
{
    // First pass: exact endpoint friendly name.
    std::vector<AudioDeviceInfo> exactMatches;

    for (const auto& d : listAudioDevices(true))
    {
        if (!equalsIgnoreCase(d.endpointFriendlyName, micNameOrSubstring))
            continue;

        if (!deviceSubstring.empty())
        {
            const bool deviceMatches =
                containsIgnoreCase(d.deviceName, deviceSubstring) ||
                containsIgnoreCase(d.adapterInterfaceName, deviceSubstring) ||
                containsIgnoreCase(d.endpointFriendlyName, deviceSubstring) ||
                containsIgnoreCase(d.endpointId, deviceSubstring);

            if (!deviceMatches)
                continue;
        }

        exactMatches.push_back(d);
    }

    if (exactMatches.size() == 1)
        return exactMatches.front();

    if (exactMatches.size() > 1)
        return std::nullopt;

    // Second pass: substring fallback.
    std::vector<AudioDeviceInfo> substringMatches =
        findMicBySubstring(micNameOrSubstring, deviceSubstring);

    if (substringMatches.size() == 1)
        return substringMatches.front();

    return std::nullopt;
}

std::optional<float>
WindowsAudioApi::getMicGainPercent(const std::wstring& endpointId) const
{
    ComPtr<IAudioEndpointVolume> endpointGain;
    HRESULT hr = activateEndpointGain(endpointId, endpointGain);
    if (FAILED(hr) || !endpointGain)
        return std::nullopt;

    float scalar = 0.0f;
    hr = endpointGain->GetMasterVolumeLevelScalar(&scalar);
    if (FAILED(hr))
        return std::nullopt;

    return scalar * 100.0f;
}

OperationResult
WindowsAudioApi::setMicGainPercent(const std::wstring& endpointId,
                                     float percent) const
{
    if (percent < 0.0f)
        percent = 0.0f;

    if (percent > 100.0f)
        percent = 100.0f;

    ComPtr<IAudioEndpointVolume> endpointGain;
    HRESULT hr = activateEndpointGain(endpointId, endpointGain);
    if (FAILED(hr) || !endpointGain)
        return { false, hr, L"Could not activate IAudioEndpointVolume." };

    hr = endpointGain->SetMasterVolumeLevelScalar(percent / 100.0f, nullptr);
    if (FAILED(hr))
        return { false, hr, L"SetMasterVolumeLevelScalar failed." };

    return { true, S_OK, L"Microphone gain set." };
}

AudioBoolStatus
WindowsAudioApi::getAgcStatus(const std::wstring& endpointId) const
{
    std::vector<ComPtr<IPart>> agcParts;
    HRESULT hr = collectAgcPartsForEndpoint(endpointId, agcParts);
    if (FAILED(hr))
        return AudioBoolStatus::Unknown;

    if (agcParts.empty())
        return AudioBoolStatus::Unsupported;

    // If more than one AGC part exists, treat enabled if any AGC node is enabled.
    bool anyKnown = false;
    bool anyEnabled = false;

    for (const auto& part : agcParts)
    {
        ComPtr<IAudioAutoGainControl> agc;
        hr = part->Activate(
            CLSCTX_ALL,
            __uuidof(IAudioAutoGainControl),
            reinterpret_cast<void**>(agc.GetAddressOf()));

        if (FAILED(hr) || !agc)
            continue;

        BOOL enabled = FALSE;
        hr = agcGetEnabled(agc.Get(), &enabled);
        if (SUCCEEDED(hr))
        {
            anyKnown = true;
            if (enabled)
                anyEnabled = true;
        }
    }

    if (!anyKnown)
        return AudioBoolStatus::Unknown;

    return anyEnabled ? AudioBoolStatus::Enabled : AudioBoolStatus::Disabled;
}

OperationResult
WindowsAudioApi::setAgcStatus(const std::wstring& endpointId,
                              bool enabled) const
{
    std::vector<ComPtr<IPart>> agcParts;
    HRESULT hr = collectAgcPartsForEndpoint(endpointId, agcParts);
    if (FAILED(hr))
        return { false, hr, L"Could not inspect device topology for AGC." };

    if (agcParts.empty())
        return { false, HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), L"No hardware AGC exposed by driver." };

    bool changedAny = false;
    HRESULT lastHr = S_OK;

    for (const auto& part : agcParts)
    {
        ComPtr<IAudioAutoGainControl> agc;
        hr = part->Activate(
            CLSCTX_ALL,
            __uuidof(IAudioAutoGainControl),
            reinterpret_cast<void**>(agc.GetAddressOf()));

        if (FAILED(hr) || !agc)
        {
            lastHr = hr;
            continue;
        }

        hr = agcSetEnabled(agc.Get(), enabled ? TRUE : FALSE, nullptr);
        if (SUCCEEDED(hr))
            changedAny = true;
        else
            lastHr = hr;
    }

    if (!changedAny)
        return { false, lastHr, L"AGC was found, but SetEnabled failed." };

    return { true, S_OK, enabled ? L"AGC enabled." : L"AGC disabled." };
}

static AudioBoolStatus audioEnhancementsStatusFromPropVariant(const PROPVARIANT& value)
{
    // Official PKEY_AudioEndpoint_Disable_SysFx is VT_UI4:
    //   ENDPOINT_SYSFX_ENABLED  == 0
    //   ENDPOINT_SYSFX_DISABLED == 1
    //
    // In practice, some drivers/endpoints return VT_EMPTY when the property is
    // not present. Treat that as Unsupported rather than Unknown.
    if (value.vt == VT_EMPTY || value.vt == VT_NULL)
        return AudioBoolStatus::Unsupported;

    if (value.vt == VT_UI4)
    {
        if (value.ulVal == ENDPOINT_SYSFX_ENABLED)
            return AudioBoolStatus::Enabled;

        if (value.ulVal == ENDPOINT_SYSFX_DISABLED)
            return AudioBoolStatus::Disabled;

        return AudioBoolStatus::Unknown;
    }

    if (value.vt == VT_I4)
    {
        if (value.lVal == static_cast<LONG>(ENDPOINT_SYSFX_ENABLED))
            return AudioBoolStatus::Enabled;

        if (value.lVal == static_cast<LONG>(ENDPOINT_SYSFX_DISABLED))
            return AudioBoolStatus::Disabled;

        return AudioBoolStatus::Unknown;
    }

    // Non-standard fallback. Some property stores expose boolean-like values.
    // This is not the documented SysFx type, but it gives useful behavior if a
    // driver maps the setting this way.
    if (value.vt == VT_BOOL)
    {
        // This property is named Disable_SysFx: TRUE means enhancements are
        // disabled, while FALSE means they are enabled.
        return value.boolVal == VARIANT_TRUE
            ? AudioBoolStatus::Disabled
            : AudioBoolStatus::Enabled;
    }

    return AudioBoolStatus::Unknown;
}

static std::wstring propVariantDebugString(const PROPVARIANT& value)
{
    std::wstringstream ss;
    ss << L"vt=" << value.vt;

    switch (value.vt)
    {
    case VT_EMPTY:
        ss << L" (VT_EMPTY)";
        break;

    case VT_NULL:
        ss << L" (VT_NULL)";
        break;

    case VT_UI4:
        ss << L" (VT_UI4), ulVal=" << value.ulVal;
        break;

    case VT_I4:
        ss << L" (VT_I4), lVal=" << value.lVal;
        break;

    case VT_BOOL:
        ss << L" (VT_BOOL), boolVal="
           << (value.boolVal == VARIANT_TRUE ? L"VARIANT_TRUE" : L"VARIANT_FALSE");
        break;

    case VT_LPWSTR:
        ss << L" (VT_LPWSTR), pwszVal="
           << (value.pwszVal ? value.pwszVal : L"<null>");
        break;

    default:
        ss << L" (unhandled type)";
        break;
    }

    return ss.str();
}

static bool propVariantHasRegisteredValue(const PROPVARIANT& value)
{
    if (value.vt == VT_LPWSTR)
        return value.pwszVal && value.pwszVal[0] != L'\0';
    if (value.vt == VT_BSTR)
        return value.bstrVal && value.bstrVal[0] != L'\0';
    if (value.vt == VT_CLSID)
        return value.puuid && !IsEqualGUID(*value.puuid, GUID_NULL);
    if (value.vt == (VT_VECTOR | VT_LPWSTR)) {
        for (ULONG i = 0; i < value.calpwstr.cElems; ++i) {
            const wchar_t* const effect = value.calpwstr.pElems[i];
            if (effect && effect[0] != L'\0')
                return true;
        }
    }

    // APO registration properties are CLSIDs or CLSID strings. Do not treat
    // an unexpected scalar/blob value as capability: permissive handling here
    // makes the checkbox appear on endpoints with no registered effect.
    return false;
}

static HRESULT getPropertyFromFxStore(const std::wstring& endpointId,
                                      const PROPERTYKEY& key,
                                      PROPVARIANT* value)
{
    if (!value)
        return E_POINTER;

    PropVariantInit(value);

    ComPtr<IPolicyConfig> policyConfig;
    const HRESULT hr = createPolicyConfig(policyConfig);
    if (FAILED(hr) || !policyConfig)
        return hr;

    return policyConfig->GetPropertyValue(
        endpointId.c_str(),
        TRUE,
        key,
        value);
}

static HRESULT getSysFxFromFxStore(const std::wstring& endpointId,
                                   PROPVARIANT* value)
{
    return getPropertyFromFxStore(
        endpointId,
        LOCAL_PKEY_AudioEndpoint_Disable_SysFx,
        value);
}

static HRESULT setSysFxInFxStore(const std::wstring& endpointId,
                                 bool enabled)
{
    ComPtr<IPolicyConfig> policyConfig;
    HRESULT hr = createPolicyConfig(policyConfig);
    if (FAILED(hr) || !policyConfig)
        return hr;

    PROPVARIANT value;
    PropVariantInit(&value);

    value.vt = VT_UI4;
    value.ulVal = enabled ? ENDPOINT_SYSFX_ENABLED : ENDPOINT_SYSFX_DISABLED;

    hr = policyConfig->SetPropertyValue(
        endpointId.c_str(),
        TRUE, // bFxStore: effects/Fx property store
        LOCAL_PKEY_AudioEndpoint_Disable_SysFx,
        &value);

    PropVariantClear(&value);
    return hr;
}

static HRESULT getPropertyFromEndpointStore(const std::wstring& endpointId,
                                            const PROPERTYKEY& key,
                                            PROPVARIANT* value)
{
    if (!value)
        return E_POINTER;

    PropVariantInit(value);

    ComPtr<IMMDevice> device;
    HRESULT hr = openEndpointById(endpointId, device);
    if (FAILED(hr) || !device)
        return FAILED(hr) ? hr : E_POINTER;

    ComPtr<IPropertyStore> props;
    hr = device->OpenPropertyStore(STGM_READ, &props);
    if (FAILED(hr) || !props)
        return FAILED(hr) ? hr : E_POINTER;

    return props->GetValue(key, value);
}

static HRESULT getSysFxFromEndpointStore(const std::wstring& endpointId,
                                         PROPVARIANT* value)
{
    return getPropertyFromEndpointStore(
        endpointId,
        LOCAL_PKEY_AudioEndpoint_Disable_SysFx,
        value);
}

static HRESULT setSysFxInEndpointStore(const std::wstring& endpointId,
                                       bool enabled)
{
    ComPtr<IMMDevice> device;
    HRESULT hr = openEndpointById(endpointId, device);
    if (FAILED(hr) || !device)
        return FAILED(hr) ? hr : E_POINTER;

    ComPtr<IPropertyStore> props;
    hr = device->OpenPropertyStore(STGM_READWRITE, &props);
    if (FAILED(hr) || !props)
        return FAILED(hr) ? hr : E_POINTER;

    PROPVARIANT value;
    PropVariantInit(&value);

    value.vt = VT_UI4;
    value.ulVal = enabled ? ENDPOINT_SYSFX_ENABLED : ENDPOINT_SYSFX_DISABLED;

    hr = props->SetValue(LOCAL_PKEY_AudioEndpoint_Disable_SysFx, value);
    PropVariantClear(&value);

    if (FAILED(hr))
        return hr;

    return props->Commit();
}

// Diagnostic-only scan of every APO registration key in one property store.
//
// Capability detection deliberately consults the Fx store alone, because a
// registration surviving in the general endpoint store can be stale. That rule
// is a detection policy, not an observation limit: to decide whether the rule
// is what costs detection on a given endpoint, the log has to show what each
// store actually holds. This function therefore reports both stores and takes
// no part in the capability decision.
static std::wstring describeRegistrationKeys(const std::wstring& endpointId,
                                             bool fxStore)
{
    std::wstringstream ss;

    unsigned registeredCount = 0;
    unsigned presentCount = 0;
    unsigned failedCount = 0;

    for (const AudioFxRegistrationKey& entry : LOCAL_AUDIO_FX_REGISTRATION_KEYS)
    {
        PROPVARIANT value;
        const HRESULT hr = fxStore
            ? getPropertyFromFxStore(endpointId, entry.key, &value)
            : getPropertyFromEndpointStore(endpointId, entry.key, &value);

        if (FAILED(hr))
        {
            ++failedCount;
            PropVariantClear(&value);
            continue;
        }

        // Separate three outcomes that the capability scan collapses into one:
        // a recognized registration, a value that exists but is not a
        // recognized registration form, and an absent value.
        if (propVariantHasRegisteredValue(value))
        {
            ++registeredCount;
            if (registeredCount > 1)
                ss << L", ";
            ss << entry.name << L"=" << propVariantDebugString(value);
        }
        else if (value.vt != VT_EMPTY && value.vt != VT_NULL)
        {
            ++presentCount;
        }

        PropVariantClear(&value);
    }

    std::wstringstream out;
    if (registeredCount == 0)
        out << L"none";
    else
        out << ss.str();

    out << L" (registered=" << registeredCount
        << L", present-unrecognized=" << presentCount
        << L", read-failed=" << failedCount
        << L")";

    return out.str();
}

AudioBoolStatus
WindowsAudioApi::getAudioEnhancementsStatus(const std::wstring& endpointId) const
{
    // Prefer the Fx/effects property store because that is the store the
    // Windows 11 Audio enhancements selector reads and writes.
    PROPVARIANT fxValue;
    HRESULT fxHr = getSysFxFromFxStore(endpointId, &fxValue);

    if (SUCCEEDED(fxHr))
    {
        const AudioBoolStatus fxStatus =
            audioEnhancementsStatusFromPropVariant(fxValue);

        PropVariantClear(&fxValue);

        if (fxStatus != AudioBoolStatus::Unknown &&
            fxStatus != AudioBoolStatus::Unsupported)
        {
            return fxStatus;
        }

        // An absent value is not an absent control. Windows writes this
        // property only to record the Off selection and deletes it whenever an
        // effects mode is chosen, so a successful read returning no value means
        // Windows default or named effects are running.
        //
        // Absence is genuinely ambiguous between "effects on by default" and
        // "endpoint has no effects at all", and no property visible to this
        // interface separates them. Chronometric analysis requires an
        // unprocessed signal, so the ambiguity is resolved toward assuming
        // processing is active. Callers gate this value on
        // hasAudioEnhancements(), which keeps the assumption out of the user
        // interface for endpoints where no control was detected.
        if (fxStatus == AudioBoolStatus::Unsupported)
            return AudioBoolStatus::Enabled;
    }
    else
    {
        PropVariantClear(&fxValue);
    }

    // The endpoint-store copy of this property is deliberately NOT consulted
    // for state. Windows does not keep it in step with the Fx store: an
    // endpoint observed running Voice Clarity still held ENDPOINT_SYSFX_DISABLED
    // there, which would report a confident and wrong "Off". It remains
    // acceptable as capability evidence in hasAudioEnhancements(), where a
    // stale value still proves the endpoint once had a master control.
    return hasAudioEnhancements(endpointId)
        ? AudioBoolStatus::Enabled
        : AudioBoolStatus::Unsupported;
}

bool WindowsAudioApi::hasAudioEnhancements(
    const std::wstring& endpointId) const
{
    // Windows can move Disable_SysFx between the active Fx store and endpoint
    // store when its Audio enhancements selector changes mode. In particular,
    // selecting a named effect such as Voice Clarity can remove the value and
    // registrations from the active Fx-store view while the endpoint master
    // value remains valid. Treat a recognized master state in either store as
    // capability so changing modes cannot make the ChronoPulse control vanish.
    PROPVARIANT value;
    HRESULT hr = getSysFxFromFxStore(endpointId, &value);
    if (SUCCEEDED(hr))
    {
        const AudioBoolStatus state =
            audioEnhancementsStatusFromPropVariant(value);
        PropVariantClear(&value);
        if (state == AudioBoolStatus::Enabled
            || state == AudioBoolStatus::Disabled)
        {
            return true;
        }
    }
    else
    {
        PropVariantClear(&value);
    }

    hr = getSysFxFromEndpointStore(endpointId, &value);
    if (SUCCEEDED(hr))
    {
        const AudioBoolStatus state =
            audioEnhancementsStatusFromPropVariant(value);
        PropVariantClear(&value);
        if (state == AudioBoolStatus::Enabled
            || state == AudioBoolStatus::Disabled)
        {
            return true;
        }
    }
    else
    {
        PropVariantClear(&value);
    }

    // Device Default Effects may omit the master value until the user changes
    // it. In that case, an SFX/MFX/EFX registered in the active Fx store is the
    // capability signal. Do not scan APO registrations in the general endpoint
    // store: those registrations can be stale or inactive even though the
    // recognized endpoint master value above remains a valid capability signal.
    for (const AudioFxRegistrationKey& entry : LOCAL_AUDIO_FX_REGISTRATION_KEYS)
    {
        hr = getPropertyFromFxStore(endpointId, entry.key, &value);
        const bool registered = SUCCEEDED(hr)
            && propVariantHasRegisteredValue(value);
        PropVariantClear(&value);
        if (registered)
            return true;
    }

    // Last signal: an effect pack bound to this endpoint.
    //
    // Windows 11 supplies its own effects, such as Voice Clarity, without
    // registering a per-endpoint APO in any of the keys scanned above. On a
    // generic class-compliant microphone that has never had its enhancements
    // setting written, every signal above is therefore absent while Windows is
    // demonstrably running effects on the capture path. Under those conditions
    // the effect-pack binding is the only capability evidence reachable through
    // IPropertyStore.
    //
    // Checked last because it is undocumented and the least dependable of the
    // signals; anything Microsoft documents should decide the answer first.
    hr = getPropertyFromFxStore(endpointId, LOCAL_AUDIO_FX_EFFECT_PACK_KEY,
                                &value);
    const bool effectPackBound = SUCCEEDED(hr)
        && propVariantHasRegisteredValue(value);
    PropVariantClear(&value);
    if (effectPackBound)
        return true;

    return false;
}

std::wstring
WindowsAudioApi::getAudioEnhancementsDebugString(const std::wstring& endpointId) const
{
    std::wstringstream ss;

    PROPVARIANT fxValue;
    HRESULT fxHr = getSysFxFromFxStore(endpointId, &fxValue);

    ss << L"FxStore/PKEY_AudioEndpoint_Disable_SysFx: ";

    if (SUCCEEDED(fxHr))
    {
        const AudioBoolStatus fxStatus =
            audioEnhancementsStatusFromPropVariant(fxValue);

        ss << propVariantDebugString(fxValue)
           << L", interpreted="
           << toString(fxStatus);
    }
    else
    {
        ss << L"GetPropertyValue via IPolicyConfig failed. HRESULT=0x"
           << std::hex << fxHr << std::dec;
    }

    PropVariantClear(&fxValue);

    ss << L" | EndpointStore/PKEY_AudioEndpoint_Disable_SysFx: ";

    PROPVARIANT endpointValue;
    HRESULT endpointHr = getSysFxFromEndpointStore(endpointId, &endpointValue);

    if (SUCCEEDED(endpointHr))
    {
        const AudioBoolStatus endpointStatus =
            audioEnhancementsStatusFromPropVariant(endpointValue);

        ss << propVariantDebugString(endpointValue)
           << L", interpreted="
           << toString(endpointStatus);
    }
    else
    {
        ss << L"GetValue failed. HRESULT=0x"
           << std::hex << endpointHr << std::dec;
    }

    PropVariantClear(&endpointValue);

    ss << L" | FxStore registrations: "
       << describeRegistrationKeys(endpointId, true);

    ss << L" | EndpointStore registrations: "
       << describeRegistrationKeys(endpointId, false);

    // Report the effect-pack binding explicitly so the log shows which signal
    // decided capability, rather than only the final verdict.
    PROPVARIANT packValue;
    const HRESULT packHr = getPropertyFromFxStore(
        endpointId, LOCAL_AUDIO_FX_EFFECT_PACK_KEY, &packValue);
    ss << L" | FxStore effect pack: ";
    if (FAILED(packHr))
        ss << L"read failed, HRESULT=0x" << std::hex << packHr << std::dec;
    else if (propVariantHasRegisteredValue(packValue))
        ss << propVariantDebugString(packValue);
    else
        ss << L"none";
    PropVariantClear(&packValue);

    ss << L" | Active Audio enhancements control: "
       << (hasAudioEnhancements(endpointId) ? L"yes" : L"no");

    return ss.str();
}

OperationResult
WindowsAudioApi::setAudioEnhancementsStatus(const std::wstring& endpointId,
                                            bool enabled) const
{
    // Drivers differ on which copy of Disable_SysFx they honor.  Keep the
    // documented endpoint property and Windows' effects/Fx property store in
    // agreement instead of returning after the first successful write.  The
    // endpoint store commonly rejects non-elevated writes, so either successful
    // store is sufficient. The Qt controller retains that successful explicit
    // selection while Windows restarts/re-enumerates the endpoint.
    const HRESULT endpointHr =
        setSysFxInEndpointStore(endpointId, enabled);
    const HRESULT fxHr = setSysFxInFxStore(endpointId, enabled);

    if (SUCCEEDED(endpointHr) || SUCCEEDED(fxHr))
    {
        std::wstringstream ss;
        ss << (enabled ? L"Requested audio enhancements enabled. "
                       : L"Requested audio enhancements disabled. ")
           << L"FxStore HRESULT=0x" << std::hex << fxHr
           << L", EndpointStore HRESULT=0x" << endpointHr;
        return { true, S_OK, ss.str() };
    }

    std::wstringstream ss;
    ss << L"Could not set audio enhancements. FxStore HRESULT=0x"
       << std::hex << fxHr
       << L", EndpointStore HRESULT=0x"
       << endpointHr;

    return { false, fxHr, ss.str() };
}

} // namespace WindowsAudio
#endif
