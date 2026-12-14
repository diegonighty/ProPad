// Control virtual de Xbox 360 usando el driver ViGEmBus (protocolo IOCTL directo).
#pragma once
#include "common.h" // <windows.h> primero
#include <winioctl.h>
#include "mapping.h"

namespace vigem {

inline constexpr GUID kBusGuid = { 0x96E42B22, 0xF5E9, 0x42F8, { 0xB0, 0x43, 0xED, 0x0F, 0x93, 0x2F, 0x01, 0x4F } };

constexpr DWORD kPlugin = CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x801, METHOD_BUFFERED, FILE_WRITE_DATA);
constexpr DWORD kUnplug = CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x802, METHOD_BUFFERED, FILE_WRITE_DATA);
constexpr DWORD kCheckVersion = CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x803, METHOD_BUFFERED, FILE_WRITE_DATA);
constexpr DWORD kWaitReady = CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0x804, METHOD_BUFFERED, FILE_WRITE_DATA);
constexpr DWORD kNotification =
    CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0xA01, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA);
constexpr DWORD kSubmit = CTL_CODE(FILE_DEVICE_BUS_EXTENDER, 0xA02, METHOD_BUFFERED, FILE_WRITE_DATA);

struct PluginTarget { ULONG size, serial, type; USHORT vendorId, productId; };
struct SerialRequest { ULONG size, serial; };
struct CheckVersion { ULONG size, version; };
struct SubmitReport { ULONG size, serial; XusbReport report; };
struct Notification { ULONG size, serial; UCHAR largeMotor, smallMotor, ledNumber; };

class VirtualPad {
public:
    ~VirtualPad() { Unplug(); }

    bool Plug() {
        Unplug();
        for (const DeviceInterface& bus : ListInterfaces(kBusGuid)) {
            bus_.Reset(CreateFileW(bus.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr));
            if (!bus_) continue;
            CheckVersion version{ sizeof(CheckVersion), 1 };
            if (!IoctlSync(bus_.get(), kCheckVersion, &version, version.size, nullptr, 0)) continue;
            // El número de serie puede estar ocupado por otro programa: probar el siguiente.
            for (ULONG serial = 1; serial <= 64; ++serial) {
                PluginTarget plug{ sizeof(PluginTarget), serial, 0 /* Xbox 360 */, 0x045E, 0x028E };
                if (!IoctlSync(bus_.get(), kPlugin, &plug, plug.size, nullptr, 0)) continue;
                serial_ = serial;
                SerialRequest ready{ sizeof(SerialRequest), serial };
                IoctlSync(bus_.get(), kWaitReady, &ready, ready.size, nullptr, 0); // no existe en drivers antiguos
                event_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
                return true;
            }
        }
        bus_.Reset();
        return false;
    }

    void Unplug() {
        if (!bus_) return;
        CancelNotification();
        if (serial_) {
            SerialRequest req{ sizeof(SerialRequest), serial_ };
            IoctlSync(bus_.get(), kUnplug, &req, req.size, nullptr, 0);
        }
        serial_ = 0;
        bus_.Reset();
    }

    // El driver descarta un reporte igual al anterior, y al crear el control su "anterior" son ceros
    // aunque Windows vea los sticks movidos. Mandar antes uno casi igual obliga a entregarlo.
    bool Refresh(const XusbReport& report) {
        XusbReport other = report;
        other.lx ^= 1;
        return Submit(other) && Submit(report);
    }

    bool Submit(const XusbReport& report) {
        SubmitReport s{ sizeof(SubmitReport), serial_, report };
        return IoctlSync(bus_.get(), kSubmit, &s, s.size, nullptr, 0);
    }

    // Pide la siguiente orden de vibración; Event() se activa cuando llega.
    bool RequestNotification() {
        ResetEvent(event_.get());
        ov_ = {};
        ov_.hEvent = event_.get();
        note_ = { sizeof(Notification), serial_, 0, 0, 0 };
        DWORD bytes = 0;
        pending_ = DeviceIoControl(bus_.get(), kNotification, &note_, sizeof(note_), &note_, sizeof(note_), &bytes,
                                   &ov_) != FALSE ||
                   GetLastError() == ERROR_IO_PENDING;
        return pending_;
    }

    bool ReadNotification(uint8_t& strong, uint8_t& weak) {
        DWORD bytes = 0;
        pending_ = false;
        if (!GetOverlappedResult(bus_.get(), &ov_, &bytes, FALSE)) return false;
        strong = note_.largeMotor;
        weak = note_.smallMotor;
        return true;
    }

    HANDLE Event() const { return event_.get(); }

private:
    void CancelNotification() {
        if (!pending_) return;
        DWORD bytes = 0;
        CancelIoEx(bus_.get(), &ov_);
        GetOverlappedResult(bus_.get(), &ov_, &bytes, TRUE);
        pending_ = false;
    }

    Handle bus_, event_;
    OVERLAPPED ov_{};
    Notification note_{};
    ULONG serial_ = 0;
    bool pending_ = false;
};

} // namespace vigem
