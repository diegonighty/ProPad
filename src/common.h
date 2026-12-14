// Utilidades de Windows compartidas.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <string>
#include <utility>
#include <vector>

// HANDLE que se cierra solo.
class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : h_(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { Reset(); }
    void Reset(HANDLE h = nullptr) {
        if (*this) CloseHandle(h_);
        h_ = h;
    }
    HANDLE get() const { return h_; }
    explicit operator bool() const { return h_ && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = nullptr;
};

struct DeviceInterface {
    std::wstring path;
    std::wstring instanceId;
    std::wstring parentId;
};

// Dispositivos presentes que exponen la interfaz indicada.
inline std::vector<DeviceInterface> ListInterfaces(const GUID& guid) {
    std::vector<DeviceInterface> result;
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return result;
    SP_DEVICE_INTERFACE_DATA itf{};
    itf.cbSize = sizeof(itf);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &itf); ++i) {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &itf, nullptr, 0, &size, nullptr);
        if (size == 0) continue;
        std::vector<BYTE> buf(size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &itf, detail, size, nullptr, &info)) continue;

        DeviceInterface d;
        d.path = detail->DevicePath;
        wchar_t id[MAX_DEVICE_ID_LEN] = {};
        if (CM_Get_Device_IDW(info.DevInst, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS) d.instanceId = id;
        DEVINST parent = 0;
        if (CM_Get_Parent(&parent, info.DevInst, 0) == CR_SUCCESS &&
            CM_Get_Device_IDW(parent, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS)
            d.parentId = id;
        result.push_back(std::move(d));
    }
    SetupDiDestroyDeviceInfoList(set);
    return result;
}

// DeviceIoControl sobre un handle abierto con FILE_FLAG_OVERLAPPED, esperando el resultado.
inline bool IoctlSync(HANDLE device, DWORD code, void* in, DWORD inSize, void* out, DWORD outSize,
                      DWORD* returned = nullptr) {
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    OVERLAPPED ov{};
    ov.hEvent = event.get();
    DWORD bytes = 0;
    if (!DeviceIoControl(device, code, in, inSize, out, outSize, &bytes, &ov)) {
        if (GetLastError() != ERROR_IO_PENDING) return false;
        if (!GetOverlappedResult(device, &ov, &bytes, TRUE)) return false;
    }
    if (returned) *returned = bytes;
    return true;
}
