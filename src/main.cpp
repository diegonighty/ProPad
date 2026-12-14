// ProPad: usa el Switch Pro Controller como control de Xbox. Icono en la bandeja del sistema.
#include "engine.h" // incluye <windows.h>, que debe ir antes que los siguientes
#include <dbt.h>
#include <shellapi.h>
#include <tlhelp32.h>

namespace {

constexpr wchar_t kWindowClass[] = L"ProPadWindow";
constexpr UINT kTrayMessage = WM_APP + 2;

enum Command : UINT {
    CMD_ENABLE = 1, CMD_RUMBLE, CMD_AUTOSTART, CMD_EXIT, CMD_BY_LABEL, CMD_BY_POSITION,
    CMD_DEADZONE = 100,  // + porcentaje
    CMD_REMAP = 1000,    // + botón Switch * 32 + destino Xbox
};

const wchar_t* const kSwitchNames[SW_COUNT] = {
    L"A", L"B", L"X", L"Y", L"L", L"R", L"ZL", L"ZR", L"−", L"+", L"Stick izq. (clic)", L"Stick der. (clic)",
    L"Home", L"Captura", L"Cruceta arriba", L"Cruceta abajo", L"Cruceta izquierda", L"Cruceta derecha" };

const wchar_t* const kXboxNames[XB_COUNT] = {
    L"Nada", L"A", L"B", L"X", L"Y", L"LB", L"RB", L"LT", L"RT", L"Back (Vista)", L"Start (Menú)",
    L"LS (clic)", L"RS (clic)", L"Botón Xbox", L"Cruceta arriba", L"Cruceta abajo", L"Cruceta izquierda",
    L"Cruceta derecha" };

Engine engine;
ButtonMap buttonMap;
NOTIFYICONDATAW tray{};
HICON icons[3]; // gris (desactivado), ámbar (esperando o problema), verde (funcionando)
UINT taskbarCreated;
bool enabled;

// Círculo de color con una "A" blanca, dibujado en memoria.
HICON MakeIcon(COLORREF color) {
    const int size = GetSystemMetrics(SM_CXSMICON) > 16 ? 32 : 16;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bitmap = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!bitmap) return LoadIconW(nullptr, IDI_APPLICATION);

    auto distance = [](float px, float py, float ax, float ay, float bx, float by) {
        const float dx = bx - ax, dy = by - ay;
        const float t = std::clamp(((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
        return std::hypot(px - ax - t * dx, py - ay - t * dy);
    };
    auto* pixel = static_cast<uint32_t*>(bits);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            const float alpha = std::clamp((0.48f - std::hypot(u - 0.5f, v - 0.5f)) * size + 0.5f, 0.0f, 1.0f);
            const float stroke = std::min({ distance(u, v, 0.30f, 0.74f, 0.50f, 0.24f),
                                            distance(u, v, 0.50f, 0.24f, 0.70f, 0.74f),
                                            distance(u, v, 0.39f, 0.57f, 0.61f, 0.57f) });
            const float white = std::clamp((0.065f - stroke) * size + 0.5f, 0.0f, 1.0f);
            auto mix = [&](int channel) {
                return static_cast<uint32_t>(channel + (255 - channel) * white);
            };
            pixel[y * size + x] = (static_cast<uint32_t>(alpha * 255) << 24) | (mix(GetRValue(color)) << 16) |
                                  (mix(GetGValue(color)) << 8) | mix(GetBValue(color));
        }
    }
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO info{ TRUE, 0, 0, mask, bitmap };
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(mask);
    DeleteObject(bitmap);
    return icon;
}

std::wstring StatusText() {
    switch (engine.state.load()) {
    case State::Off: return L"Desactivado";
    case State::Waiting: return L"Esperando el control…";
    case State::OpenError: return L"No se pudo abrir el control; reconéctalo";
    case State::NoViGEm: return L"Falta el driver ViGEmBus";
    case State::Connected: break;
    }
    std::wstring text = engine.bluetooth ? L"Conectado por Bluetooth" : L"Conectado por USB";
    static const wchar_t* const levels[] = { L"vacía", L"baja", L"media", L"alta", L"llena" };
    const int battery = engine.battery;
    if (battery >= 0 && battery <= 4) text += std::wstring(L" · batería ") + levels[battery];
    return text;
}

bool MayDuplicate() { return enabled && !engine.hidden && engine.state == State::Connected; }

void RefreshTray() {
    const State s = engine.state;
    tray.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
    tray.hIcon = icons[!enabled ? 0 : (s == State::Connected && !MayDuplicate()) ? 2 : 1];
    const std::wstring tip = L"ProPad: " + StatusText();
    wcsncpy_s(tray.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &tray);
}

void AddTray() {
    tray.uFlags = NIF_MESSAGE | NIF_ICON;
    tray.hIcon = icons[0];
    Shell_NotifyIconW(NIM_ADD, &tray);
    tray.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &tray);
    RefreshTray();
}

