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

/* 256 RGB565 entries, linear RGB interpolation between six palette stops.
 * 121864, 0069dc, 00cdb4, 6edc28, ffbc00, d21e0f. */
static const uint16_t palette[256] = {
    0x10cc, 0x10cc, 0x10cd, 0x10ed, 0x10ed, 0x110e, 0x110e, 0x110e,
    0x092e, 0x092f, 0x094f, 0x094f, 0x0950, 0x0970, 0x0970, 0x0990,
    0x0991, 0x0991, 0x09b1, 0x09b2, 0x09d2, 0x09d2, 0x09d3, 0x09f3,
    0x09f3, 0x0a13, 0x0a14, 0x0a14, 0x0a34, 0x0a35, 0x0255, 0x0255,
    0x0255, 0x0276, 0x0276, 0x0296, 0x0297, 0x0297, 0x02b7, 0x02b8,
    0x02d8, 0x02d8, 0x02d8, 0x02f9, 0x02f9, 0x02f9, 0x031a, 0x031a,
    0x033a, 0x033a, 0x033b, 0x035b, 0x035b, 0x037b, 0x037b, 0x039b,
    0x039b, 0x03ba, 0x03ba, 0x03da, 0x03da, 0x03fa, 0x03fa, 0x041a,
    0x041a, 0x043a, 0x043a, 0x0459, 0x0459, 0x0479, 0x0479, 0x0499,
    0x0499, 0x04b9, 0x04b9, 0x04d9, 0x04d9, 0x04f9, 0x04f8, 0x0518,
    0x0518, 0x0538, 0x0538, 0x0558, 0x0558, 0x0578, 0x0578, 0x0598,
    0x0597, 0x05b7, 0x05b7, 0x05b7, 0x05d7, 0x05d7, 0x05f7, 0x05f7,
    0x0617, 0x0617, 0x0636, 0x0636, 0x0656, 0x0656, 0x0676, 0x0676,
    0x0675, 0x0675, 0x0e75, 0x0e74, 0x0e74, 0x0e74, 0x1673, 0x1693,
    0x1693, 0x1e92, 0x1e92, 0x1e92, 0x1e91, 0x2691, 0x2691, 0x2690,
    0x2690, 0x2e90, 0x2e8f, 0x2e8f, 0x2e8f, 0x36ae, 0x36ae, 0x36ad,
    0x3ead, 0x3ead, 0x3eac, 0x3eac, 0x46ac, 0x46ab, 0x46ab, 0x46ab,
    0x4eaa, 0x4eaa, 0x4eca, 0x56c9, 0x56c9, 0x56c9, 0x56c8, 0x5ec8,
    0x5ec8, 0x5ec7, 0x5ec7, 0x66c7, 0x66c6, 0x66c6, 0x6ec6, 0x6ec5,
    0x6ee5, 0x6ee5, 0x76c4, 0x76c4, 0x76c4, 0x7ec4, 0x7ec4, 0x7ec4,
    0x86c4, 0x86a4, 0x8ea4, 0x8ea4, 0x8ea3, 0x96a3, 0x96a3, 0x9683,
    0x9e83, 0x9e83, 0x9e83, 0xa683, 0xa683, 0xa663, 0xae63, 0xae62,
    0xae62, 0xb662, 0xb662, 0xbe62, 0xbe42, 0xbe42, 0xc642, 0xc642,
    0xc642, 0xce41, 0xce21, 0xce21, 0xd621, 0xd621, 0xd621, 0xde21,
    0xde21, 0xe601, 0xe601, 0xe600, 0xee00, 0xee00, 0xee00, 0xf5e0,
    0xf5e0, 0xf5e0, 0xfde0, 0xfde0, 0xfde0, 0xfdc0, 0xfda0, 0xfd80,
    0xfd80, 0xfd60, 0xfd40, 0xfd20, 0xfd00, 0xf500, 0xf4e0, 0xf4c0,
    0xf4a0, 0xf4a0, 0xf480, 0xf460, 0xf440, 0xf420, 0xec20, 0xec00,
    0xebe0, 0xebc0, 0xebc0, 0xeba0, 0xeb80, 0xeb60, 0xeb41, 0xe341,
    0xe321, 0xe301, 0xe2e1, 0xe2e1, 0xe2c1, 0xe2a1, 0xe281, 0xe281,
    0xda61, 0xda41, 0xda21, 0xda01, 0xda01, 0xd9e1, 0xd9c1, 0xd9a1,
    0xd9a1, 0xd181, 0xd161, 0xd141, 0xd121, 0xd121, 0xd101, 0xd0e1,
};

uint16_t OwlHeatColor(int t)
{
    if (t <= OWL_FIELD_MIN) return palette[0];
    if (t >= OWL_FIELD_MAX) return palette[255];
    const int span = OWL_FIELD_MAX - OWL_FIELD_MIN;
    return palette[((t - OWL_FIELD_MIN) * 255 + span / 2) / span];
}

