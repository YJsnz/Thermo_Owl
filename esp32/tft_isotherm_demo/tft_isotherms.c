#include "tft_isotherms.h"

typedef struct { char ch; uint8_t row[7]; } Glyph;
static const Glyph glyphs[] = {
    {'%',{25,26,2,4,8,11,19}}, {'P',{30,17,17,30,16,16,16}},
    {'G',{14,17,16,23,17,17,14}}, {'O',{14,17,17,17,17,17,14}},
    {'0',{14,17,19,21,25,17,14}}, {'1',{4,12,4,4,4,4,14}},
    {'2',{14,17,1,2,4,8,31}}, {'3',{30,1,1,14,1,1,30}},
    {'4',{2,6,10,18,31,2,2}}, {'5',{31,16,16,30,1,1,30}},
    {'6',{14,16,16,30,17,17,14}}, {'7',{31,1,2,4,8,8,8}},
    {'8',{14,17,17,14,17,17,14}}, {'9',{14,17,17,15,1,1,14}},
    {'A',{14,17,17,31,17,17,17}}, {'C',{14,17,16,16,16,17,14}},
    {'D',{30,17,17,17,17,17,30}}, {'E',{31,16,16,30,16,16,31}},
    {'F',{31,16,16,30,16,16,16}}, {'H',{17,17,17,31,17,17,17}},
    {'I',{14,4,4,4,4,4,14}}, {'L',{16,16,16,16,16,16,31}},
    {'M',{17,27,21,21,17,17,17}}, {'N',{17,25,21,19,17,17,17}},
    {'S',{15,16,16,14,1,1,30}}, {'T',{31,4,4,4,4,4,4}},
};

static int TextPixel(const char *s, int x, int y, int scale)
{
    if (x < 0 || y < 0 || y >= 7 * scale) return 0;
    int n = x / (6 * scale), col = (x / scale) % 6;
    while (n-- > 0 && *s) ++s;
    if (!*s || col >= 5) return 0;
    for (size_t i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); ++i) {
        if (glyphs[i].ch == *s)
            return (glyphs[i].row[y / scale] >> (4 - col)) & 1;
    }
    return 0;
}

uint16_t OwlHeatColor(int t)
{
    static const uint8_t rgb[6][3] = {
        {18, 24, 100}, {0, 105, 220}, {0, 205, 180},
        {110, 220, 40}, {255, 188, 0}, {210, 30, 15}
    };
    if (t < OWL_FIELD_MIN) t = OWL_FIELD_MIN;
    if (t > OWL_FIELD_MAX) t = OWL_FIELD_MAX;
    int v = (t - OWL_FIELD_MIN) * 5;
    int i = v / (OWL_FIELD_MAX - OWL_FIELD_MIN);
    int rem = v % (OWL_FIELD_MAX - OWL_FIELD_MIN);
    if (i == 5) { i = 4; rem = OWL_FIELD_MAX - OWL_FIELD_MIN; }
    int c[3];
    for (int k = 0; k < 3; ++k)
        c[k] = rgb[i][k] + ((int)rgb[i + 1][k] - rgb[i][k]) * rem /
                           (OWL_FIELD_MAX - OWL_FIELD_MIN);
    return (uint16_t)(((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3));
}

static uint16_t Pixel(const OwlField *field, int x, int y)
{
    const uint16_t bg = 0x10A3, white = 0xFFFF;
    if (x >= 20 && x < 380 && y >= 50 && y < 290) {
        int u = x - 20, v = 289 - y;
        if (!OwlCellCovered(field, u / OWL_FIELD_CELL, v / OWL_FIELD_CELL))
            return ((u + y) % 9 < 2) ? 0x4A8B : 0x2106;
        int t = OwlFieldAt(field, u, v);
        int level = t / 200;
        if ((u > 0 && OwlCellCovered(field, (u - 1) / OWL_FIELD_CELL, v / OWL_FIELD_CELL) &&
              OwlFieldAt(field, u - 1, v) / 200 != level) ||
            (v > 0 && OwlCellCovered(field, u / OWL_FIELD_CELL, (v - 1) / OWL_FIELD_CELL) &&
              OwlFieldAt(field, u, v - 1) / 200 != level))
            return white;
        return OwlHeatColor(t);
    }
    if (x >= 398 && x < 420 && y >= 50 && y < 290)
        return OwlHeatColor(OWL_FIELD_MAX - (y - 50) * (OWL_FIELD_MAX - OWL_FIELD_MIN) / 239);
    if (TextPixel(field->simulated ? "SIM HEAT FIELD" : "HEAT FIELD", x - 20, y - 12, 3) ||
        TextPixel("TEMP C", x - 397, y - 18, 2) ||
        TextPixel("2C LINES", x - 20, y - 301, 2) ||
        TextPixel("SCAN", x - 159, y - 301, 2)) return white;
    if (y >= 301 && x >= 219) {
        unsigned pct = field->total ? (unsigned)field->done * 100u / field->total : 0;
        if (x < 399 && y >= 304 && y <= 311)
            return (unsigned)(x - 219) * 100 < pct * 180 ? 0x3ED9 : 0x2947;
        char label[] = {pct == 100 ? '1' : ' ', pct >= 10 ? (char)('0' + pct / 10 % 10) : ' ',
                        (char)('0' + pct % 10), '%', 0};
        if (TextPixel(label, x - 412, y - 301, 2)) return white;
    }
    static const char *labels[] = {"32", "28", "24", "20"};
    static const int ly[] = {50, 129, 209, 276};
    if (x >= 429 && x < 470) {
        for (int i = 0; i < 4; ++i)
            if (TextPixel(labels[i], x - 429, y - ly[i], 2)) return white;
    }
    return bg;
}

int OwlRenderIsothermRows(const OwlField *field, unsigned int first,
                          unsigned int rows, uint8_t *out, size_t capacity)
{
    if (!field || !out || rows == 0 || first >= OWL_TFT_HEIGHT ||
        rows > OWL_TFT_HEIGHT - first || capacity < (size_t)rows * OWL_TFT_WIDTH * 2)
        return -1;
    for (unsigned int y = first; y < first + rows; ++y) {
        for (int x = 0; x < OWL_TFT_WIDTH; ++x) {
            uint16_t p = Pixel(field, x, (int)y);
            *out++ = (uint8_t)(p >> 8);
            *out++ = (uint8_t)p;
        }
    }
    return 0;
}
