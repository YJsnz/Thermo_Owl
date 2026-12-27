#include "oled_curve.h"
#include <string.h>

static void Pixel(uint8_t *frame, int x, int y)
{
    if (x >= 0 && x < OWL_OLED_WIDTH && y >= 0 && y < OWL_OLED_HEIGHT) {
        frame[(y / 8) * OWL_OLED_WIDTH + x] |= (uint8_t)(1u << (y % 8));
    }
}

static void Line(uint8_t *frame, int x, int y, int end_x, int end_y)
{
    int dx = end_x >= x ? end_x - x : x - end_x;
    int dy = end_y >= y ? y - end_y : end_y - y;
    int sx = x < end_x ? 1 : -1, sy = y < end_y ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        Pixel(frame, x, y);
        if (x == end_x && y == end_y) break;
        int twice = 2 * err;
        if (twice >= dy) { err += dy; x += sx; }
        if (twice <= dx) { err += dx; y += sy; }
    }
}

/* 3 by 5 glyphs, each row encoded from left to right. */
static const uint8_t digits[10][5] = {
    {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
    {7,4,7,1,7},{7,4,7,5,7},{7,1,2,2,2},{7,5,7,5,7},{7,5,7,1,7}
};
static void Text(uint8_t *frame, int x, int y, const char *text)
{
    static const uint8_t s[5] = {7,4,7,1,7}, i[5] = {7,2,2,2,7};
    static const uint8_t m[5] = {5,7,7,5,5}, c[5] = {7,4,4,4,7};
    static const uint8_t dash[5] = {0,0,7,0,0}, dot[5] = {0,0,0,0,2};
    for (; *text; ++text, x += 4) {
        const uint8_t *rows = 0;
        if (*text >= '0' && *text <= '9') rows = digits[*text - '0'];
        else if (*text == 'S') rows = s;
        else if (*text == 'I') rows = i;
        else if (*text == 'M') rows = m;
        else if (*text == 'C') rows = c;
        else if (*text == '-') rows = dash;
        else if (*text == '.') rows = dot;
        if (!rows) continue;
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 3; ++col)
                if (rows[row] & (1u << (2 - col))) Pixel(frame, x + col, y + row);
    }
}

static void IntegerText(int value, char out[6])
{
    char reverse[4];
    unsigned int n = 0, pos = 0;
    if (value < 0) { out[pos++] = '-'; value = -value; }
    do {
        reverse[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && n < sizeof(reverse));
    while (n) out[pos++] = reverse[--n];
    out[pos] = 0;
}

void OwlRenderSimulatedCurve(uint8_t frame[OWL_OLED_BYTES],
                            const OwlTemperatureHistory *history, uint32_t now)
{
    memset(frame, 0, OWL_OLED_BYTES);
    Text(frame, 0, 1, "SIM");
    const OwlTemperatureSample *last = history->count ? OwlHistoryAt(history, history->count - 1u) : 0;
    if (last && last->valid) {
        int t = last->centi_celsius;
        unsigned int magnitude = (unsigned int)(t < 0 ? -t : t);
        unsigned int tenths = (magnitude + 5u) / 10u;
        char value[12], whole[6];
        IntegerText((int)(tenths / 10u), whole);
        unsigned int pos = 0;
        if (t < 0 && tenths) value[pos++] = '-';
        for (unsigned int i = 0; whole[i]; ++i) value[pos++] = whole[i];
        value[pos++] = '.';
        value[pos++] = (char)('0' + tenths % 10u);
        value[pos++] = 'C';
        value[pos] = 0;
        Text(frame, 20, 1, value);
    } else {
        Text(frame, 20, 1, "--.-C");
    }
    /* Expand the default demonstration scale to include all visible values. */
    int low = 2000, high = 3000;
    for (unsigned int n = 0; n < history->count; ++n) {
        const OwlTemperatureSample *p = OwlHistoryAt(history, n);
        if (!p->valid || (uint32_t)(now - p->seconds) > OWL_WINDOW_SECONDS) continue;
        int t = p->centi_celsius;
        if (t < low) low = -(((-t + 499) / 500) * 500);
        if (t > high) high = ((t + 499) / 500) * 500;
    }
    char label[6];
    IntegerText(high / 100, label); Text(frame, 0, 13, label);
    IntegerText((low + high) / 200, label); Text(frame, 0, 31, label);
    IntegerText(low / 100, label); Text(frame, 0, 48, label);
    Line(frame, 17, 13, 17, 52);
    Line(frame, 17, 52, 126, 52);
    for (int x = 19; x <= 126; x += 3) Pixel(frame, x, 33);
    for (int x = 18; x <= 126; x += 54) Line(frame, x, 52, x, 54);
    Text(frame, 18, 58, "-300");
    Text(frame, 66, 58, "-150");
    Text(frame, 120, 58, "0");
    int prev_x = 0, prev_y = 0, have_prev = 0;
    uint32_t prev_time = 0;
    for (unsigned int n = 0; n < history->count; ++n) {
        const OwlTemperatureSample *p = OwlHistoryAt(history, n);
        uint32_t age = now - p->seconds;
        if (!p->valid || age > OWL_WINDOW_SECONDS) {
            have_prev = 0;
            continue;
        }
        int x = 18 + (int)(((OWL_WINDOW_SECONDS - age) * 108u + 150u) / OWL_WINDOW_SECONDS);
        int y = 13 + ((high - p->centi_celsius) * 39 + (high - low) / 2) / (high - low);
        if (have_prev && (uint32_t)(p->seconds - prev_time) > 0 &&
            (uint32_t)(p->seconds - prev_time) <= OWL_SAMPLE_SECONDS) {
            Line(frame, prev_x, prev_y, x, y);
        } else {
            Pixel(frame, x, y);
        }
        prev_x = x; prev_y = y; prev_time = p->seconds; have_prev = 1;
    }
}
