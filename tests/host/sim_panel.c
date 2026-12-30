#include "sim_panel.h"
#include <assert.h>
#include <string.h>

int SimWrite(void *ctx, const uint8_t *data, size_t n)
{
    SimBus *b = ctx;
    assert(n && (data[0] == 0 || data[0] == 0x40));
    if (!data[0]) {
        if (n == 4 && (data[1] & 0xf8) == 0xb0) {
            assert(data[2] == 0 && data[3] == 0x10);
            b->page = data[1] & 7;
            b->column = 0;
        }
    } else {
        assert(n == 33 && b->column + n - 1 <= OWL_OLED_WIDTH);
        memcpy(b->ram + b->page * OWL_OLED_WIDTH + b->column, data + 1, n - 1);
        b->column += (unsigned)n - 1;
        ++b->packets;
    }
    return 0;
}

/* Three column glyphs on the unused right half of the simulation header. */
void SimLabel(uint8_t *frame, unsigned x, const char *s)
{
    static const char chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ %";
    static const uint8_t glyph[][3] = {
        {31,17,31},{18,31,16},{29,21,23},{17,21,31},{7,4,31},
        {23,21,29},{31,21,29},{1,1,31},{31,21,31},{23,21,31},
        {30,5,30},{31,21,10},{31,17,17},{31,17,14},{31,21,17},{31,5,1},
        {31,17,29},{31,4,31},{17,31,17},{24,16,31},{31,4,27},{31,16,16},
        {31,2,31},{31,1,30},{31,17,31},{31,5,7},{15,9,31},{31,5,26},
        {23,21,29},{1,31,1},{31,16,31},{15,16,15},{31,8,31},{27,4,27},
        {3,28,3},{25,21,19},{0,0,0},{25,4,19}
    };
    for (; *s; ++s, x += 4) {
        const char *p = strchr(chars, *s);
        assert(p && x + 3 <= OWL_OLED_WIDTH);
        for (int col = 0; col < 3; ++col)
            frame[x + col] = (uint8_t)(glyph[p - chars][col] << 1);
    }
}

void SimCurve(uint8_t *frame, const OwlTemperatureHistory *h, uint32_t seconds,
              OwlChange change, bool disconnected)
{
    OwlRenderSimulatedCurve(frame, h, seconds);
    const OwlTemperatureSample *s = h->count ? OwlHistoryAt(h, h->count - 1) : NULL;
    const char *label = disconnected ? "OFF" : !s || !s->valid ? "GAP" :
                        change == OWL_RISE ? "UP" : change == OWL_FALL ? "DOWN" : "OK";
    SimLabel(frame, 52, label);
}
