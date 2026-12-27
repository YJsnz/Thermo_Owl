#include "st7796s.h"
#include "tft_isotherms.h"

static int Command(OwlSt7796s *d, uint8_t cmd, const uint8_t *args, size_t count)
{
    if (d->write(d->ctx, 0, &cmd, 1) != 0) return -1;
    if (count && d->write(d->ctx, 1, args, count) != 0) return -1;
    return 0;
}

typedef struct { uint8_t cmd, count, data[14]; } InitStep;

/* Panel settings follow the MSP3525/MSP3526 ST7796 initialization reference.
 * Actual panel compatibility and RGB/BGR order require physical verification. */
static const InitStep setup[] = {
    {0x36, 1, {0x28}}, {0x3A, 1, {0x55}},
    {0xF0, 1, {0xC3}}, {0xF0, 1, {0x96}},
    {0xB4, 1, {0x02}}, {0xB7, 1, {0xC6}},
    {0xC0, 2, {0xC0, 0x00}}, {0xC1, 1, {0x13}},
    {0xC2, 1, {0xA7}}, {0xC5, 1, {0x21}},
    {0xE8, 8, {0x40, 0x8A, 0x1B, 0x1B, 0x23, 0x0A, 0xAC, 0x33}},
    {0xE0, 14, {0xD2, 0x05, 0x08, 0x06, 0x05, 0x02, 0x2A, 0x44, 0x46, 0x39, 0x15, 0x15, 0x2D, 0x32}},
    {0xE1, 14, {0x96, 0x08, 0x0C, 0x09, 0x09, 0x25, 0x2E, 0x43, 0x42, 0x35, 0x11, 0x11, 0x28, 0x2E}},
    {0xF0, 1, {0x3C}}, {0xF0, 1, {0x69}},
};

int OwlSt7796sInit(OwlSt7796s *d, OwlTftWrite write, OwlTftReset reset,
                   OwlTftDelay delay, void *ctx)
{
    if (!d || !write || !reset || !delay) return -1;
    d->write = write;
    d->reset = reset;
    d->delay = delay;
    d->ctx = ctx;
    d->ready = 0;
    if (reset(ctx, 0) || delay(ctx, 100) || reset(ctx, 1) || delay(ctx, 50) ||
        Command(d, 0x11, NULL, 0) || delay(ctx, 120)) return -1;
    for (size_t i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i)
        if (Command(d, setup[i].cmd, setup[i].data, setup[i].count)) return -1;
    if (delay(ctx, 120) || Command(d, 0x21, NULL, 0) ||
        Command(d, 0x29, NULL, 0) || delay(ctx, 20)) return -1;
    d->ready = 1;
    return 0;
}

int OwlSt7796sRows(OwlSt7796s *d, unsigned int first, unsigned int rows,
                   const uint8_t *rgb565, size_t length)
{
    if (!d || !d->ready || !rgb565 || !rows || first >= OWL_TFT_HEIGHT ||
        rows > OWL_TFT_HEIGHT - first || length != (size_t)rows * OWL_TFT_WIDTH * 2)
        return -1;
    unsigned int last = first + rows - 1;
    const uint8_t x[] = {0, 0, (OWL_TFT_WIDTH - 1) >> 8, (OWL_TFT_WIDTH - 1) & 255};
    const uint8_t y[] = {first >> 8, first & 255, last >> 8, last & 255};
    if (Command(d, 0x2A, x, sizeof(x)) || Command(d, 0x2B, y, sizeof(y)) ||
        Command(d, 0x2C, NULL, 0) || d->write(d->ctx, 1, rgb565, length)) {
        d->ready = 0;
        return -1;
    }
    return 0;
}
