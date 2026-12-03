#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr int kPayloadResourceId = 201;
constexpr wchar_t kPayloadArchiveName[] = L"ChronoPulseInstallerPayload.zip";
constexpr wchar_t kInternalSetupName[] = L"ChronoPulse-IFW-Setup.exe";

std::wstring windowsErrorMessage(DWORD errorCode)
{
    wchar_t* messageBuffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        errorCode,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&messageBuffer),
        0,
        nullptr);

    std::wstring message;
    if (length != 0 && messageBuffer != nullptr) {
        message.assign(messageBuffer, length);
        LocalFree(messageBuffer);
        while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n'))
            message.pop_back();
    }
    else {
        std::wostringstream stream;
        stream << L"Windows error " << errorCode;
        message = stream.str();
    }
    return message;
}

void showError(const std::wstring& details)
{
    MessageBoxW(
        nullptr,
        details.c_str(),
        L"ChronoPulse Setup",
        MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

std::wstring quoteWindowsArgument(const std::wstring& argument)
{
    if (argument.empty())
        return L"\"\"";

    const bool needsQuotes = argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes)
        return argument;

    std::wstring quoted = L"\"";
    std::size_t backslashCount = 0;

    for (const wchar_t character : argument) {
        if (character == L'\\') {
            ++backslashCount;
            continue;
        }

        if (character == L'\"') {
            quoted.append(backslashCount * 2 + 1, L'\\');
            quoted.push_back(L'\"');
            backslashCount = 0;
            continue;
        }

        quoted.append(backslashCount, L'\\');
        backslashCount = 0;
        quoted.push_back(character);
    }

    quoted.append(backslashCount * 2, L'\\');
    quoted.push_back(L'\"');
    return quoted;
}

std::wstring quotePowerShellLiteral(const std::wstring& value)
{
    std::wstring quoted = L"'";
    for (const wchar_t character : value) {
        if (character == L'\'')
            quoted += L"''";
        else
            quoted.push_back(character);
    }
    quoted.push_back(L'\'');
    return quoted;
}

bool runProcess(
    const fs::path& executable,
    const std::vector<std::wstring>& arguments,
    const fs::path& workingDirectory,
    bool hidden,
    DWORD& exitCode,
    std::wstring& errorMessage)
{
    std::wstring commandLine = quoteWindowsArgument(executable.wstring());
    for (const std::wstring& argument : arguments) {
        commandLine.push_back(L' ');
        commandLine += quoteWindowsArgument(argument);
    }

    std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    if (hidden) {
        startupInfo.dwFlags = STARTF_USESHOWWINDOW;
        startupInfo.wShowWindow = SW_HIDE;
    }

    PROCESS_INFORMATION processInfo{};
    const DWORD creationFlags = hidden ? CREATE_NO_WINDOW : 0;
    const std::wstring workingDirectoryText = workingDirectory.wstring();

    const BOOL started = CreateProcessW(
        executable.c_str(),
        mutableCommandLine.data(),
        nullptr,
        nullptr,
        FALSE,
        creationFlags,
        nullptr,
        workingDirectoryText.empty() ? nullptr : workingDirectoryText.c_str(),
        &startupInfo,
        &processInfo);

    if (!started) {
        errorMessage = L"Could not start " + executable.wstring() + L":\n\n"
            + windowsErrorMessage(GetLastError());
        return false;
    }

    WaitForSingleObject(processInfo.hProcess, INFINITE);
    if (!GetExitCodeProcess(processInfo.hProcess, &exitCode)) {
        errorMessage = L"Could not read the setup process result:\n\n"
            + windowsErrorMessage(GetLastError());
        CloseHandle(processInfo.hThread);
        CloseHandle(processInfo.hProcess);
        return false;
    }

    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);
    return true;
}

