#include "dht11.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int level;
    uint32_t us;
} Edge;

typedef struct {
    Edge edges[128];
    size_t count;
    size_t idx;
    uint32_t now;
    uint32_t now_step;
    int current_level;
    int trigger_count;
    int force_io_err;
} FakeDhtHal;

static void fake_low(void *ctx)
{
    FakeDhtHal *f = (FakeDhtHal *)ctx;
    f->current_level = 0;
    f->trigger_count++;
}

static void fake_pullup(void *ctx)
{
    FakeDhtHal *f = (FakeDhtHal *)ctx;
    f->current_level = 1;
}

static void fake_delay_ms(void *ctx, uint32_t ms)
{
    FakeDhtHal *f = (FakeDhtHal *)ctx;
    f->now += ms * 1000u;
    f->idx = 0u;
}

static uint32_t fake_now_us(void *ctx)
{
    FakeDhtHal *f = (FakeDhtHal *)ctx;
    return f->now;
}

static int fake_read_pin(void *ctx)
{
    FakeDhtHal *f = (FakeDhtHal *)ctx;
    if (f->force_io_err) {
        return -1;
    }
    if (f->idx < f->count) {
        if ((int32_t)(f->now - f->edges[f->idx].us) >= 0) {
            f->current_level = f->edges[f->idx].level;
            f->idx++;
        }
    }
    f->now += f->now_step;
    return f->current_level;
}

static void push_edge(FakeDhtHal *f, int level, uint32_t dt_us, uint32_t *cursor)
{
    assert(f->count < 128u);
    *cursor += dt_us;
    f->edges[f->count].level = level;
    f->edges[f->count].us = *cursor;
    f->count++;
}

static void load_frame_waveform(FakeDhtHal *f, const uint8_t raw[5], uint32_t start_us)
{
    f->count = 0u;
    f->idx = 0u;
    f->now = start_us;
    f->now_step = 4u;
    f->current_level = 1;
    f->force_io_err = 0;

    uint32_t cur = start_us + 20000u; /* matches 20 ms host low */
    push_edge(f, 0, 30u, &cur);       /* sensor response low */
    push_edge(f, 1, 80u, &cur);       /* sensor response high */
    push_edge(f, 0, 80u, &cur);       /* start of bit 0 low */

    for (unsigned i = 0; i < 40u; ++i) {
        uint8_t bit = (uint8_t)((raw[i / 8u] >> (7u - (i % 8u))) & 1u);
        push_edge(f, 1, 50u, &cur);
        push_edge(f, 0, bit ? 70u : 26u, &cur);
    }
    push_edge(f, 1, 50u, &cur);       /* final release */
}

static void test_decode_frame_cases(void)
{
    OwlDht11Reading r;

    /* 1. Normal frame with decimals: 24.6 C, 58.3 %RH */
    uint8_t ok_raw[5] = {58u, 3u, 24u, 6u, (uint8_t)(58u + 3u + 24u + 6u)};
    assert(OwlDht11DecodeFrame(ok_raw, &r) == OWL_DHT11_OK);
    assert(r.flags == 0u);
    assert(r.temp_centi_c == 2460);
    assert(r.rh_percent == 58);
    assert(r.rh_deci_percent == 583);

    /* 2. Valid 0.00 C must be preserved with flags == 0 */
    uint8_t zero_raw[5] = {45u, 0u, 0u, 0u, 45u};
    assert(OwlDht11DecodeFrame(zero_raw, &r) == OWL_DHT11_OK);
    assert(r.flags == 0u);
    assert(r.temp_centi_c == 0);
    assert(r.rh_percent == 45);

    /* 3. Negative temperature variant: -1.2 C (b3 = 0x82) */
    uint8_t neg_raw[5] = {50u, 0u, 1u, 0x82u, (uint8_t)(50u + 0u + 1u + 0x82u)};
    assert(OwlDht11DecodeFrame(neg_raw, &r) == OWL_DHT11_OK);
    assert(r.temp_centi_c == -120);
    assert(r.flags == 0u);

    /* 4. Checksum error */
    uint8_t bad_ck[5] = {58u, 3u, 24u, 6u, 0u};
    assert(OwlDht11DecodeFrame(bad_ck, &r) == OWL_DHT11_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_CHECKSUM));

    /* 5. Out-of-range humidity / temperature */
    uint8_t bad_rh[5] = {105u, 0u, 24u, 0u, 129u};
    assert(OwlDht11DecodeFrame(bad_rh, &r) == OWL_DHT11_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_OUT_OF_RANGE));

    uint8_t bad_t[5] = {50u, 0u, 70u, 0u, 120u};
    assert(OwlDht11DecodeFrame(bad_t, &r) == OWL_DHT11_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_OUT_OF_RANGE));

    /* 100.5 %RH exceeds 100.0 %RH physical limit */
    uint8_t bad_rh_dec[5] = {100u, 5u, 24u, 0u, 129u};
    assert(OwlDht11DecodeFrame(bad_rh_dec, &r) == OWL_DHT11_BAD_DATA);
    assert(r.flags == (OWL_INVALID | OWL_OUT_OF_RANGE));
}

