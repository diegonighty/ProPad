// Oculta el control físico a los demás programas mediante el driver HidHide.
#pragma once
#include "common.h" // <windows.h> primero
#include <winioctl.h>
#include <algorithm>
#include <optional>

namespace hidhide {

constexpr DWORD Code(DWORD function) { return CTL_CODE(32769, function, METHOD_BUFFERED, FILE_READ_DATA); }
constexpr DWORD kGetWhitelist = Code(2048), kSetWhitelist = Code(2049);
constexpr DWORD kGetBlacklist = Code(2050), kSetBlacklist = Code(2051);
constexpr DWORD kGetActive = Code(2052), kSetActive = Code(2053);

using List = std::vector<std::wstring>;

// El dispositivo de control solo admite un cliente a la vez: abrir, usar y cerrar.
class Client {
public:
    Client() {
        for (int i = 0; i < 10; ++i) {
            device_.Reset(CreateFileW(L"\\\\.\\HidHide", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (device_ || GetLastError() != ERROR_ACCESS_DENIED) break;
            Sleep(50);
        }
    }
    explicit operator bool() const { return static_cast<bool>(device_); }

    // Primero se pregunta el tamaño: el driver rechaza búferes de más de 32767 caracteres.
    std::optional<List> Get(DWORD code) const {
        DWORD bytes = 0;
        if (!DeviceIoControl(device_.get(), code, nullptr, 0, nullptr, 0, &bytes, nullptr)) return std::nullopt;
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 1, L'\0');
        if (!DeviceIoControl(device_.get(), code, nullptr, 0, buf.data(), bytes, &bytes, nullptr))
            return std::nullopt;
        List list;
        const size_t chars = bytes / sizeof(wchar_t);
        for (size_t i = 0; i < chars && buf[i];) {
            list.emplace_back(&buf[i]);
            i += list.back().size() + 1;
        }
        return list;
    }

    bool Set(DWORD code, const List& list) const {
        std::vector<wchar_t> buf;
        for (const std::wstring& s : list) {
            buf.insert(buf.end(), s.begin(), s.end());
            buf.push_back(L'\0');
        }
        buf.push_back(L'\0');
        DWORD bytes = 0;
        return DeviceIoControl(device_.get(), code, buf.data(), static_cast<DWORD>(buf.size() * sizeof(wchar_t)),
                               nullptr, 0, &bytes, nullptr) != FALSE;
    }

    bool Active() const {
        BOOLEAN value = FALSE;
        DWORD bytes = 0;
        DeviceIoControl(device_.get(), kGetActive, nullptr, 0, &value, sizeof(value), &bytes, nullptr);
        return value != FALSE;
    }

    bool SetActiveState(bool active) const {
        BOOLEAN value = active ? TRUE : FALSE;
        DWORD bytes = 0;
        return DeviceIoControl(device_.get(), kSetActive, &value, sizeof(value), nullptr, 0, &bytes, nullptr) != FALSE;
    }

private:
    Handle device_;
};

inline bool Contains(const List& list, const std::wstring& value) {
    return std::any_of(list.begin(), list.end(),
                       [&](const std::wstring& s) { return _wcsicmp(s.c_str(), value.c_str()) == 0; });
}

// Ruta del ejecutable en el formato que usa HidHide (\Device\HarddiskVolumeN\...).
inline std::wstring OwnImagePath() {
    wchar_t exe[MAX_PATH * 4] = {}, nt[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
    Handle file(CreateFileW(exe, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                            nullptr));
    if (!file || !GetFinalPathNameByHandleW(file.get(), nt, MAX_PATH * 4, VOLUME_NAME_NT)) return {};
    return nt;
}

struct HideResult {
    bool ok = false;        // el control queda oculto
    bool newlyHidden = false; // no lo estaba: los programas ya abiertos pueden seguir viéndolo
    bool activated = false; // HidHide estaba apagado y lo encendimos nosotros
};

inline HideResult Hide(const List& ids) {
    HideResult result;
    Client client;
    if (!client) return result;
    auto white = client.Get(kGetWhitelist);
    auto black = client.Get(kGetBlacklist);
    if (!white || !black) return result;

    const std::wstring self = OwnImagePath();
    if (self.empty()) return result;
    if (!Contains(*white, self)) {
        white->push_back(self);
        if (!client.Set(kSetWhitelist, *white)) return result;
    }
    for (const std::wstring& id : ids) {
        if (id.empty() || Contains(*black, id)) continue;
        black->push_back(id);
        result.newlyHidden = true;
    }
    if (result.newlyHidden && !client.Set(kSetBlacklist, *black)) return result;
    if (!client.Active()) {
        if (!client.SetActiveState(true)) return result;
        result.activated = true;
        result.newlyHidden = true;
    }
    result.ok = true;
    return result;
}

// Quita solo lo que añadimos; lo que otros programas ocultaron se respeta.
inline bool Unhide(const List& ids, bool deactivate) {
    Client client;
    if (!client) return false;
    auto black = client.Get(kGetBlacklist);
    if (!black) return false;
    black->erase(std::remove_if(black->begin(), black->end(),
                                [&](const std::wstring& s) { return Contains(ids, s); }),
                 black->end());
    if (!client.Set(kSetBlacklist, *black)) return false;
    if (deactivate && black->empty()) client.SetActiveState(false);
    return true;
}

} // namespace hidhide