bool writeEmbeddedPayload(const fs::path& outputPath, std::wstring& errorMessage)
{
    HRSRC resource = FindResourceW(
        GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(kPayloadResourceId),
        RT_RCDATA);
    if (resource == nullptr) {
        errorMessage = L"The embedded installer payload could not be located:\n\n"
            + windowsErrorMessage(GetLastError());
        return false;
    }

    HGLOBAL loadedResource = LoadResource(GetModuleHandleW(nullptr), resource);
    if (loadedResource == nullptr) {
        errorMessage = L"The embedded installer payload could not be loaded:\n\n"
            + windowsErrorMessage(GetLastError());
        return false;
    }

    const DWORD payloadSize = SizeofResource(GetModuleHandleW(nullptr), resource);
    const void* payloadData = LockResource(loadedResource);
    if (payloadData == nullptr || payloadSize == 0) {
        errorMessage = L"The embedded installer payload is empty or unreadable.";
        return false;
    }

    HANDLE outputFile = CreateFileW(
        outputPath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (outputFile == INVALID_HANDLE_VALUE) {
        errorMessage = L"Could not create temporary installer payload:\n\n"
            + outputPath.wstring() + L"\n\n" + windowsErrorMessage(GetLastError());
        return false;
    }

    const auto* current = static_cast<const unsigned char*>(payloadData);
    std::size_t remaining = payloadSize;
    constexpr DWORD kWriteChunkSize = 64u * 1024u * 1024u;

    while (remaining != 0) {
        const DWORD requested = static_cast<DWORD>(
            remaining > kWriteChunkSize ? kWriteChunkSize : remaining);
        DWORD written = 0;
        if (!WriteFile(outputFile, current, requested, &written, nullptr)
                || written != requested) {
            const DWORD writeError = GetLastError();
            CloseHandle(outputFile);
            errorMessage = L"Could not write the temporary installer payload:\n\n"
                + outputPath.wstring() + L"\n\n" + windowsErrorMessage(writeError);
            return false;
        }
        current += written;
        remaining -= written;
    }

    CloseHandle(outputFile);
    return true;
}

fs::path createTemporaryDirectory(std::wstring& errorMessage)
{
    wchar_t tempPathBuffer[MAX_PATH + 1]{};
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempPathBuffer);
    if (tempLength == 0 || tempLength > MAX_PATH) {
        errorMessage = L"Could not determine the Windows temporary directory:\n\n"
            + windowsErrorMessage(GetLastError());
        return {};
    }

    const auto timestamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    const DWORD processId = GetCurrentProcessId();
    const fs::path baseDirectory(tempPathBuffer);

    for (unsigned int attempt = 0; attempt < 32; ++attempt) {
        std::wostringstream name;
        name << L"ChronoPulseSetup_" << processId << L"_" << timestamp << L"_" << attempt;
        const fs::path candidate = baseDirectory / name.str();

        std::error_code error;
        if (fs::create_directories(candidate, error))
            return candidate;
        if (!error && fs::exists(candidate))
            continue;
    }

    errorMessage = L"Could not create a temporary folder for ChronoPulse Setup.";
    return {};
}

fs::path locatePowerShell()
{
    wchar_t windowsDirectoryBuffer[MAX_PATH + 1]{};
    const UINT length = GetWindowsDirectoryW(windowsDirectoryBuffer, MAX_PATH);
    if (length != 0 && length <= MAX_PATH) {
        const fs::path candidate = fs::path(windowsDirectoryBuffer)
            / L"System32"
            / L"WindowsPowerShell"
            / L"v1.0"
            / L"powershell.exe";
        if (fs::exists(candidate))
            return candidate;
    }
    return fs::path(L"powershell.exe");
}

std::vector<std::wstring> forwardedArguments()
{
    int argumentCount = 0;
    LPWSTR* argumentValues = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    std::vector<std::wstring> result;
    if (argumentValues == nullptr)
        return result;

    for (int index = 1; index < argumentCount; ++index)
        result.emplace_back(argumentValues[index]);

    LocalFree(argumentValues);
    return result;
}

std::wstring lowerCase(std::wstring value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t character) {
        return static_cast<wchar_t>(std::towlower(character));
    });
    return value;
}

bool containsCaseInsensitive(const std::wstring& text, const std::wstring& needle)
{
    return lowerCase(text).find(lowerCase(needle)) != std::wstring::npos;
}

