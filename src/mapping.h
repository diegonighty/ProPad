// Lógica pura: lectura del reporte del Pro Controller y traducción a Xbox 360.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

// Botones físicos del Switch Pro Controller.
enum SwitchInput {
    SW_A, SW_B, SW_X, SW_Y, SW_L, SW_R, SW_ZL, SW_ZR, SW_MINUS, SW_PLUS,
    SW_LSTICK, SW_RSTICK, SW_HOME, SW_CAPTURE, SW_UP, SW_DOWN, SW_LEFT, SW_RIGHT,
    SW_COUNT
};

// Destinos posibles en el control de Xbox.
enum XboxTarget {
    XB_NONE, XB_A, XB_B, XB_X, XB_Y, XB_LB, XB_RB, XB_LT, XB_RT, XB_BACK, XB_START,
    XB_LS, XB_RS, XB_GUIDE, XB_UP, XB_DOWN, XB_LEFT, XB_RIGHT,
    XB_COUNT
};

using ButtonMap = std::array<uint8_t, SW_COUNT>;

// Mismo formato que XINPUT_GAMEPAD / XUSB_REPORT.
struct XusbReport {
    uint16_t buttons = 0;
    uint8_t leftTrigger = 0;
    uint8_t rightTrigger = 0;
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;

    bool operator==(const XusbReport& o) const {
        return buttons == o.buttons && leftTrigger == o.leftTrigger && rightTrigger == o.rightTrigger &&
               lx == o.lx && ly == o.ly && rx == o.rx && ry == o.ry;
    }
};
static_assert(sizeof(XusbReport) == 12, "XusbReport debe medir 12 bytes");

// "Por letra": la A del Switch es la A de Xbox.
inline ButtonMap MapByLabel() {
    return { XB_A, XB_B, XB_X, XB_Y, XB_LB, XB_RB, XB_LT, XB_RT, XB_BACK, XB_START,
             XB_LS, XB_RS, XB_GUIDE, XB_NONE, XB_UP, XB_DOWN, XB_LEFT, XB_RIGHT };
}

// "Por posición": el botón de abajo del Switch (B) es el de abajo de Xbox (A).
inline ButtonMap MapByPosition() {
    ButtonMap m = MapByLabel();
    m[SW_A] = XB_B;
    m[SW_B] = XB_A;
    m[SW_X] = XB_Y;
    m[SW_Y] = XB_X;
    return m;
}

struct StickCalibration {
    int centerX = 2048, centerY = 2048;
    int belowX = 1500, belowY = 1500;
    int aboveX = 1500, aboveY = 1500;
};

struct Calibration {
    StickCalibration left, right;
};

// 9 bytes de la memoria del control = 6 valores de 12 bits.
inline void Unpack12(const uint8_t* b, int (&v)[6]) {
    for (int i = 0; i < 3; ++i) {
        const uint8_t* p = b + i * 3;
        v[i * 2] = ((p[1] & 0x0F) << 8) | p[0];
        v[i * 2 + 1] = (p[2] << 4) | (p[1] >> 4);
    }
}

// El orden de los campos es distinto en cada stick. Los datos vacíos se ignoran.
inline bool ParseStickCalibration(const uint8_t* data, bool isLeft, StickCalibration& out) {
    int v[6];
    Unpack12(data, v);
    StickCalibration c;
    if (isLeft) {
        c = { v[2], v[3], v[4], v[5], v[0], v[1] };
    } else {
        c = { v[0], v[1], v[2], v[3], v[4], v[5] };
    }
    auto sane = [](int center, int below, int above) {
        return center > 1000 && center < 3100 && below > 500 && below < 2500 && above > 500 && above < 2500;
    };
    if (!sane(c.centerX, c.belowX, c.aboveX) || !sane(c.centerY, c.belowY, c.aboveY)) return false;
    out = c;
    return true;
}

inline float NormalizeAxis(int raw, int center, int below, int above) {
    const int d = raw - center;
    // 0.95: llega al 100 % aunque el stick no alcance del todo el extremo calibrado.
    const float range = static_cast<float>(d >= 0 ? above : below) * 0.95f;
    return std::clamp(static_cast<float>(d) / range, -1.0f, 1.0f);
}

