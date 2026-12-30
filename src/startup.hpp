#pragma once
#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <filesystem>
#include <optional>

namespace tray {
// Use the shortcut itself as the source of truth. Never replace a different
// program's link, or recreate a link the user removed outside this app.
struct LoginShortcut {
    std::filesystem::path link, executable;

    static LoginShortcut currentUser() {
        wchar_t path[32768];
        const DWORD n = GetModuleFileNameW(nullptr,path,DWORD(std::size(path)));
        if (!n || n >= std::size(path)) return {};
        PWSTR folder = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Startup,0,nullptr,&folder))) return {};
        LoginShortcut result{std::filesystem::path(folder)/L"TrayWidget.lnk",path};
        CoTaskMemFree(folder);
        return result;
    }

    std::optional<bool> enabled() const {
        if (link.empty() || executable.empty()) return {};
        std::error_code ec;
        const bool exists = std::filesystem::exists(link,ec);
        if (ec) return {};
        if (!exists) return false;
        Microsoft::WRL::ComPtr<IShellLinkW> shortcut;
        Microsoft::WRL::ComPtr<IPersistFile> file;
        wchar_t target[32768]{}, args[2]{};
        if (FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shortcut))) ||
            FAILED(shortcut.As(&file)) || FAILED(file->Load(link.c_str(),STGM_READ)) ||
            FAILED(shortcut->GetPath(target,int(std::size(target)),nullptr,SLGP_RAWPATH)) ||
            _wcsicmp(target,executable.c_str()) != 0 ||
            FAILED(shortcut->GetArguments(args,int(std::size(args)))) || args[0]) return {};
        return true;
    }

    bool set(bool value) const {
        const auto before = enabled();
        if (!before) return false;
        if (*before == value) return true;
        if (!value) {
            std::error_code ec;
            return std::filesystem::remove(link,ec);
        }
        Microsoft::WRL::ComPtr<IShellLinkW> shortcut;
        Microsoft::WRL::ComPtr<IPersistFile> file;
        return SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shortcut))) &&
               SUCCEEDED(shortcut->SetPath(executable.c_str())) &&
               SUCCEEDED(shortcut->SetWorkingDirectory(executable.parent_path().c_str())) &&
               SUCCEEDED(shortcut.As(&file)) && SUCCEEDED(file->Save(link.c_str(),TRUE)) &&
               enabled() == true;
    }
};
} // namespace tray