std::optional<std::wstring> readRegistryString(HKEY key, const wchar_t* valueName)
{
    DWORD type = 0;
    DWORD byteCount = 0;
    LONG result = RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &byteCount);
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || byteCount == 0)
        return std::nullopt;

    std::vector<wchar_t> buffer(byteCount / sizeof(wchar_t) + 1, L'\0');
    result = RegQueryValueExW(
        key,
        valueName,
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(buffer.data()),
        &byteCount);
    if (result != ERROR_SUCCESS)
        return std::nullopt;

    std::wstring value(buffer.data());
    if (type == REG_EXPAND_SZ) {
        const DWORD required = ExpandEnvironmentStringsW(value.c_str(), nullptr, 0);
        if (required > 1) {
            std::vector<wchar_t> expanded(required, L'\0');
            if (ExpandEnvironmentStringsW(value.c_str(), expanded.data(), required) != 0)
                value.assign(expanded.data());
        }
    }
    return value;
}

std::optional<fs::path> environmentPath(const wchar_t* variableName)
{
    const DWORD required = GetEnvironmentVariableW(variableName, nullptr, 0);
    if (required <= 1)
        return std::nullopt;

    std::vector<wchar_t> buffer(required, L'\0');
    if (GetEnvironmentVariableW(variableName, buffer.data(), required) == 0)
        return std::nullopt;
    return fs::path(buffer.data());
}

std::optional<fs::path> executablePathFromCommand(const std::wstring& command)
{
    if (command.empty())
        return std::nullopt;

    if (command.front() == L'"') {
        const std::size_t closingQuote = command.find(L'"', 1);
        if (closingQuote != std::wstring::npos)
            return fs::path(command.substr(1, closingQuote - 1));
    }

    const std::wstring lowered = lowerCase(command);
    const std::size_t extension = lowered.find(L".exe");
    if (extension != std::wstring::npos)
        return fs::path(command.substr(0, extension + 4));

    return std::nullopt;
}

std::optional<fs::path> maintenanceToolInDirectory(const fs::path& directory)
{
    static constexpr const wchar_t* kMaintenanceToolNames[] = {
        L"ChronoPulseMaintenanceTool.exe",
        L"maintenancetool.exe",
        L"MaintenanceTool.exe",
    };

    std::error_code error;
    if (!fs::is_directory(directory, error))
        return std::nullopt;

    for (const wchar_t* toolName : kMaintenanceToolNames) {
        const fs::path candidate = directory / toolName;
        if (fs::is_regular_file(candidate, error))
            return candidate;
        error.clear();
    }
    return std::nullopt;
}

void addCandidateDirectory(
    std::vector<fs::path>& candidates,
    const fs::path& directory)
{
    if (directory.empty())
        return;

    const std::wstring normalized = lowerCase(directory.lexically_normal().wstring());
    for (const fs::path& existing : candidates) {
        if (lowerCase(existing.lexically_normal().wstring()) == normalized)
            return;
    }
    candidates.push_back(directory);
}

void addRegistryInstallCandidates(
    std::vector<fs::path>& candidates,
    HKEY registryRoot,
    REGSAM registryView)
{
    constexpr wchar_t kUninstallKey[] =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";

    HKEY uninstallKey = nullptr;
    if (RegOpenKeyExW(
            registryRoot,
            kUninstallKey,
            0,
            KEY_READ | registryView,
            &uninstallKey) != ERROR_SUCCESS) {
        return;
    }

    DWORD index = 0;
    wchar_t subkeyName[512]{};
    while (true) {
        DWORD nameLength = static_cast<DWORD>(std::size(subkeyName));
        const LONG enumerateResult = RegEnumKeyExW(
            uninstallKey,
            index++,
            subkeyName,
            &nameLength,
            nullptr,
            nullptr,
            nullptr,
            nullptr);
        if (enumerateResult == ERROR_NO_MORE_ITEMS)
            break;
        if (enumerateResult != ERROR_SUCCESS)
            continue;

        HKEY productKey = nullptr;
        if (RegOpenKeyExW(
                uninstallKey,
                subkeyName,
                0,
                KEY_READ | registryView,
                &productKey) != ERROR_SUCCESS) {
            continue;
        }

        const std::wstring displayName = readRegistryString(productKey, L"DisplayName").value_or(L"");
        if (containsCaseInsensitive(displayName, L"ChronoPulse")) {
            const auto installLocation = readRegistryString(productKey, L"InstallLocation");
            if (installLocation && !installLocation->empty())
                addCandidateDirectory(candidates, fs::path(*installLocation));

            const auto uninstallCommand = readRegistryString(productKey, L"UninstallString");
            if (uninstallCommand) {
                const auto uninstaller = executablePathFromCommand(*uninstallCommand);
                if (uninstaller)
                    addCandidateDirectory(candidates, uninstaller->parent_path());
            }
        }

        RegCloseKey(productKey);
    }

    RegCloseKey(uninstallKey);
}

