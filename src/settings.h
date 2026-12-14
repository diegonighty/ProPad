// Ajustes guardados en HKCU\Software\ProPad.
#pragma once
#include <algorithm>
#include "common.h"
#include "mapping.h"

namespace settings {

inline constexpr wchar_t kKey[] = L"Software\\ProPad";
inline constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

inline DWORD GetDword(const wchar_t* name, DWORD fallback) {
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS
               ? value
               : fallback;
}

inline void SetDword(const wchar_t* name, DWORD value) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_DWORD, &value, sizeof(value));
}

inline ButtonMap GetMap() {
    ButtonMap map{};
    DWORD size = static_cast<DWORD>(map.size());
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, L"Map", RRF_RT_REG_BINARY, nullptr, map.data(), &size) != ERROR_SUCCESS ||
        size != map.size() || std::any_of(map.begin(), map.end(), [](uint8_t t) { return t >= XB_COUNT; }))
        return MapByLabel();
    return map;
}

inline void SetMap(const ButtonMap& map) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, L"Map", REG_BINARY, map.data(), static_cast<DWORD>(map.size()));
}

inline std::vector<std::wstring> GetList(const wchar_t* name) {
    std::vector<std::wstring> list;
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return list;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS)
        return list;
    for (size_t i = 0; i < buf.size() && buf[i]; i += list.back().size() + 1) list.emplace_back(&buf[i]);
    return list;
}

inline void SetList(const wchar_t* name, const std::vector<std::wstring>& list) {
    std::vector<wchar_t> buf;
    for (const auto& s : list) {
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back(L'\0');
    }
    buf.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_MULTI_SZ, buf.data(),
                    static_cast<DWORD>(buf.size() * sizeof(wchar_t)));
}

inline std::wstring ExeCommand() {
    wchar_t exe[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
    return L"\"" + std::wstring(exe) + L"\"";
}

inline bool AutoStart() {
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"ProPad", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) ==
           ERROR_SUCCESS;
}

inline void SetAutoStart(bool on) {
    if (on) {
        const std::wstring cmd = ExeCommand();
        RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, L"ProPad", REG_SZ, cmd.c_str(),
                        static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"ProPad");
    }
}

} // namespace settings
