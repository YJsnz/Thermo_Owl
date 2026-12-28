#include <assert.h>
#include <string.h>
#include "tft_isotherms.h"

static OwlFieldInbox box;
static OwlField f;
static int16_t values[OWL_FIELD_POINTS];
static uint8_t mask[OWL_MASK_BYTES], line[OWL_TFT_WIDTH*2];

static bool Submit(uint32_t v, unsigned done)
{
    return OwlFieldSubmit(&box, values, OWL_FIELD_POINTS, mask, sizeof(mask),
                          v, UINT32_MAX-9, 100, done, 100);
}

static unsigned Pixel(int x, int y)
{
    assert(!OwlRenderIsothermRows(&f, y, 1, line, sizeof(line)));
    return (line[2*x] << 8) | line[2*x+1];
}

int main(void)
{
    assert(!OwlFieldTake(&box, &f));
    memset(mask, 255, sizeof(mask));
    for (int i=0; i<OWL_FIELD_POINTS; ++i) values[i] = i < 310 ? 2300 : 2900;
    assert(!OwlFieldSubmit(&box, values, 650, mask, sizeof(mask), 1, 1, 2, 0, 1));
    assert(!OwlFieldSubmit(&box, values, 651, mask, sizeof(mask)-1, 1, 1, 2, 0, 1));
    assert(!OwlFieldSubmit(&box, values, 651, mask, sizeof(mask), 1, 2, 1, 0, 1));
    assert(!Submit(1, 101));
    assert(Submit(UINT32_MAX, 50));
    assert(!Submit(UINT32_MAX, 51));
    assert(!Submit(42, 101));
    values[0] = 0;
    assert(OwlFieldTake(&box, &f) && f.centi_c[0][0] == 2300);
    assert(!f.simulated && Pixel(22, 51) == OwlHeatColor(2900));
    assert(Pixel(22, 285) == OwlHeatColor(2300));
    assert(Pixel(308, 305) != Pixel(309, 305));
    assert(Submit(0, 60));
    assert(!Submit(UINT32_MAX, 90));
    mask[0] &= ~1u;
    assert(Submit(1, 100));
    assert(f.done == 50 && OwlFieldTake(&box, &f) && f.done == 100);
    assert(!OwlFieldTake(&box, &f));
    assert(!OwlCellCovered(&f, 0, 0) && OwlCellCovered(&f, 1, 0));
    assert(Pixel(22, 285) != OwlHeatColor(2300) && Pixel(22, 285) != 0xffff);
    assert(Pixel(398, 305) == Pixel(219, 305));
    assert(!OwlCellCovered(&f, -1, 0) && !OwlCellCovered(&f, 30, 0));
    memset(f.valid, 0, sizeof(f.valid));
    for (int y = 50; y < 290; ++y) {
        assert(!OwlRenderIsothermRows(&f, y, 1, line, sizeof(line)));
        for (int x = 20; x < 380; ++x) assert(line[2*x] != 255);
    }
}