static uint16_t Pixel(const OwlField *field, int x, int y)
{
    const uint16_t bg = 0x10A3, white = 0xFFFF;
    if (x >= 20 && x < 380 && y >= 50 && y < 290) {
        int u = x - 20, v = 289 - y;
        if (!OwlCellCovered(field, u / OWL_FIELD_CELL, v / OWL_FIELD_CELL))
            return ((u + y) % 9 < 2) ? 0x4A8B : 0x2106;
        return OwlHeatColor(OwlFieldAt(field, u, v));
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

/* Clockwise edges: top, right, bottom, left. Corners: TL, TR, BR, BL.
 * In alternating cases the center decides which pair of corners connects. */
unsigned OwlContourSegments(const int16_t corner[4], int level, OwlSegment out[2])
{
    if (!corner || !out || level < INT16_MIN || level > INT16_MAX) return 0;
    int sum = 0, n = 0;
    OwlVertex points[4];
    for (int i = 0; i < 4; ++i) {
        int a = corner[i], b = corner[(i + 1) % 4];
        sum += a;
        if ((a >= level) == (b >= level)) continue;
        /* Interpolate from left or top for identical rounding on shared edges. */
        if (i >= 2) { int tmp = a; a = b; b = tmp; }
        int den = b - a, num = level - a;
        if (den < 0) { den = -den; num = -num; }
        int d = (num * OWL_FIELD_CELL + den / 2) / den;
        points[n++] = (OwlVertex){
            (i & 1) ? (i == 1 ? OWL_FIELD_CELL : 0) : d,
            (i & 1) ? d : (i == 2 ? OWL_FIELD_CELL : 0)
        };
    }
    if (!n) return 0;
    if (n == 2) {
        out[0] = (OwlSegment){points[0], points[1]};
        return 1;
    }
    if ((sum >= 4 * level) == (corner[0] >= level)) {
        out[0] = (OwlSegment){points[0], points[1]};
        out[1] = (OwlSegment){points[2], points[3]};
    } else {
        out[0] = (OwlSegment){points[0], points[3]};
        out[1] = (OwlSegment){points[1], points[2]};
    }
    return 2;
}

typedef struct {
    uint8_t *data;
    int first, end;
} Tile;

static void DrawLine(const OwlField *f, Tile tile, int left, int top, OwlSegment line)
{
    int x = left + line.a.x, y = top + line.a.y;
    int end_x = left + line.b.x, end_y = top + line.b.y;
    int sx = x < end_x ? 1 : -1, sy = y < end_y ? 1 : -1;
    int dx = (end_x - x) * sx, dy = (y - end_y) * sy;
    int error = dx + dy;
    for (;;) {
        if (y >= tile.first && y < tile.end && y >= 50 && y < 290 && x >= 20 && x < 380 &&
            OwlCellCovered(f, (x - 20) / OWL_FIELD_CELL, (289 - y) / OWL_FIELD_CELL)) {
            int offset = ((y - tile.first) * OWL_TFT_WIDTH + x) * 2;
            tile.data[offset] = tile.data[offset + 1] = 255;
        }
        if (x == end_x && y == end_y) break;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; x += sx; }
        if (twice <= dx) { error += dx; y += sy; }
    }
}

static void DrawContours(const OwlField *f, Tile tile)
{
    for (int row = 0; row < OWL_FIELD_ROWS - 1; ++row) {
        int top = 289 - (row + 1) * OWL_FIELD_CELL;
        if (top >= tile.end || top + OWL_FIELD_CELL < tile.first) continue;
        for (int col = 0; col < OWL_FIELD_COLS - 1; ++col) {
            if (!OwlCellCovered(f, col, row)) continue;
            int16_t corners[] = {
                f->centi_c[row + 1][col], f->centi_c[row + 1][col + 1],
                f->centi_c[row][col + 1], f->centi_c[row][col]
            };
            for (int level = OWL_FIELD_MIN; level <= OWL_FIELD_MAX; level += 200) {
                OwlSegment lines[2];
                unsigned n = OwlContourSegments(corners, level, lines);
                for (unsigned i = 0; i < n; ++i)
                    DrawLine(f, tile, 20 + col * OWL_FIELD_CELL, top, lines[i]);
            }
        }
    }
}

int OwlRenderIsothermRows(const OwlField *field, unsigned int first,
                          unsigned int rows, uint8_t *out, size_t capacity)
{
    if (!field || !out || rows == 0 || first >= OWL_TFT_HEIGHT ||
        rows > OWL_TFT_HEIGHT - first || capacity < (size_t)rows * OWL_TFT_WIDTH * 2)
        return -1;
    Tile tile = {out, (int)first, (int)(first + rows)};
    for (unsigned int y = first; y < first + rows; ++y) {
        for (int x = 0; x < OWL_TFT_WIDTH; ++x) {
            uint16_t p = Pixel(field, x, (int)y);
            *out++ = (uint8_t)(p >> 8);
            *out++ = (uint8_t)p;
        }
    }
    DrawContours(field, tile);
    return 0;
}
