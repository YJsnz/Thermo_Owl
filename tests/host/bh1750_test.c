#include "bh1750.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t last_addr;
    uint8_t last_writes[16];
    size_t write_count;
    uint8_t next_read[2];
    int fail_write;
    int fail_on_write_n; /* 1-indexed write call to fail (0 = disabled) */
    int write_seq;
    int fail_read;
    int read_calls;
    uint8_t dev_mtreg;   /* simulated device register (hi/lo apply separately) */
} FakeI2c;

static int fake_write(void *ctx, uint8_t addr7, const uint8_t *data, size_t len)
{
    FakeI2c *f = (FakeI2c *)ctx;
    f->write_seq++;
    if (f->fail_write || (f->fail_on_write_n > 0 && f->write_seq == f->fail_on_write_n)) {
        return -1;
    }
    f->last_addr = addr7;
    for (size_t i = 0; i < len; ++i) {
        uint8_t b = data[i];
        if (f->write_count < sizeof(f->last_writes)) {
            f->last_writes[f->write_count++] = b;
        }
        if ((b & 0xE0u) == 0x40u) {
            f->dev_mtreg = (uint8_t)((f->dev_mtreg & 0x1Fu) | ((b & 0x07u) << 5u));
        } else if ((b & 0xE0u) == 0x60u) {
            f->dev_mtreg = (uint8_t)((f->dev_mtreg & 0xE0u) | (b & 0x1Fu));
        }
    }
    return 0;
}

static int fake_read(void *ctx, uint8_t addr7, uint8_t *data, size_t len)
{
    FakeI2c *f = (FakeI2c *)ctx;
    f->read_calls++;
    f->last_addr = addr7;
    if (f->fail_read || len != 2u) {
        return -1;
    }
    data[0] = f->next_read[0];
    data[1] = f->next_read[1];
    return 0;
}

static void set_read_lux(FakeI2c *bus, int32_t true_lux)
{
    /* Sensor outputs raw = round(true_lux * 1.2 * dev_mtreg / 69) */
    uint32_t raw = (uint32_t)((true_lux * 12u * bus->dev_mtreg + 345u) / 690u);
    bus->next_read[0] = (uint8_t)(raw >> 8u);
    bus->next_read[1] = (uint8_t)(raw & 0xFFu);
}

static void test_decode_math_and_zero(void)
{
    OwlBh1750Reading r;

    /* Default MTreg=69, H-res: 120 / 1.2 = 100 lx, 600 / 1.2 = 500 lx */
    assert(OwlBh1750DecodeRaw(120u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, false, &r) == OWL_BH1750_OK);
    assert(r.lux == 100 && r.flags == 0u);
    assert(OwlBh1750DecodeRaw(600u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, false, &r) == OWL_BH1750_OK);
    assert(r.lux == 500 && r.flags == 0u);

    /* Real 0 lx darkness must be valid when mark_zero_occluded=false */
    assert(OwlBh1750DecodeRaw(0u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, false, &r) == OWL_BH1750_OK);
    assert(r.lux == 0 && r.flags == 0u);

    /* Explicit mark_zero_occluded=true marks OWL_OCCLUDED */
    assert(OwlBh1750DecodeRaw(0u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, true, &r) == OWL_BH1750_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_OCCLUDED));

    /* H-res2 & doubled MTreg=138 */
    assert(OwlBh1750DecodeRaw(240u, OWL_BH1750_ONE_TIME_HIGH_RES2, 69u, false, &r) == OWL_BH1750_OK);
    assert(r.lux == 100 && r.flags == 0u);
    assert(OwlBh1750DecodeRaw(240u, OWL_BH1750_ONE_TIME_HIGH_RES, 138u, false, &r) == OWL_BH1750_OK);
    assert(r.lux == 100 && r.flags == 0u);

    /* Saturation */
    assert(OwlBh1750DecodeRaw(0xFFFFu, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, false, &r) == OWL_BH1750_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_SATURATED));
}