static void test_waveform_wrap_and_errors(void)
{
    FakeDhtHal fake;
    memset(&fake, 0, sizeof(fake));
    OwlDht11Hal hal = {
        fake_low, fake_pullup, fake_read_pin, fake_delay_ms, fake_now_us, &fake
    };
    OwlDht11 dev;
    assert(OwlDht11Init(&dev, &hal, 77u, 2000u) == 0);

    OwlSample ts, rs;
    OwlDht11Reading reading;

    /* 1. Valid frame across 32-bit microsecond wraparound */
    uint8_t raw[5] = {60u, 2u, 25u, 4u, (uint8_t)(60u + 2u + 25u + 4u)};
    load_frame_waveform(&fake, raw, 0xFFFF0000u);
    assert(OwlDht11Read(&dev, 0xFFFFFF00u, &ts, &rs, &reading) == OWL_DHT11_OK);
    assert(OwlSampleUsable(&ts) && OwlSampleUsable(&rs));
    assert(ts.boot_id == 77u && ts.kind == OWL_AIR_TEMP && ts.unit == OWL_CENTI_C);
    assert(ts.value == 2540);
    assert(rs.kind == OWL_HUMIDITY && rs.unit == OWL_PERCENT_RH && rs.value == 60);
    assert(dev.stats.ok_count == 1u && dev.stats.consecutive_failures == 0u);

    /* 2. Minimum interval guard (including 32-bit ms wraparound) */
    int prev_trig = fake.trigger_count;
    assert(OwlDht11Read(&dev, 0x00000200u, &ts, &rs, &reading) == OWL_DHT11_NOT_READY);
    assert(fake.trigger_count == prev_trig);

    /* 3. Timeout when sensor never pulls low */
    fake.count = 0u;
    fake.idx = 0u;
    fake.current_level = 1;
    fake.now = 1000u;
    fake.now_step = 10u;
    assert(OwlDht11Read(&dev, 0x00000800u, &ts, &rs, &reading) == OWL_DHT11_TIMEOUT);
    assert(!OwlSampleUsable(&ts) && !OwlSampleUsable(&rs));
    assert((ts.flags & (OWL_INVALID | OWL_TIMEOUT)) == (OWL_INVALID | OWL_TIMEOUT));
    assert(dev.stats.timeout_count == 1u && dev.stats.consecutive_failures == 1u);

    /* 4. IO error */
    fake.force_io_err = 1;
    assert(OwlDht11Read(&dev, 0x00001800u, &ts, &rs, &reading) == OWL_DHT11_IO_ERROR);
    assert((ts.flags & (OWL_INVALID | OWL_IO_ERROR)) == (OWL_INVALID | OWL_IO_ERROR));
    assert(dev.stats.io_error_count == 1u && dev.stats.consecutive_failures == 2u);

    /* 5. Monotonic timestamp regression must be rejected without touching bus */
    fake.force_io_err = 0;
    prev_trig = fake.trigger_count;
    assert(OwlDht11Read(&dev, 0x00001000u, &ts, &rs, &reading) == OWL_DHT11_IO_ERROR);
    assert(fake.trigger_count == prev_trig);
    assert((ts.flags & (OWL_INVALID | OWL_BAD_TIME)) == (OWL_INVALID | OWL_BAD_TIME));
    assert(!OwlSampleUsable(&ts) && !OwlSampleUsable(&rs));

    /* 6. Line stuck low (short-to-GND / missing pull-up) must timeout */
    fake.count = 0u;
    fake.idx = 0u;
    fake.current_level = 0;
    fake.now = 5000u;
    fake.now_step = 10u;
    assert(OwlDht11Read(&dev, 0x00003000u, &ts, &rs, &reading) == OWL_DHT11_TIMEOUT);
    assert((ts.flags & (OWL_INVALID | OWL_TIMEOUT)) == (OWL_INVALID | OWL_TIMEOUT));

    /* 7. Malformed short pulses (2 us resp + 2 us low / 10 us high bits) must NOT yield valid 0 C / 0 %RH */
    fake.count = 0u;
    fake.idx = 0u;
    fake.now = 10000u;
    fake.now_step = 1u;
    fake.current_level = 1;
    fake.force_io_err = 0;
    uint32_t cur = 10000u + 20000u;
    push_edge(&fake, 0, 5u, &cur);
    push_edge(&fake, 1, 2u, &cur);
    push_edge(&fake, 0, 2u, &cur);
    for (unsigned i = 0; i < 40u; ++i) {
        push_edge(&fake, 1, 2u, &cur);
        push_edge(&fake, 0, 10u, &cur);
    }
    push_edge(&fake, 1, 5u, &cur);
    assert(OwlDht11Read(&dev, 0x00005000u, &ts, &rs, &reading) == OWL_DHT11_BAD_DATA);
    assert(!OwlSampleUsable(&ts) && !OwlSampleUsable(&rs));
    assert((ts.flags & (OWL_INVALID | OWL_IO_ERROR)) == (OWL_INVALID | OWL_IO_ERROR));

    /* 8. High pulse in deadband (47 us) must be rejected */
    uint32_t deadband[40];
    for (unsigned i = 0; i < 40u; ++i) {
        deadband[i] = 26u;
    }
    deadband[7] = 47u;
    uint8_t dummy_raw[5];
    assert(OwlDht11DecodePulses(deadband, dummy_raw) == OWL_DHT11_BAD_DATA);

    /* 8b. Hi3861 polling shifts logic-0 high pulses to 14 us (valid); 8 us glitch rejected */
    uint32_t hi3861_zero[40];
    for (unsigned i = 0; i < 40u; ++i) {
        hi3861_zero[i] = 14u;
    }
    assert(OwlDht11DecodePulses(hi3861_zero, dummy_raw) == OWL_DHT11_OK);
    hi3861_zero[3] = 8u;
    assert(OwlDht11DecodePulses(hi3861_zero, dummy_raw) == OWL_DHT11_BAD_DATA);

    /* 9. Late edge match after timeout (single read_pin costs 1000 us > 60 us timeout) must timeout */
    fake.count = 0u;
    fake.idx = 0u;
    fake.current_level = 1;
    fake.now = 0u;
    fake.now_step = 1000u;
    assert(OwlDht11Read(&dev, 0x00007000u, &ts, &rs, &reading) == OWL_DHT11_TIMEOUT);
    assert(!OwlSampleUsable(&ts) && (ts.flags & OWL_TIMEOUT) != 0u);

    /* 10. NULL dev and invalid HAL overwrite stale outputs with OWL_INVALID | OWL_IO_ERROR */
    ts.flags = 0u;
    ts.value = 2200;
    rs.flags = 0u;
    rs.value = 45;
    reading.flags = 0u;
    assert(OwlDht11Read(NULL, 0x00008000u, &ts, &rs, &reading) == OWL_DHT11_IO_ERROR);
    assert(!OwlSampleUsable(&ts) && !OwlSampleUsable(&rs));
    assert(ts.flags == (OWL_INVALID | OWL_IO_ERROR) && ts.value == 0);
    assert(rs.flags == (OWL_INVALID | OWL_IO_ERROR) && rs.value == 0);
    assert(reading.flags == (OWL_INVALID | OWL_IO_ERROR));
}

int main(void)
{
    test_decode_frame_cases();
    test_waveform_wrap_and_errors();
    puts("DHT11 driver: OK");
    return 0;
}
