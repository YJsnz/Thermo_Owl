#include "bh1750.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t last_addr;
    uint8_t last_writes[8];
    size_t write_count;
    uint8_t next_read[2];
    int fail_write;
    int fail_read;
    int read_calls;
} FakeI2c;

static int fake_write(void *ctx, uint8_t addr7, const uint8_t *data, size_t len)
{
    FakeI2c *f = (FakeI2c *)ctx;
    if (f->fail_write) {
        return -1;
    }
    f->last_addr = addr7;
    for (size_t i = 0; i < len && f->write_count < sizeof(f->last_writes); ++i) {
        f->last_writes[f->write_count++] = data[i];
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

static void test_decode_math(void)
{
    OwlBh1750Reading r;

    /* Default MTreg=69, H-res: 120 / 1.2 = 100 lx, 600 / 1.2 = 500 lx */
    assert(OwlBh1750DecodeRaw(120u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, true, &r) == OWL_BH1750_OK);
    assert(r.lux == 100 && r.flags == 0u);
    assert(OwlBh1750DecodeRaw(600u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, true, &r) == OWL_BH1750_OK);
    assert(r.lux == 500 && r.flags == 0u);

    /* H-res2 halves lux per count */
    assert(OwlBh1750DecodeRaw(240u, OWL_BH1750_ONE_TIME_HIGH_RES2, 69u, true, &r) == OWL_BH1750_OK);
    assert(r.lux == 100 && r.flags == 0u);

    /* Doubled MTreg=138 halves lux */
    assert(OwlBh1750DecodeRaw(240u, OWL_BH1750_ONE_TIME_HIGH_RES, 138u, true, &r) == OWL_BH1750_OK);
    assert(r.lux == 100 && r.flags == 0u);

    /* Saturation & occlusion */
    assert(OwlBh1750DecodeRaw(0xFFFFu, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, true, &r) == OWL_BH1750_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_SATURATED));
    assert(OwlBh1750DecodeRaw(0u, OWL_BH1750_ONE_TIME_HIGH_RES, 69u, true, &r) == OWL_BH1750_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_OCCLUDED));
}

static void test_state_machine_wrap_and_errors(void)
{
    FakeI2c bus;
    memset(&bus, 0, sizeof(bus));
    OwlBh1750Hal hal = {fake_write, fake_read, &bus};
    OwlBh1750 dev;
    assert(OwlBh1750Init(&dev, &hal, OWL_BH1750_ADDR_LOW,
                         OWL_BH1750_ONE_TIME_HIGH_RES, 99u) == 0);

    OwlSample s;
    OwlBh1750Reading r;
    uint32_t due = 0u;

    /* Reading before start */
    assert(OwlBh1750Read(&dev, 1000u, &s, &r) == OWL_BH1750_NOT_READY);

    /* Valid measurement across 32-bit ms wraparound */
    assert(OwlBh1750Start(&dev, 0xFFFFFFA0u, &due) == OWL_BH1750_OK);
    assert(bus.last_addr == OWL_BH1750_ADDR_LOW);
    assert(bus.last_writes[0] == 0x01u && bus.last_writes[1] == 0x20u);

    /* Too early -> NOT_READY, must not touch I2C read */
    assert(OwlBh1750Read(&dev, 0xFFFFFFF0u, &s, &r) == OWL_BH1750_NOT_READY);
    assert(bus.read_calls == 0);

    /* After wraparound, raw=120 -> 100 lx */
    bus.next_read[0] = 0x00u;
    bus.next_read[1] = 120u;
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_OK);
    assert(OwlSampleUsable(&s) && s.kind == OWL_LIGHT && s.unit == OWL_LUX && s.value == 100);
    assert(s.boot_id == 99u && dev.stats.ok_count == 1u);

    /* Monotonic time regression -> OWL_BAD_TIME */
    assert(OwlBh1750Start(&dev, 1000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, 900u, &s, &r) == OWL_BH1750_IO_ERROR);
    assert((s.flags & (OWL_INVALID | OWL_BAD_TIME)) == (OWL_INVALID | OWL_BAD_TIME));
    assert(!OwlSampleUsable(&s));

    /* I2C read failure -> OWL_IO_ERROR */
    bus.fail_read = 1;
    assert(OwlBh1750Start(&dev, 2000u, &due) == OWL_BH1750_OK);
    assert(OwlBh1750Read(&dev, due, &s, &r) == OWL_BH1750_IO_ERROR);
    assert((s.flags & (OWL_INVALID | OWL_IO_ERROR)) == (OWL_INVALID | OWL_IO_ERROR));
    bus.fail_read = 0;

    /* SetMtreg failure preserves previous mtreg */
    bus.fail_write = 1;
    assert(OwlBh1750SetMtreg(&dev, 138u) == OWL_BH1750_IO_ERROR);
    assert(dev.mtreg == 69u);
    bus.fail_write = 0;
    assert(OwlBh1750SetMtreg(&dev, 138u) == OWL_BH1750_OK);
    assert(dev.mtreg == 138u);
}

int main(void)
{
    test_decode_math();
    test_state_machine_wrap_and_errors();
    puts("BH1750 driver: OK");
    return 0;
}
