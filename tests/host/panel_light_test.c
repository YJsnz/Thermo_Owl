#include "panel_light.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    unsigned reads, writes, raw;
    bool fail_read, fail_write;
} FakeBus;

static FakeBus bus;
static OwlPanel p;
static OwlPanelLight light;

static int Write(void *ctx, uint8_t addr, const uint8_t *buf, size_t n)
{
    FakeBus *b = ctx;
    assert(addr == 0x23 && buf && n == 1);
    ++b->writes;
    return b->fail_write ? -1 : 0;
}

static int Read(void *ctx, uint8_t addr, uint8_t *buf, size_t n)
{
    FakeBus *b = ctx;
    assert(addr == 0x23 && buf && n == 2);
    ++b->reads;
    buf[0] = (uint8_t)(b->raw >> 8);
    buf[1] = (uint8_t)b->raw;
    return b->fail_read ? -1 : 0;
}

static void Init(uint32_t now)
{
    const OwlBh1750Hal hal = {Write, Read, &bus};
    bus = (FakeBus){0};
    assert(OwlPanelInit(&p) && !OwlPanelLightInit(&light, &p, &hal, 0x23, now));
    assert(OwlPanelInitSensor(&p, 7));
    assert(OwlPanelLightInit(&light, &p, &hal, 0x23, now));
}

static void Measure(uint32_t now, unsigned raw)
{
    bus.raw = raw;
    unsigned reads = bus.reads;
    assert(!OwlPanelLightPoll(&light, &p, now));
    assert(!OwlPanelLightPoll(&light, &p, now+179));
    assert(bus.reads == reads);
    assert(OwlPanelLightPoll(&light, &p, now+180));
    assert(bus.reads == reads+1 && p.light.sample.t_mono_ms == now+180);
    assert(!OwlPanelLightPoll(&light, &p, now+181));
}

static void Faults(void)
{
    Init(0);
    p.dirty = false;
    Measure(0, 0);
    assert(p.valid[2] && p.values[2] == 0 && !p.light.sample.flags && !p.dirty);
    assert(p.plots[0].channel[2][0].low == 1);
    OwlPanelEvent(&p, (OwlInputEvent){.action=OWL_OLED_REQUEST, .oled={OWL_LUX_PAGE,300}});
    uint8_t dark[1024], fault[1024];
    OwlPanelRender(&p, 180, dark);
    p.dirty = false;
    Measure(1000, 65535);
    assert(!p.valid[2] && p.dirty && (p.light.sample.flags & OWL_SATURATED));
    OwlPanelRender(&p, 1180, fault);
    assert(memcmp(dark, fault, sizeof dark));
    assert(p.plots[0].channel[2][0].gap);
    bus.fail_read = true;
    Measure(2000, 120);
    assert(!p.valid[2] && (p.light.sample.flags & OWL_IO_ERROR));
    bus.fail_read = false;
    unsigned before = bus.writes;
    Measure(3000, 120);
    assert(bus.writes-before == 5 && p.valid[2] && p.values[2] == 100);
    bus.fail_write = true;
    assert(OwlPanelLightPoll(&light, &p, 4000));
    assert(!p.valid[2] && (p.light.sample.flags & OWL_IO_ERROR));
    assert(!OwlPanelLightPoll(&light, &p, 4001));
    bus.fail_write = false;
    assert(!OwlPanelLightPoll(&light, &p, 5000));
    before = bus.reads;
    assert(OwlPanelLightPoll(&light, &p, 6001));
    assert((p.light.sample.flags & OWL_STALE) && !p.valid[2] && bus.reads == before);
    Measure(6002, 240);
    assert(p.valid[2] && p.values[2] == 200);
    assert(!OwlBh1750SetOcclusionPolicy(&light.sensor, true, 0, 2));
    Measure(7000, 0);
    assert(p.valid[2]);
    Measure(8000, 0);
    assert(!p.valid[2] && (p.light.sample.flags & OWL_OCCLUDED));
    assert(!p.handoff.has_slot && !p.filter.initialized);
    Measure(14000, 120);
    assert(p.plots[0].light_head == 4 && p.plots[0].light_samples == 3);
    assert(p.plots[0].channel[2][3].gap && !p.plots[0].channel[2][3].low);
    assert(light.detector.count == 1);
}

static void Independent(void)
{
    uint32_t start = UINT32_MAX-90;
    Init(start);
    for (uint32_t i=0; i<86403; ++i) {
        uint32_t now = start + i*1000;
        if (!(i%3)) {
            OwlSample t = {7, i, now, OWL_AIR_TEMP, 2400, OWL_CENTI_C, 0};
            OwlSample h = {7, i, now, OWL_HUMIDITY, 60, OWL_PERCENT_RH, 0};
            assert(OwlPanelFeed(&p, t, h, now));
        }
        uint32_t last = p.filter.last_ts_ms;
        Measure(now, i>=8 && i<22 ? 240 : 120);
        assert(p.valid[2] && p.valid[0] && p.valid[1]);
        assert(p.light.change == (i==8 ? OWL_RISE : i==22 ? OWL_FALL : OWL_NO_CHANGE));
        assert(p.filter.last_ts_ms == last && p.air.change == OWL_NO_CHANGE);
    }
    assert(p.plots[3].light_head == 0 && p.plots[3].light_samples == 3);
    assert(p.plots[3].head == 0 && p.plots[3].samples == 1);
    assert(OwlPanelMissing(&p, start+86403000, start+86403000));
    assert(!p.valid[0] && p.valid[2] && p.plots[3].light_samples == 3);
    Measure(start+200000000, 36);
    for (unsigned w=0; w<4; ++w) {
        OwlPlot *r = &p.plots[w];
        for (unsigned j=0; j<OWL_COLUMNS; ++j)
            if (j != r->light_head) assert(!r->channel[2][j].low && r->channel[2][j].gap);
    }
}

int main(void)
{
    Faults();
    Independent();
    printf("Light: 86403 slots, wrap, zero, faults, stale, CUSUM up/down OK; state=%u B\n",
           (unsigned)sizeof light);
}