// Zona muerta circular, reescalada para que no haya salto al salir de ella.
inline void ApplyStick(const uint8_t* p, const StickCalibration& c, float deadzone, int16_t& outX, int16_t& outY) {
    const int rawX = p[0] | ((p[1] & 0x0F) << 8);
    const int rawY = (p[1] >> 4) | (p[2] << 4);
    float x = NormalizeAxis(rawX, c.centerX, c.belowX, c.aboveX);
    float y = NormalizeAxis(rawY, c.centerY, c.belowY, c.aboveY);
    const float len = std::sqrt(x * x + y * y);
    if (len <= deadzone || len == 0.0f) {
        outX = outY = 0;
        return;
    }
    const float scale = (len - deadzone) / (1.0f - deadzone) / len;
    outX = static_cast<int16_t>(std::lround(std::clamp(x * scale, -1.0f, 1.0f) * 32767.0f));
    outY = static_cast<int16_t>(std::lround(std::clamp(y * scale, -1.0f, 1.0f) * 32767.0f));
}

// Devuelve un bit por cada SwitchInput presionado. 'r' empieza en el ID del reporte.
inline uint32_t PressedInputs(const uint8_t* r) {
    struct Bit { int byte; uint8_t mask; SwitchInput input; };
    static constexpr Bit bits[] = {
        {3, 0x01, SW_Y}, {3, 0x02, SW_X}, {3, 0x04, SW_B}, {3, 0x08, SW_A},
        {3, 0x40, SW_R}, {3, 0x80, SW_ZR},
        {4, 0x01, SW_MINUS}, {4, 0x02, SW_PLUS}, {4, 0x04, SW_RSTICK}, {4, 0x08, SW_LSTICK},
        {4, 0x10, SW_HOME}, {4, 0x20, SW_CAPTURE},
        {5, 0x01, SW_DOWN}, {5, 0x02, SW_UP}, {5, 0x04, SW_RIGHT}, {5, 0x08, SW_LEFT},
        {5, 0x40, SW_L}, {5, 0x80, SW_ZL},
    };
    uint32_t pressed = 0;
    for (const Bit& b : bits)
        if (r[b.byte] & b.mask) pressed |= 1u << b.input;
    return pressed;
}

inline bool IsInputReport(const uint8_t* r, size_t n) {
    return n >= 12 && (r[0] == 0x30 || r[0] == 0x21);
}

inline XusbReport Translate(const uint8_t* r, const ButtonMap& map, const Calibration& cal, float deadzone) {
    static constexpr uint16_t buttonBits[XB_COUNT] = {
        0, 0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0, 0, 0x0020, 0x0010,
        0x0040, 0x0080, 0x0400, 0x0001, 0x0002, 0x0004, 0x0008 };
    XusbReport out;
    const uint32_t pressed = PressedInputs(r);
    for (int i = 0; i < SW_COUNT; ++i) {
        if (!(pressed & (1u << i))) continue;
        const uint8_t t = map[i];
        if (t >= XB_COUNT) continue;
        if (t == XB_LT) out.leftTrigger = 255;
        else if (t == XB_RT) out.rightTrigger = 255;
        else out.buttons |= buttonBits[t];
    }
    ApplyStick(r + 6, cal.left, deadzone, out.lx, out.ly);
    ApplyStick(r + 9, cal.right, deadzone, out.rx, out.ry);
    return out;
}

// Vibración HD del Switch con frecuencias fijas; amplitud 0..255 como en Xbox.
inline void EncodeRumble(uint8_t amplitude, uint8_t out[4]) {
    const int level = amplitude * 100 / 255; // 0..100, el máximo seguro
    if (level == 0) {
        out[0] = 0x00; out[1] = 0x01; out[2] = 0x40; out[3] = 0x40;
        return;
    }
    const uint8_t highAmp = static_cast<uint8_t>(level * 2);
    const uint16_t lowAmp = static_cast<uint16_t>((0x40 + level / 2) | ((level & 1) ? 0x8000 : 0));
    out[0] = 0x74;
    out[1] = highAmp;
    out[2] = static_cast<uint8_t>(0x3D | ((lowAmp >> 8) & 0x80));
    out[3] = static_cast<uint8_t>(lowAmp & 0xFF);
}
