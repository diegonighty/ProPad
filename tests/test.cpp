// Pruebas.  test.exe          -> lógica + Xbox virtual real (leído con XInput)
//           test.exe live 20  -> muestra durante 20 s lo que se pulsa en el control
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../src/hidhide.h"
#include "../src/procon.h"
#include "../src/vigem.h"
#include <xinput.h> // despues de windows.h

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FALLO linea %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static void Press(uint8_t (&r)[49], int byte, uint8_t mask) {
    std::memset(r, 0, sizeof(r));
    r[0] = 0x30;
    // Sticks centrados en 2048.
    for (int o : { 6, 9 }) { r[o] = 0x00; r[o + 1] = 0x08; r[o + 2] = 0x80; }
    if (byte) r[byte] = mask;
}

static void LogicTests() {
    uint8_t r[49];
    const Calibration cal;
    Press(r, 3, 0x08); // A
    CHECK(Translate(r, MapByLabel(), cal, 0.08f).buttons == XINPUT_GAMEPAD_A);
    CHECK(Translate(r, MapByPosition(), cal, 0.08f).buttons == XINPUT_GAMEPAD_B);
    Press(r, 3, 0x04); // B
    CHECK(Translate(r, MapByLabel(), cal, 0.08f).buttons == XINPUT_GAMEPAD_B);
    Press(r, 3, 0x02); // X
    CHECK(Translate(r, MapByLabel(), cal, 0.08f).buttons == XINPUT_GAMEPAD_X);
    Press(r, 3, 0x01); // Y
    CHECK(Translate(r, MapByLabel(), cal, 0.08f).buttons == XINPUT_GAMEPAD_Y);
    Press(r, 5, 0x80); // ZL
    CHECK(Translate(r, MapByLabel(), cal, 0.08f).leftTrigger == 255);
    Press(r, 3, 0x80); // ZR
    CHECK(Translate(r, MapByLabel(), cal, 0.08f).rightTrigger == 255);
    Press(r, 0, 0);
    CHECK(Translate(r, MapByLabel(), cal, 0.08f) == XusbReport{});

    // Stick izquierdo a tope hacia la derecha y arriba.
    r[6] = 0xFF; r[7] = 0xFF; r[8] = 0xFF;
    const XusbReport full = Translate(r, MapByLabel(), cal, 0.0f);
    CHECK(full.lx > 23000 && full.ly > 23000 && full.rx == 0 && full.ry == 0);

    uint8_t rumble[4];
    EncodeRumble(0, rumble);
    CHECK(rumble[0] == 0x00 && rumble[1] == 0x01 && rumble[2] == 0x40 && rumble[3] == 0x40);
    EncodeRumble(255, rumble);
    CHECK(rumble[1] == 0xC8 && rumble[3] == 0x72);
}

static void VirtualPadTest() {
    bool before[4];
    XINPUT_STATE state{};
    for (DWORD i = 0; i < 4; ++i) before[i] = XInputGetState(i, &state) == ERROR_SUCCESS;

    vigem::VirtualPad pad;
    CHECK(pad.Plug());
    XusbReport report;
    report.buttons = XINPUT_GAMEPAD_A;
    report.leftTrigger = 200;
    report.lx = 12345;

    int slot = -1;
    for (int attempt = 0; attempt < 100 && slot < 0; ++attempt) {
        pad.Submit(report);
        Sleep(50);
        for (DWORD i = 0; i < 4; ++i)
            if (!before[i] && XInputGetState(i, &state) == ERROR_SUCCESS &&
                state.Gamepad.wButtons == XINPUT_GAMEPAD_A) { slot = static_cast<int>(i); break; }
    }
    CHECK(slot >= 0);
    if (slot >= 0) {
        CHECK(state.Gamepad.bLeftTrigger == 200);
        CHECK(state.Gamepad.sThumbLX == 12345);
        std::printf("Xbox virtual visto por XInput en el puerto %d: A, LT=200, LX=12345\n", slot);

        // La vibración que pide un juego debe llegar de vuelta.
        CHECK(pad.RequestNotification());
        XINPUT_VIBRATION vibration{ 65535, 0 };
        XInputSetState(slot, &vibration);
        bool got = false;
        for (int i = 0; i < 5 && !got; ++i) {
            if (WaitForSingleObject(pad.Event(), 1000) != WAIT_OBJECT_0) break;
            uint8_t strong = 0, weak = 0;
            if (pad.ReadNotification(strong, weak) && strong == 255) got = true;
            else pad.RequestNotification();
        }
        CHECK(got);
    }
}