std::optional<fs::path> rootArgument(const std::vector<std::wstring>& arguments)
{
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        const std::wstring lowered = lowerCase(arguments[index]);
        if ((lowered == L"--root" || lowered == L"-t") && index + 1 < arguments.size())
            return fs::path(arguments[index + 1]);
        if (lowered.rfind(L"--root=", 0) == 0)
            return fs::path(arguments[index].substr(7));
    }
    return std::nullopt;
}

struct ExistingInstallation
{
    fs::path directory;
    std::optional<fs::path> maintenanceTool;
};

std::optional<ExistingInstallation> findExistingInstallation(
    const std::vector<std::wstring>& arguments)
{
    std::vector<fs::path> candidates;

    if (const auto explicitRoot = rootArgument(arguments))
        addCandidateDirectory(candidates, *explicitRoot);

    for (const wchar_t* variable : {L"ProgramW6432", L"ProgramFiles", L"ProgramFiles(x86)"}) {
        if (const auto programFiles = environmentPath(variable))
            addCandidateDirectory(candidates, *programFiles / L"ChronoPulse");
    }
    if (const auto localAppData = environmentPath(L"LOCALAPPDATA")) {
        addCandidateDirectory(candidates, *localAppData / L"Programs" / L"ChronoPulse");
        addCandidateDirectory(candidates, *localAppData / L"ChronoPulse");
    }

    addRegistryInstallCandidates(candidates, HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY);
    addRegistryInstallCandidates(candidates, HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY);
    addRegistryInstallCandidates(candidates, HKEY_CURRENT_USER, KEY_WOW64_64KEY);
    addRegistryInstallCandidates(candidates, HKEY_CURRENT_USER, KEY_WOW64_32KEY);

    std::optional<ExistingInstallation> applicationOnlyMatch;
    for (const fs::path& directory : candidates) {
        if (const auto tool = maintenanceToolInDirectory(directory))
            return ExistingInstallation{directory, tool};

        std::error_code error;
        if (fs::is_regular_file(directory / L"ChronoPulse.exe", error))
            applicationOnlyMatch = ExistingInstallation{directory, std::nullopt};
    }
    return applicationOnlyMatch;
}

std::wstring utf8PercentEncodeFileUrl(const fs::path& path)
{
    std::wstring generic = path.lexically_normal().generic_wstring();
    const int byteCount = WideCharToMultiByte(
        CP_UTF8, 0, generic.c_str(), static_cast<int>(generic.size()), nullptr, 0, nullptr, nullptr);
    if (byteCount <= 0)
        return L"";

    std::string utf8(static_cast<std::size_t>(byteCount), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, generic.c_str(), static_cast<int>(generic.size()), utf8.data(), byteCount, nullptr, nullptr);

    std::wostringstream encoded;
    encoded << L"file:///";
    constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    for (const unsigned char byte : utf8) {
        const bool safe =
            (byte >= 'A' && byte <= 'Z')
            || (byte >= 'a' && byte <= 'z')
            || (byte >= '0' && byte <= '9')
            || byte == '-' || byte == '_' || byte == '.' || byte == '~'
            || byte == '/' || byte == ':';
        if (safe) {
            encoded << static_cast<wchar_t>(byte);
        }
        else {
            encoded << L'%' << kHex[(byte >> 4) & 0x0F] << kHex[byte & 0x0F];
        }
    }
    return encoded.str();
}