void Balloon(const wchar_t* text) {
    NOTIFYICONDATAW n = tray;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(n.szInfoTitle, L"ProPad");
    wcsncpy_s(n.szInfo, text, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

bool SteamRunning() {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Process32FirstW(snapshot.get(), &entry); ok; ok = Process32NextW(snapshot.get(), &entry))
        if (_wcsicmp(entry.szExeFile, L"steam.exe") == 0) return true;
    return false;
}

void SetEnabled(HWND window, bool on) {
    enabled = on;
    settings::SetDword(L"Enabled", on);
    if (on) {
        engine.Start(window);
    } else {
        engine.Stop();
        if (SteamRunning()) Balloon(L"Desactivado. Si Steam no ve el control, apágalo y vuelve a encenderlo.");
    }
    RefreshTray();
}

void SetMap(const ButtonMap& map) {
    buttonMap = map;
    settings::SetMap(map);
    engine.SetMap(map);
}

void ShowMenu(HWND window, int x, int y) {
    auto check = [](bool on) { return static_cast<UINT>(on ? MF_CHECKED : MF_UNCHECKED); };

    HMENU buttons = CreatePopupMenu();
    AppendMenuW(buttons, MF_STRING | check(buttonMap == MapByLabel()), CMD_BY_LABEL,
                L"Por letra (A del Switch = A de Xbox)");
    AppendMenuW(buttons, MF_STRING | check(buttonMap == MapByPosition()), CMD_BY_POSITION,
                L"Por posición (abajo = abajo)");
    AppendMenuW(buttons, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < SW_COUNT; ++i) {
        HMENU targets = CreatePopupMenu();
        for (int t = 0; t < XB_COUNT; ++t)
            AppendMenuW(targets, MF_STRING, CMD_REMAP + i * 32 + t, kXboxNames[t]);
        CheckMenuRadioItem(targets, CMD_REMAP + i * 32, CMD_REMAP + i * 32 + XB_COUNT - 1,
                           CMD_REMAP + i * 32 + buttonMap[i], MF_BYCOMMAND);
        const std::wstring label = std::wstring(kSwitchNames[i]) + L"  →  " + kXboxNames[buttonMap[i]];
        AppendMenuW(buttons, MF_POPUP, reinterpret_cast<UINT_PTR>(targets), label.c_str());
    }

    HMENU deadzone = CreatePopupMenu();
    for (int percent : { 0, 5, 8, 12, 18 })
        AppendMenuW(deadzone, MF_STRING | check(engine.deadzonePercent == percent), CMD_DEADZONE + percent,
                    (std::to_wstring(percent) + L" %").c_str());

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, StatusText().c_str());
    if (MayDuplicate())
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"⚠ HidHide inactivo: puede haber doble entrada");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | check(enabled), CMD_ENABLE, L"Activado");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(buttons), L"Botones");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(deadzone), L"Zona muerta de los sticks");
    AppendMenuW(menu, MF_STRING | check(engine.rumble), CMD_RUMBLE, L"Vibración");
    AppendMenuW(menu, MF_STRING | check(settings::AutoStart()), CMD_AUTOSTART, L"Iniciar con Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_EXIT, L"Salir");

    SetForegroundWindow(window); // para que el menú se cierre al hacer clic fuera
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, x, y, 0, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(menu); // destruye también los submenús
}