// Recién creado y con el control en reposo, los juegos deben ver los sticks en el centro.
static void RestingPadTest() {
    vigem::VirtualPad pad;
    CHECK(pad.Plug());
    XINPUT_STATE state{};
    for (int i = 0; i < 40; ++i) { pad.Submit(XusbReport{}); Sleep(15); }
    if (XInputGetState(0, &state) == ERROR_SUCCESS)
        std::printf("Solo enviando ceros: LX=%d LY=%d\n", state.Gamepad.sThumbLX, state.Gamepad.sThumbLY);
    for (int i = 0; i < 40; ++i) { pad.Refresh(XusbReport{}); Sleep(15); }
    CHECK(XInputGetState(0, &state) == ERROR_SUCCESS);
    std::printf("Con Refresh: LX=%d LY=%d RX=%d RY=%d\n", state.Gamepad.sThumbLX, state.Gamepad.sThumbLY,
                state.Gamepad.sThumbRX, state.Gamepad.sThumbRY);
    CHECK(std::abs(state.Gamepad.sThumbLX) <= 1 && state.Gamepad.sThumbLY == 0);
    CHECK(state.Gamepad.sThumbRX == 0 && state.Gamepad.sThumbRY == 0);
}

// La lista de programas permitidos nunca está vacía si la app ya se usó: debe poder leerse.
static void HidHideReadTest() {
    hidhide::Client client;
    if (!client) { std::printf("HidHide no disponible: prueba omitida\n"); return; }
    CHECK(client.Get(hidhide::kGetWhitelist).has_value());
    CHECK(client.Get(hidhide::kGetBlacklist).has_value());
}

static int Live(int seconds) {
    const auto device = procon::Find();
    if (!device) { std::printf("No se encontro el Pro Controller\n"); return 1; }
    procon::Controller pad;
    Calibration cal;
    if (!pad.Open(*device) || !pad.Initialize(cal)) { std::printf("No se pudo abrir/iniciar\n"); return 1; }
    std::printf("%s. Calibracion izq centro %d,%d  der centro %d,%d\n", device->bluetooth ? "Bluetooth" : "USB",
                cal.left.centerX, cal.left.centerY, cal.right.centerX, cal.right.centerY);
    static const char* names[SW_COUNT] = { "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "-", "+", "LS", "RS", "Home",
                                           "Captura", "Arriba", "Abajo", "Izquierda", "Derecha" };
    uint32_t last = 0;
    size_t reports = 0;
    XusbReport out;
    const ULONGLONG end = GetTickCount64() + seconds * 1000ULL;
    while (GetTickCount64() < end) {
        if (!pad.BeginRead() || WaitForSingleObject(pad.ReadEvent(), 2000) != WAIT_OBJECT_0) break;
        const size_t n = pad.EndRead();
        if (!IsInputReport(pad.Data(), n)) continue;
        ++reports;
        out = Translate(pad.Data(), MapByLabel(), cal, 0.08f);
        const uint32_t pressed = PressedInputs(pad.Data());
        for (int i = 0; i < SW_COUNT; ++i)
            if ((pressed & ~last) & (1u << i))
                std::printf("Switch %s -> Xbox botones=0x%04X LT=%u RT=%u\n", names[i], out.buttons, out.leftTrigger,
                            out.rightTrigger);
        last = pressed;
    }
    std::printf("%zu reportes; sticks al final L=%d,%d R=%d,%d; bateria %d/4\n", reports, out.lx, out.ly, out.rx,
                out.ry, (pad.Data()[2] >> 5) & 7);
    return reports ? 0 : 1;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && std::strcmp(argv[1], "live") == 0) return Live(argc > 2 ? std::atoi(argv[2]) : 15);
    LogicTests();
    VirtualPadTest();
    Sleep(1000);
    RestingPadTest();
    HidHideReadTest();
    std::printf(failures ? "%d fallos\n" : "Todo OK\n", failures);
    return failures ? 1 : 0;
}