void removeTemporaryDirectory(const fs::path& directory)
{
    for (unsigned int attempt = 0; attempt < 10; ++attempt) {
        std::error_code error;
        fs::remove_all(directory, error);
        if (!fs::exists(directory))
            return;
        Sleep(200);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    std::wstring errorMessage;
    const fs::path temporaryDirectory = createTemporaryDirectory(errorMessage);
    if (temporaryDirectory.empty()) {
        showError(errorMessage);
        return 1;
    }

    const fs::path payloadArchive = temporaryDirectory / kPayloadArchiveName;
    const fs::path payloadDirectory = temporaryDirectory / L"payload";

    if (!writeEmbeddedPayload(payloadArchive, errorMessage)) {
        showError(errorMessage);
        removeTemporaryDirectory(temporaryDirectory);
        return 1;
    }

    std::error_code createError;
    fs::create_directories(payloadDirectory, createError);
    if (createError) {
        showError(L"Could not create the temporary payload directory:\n\n"
            + payloadDirectory.wstring());
        removeTemporaryDirectory(temporaryDirectory);
        return 1;
    }

    const fs::path powershell = locatePowerShell();
    const std::wstring expandCommand =
        L"$ErrorActionPreference='Stop'; Expand-Archive -LiteralPath "
        + quotePowerShellLiteral(payloadArchive.wstring())
        + L" -DestinationPath "
        + quotePowerShellLiteral(payloadDirectory.wstring())
        + L" -Force";

    DWORD extractionExitCode = 1;
    if (!runProcess(
            powershell,
            {
                L"-NoProfile",
                L"-NonInteractive",
                L"-ExecutionPolicy", L"Bypass",
                L"-WindowStyle", L"Hidden",
                L"-Command", expandCommand,
            },
            temporaryDirectory,
            true,
            extractionExitCode,
            errorMessage)
        || extractionExitCode != 0) {
        if (errorMessage.empty()) {
            std::wostringstream message;
            message << L"The embedded ChronoPulse installer could not be extracted.\n\n"
                    << L"PowerShell exit code: " << extractionExitCode;
            errorMessage = message.str();
        }
        showError(errorMessage);
        removeTemporaryDirectory(temporaryDirectory);
        return static_cast<int>(extractionExitCode == 0 ? 1 : extractionExitCode);
    }

    const fs::path internalSetup = payloadDirectory / kInternalSetupName;
    const fs::path updatesXml = payloadDirectory / L"repository" / L"Updates.xml";
    if (!fs::is_regular_file(internalSetup) || !fs::is_regular_file(updatesXml)) {
        showError(
            L"The embedded ChronoPulse installer payload is incomplete or damaged.\n\n"
            L"Please download the setup executable again.");
        removeTemporaryDirectory(temporaryDirectory);
        return 1;
    }

    DWORD setupExitCode = 1;
    const std::vector<std::wstring> setupArguments = forwardedArguments();
    const auto existingInstallation = findExistingInstallation(setupArguments);

    if (existingInstallation && existingInstallation->maintenanceTool) {
        // An installed maintenance tool owns the component database for an
        // existing Qt IFW installation. Launch it directly in updater mode;
        // do not ask a new installer binary to overwrite the same TargetDir.
        const std::wstring repositoryUrl = utf8PercentEncodeFileUrl(
            payloadDirectory / L"repository");
        if (repositoryUrl.empty()) {
            showError(L"Could not create the local update repository URL.");
            removeTemporaryDirectory(temporaryDirectory);
            return 1;
        }

        const std::vector<std::wstring> updateArguments = {
            L"--set-temp-repository",
            repositoryUrl,
            L"--start-updater",
        };

        if (!runProcess(
                *existingInstallation->maintenanceTool,
                updateArguments,
                existingInstallation->directory,
                false,
                setupExitCode,
                errorMessage)) {
            showError(errorMessage);
            removeTemporaryDirectory(temporaryDirectory);
            return 1;
        }
    }
    else if (existingInstallation) {
        showError(
            L"An existing ChronoPulse installation was found at:\n\n"
            + existingInstallation->directory.wstring()
            + L"\n\nIts maintenance tool is missing, so Setup cannot safely update it in place. "
              L"Restore or uninstall that installation before running this setup again.");
        removeTemporaryDirectory(temporaryDirectory);
        return 1;
    }
    else {
        // No existing installation was found, so run the embedded offline
        // installer normally for a first-time installation.
        if (!runProcess(
                internalSetup,
                setupArguments,
                payloadDirectory,
                false,
                setupExitCode,
                errorMessage)) {
            showError(errorMessage);
            removeTemporaryDirectory(temporaryDirectory);
            return 1;
        }
    }

    removeTemporaryDirectory(temporaryDirectory);
    return static_cast<int>(setupExitCode);
}
