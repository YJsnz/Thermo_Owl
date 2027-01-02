#include "panel_dht11.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
    uint32_t us;
    uint8_t bytes[5];
    int fault;
    unsigned zero_us;
} Bus;

static void Low(void *ctx) { ((Bus *)ctx)->us = 0; }
static void Release(void *ctx) { (void)ctx; }
static void Delay(void *ctx, uint32_t ms) { (void)ctx; assert(ms == 20); }
static uint32_t Micros(void *ctx) { return ((Bus *)ctx)->us; }

static int Read(void *ctx)
{
    Bus *b = ctx;
    uint32_t t = b->us++;
    if (b->fault) return b->fault;
    if (t < 190) return t < 30 || t >= 110;
    t -= 190;
    for (unsigned i = 0; i < 40; ++i) {
        unsigned end = 50 + ((b->bytes[i / 8] & (128u >> (i % 8))) ? 70 : (b->zero_us ? b->zero_us : 26));
        if (t < end) return t >= 50;
        t -= end;
    }
    return t >= 50;
}

int main(void)
{
    OwlPanel p;
    OwlDht11 dev;
    Bus bus = {.bytes = {45, 0, 0, 0, 45}};
    OwlDht11Hal hal = {Low, Release, Read, Delay, Micros, &bus};
    assert(OwlDht11Init(&dev, &hal, 22, 2000) == 0);
    assert(OwlPanelInit(&p) && !OwlPanelReadDht11(&p, &dev, 0));
    assert(OwlPanelInitSensor(&p, 22));
    assert(OwlPanelReadDht11(&p, &dev, 0));
    assert(p.valid[0] && p.values[0] == 0 && p.valid[1] && p.values[1] == 45);
    assert(!p.valid[2] && p.plots[0].samples == 1);
    assert(!OwlPanelReadDht11(&p, &dev, 1000) && !p.filter.missing_count);
    bus.bytes[4]++;
    assert(OwlPanelReadDht11(&p, &dev, 3000));
    assert((p.air.sample.flags & OWL_CHECKSUM) && !p.valid[0] && !p.valid[1]);
    bus.fault = -1;
    assert(OwlPanelReadDht11(&p, &dev, 6000) && (p.air.sample.flags & OWL_IO_ERROR));
    bus.fault = 1;
    assert(OwlPanelReadDht11(&p, &dev, 9000) && (p.air.sample.flags & OWL_TIMEOUT));
    bus = (Bus){.zero_us = 6};
    assert(OwlPanelReadDht11(&p, &dev, 12000) && !p.valid[0] && !p.valid[1]);
    bus = (Bus){.bytes = {58, 3, 24, 6, 91}};
    assert(OwlPanelReadDht11(&p, &dev, 15000));
    assert(p.valid[0] && p.air.sample.value == 2460 && p.values[1] == 58);
    bus = (Bus){0};
    assert(OwlPanelReadDht11(&p, &dev, 18000) && p.valid[0] && p.valid[1]);
    assert(!p.air.sample.value && !p.values[1]);
    puts("DHT11 #38: zero, rate limit, checksum, IO, timeout, short pulse, recovery OK");
}
