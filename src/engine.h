// Hilo que lee el control y alimenta el Xbox virtual. Solo existe mientras está activado.
#pragma once
#include <atomic>
#include <thread>
#include "hidhide.h"
#include "procon.h"
#include "settings.h"
#include "vigem.h"

enum class State { Off, Waiting, Connected, OpenError, NoViGEm };

class Engine {
public:
    static constexpr UINT kStatusMessage = WM_APP + 1; // wParam = 1 si hay que avisar de reconectar

    Engine()
        : stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          devicesChanged_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {
        for (int i = 0; i < SW_COUNT; ++i) map_[i] = MapByLabel()[i];
    }
    ~Engine() { Stop(); }

    void Start(HWND notify) {
        if (thread_.joinable()) return;
        notify_ = notify;
        ResetEvent(stop_.get());
        thread_ = std::thread(&Engine::Run, this);
    }

    void Stop() {
        if (!thread_.joinable()) return;
        SetEvent(stop_.get());
        thread_.join();
        state = State::Off;
        battery = -1;
    }

    void DevicesChanged() { SetEvent(devicesChanged_.get()); }

    void SetMap(const ButtonMap& m) {
        for (int i = 0; i < SW_COUNT; ++i) map_[i] = m[i];
    }

    // Deshace la ocultación (al desactivar, o si el programa se cerró mal la vez anterior).
    static void RestoreController() {
        const auto ids = settings::GetList(L"HiddenIds");
        if (ids.empty()) return;
        if (hidhide::Unhide(ids, settings::GetDword(L"ActivatedHidHide", 0) != 0))
            settings::SetDword(L"ActivatedHidHide", 0);
    }

    std::atomic<State> state{ State::Off };
    std::atomic<bool> hidden{ false };
    std::atomic<bool> bluetooth{ false };
    std::atomic<int> battery{ -1 }; // 0..4
    std::atomic<bool> rumble{ true };
    std::atomic<int> deadzonePercent{ 8 };

private:
    void Notify(bool reconnectHint = false) {
        PostMessageW(notify_, kStatusMessage, reconnectHint ? 1 : 0, 0);
    }

    void SetState(State s) {
        if (state.exchange(s) != s) Notify();
    }

    bool Stopping(DWORD waitMs = 0) { return WaitForSingleObject(stop_.get(), waitMs) == WAIT_OBJECT_0; }

    // Espera un cambio de dispositivos. Devuelve false si hay que parar.
    bool WaitForDevices(DWORD timeoutMs) {
        const HANDLE events[] = { stop_.get(), devicesChanged_.get() };
        const DWORD r = WaitForMultipleObjects(2, events, FALSE, timeoutMs);
        if (r == WAIT_OBJECT_0) return false;
        if (r == WAIT_OBJECT_0 + 1) return !Stopping(500); // dar tiempo a que termine de aparecer
        return true;
    }

    // Recuerda los IDs para ocultar el control antes de que otros programas lo abran.
    void Hide(const std::vector<std::wstring>& found) {
        auto ids = settings::GetList(L"HiddenIds");
        for (const auto& id : found)
            if (!id.empty() && !hidhide::Contains(ids, id)) ids.push_back(id);
        if (ids.empty()) {
            hidden = static_cast<bool>(hidhide::Client());
            return;
        }
        const hidhide::HideResult r = hidhide::Hide(ids);
        hidden = r.ok;
        if (r.activated) settings::SetDword(L"ActivatedHidHide", 1);
        settings::SetList(L"HiddenIds", ids);
        if (r.ok && r.newlyHidden && !found.empty()) Notify(true);
    }

    void Run() {
        while (!Stopping()) {
            // Sin ViGEmBus no hay Xbox virtual: jamás ocultar el control real en ese caso.
            if (ListInterfaces(vigem::kBusGuid).empty()) {
                RestoreController();
                hidden = false;
                SetState(State::NoViGEm);
                if (!WaitForDevices(5000)) break;
                continue;
            }
            const auto device = procon::Find();
            // Aunque no esté conectado, se ocultan los ya conocidos para adelantarse a otros programas.
            if (device) Hide({ device->itf.instanceId, device->itf.parentId });
            else Hide({});
            if (!device) {
                battery = -1;
                SetState(State::Waiting);
                if (!WaitForDevices(INFINITE)) break;
                continue;
            }
            bluetooth = device->bluetooth;
            Session(*device);
            if (state == State::Connected) SetState(State::Waiting);
            if (!WaitForDevices(2000)) break;
        }
        RestoreController();
        hidden = false;
    }

    // Dura mientras el control esté conectado. Al salir desaparece el Xbox virtual.
    void Session(const procon::Device& device) {
        procon::Controller pad;
        Calibration cal;
        if (!pad.Open(device) || !pad.Initialize(cal)) {
            SetState(State::OpenError);
            return;
        }
        vigem::VirtualPad xbox;
        if (!xbox.Plug()) {
            RestoreController();
            hidden = false;
            SetState(State::NoViGEm);
            return;
        }
        if (!pad.BeginRead() || !xbox.RequestNotification()) {
            SetState(State::OpenError);
            return;
        }
        SetState(State::Connected);

        XusbReport last;
        xbox.Refresh(last);
        uint8_t strong = 0, weak = 0;
        bool rumbling = false;
        ULONGLONG lastRumble = 0, lastInput = GetTickCount64();
        const ULONGLONG pluggedAt = lastInput;
        const HANDLE events[] = { stop_.get(), pad.ReadEvent(), xbox.Event() };

        for (;;) {
            const DWORD r = WaitForMultipleObjects(3, events, FALSE, 1000);
            if (r == WAIT_OBJECT_0) break;
            const ULONGLONG now = GetTickCount64();
            if (r == WAIT_OBJECT_0 + 1) {
                const size_t n = pad.EndRead();
                if (n == 0) break; // desconectado
                const uint8_t* data = pad.Data();
                if (IsInputReport(data, n)) {
                    lastInput = now;
                    ButtonMap map;
                    for (int i = 0; i < SW_COUNT; ++i) map[i] = map_[i];
                    const XusbReport report = Translate(data, map, cal, deadzonePercent / 100.0f);
                    // Solo se envía si algo cambió, salvo los primeros 2 s (ver VirtualPad::Refresh).
                    const bool warmingUp = now - pluggedAt < 2000;
                    if (warmingUp || !(report == last)) {
                        if (!(warmingUp ? xbox.Refresh(report) : xbox.Submit(report))) break;
                        last = report;
                    }
                    const int level = std::min((data[2] >> 5) & 0x07, 4);
                    if (battery.exchange(level) != level) Notify();
                }
                if (!pad.BeginRead()) break;
            } else if (r == WAIT_OBJECT_0 + 2) {
                xbox.ReadNotification(strong, weak);
                if (!xbox.RequestNotification()) break;
            } else if (r == WAIT_FAILED) {
                break;
            }
            if (now - lastInput > 3000) break; // el control dejó de responder

            const uint8_t outStrong = rumble ? strong : 0, outWeak = rumble ? weak : 0;
            const bool wants = outStrong || outWeak;
            // El control apaga la vibración solo, así que hay que repetirla. Máximo ~30 envíos/s.
            if ((wants || rumbling) && now - lastRumble >= 32) {
                pad.SendRumble(outStrong, outWeak);
                rumbling = wants;
                lastRumble = now;
            }
        }
        if (rumbling) pad.SendRumble(0, 0);
        battery = -1;
    }

    std::thread thread_;
    Handle stop_, devicesChanged_;
    HWND notify_ = nullptr;
    std::atomic<uint8_t> map_[SW_COUNT];
};