void OnCommand(HWND window, UINT command) {
    if (command >= CMD_REMAP) {
        const UINT input = (command - CMD_REMAP) / 32, target = (command - CMD_REMAP) % 32;
        if (input < SW_COUNT && target < XB_COUNT) {
            ButtonMap map = buttonMap;
            map[input] = static_cast<uint8_t>(target);
            SetMap(map);
        }
    } else if (command >= CMD_DEADZONE) {
        engine.deadzonePercent = static_cast<int>(command - CMD_DEADZONE);
        settings::SetDword(L"Deadzone", command - CMD_DEADZONE);
    } else if (command == CMD_ENABLE) {
        SetEnabled(window, !enabled);
    } else if (command == CMD_RUMBLE) {
        engine.rumble = !engine.rumble;
        settings::SetDword(L"Rumble", engine.rumble);
    } else if (command == CMD_AUTOSTART) {
        settings::SetAutoStart(!settings::AutoStart());
    } else if (command == CMD_BY_LABEL) {
        SetMap(MapByLabel());
    } else if (command == CMD_BY_POSITION) {
        SetMap(MapByPosition());
    } else if (command == CMD_EXIT) {
        DestroyWindow(window);
    }
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == taskbarCreated) { // el Explorador se reinició
        AddTray();
        return 0;
    }
    switch (message) {
    case kTrayMessage:
        if (LOWORD(lParam) == WM_CONTEXTMENU || LOWORD(lParam) == NIN_SELECT || LOWORD(lParam) == NIN_KEYSELECT)
            ShowMenu(window, static_cast<short>(LOWORD(wParam)), static_cast<short>(HIWORD(wParam)));
        return 0;
    case Engine::kStatusMessage:
        RefreshTray();
        if (wParam == 1 && SteamRunning())
            Balloon(L"Control oculto. Apágalo y vuelve a encenderlo (o reinicia Steam) para evitar la doble entrada.");
        return 0;
    case WM_COMMAND:
        OnCommand(window, LOWORD(wParam));
        return 0;
    case WM_DEVICECHANGE:
        if (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE) engine.DevicesChanged();
        return TRUE;
    case WM_ENDSESSION: // apagado o cierre de sesión
        if (wParam) engine.Stop();
        return 0;
    case WM_DESTROY:
        engine.Stop();
        Shell_NotifyIconW(NIM_DELETE, &tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    // "ProPad.exe --exit" cierra la copia que esté abierta.
    if (wcsstr(args, L"--exit")) {
        if (HWND other = FindWindowW(kWindowClass, nullptr)) PostMessageW(other, WM_CLOSE, 0, 0);
        return 0;
    }
    Handle single(CreateMutexW(nullptr, TRUE, L"Local\\ProPadSingleInstance"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    icons[0] = MakeIcon(RGB(120, 120, 120));
    icons[1] = MakeIcon(RGB(215, 140, 0));
    icons[2] = MakeIcon(RGB(16, 124, 16));

    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = kWindowClass;
    RegisterClassW(&wc);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    // Ventana invisible normal (no "message-only") para recibir avisos de apagado y de la barra de tareas.
    HWND window = CreateWindowExW(0, kWindowClass, L"ProPad", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance,
                                  nullptr);
    if (!window) return 1;

    DEV_BROADCAST_DEVICEINTERFACE_W filter{};
    filter.dbcc_size = sizeof(filter);
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    HidD_GetHidGuid(&filter.dbcc_classguid);
    HDEVNOTIFY notification = RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);

    buttonMap = settings::GetMap();
    engine.SetMap(buttonMap);
    engine.rumble = settings::GetDword(L"Rumble", 1) != 0;
    engine.deadzonePercent = static_cast<int>(std::min<DWORD>(settings::GetDword(L"Deadzone", 8), 50));
    enabled = settings::GetDword(L"Enabled", 1) != 0;

    tray.cbSize = sizeof(tray);
    tray.hWnd = window;
    tray.uID = 1;
    tray.uCallbackMessage = kTrayMessage;
    AddTray();

    if (enabled) engine.Start(window);
    else Engine::RestoreController();
    RefreshTray();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (notification) UnregisterDeviceNotification(notification);
    return 0;
}
