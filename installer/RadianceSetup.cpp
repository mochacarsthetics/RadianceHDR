#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <cstdio>
#include <string>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

#define IDR_PAYLOAD 101

namespace
{
std::wstring GetKnownFolder(REFKNOWNFOLDERID id)
{
    PWSTR p = nullptr;
    std::wstring res;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p)
    {
        res = p;
        CoTaskMemFree(p);
    }
    return res;
}

std::wstring InstallDir()
{
    return GetKnownFolder(FOLDERID_LocalAppData) + L"\\Programs\\RadianceHDR";
}

std::wstring StartMenuShortcutPath()
{
    return GetKnownFolder(FOLDERID_Programs) + L"\\Radiance HDR.lnk";
}

void WriteStdoutLine(const std::string& s)
{
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        std::string line = s + "\r\n";
        WriteFile(hOut, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

bool FindPayload(const void*& outData, DWORD& outSize)
{
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_PAYLOAD), RT_RCDATA);
    if (!res)
        return false;
    outSize = SizeofResource(nullptr, res);
    HGLOBAL loaded = LoadResource(nullptr, res);
    if (!loaded || outSize == 0)
        return false;
    outData = LockResource(loaded);
    return outData != nullptr;
}

bool RunHiddenAndWait(const std::wstring& cmdLine)
{
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return false;

    WaitForSingleObject(pi.hProcess, 120000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exitCode == 0;
}

bool CreateShortcut(const std::wstring& lnkPath, const std::wstring& targetExe, const std::wstring& workDir)
{
    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&psl));
    if (FAILED(hr) || !psl)
        return false;

    psl->SetPath(targetExe.c_str());
    psl->SetWorkingDirectory(workDir.c_str());
    psl->SetDescription(L"Radiance HDR — Inverse Tone Mapping Overlay");
    psl->SetIconLocation(targetExe.c_str(), 0);

    IPersistFile* ppf = nullptr;
    hr = psl->QueryInterface(IID_PPV_ARGS(&ppf));
    bool ok = false;
    if (SUCCEEDED(hr) && ppf)
    {
        ok = SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
        ppf->Release();
    }
    psl->Release();
    return ok;
}

void WriteUninstallReg(const std::wstring& dir, const std::wstring& uninstallerExe)
{
    HKEY key = nullptr;
    const wchar_t* regPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\RadianceHDR";
    if (RegCreateKeyExW(HKEY_CURRENT_USER, regPath, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return;

    auto setStr = [key](const wchar_t* name, const std::wstring& val) {
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    };
    auto setDword = [key](const wchar_t* name, DWORD val) {
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD));
    };

    setStr(L"DisplayName", L"Radiance HDR");
    setStr(L"DisplayVersion", L"1.0.0");
    setStr(L"Publisher", L"Radiance HDR");
    setStr(L"InstallLocation", dir);
    setStr(L"DisplayIcon", dir + L"\\RadianceHDR.exe");
    setStr(L"UninstallString", L"\"" + uninstallerExe + L"\" --uninstall");
    setDword(L"NoModify", 1);
    setDword(L"NoRepair", 1);
    RegCloseKey(key);
}

int DoUninstall()
{
    std::wstring dir = InstallDir();
    std::wstring msg = L"Uninstall Radiance HDR from:\n" + dir + L"?";
    if (MessageBoxW(nullptr, msg.c_str(), L"Uninstall Radiance HDR", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;

    DeleteFileW(StartMenuShortcutPath().c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\RadianceHDR");

    std::wstring cmd = L"cmd.exe /c ping -n 2 127.0.0.1 >nul & rmdir /s /q \"" + dir + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    MessageBoxW(nullptr, L"Radiance HDR has been uninstalled.", L"Uninstall Radiance HDR", MB_OK | MB_ICONINFORMATION);
    return 0;
}

int DoInstall()
{
    std::wstring dir = InstallDir();
    std::wstring prompt = L"Install Radiance HDR to:\n" + dir + L"\n\nNo administrator privileges required.";
    if (MessageBoxW(nullptr, prompt.c_str(), L"Radiance HDR Setup", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;

    const void* payloadData = nullptr;
    DWORD payloadSize = 0;
    if (!FindPayload(payloadData, payloadSize))
    {
        MessageBoxW(nullptr, L"Installer payload is missing or corrupted.", L"Radiance HDR Setup", MB_OK | MB_ICONERROR);
        return 1;
    }

    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);
    std::wstring tempZip = std::wstring(tempDir) + L"RadianceHDR-setup-payload.zip";

    HANDLE hFile = CreateFileW(tempZip.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        MessageBoxW(nullptr, L"Failed to create temporary archive file.", L"Radiance HDR Setup", MB_OK | MB_ICONERROR);
        return 1;
    }
    DWORD written = 0;
    BOOL writeOk = WriteFile(hFile, payloadData, payloadSize, &written, nullptr);
    CloseHandle(hFile);
    if (!writeOk || written != payloadSize)
    {
        DeleteFileW(tempZip.c_str());
        MessageBoxW(nullptr, L"Failed to write installer payload.", L"Radiance HDR Setup", MB_OK | MB_ICONERROR);
        return 1;
    }

    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);

    std::wstring tarCmd = L"tar.exe -xf \"" + tempZip + L"\" -C \"" + dir + L"\"";
    bool extracted = RunHiddenAndWait(tarCmd);
    DeleteFileW(tempZip.c_str());
    if (!extracted)
    {
        MessageBoxW(nullptr, L"Failed to extract Radiance HDR files.", L"Radiance HDR Setup", MB_OK | MB_ICONERROR);
        return 1;
    }

    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    std::wstring uninstaller = dir + L"\\Uninstall.exe";
    CopyFileW(selfPath, uninstaller.c_str(), FALSE);

    std::wstring exePath = dir + L"\\RadianceHDR.exe";
    CreateShortcut(StartMenuShortcutPath(), exePath, dir);
    WriteUninstallReg(dir, uninstaller);

    if (MessageBoxW(nullptr, L"Radiance HDR installed successfully!\n\nLaunch Radiance HDR now?",
                    L"Radiance HDR Setup", MB_YESNO | MB_ICONINFORMATION) == IDYES)
    {
        ShellExecuteW(nullptr, L"open", exePath.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    }
    return 0;
}
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::wstring args = cmdLine ? cmdLine : L"";
    int rc = 0;
    if (args.find(L"--verify-payload") != std::wstring::npos)
    {
        const void* data = nullptr;
        DWORD size = 0;
        if (FindPayload(data, size))
        {
            char buf[128]{};
            std::snprintf(buf, sizeof(buf), "PAYLOAD_OK bytes=%lu", static_cast<unsigned long>(size));
            WriteStdoutLine(buf);
            rc = 0;
        }
        else
        {
            WriteStdoutLine("PAYLOAD_MISSING");
            rc = 1;
        }
    }
    else if (args.find(L"--uninstall") != std::wstring::npos)
    {
        rc = DoUninstall();
    }
    else
    {
        rc = DoInstall();
    }

    CoUninitialize();
    return rc;
}
