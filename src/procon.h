// Comunicación HID con el Switch Pro Controller (Bluetooth y USB).
#pragma once
#include "common.h" // <windows.h> primero
#include <hidsdi.h>
#include <algorithm>
#include <cwctype>
#include <cstring>
#include <optional>
#include "mapping.h"

namespace procon {

struct Device {
    DeviceInterface itf;
    bool bluetooth = false;
};

inline std::optional<Device> Find() {
    GUID hid;
    HidD_GetHidGuid(&hid);
    for (DeviceInterface& itf : ListInterfaces(hid)) {
        std::wstring p = itf.path;
        std::transform(p.begin(), p.end(), p.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        const bool usb = p.find(L"vid_057e&pid_2009") != std::wstring::npos;
        const bool bt = p.find(L"vid&0002057e_pid&2009") != std::wstring::npos;
        if (usb || bt) return Device{ std::move(itf), bt };
    }
    return std::nullopt;
}

class Controller {
public:
    ~Controller() { Close(); }

    bool Open(const Device& device) {
        Close();
        bluetooth_ = device.bluetooth;
        handle_.Reset(CreateFileW(device.itf.path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                                  nullptr));
        if (!handle_) return false;
        PHIDP_PREPARSED_DATA prep = nullptr;
        if (!HidD_GetPreparsedData(handle_.get(), &prep)) return false;
        HIDP_CAPS caps{};
        HidP_GetCaps(prep, &caps);
        HidD_FreePreparsedData(prep);
        in_.assign(caps.InputReportByteLength, 0);
        out_.assign(caps.OutputReportByteLength, 0);
        readEvent_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        writeEvent_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        return in_.size() >= 49 && out_.size() >= 12;
    }

    void Close() {
        CancelRead();
        handle_.Reset();
    }

    // Activa el modo de reporte completo (0x30) y lee la calibración de los sticks.
    bool Initialize(Calibration& cal) {
        if (!bluetooth_) {
            // Por USB el control exige este saludo antes de enviar datos.
            static constexpr uint8_t handshake[] = { 0x02, 0x03, 0x02, 0x04 };
            for (uint8_t cmd : handshake) {
                const uint8_t msg[] = { 0x80, cmd };
                if (!Write(msg, sizeof(msg))) return false;
                if (cmd != 0x04) WaitForReport(0x81, 100);
            }
        }
        const uint8_t fullMode = 0x30, on = 0x01, firstLed = 0x01;
        if (!Subcommand(0x03, &fullMode, 1)) return false;
        Subcommand(0x48, &on, 1);       // vibración
        Subcommand(0x30, &firstLed, 1); // luz de jugador 1
        LoadCalibration(cal);
        return true;
    }

    bool BeginRead() {
        ResetEvent(readEvent_.get());
        readOv_ = {};
        readOv_.hEvent = readEvent_.get();
        reading_ = ReadFile(handle_.get(), in_.data(), static_cast<DWORD>(in_.size()), nullptr, &readOv_) != FALSE ||
                   GetLastError() == ERROR_IO_PENDING;
        return reading_;
    }

    // Llamar cuando ReadEvent() se active. Devuelve los bytes leídos (0 = error).
    size_t EndRead() {
        DWORD n = 0;
        reading_ = false;
        return GetOverlappedResult(handle_.get(), &readOv_, &n, FALSE) ? n : 0;
    }

    HANDLE ReadEvent() const { return readEvent_.get(); }
    const uint8_t* Data() const { return in_.data(); }

    bool SendRumble(uint8_t strong, uint8_t weak) {
        uint8_t msg[10] = { 0x10, NextPacket() };
        EncodeRumble(strong, msg + 2); // motor grande a la izquierda
        EncodeRumble(weak, msg + 6); // motor pequeño a la derecha
        return Write(msg, sizeof(msg));
    }

private:
    uint8_t NextPacket() { return packet_++ & 0x0F; }

    bool Write(const uint8_t* data, size_t n) {
        std::fill(out_.begin(), out_.end(), uint8_t{ 0 });
        std::memcpy(out_.data(), data, std::min(n, out_.size()));
        ResetEvent(writeEvent_.get());
        OVERLAPPED ov{};
        ov.hEvent = writeEvent_.get();
        DWORD done = 0;
        if (!WriteFile(handle_.get(), out_.data(), static_cast<DWORD>(out_.size()), nullptr, &ov) &&
            GetLastError() != ERROR_IO_PENDING)
            return false;
        if (WaitForSingleObject(ov.hEvent, 500) != WAIT_OBJECT_0) CancelIoEx(handle_.get(), &ov);
        return GetOverlappedResult(handle_.get(), &ov, &done, TRUE) != FALSE;
    }

    // Lee hasta encontrar un reporte con ese ID (solo durante la inicialización).
    bool WaitForReport(uint8_t id, DWORD timeoutMs) {
        const ULONGLONG end = GetTickCount64() + timeoutMs;
        for (ULONGLONG now = GetTickCount64(); now < end; now = GetTickCount64()) {
            if (!reading_ && !BeginRead()) return false;
            if (WaitForSingleObject(readEvent_.get(), static_cast<DWORD>(end - now)) != WAIT_OBJECT_0) break;
            if (EndRead() && in_[0] == id) return true;
        }
        CancelRead();
        return false;
    }

    // Envía un subcomando y espera su respuesta (reporte 0x21). Reintenta 3 veces.
    bool Subcommand(uint8_t id, const uint8_t* args, size_t n) {
        uint8_t msg[24] = { 0x01, 0, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, id };
        std::memcpy(msg + 11, args, n);
        for (int attempt = 0; attempt < 3; ++attempt) {
            msg[1] = NextPacket();
            if (!Write(msg, 11 + n)) return false;
            const ULONGLONG end = GetTickCount64() + 300;
            while (GetTickCount64() < end) {
                if (!WaitForReport(0x21, static_cast<DWORD>(end - GetTickCount64()))) break;
                if ((in_[13] & 0x80) && in_[14] == id) return true;
            }
        }
        return false;
    }

    bool ReadFlash(uint32_t address, uint8_t length, uint8_t* out) {
        const uint8_t args[5] = { static_cast<uint8_t>(address), static_cast<uint8_t>(address >> 8),
                                  static_cast<uint8_t>(address >> 16), static_cast<uint8_t>(address >> 24), length };
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (!Subcommand(0x10, args, sizeof(args))) return false;
            if (std::memcmp(in_.data() + 15, args, 4) == 0) {
                std::memcpy(out, in_.data() + 20, length);
                return true;
            }
        }
        return false;
    }

    // Primero la calibración de fábrica y, si existe, la del usuario por encima.
    void LoadCalibration(Calibration& cal) {
        uint8_t factory[18];
        if (ReadFlash(0x603D, sizeof(factory), factory)) {
            ParseStickCalibration(factory, true, cal.left);
            ParseStickCalibration(factory + 9, false, cal.right);
        }
        uint8_t user[22];
        if (ReadFlash(0x8010, sizeof(user), user)) {
            if (user[0] == 0xB2 && user[1] == 0xA1) ParseStickCalibration(user + 2, true, cal.left);
            if (user[11] == 0xB2 && user[12] == 0xA1) ParseStickCalibration(user + 13, false, cal.right);
        }
    }

    void CancelRead() {
        if (!reading_) return;
        DWORD n = 0;
        CancelIoEx(handle_.get(), &readOv_);
        GetOverlappedResult(handle_.get(), &readOv_, &n, TRUE);
        reading_ = false;
    }

    Handle handle_, readEvent_, writeEvent_;
    OVERLAPPED readOv_{};
    std::vector<uint8_t> in_, out_;
    uint8_t packet_ = 0;
    bool bluetooth_ = false;
    bool reading_ = false;
};

} // namespace procon