static void test_mtreg_partial_write_and_pending_guard(void)
{
    FakeI2c bus;
    memset(&bus, 0, sizeof(bus));
    bus.dev_mtreg = 69u;
    OwlBh1750Hal hal = {fake_write, fake_read, &bus};
    OwlBh1750 dev;
    assert(OwlBh1750Init(&dev, &hal, OWL_BH1750_ADDR_LOW,
                         OWL_BH1750_ONE_TIME_HIGH_RES, 10u) == 0);

    OwlSample s;
    OwlBh1750Reading r;
    uint32_t due = 0u;

    /* First Start syncs known MTreg=69 to device */
    assert(OwlBh1750Start(&dev, 1000u, &due) == OWL_BH1750_OK);
    assert(bus.dev_mtreg == 69u);

    /* Modifying MTreg while pending must be rejected and must NOT affect in-flight read */
    assert(OwlBh1750SetMtreg(&dev, 138u) == OWL_BH1750_NOT_READY);
    bus.next_read[0] = 0x00u;
    bus.next_read[1] = 120u;
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(s.value == 100 && s.flags == 0u); /* decoded with snapshot mtreg=69 */

    /* Partial write failure: 69 -> 138 fails on LO byte (3rd write: PWR, HI, LO) */
    bus.write_seq = 0;
    bus.fail_on_write_n = 3;
    assert(OwlBh1750SetMtreg(&dev, 138u) == OWL_BH1750_IO_ERROR);
    assert(dev.config_unknown == true);
    /* Simulated device now holds partial MTreg (133 != 69) */
    assert(bus.dev_mtreg == 133u);

    /* Subsequent Start while bus still fails stays IO_ERROR */
    bus.fail_on_write_n = 0;
    bus.fail_write = 1;
    assert(OwlBh1750Start(&dev, 2000u, &due) == OWL_BH1750_IO_ERROR);
    assert(dev.config_unknown == true);

    /* Once bus recovers, Start automatically rewrites full MTreg=69 and yields accurate 100 lx */
    bus.fail_write = 0;
    assert(OwlBh1750Start(&dev, 2500u, &due) == OWL_BH1750_OK);
    assert(dev.config_unknown == false && bus.dev_mtreg == 69u);
    set_read_lux(&bus, 100);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 100);

    /* Explicit SetMtreg(138) also works when idle */
    assert(OwlBh1750SetMtreg(&dev, 138u) == OWL_BH1750_OK);
    assert(dev.config_unknown == false && bus.dev_mtreg == 138u);
    assert(OwlBh1750Start(&dev, 3500u, &due) == OWL_BH1750_OK);
    set_read_lux(&bus, 100);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 100);

    /* Initial Start transient NACK must self-recover on next Start */
    memset(&bus, 0, sizeof(bus));
    bus.dev_mtreg = 69u;
    bus.fail_write = 1;
    assert(OwlBh1750Init(&dev, &hal, OWL_BH1750_ADDR_LOW,
                         OWL_BH1750_ONE_TIME_HIGH_RES, 11u) == 0);
    assert(OwlBh1750Start(&dev, 1000u, &due) == OWL_BH1750_IO_ERROR);
    assert(dev.config_unknown == true);
    bus.fail_write = 0;
    assert(OwlBh1750Start(&dev, 2000u, &due) == OWL_BH1750_OK);
    assert(dev.config_unknown == false);
    set_read_lux(&bus, 100);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 100);

    /* Non-default MTreg=138 + read failure + simulated power-on reset to 69 must re-sync 138 */
    assert(OwlBh1750SetMtreg(&dev, 138u) == OWL_BH1750_OK);
    assert(bus.dev_mtreg == 138u);
    assert(OwlBh1750Start(&dev, 3000u, &due) == OWL_BH1750_OK);
    bus.fail_read = 1;
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_IO_ERROR);
    assert(dev.config_unknown == true);
    bus.fail_read = 0;
    bus.dev_mtreg = 69u; /* simulated sensor brownout reset */
    assert(OwlBh1750Start(&dev, 4000u, &due) == OWL_BH1750_OK);
    assert(dev.config_unknown == false && bus.dev_mtreg == 138u);
    set_read_lux(&bus, 100);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 100);
}

