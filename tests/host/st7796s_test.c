#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "st7796s.h"
#include "tft_isotherms.h"

typedef struct {
    unsigned int calls, fail_at, reset_count, delay_count;
    int data[128];
    size_t size[128];
    uint8_t bytes[128][16];
} Fake;

static int Write(void *ctx, int data, const uint8_t *bytes, size_t size)
{
    Fake *f = ctx;
    unsigned int n = f->calls++;
    if (f->fail_at && f->calls == f->fail_at) return -1;
    assert(n < 128 && bytes && size);
    f->data[n] = data;
    f->size[n] = size;
    memcpy(f->bytes[n], bytes, size < 16 ? size : 16);
    return 0;
}

static int Reset(void *ctx, int released)
{
    Fake *f = ctx;
    assert(released == (int)(f->reset_count % 2));
    ++f->reset_count;
    return 0;
}

static int Delay(void *ctx, unsigned int ms)
{
    Fake *f = ctx;
    assert(ms > 0);
    ++f->delay_count;
    return 0;
}

int main(void)
{
    Fake f = {0};
    OwlSt7796s d = {0};
    static uint8_t pixels[OWL_TFT_TILE_BYTES];
    assert(OwlSt7796sRows(&d, 0, 8, pixels, sizeof(pixels)) != 0);
    assert(OwlSt7796sInit(&d, Write, Reset, Delay, &f) == 0);
    assert(d.ready && f.reset_count == 2 && f.delay_count == 5);
    assert(!f.data[0] && f.bytes[0][0] == 0x11);
    unsigned int n = f.calls;
    assert(OwlSt7796sRows(&d, 312, 8, pixels, sizeof(pixels)) == 0);
    assert(f.calls == n + 6);
    assert(!f.data[n] && f.bytes[n][0] == 0x2A);
    assert(f.data[n + 1] && f.bytes[n + 1][2] == 1 && f.bytes[n + 1][3] == 223);
    assert(f.bytes[n + 2][0] == 0x2B);
    assert(f.bytes[n + 3][0] == 1 && f.bytes[n + 3][1] == 56 &&
           f.bytes[n + 3][2] == 1 && f.bytes[n + 3][3] == 63);
    assert(f.bytes[n + 4][0] == 0x2C && f.size[n + 5] == sizeof(pixels));
    assert(OwlSt7796sRows(&d, 319, 2, pixels, sizeof(pixels)) != 0);
    assert(OwlSt7796sRows(&d, 0, 1, pixels, 1) != 0);
    f.fail_at = f.calls + 3;
    assert(OwlSt7796sRows(&d, 0, 8, pixels, sizeof(pixels)) != 0 && !d.ready);
    memset(&f, 0, sizeof(f));
    f.fail_at = 2;
    assert(OwlSt7796sInit(&d, Write, Reset, Delay, &f) != 0 && !d.ready);
    puts("ST7796S protocol: OK");
    return 0;
}