static void test_timestamp_staleness_wrap_and_occlusion_policy(void)
{
    FakeI2c bus;
    memset(&bus, 0, sizeof(bus));
    bus.dev_mtreg = 69u;
    OwlBh1750Hal hal = {fake_write, fake_read, &bus};
    OwlBh1750 dev;
    assert(OwlBh1750Init(&dev, &hal, OWL_BH1750_ADDR_LOW,
                         OWL_BH1750_ONE_TIME_HIGH_RES, 99u) == 0);

    OwlSample s;
    OwlBh1750Reading r;
    uint32_t due = 0u;

    /* 1. In-slot read stamps sample with scheduled completion time (1180), not read time (1500) */
    assert(OwlBh1750Start(&dev, 1000u, &due) == OWL_BH1750_OK);
    assert(due == 1180u);
    bus.next_read[0] = 0x00u;
    bus.next_read[1] = 120u;
    assert(OwlBh1750Read(&dev, 1500u, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.t_mono_ms == 1180u && s.value == 100);

    /* 2. Delayed read beyond 1 s slot (61000 ms) must return STALE|TIMEOUT, not valid data */
    assert(OwlBh1750Start(&dev, 1000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, 61000u, &s, &r) == OWL_BH1750_TIMEOUT);
    assert(!OwlSampleUsable(&s));
    assert(s.t_mono_ms == 1180u);
    assert(s.flags == (OWL_STALE | OWL_TIMEOUT));
    assert(dev.stats.stale_count == 1u);

    /* 3. 32-bit wraparound: in-slot OK & out-of-slot STALE */
    assert(OwlBh1750Start(&dev, 0xFFFFFFA0u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, 0xFFFFFFF0u, &s, &r) == OWL_BH1750_NOT_READY);
    assert(bus.read_calls == 1);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.t_mono_ms == due);

    assert(OwlBh1750Start(&dev, 0xFFFFFFA0u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due + 900u, &s, &r) == OWL_BH1750_TIMEOUT);
    assert(s.flags == (OWL_STALE | OWL_TIMEOUT) && s.t_mono_ms == due);

    /* 4. Monotonic time regression -> OWL_BAD_TIME */
    assert(OwlBh1750Start(&dev, 1000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, 900u, &s, &r) == OWL_BH1750_IO_ERROR);
    assert((s.flags & (OWL_INVALID | OWL_BAD_TIME)) == (OWL_INVALID | OWL_BAD_TIME));

    /* 5. Default raw=0 is valid 0 lx (darkness) */
    bus.next_read[0] = 0x00u;
    bus.next_read[1] = 0x00u;
    assert(OwlBh1750Start(&dev, 2000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 0 && s.flags == 0u);

    /* 6. Explicit occlusion policy requires consecutive streak >= 2 */
    assert(OwlBh1750SetOcclusionPolicy(&dev, true, 0u, 2u) == 0);
    assert(OwlBh1750Start(&dev, 3000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 0);
    assert(OwlBh1750Start(&dev, 4000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_BAD_DATA);
    assert(s.flags == (OWL_INVALID | OWL_OCCLUDED) && dev.stats.occluded_count == 1u);

    /* Bright reading resets streak */
    bus.next_read[0] = 0x00u;
    bus.next_read[1] = 120u;
    assert(OwlBh1750Start(&dev, 5000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 100 && dev.dark_streak == 0u);

    /* dark -> IO_ERROR -> dark must NOT falsely trigger OCCLUDED */
    bus.next_read[0] = 0x00u;
    bus.next_read[1] = 0x00u;
    assert(OwlBh1750Start(&dev, 6000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(dev.dark_streak == 1u);
    bus.fail_read = 1;
    assert(OwlBh1750Start(&dev, 7000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_IO_ERROR);
    assert(dev.dark_streak == 0u);
    bus.fail_read = 0;
    assert(OwlBh1750Start(&dev, 8000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.value == 0 && dev.dark_streak == 1u);
}

int main(void)
{
    test_decode_math_and_zero();
    test_mtreg_partial_write_and_pending_guard();
    test_timestamp_staleness_wrap_and_occlusion_policy();
    puts("BH1750 driver: OK");
    return 0;
}
