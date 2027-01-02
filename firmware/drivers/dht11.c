#include "dht11.h"

#include <string.h>

/* DHT11 timing bounds (us) with safe MCU/interrupt jitter tolerance. */
#define DHT11_WAIT_HIGH_TIMEOUT_US    60u
#define DHT11_WAIT_RELEASE_TIMEOUT_US 100u
#define DHT11_RESP_LOW_MIN_US         40u
#define DHT11_RESP_LOW_TIMEOUT_US     140u
#define DHT11_RESP_HIGH_MIN_US        40u
#define DHT11_RESP_HIGH_TIMEOUT_US    140u
#define DHT11_BIT_LOW_MIN_US          25u
#define DHT11_BIT_LOW_TIMEOUT_US      110u
#define DHT11_BIT_ZERO_MIN_US         OWL_DHT11_DEFAULT_ZERO_MIN_US
#define DHT11_BIT_ZERO_MAX_US         OWL_DHT11_MAX_ZERO_MIN_US
#define DHT11_BIT_ONE_MIN_US          54u
#define DHT11_BIT_ONE_MAX_US          110u
#define DHT11_BIT_HIGH_TIMEOUT_US     120u

static bool hal_valid(const OwlDht11Hal *hal)
{
    return hal &&
           hal->set_output_low &&
           hal->set_input_pullup &&
           hal->read_pin &&
           hal->delay_ms &&
           hal->now_us;
}

/*
 * Waits until pin equals target_level.
 * Checks IO error and timeout BEFORE accepting a late level match.
 * Returns 0 on match, -1 timeout (or clock regression), -2 IO error.
 */
static int wait_for_level(const OwlDht11Hal *hal, int target_level,
                          uint32_t timeout_us, uint32_t *elapsed_us)
{
    uint32_t start = hal->now_us(hal->ctx);
    for (;;) {
        int v = hal->read_pin(hal->ctx);
        uint32_t dt = (uint32_t)(hal->now_us(hal->ctx) - start);
        if (v < 0) {
            if (elapsed_us) {
                *elapsed_us = dt;
            }
            return -2;
        }
        if (dt > timeout_us) {
            if (elapsed_us) {
                *elapsed_us = dt;
            }
            return -1;
        }
        if ((v != 0) == (target_level != 0)) {
            if (elapsed_us) {
                *elapsed_us = dt;
            }
            return 0;
        }
    }
}

int OwlDht11Init(OwlDht11 *dev, const OwlDht11Hal *hal,
                 uint32_t boot_id, uint32_t min_interval_ms)
{
    if (!dev || !hal_valid(hal)) {
        return -1;
    }
    memset(dev, 0, sizeof(*dev));
    dev->hal = *hal;
    dev->boot_id = boot_id;
    dev->seq = 1u;
    if (min_interval_ms == 0u) {
        dev->min_interval_ms = OWL_DHT11_DEFAULT_MIN_INTERVAL_MS;
    } else if (min_interval_ms < OWL_DHT11_HARD_MIN_INTERVAL_MS) {
        dev->min_interval_ms = OWL_DHT11_HARD_MIN_INTERVAL_MS;
    } else {
        dev->min_interval_ms = min_interval_ms;
    }
    dev->start_low_ms = OWL_DHT11_DEFAULT_START_LOW_MS;
    dev->bit_zero_min_us = DHT11_BIT_ZERO_MIN_US;
    dev->hal.set_input_pullup(dev->hal.ctx);
    return 0;
}

int OwlDht11SetBitZeroMinUs(OwlDht11 *dev, uint32_t min_us)
{
    if (!dev || min_us < OWL_DHT11_MIN_ZERO_MIN_US || min_us > DHT11_BIT_ZERO_MAX_US) {
        return -1;
    }
    dev->bit_zero_min_us = min_us;
    return 0;
}

OwlDht11Status OwlDht11DecodePulsesWithMin(const uint32_t high_us[40],
                                           uint32_t zero_min_us,
                                           uint8_t out_raw[5])
{
    if (!high_us || !out_raw ||
        zero_min_us < OWL_DHT11_MIN_ZERO_MIN_US ||
        zero_min_us > DHT11_BIT_ZERO_MAX_US) {
        return OWL_DHT11_IO_ERROR;
    }
    memset(out_raw, 0, 5u);
    for (unsigned i = 0; i < 40u; ++i) {
        uint32_t w = high_us[i];
        if (w > DHT11_BIT_ONE_MAX_US) {
            return OWL_DHT11_TIMEOUT;
        }
        out_raw[i / 8u] <<= 1u;
        if (w >= DHT11_BIT_ONE_MIN_US) {
            out_raw[i / 8u] |= 1u;
        } else if (w >= zero_min_us && w <= DHT11_BIT_ZERO_MAX_US) {
            /* valid logic 0 */
        } else {
            /* glitch (<zero_min_us) or ambiguous deadband (41..53 us) */
            return OWL_DHT11_BAD_DATA;
        }
    }
    return OWL_DHT11_OK;
}

OwlDht11Status OwlDht11DecodePulses(const uint32_t high_us[40], uint8_t out_raw[5])
{
    return OwlDht11DecodePulsesWithMin(high_us, DHT11_BIT_ZERO_MIN_US, out_raw);
}

OwlDht11Status OwlDht11DecodeFrame(const uint8_t raw[5], OwlDht11Reading *out)
{
    if (!raw || !out) {
        return OWL_DHT11_IO_ERROR;
    }
    uint8_t frame[5];
    memcpy(frame, raw, 5u);
    memset(out, 0, sizeof(*out));
    memcpy(out->raw, frame, 5u);

    uint8_t sum = (uint8_t)(frame[0] + frame[1] + frame[2] + frame[3]);
    if (sum != frame[4]) {
        out->flags = OWL_INVALID | OWL_CHECKSUM;
        return OWL_DHT11_BAD_DATA;
    }

    uint8_t rh_int = frame[0];
    uint8_t rh_dec = frame[1];
    uint8_t t_int = frame[2];
    uint8_t t_dec_raw = frame[3];
    uint8_t t_dec = (uint8_t)(t_dec_raw & 0x7Fu);

    if (rh_int > 100u || rh_dec > 9u || (rh_int == 100u && rh_dec > 0u) ||
        t_int > 60u || t_dec > 9u || (t_int == 60u && t_dec > 0u)) {
        out->flags = OWL_INVALID | OWL_OUT_OF_RANGE;
        return OWL_DHT11_BAD_DATA;
    }

    int32_t temp_centi = (int32_t)t_int * 100 + (int32_t)t_dec * 10;
    if ((t_dec_raw & 0x80u) != 0u) {
        temp_centi = -temp_centi;
    }

    out->temp_centi_c = temp_centi;
    out->rh_percent = (int32_t)rh_int;
    out->rh_deci_percent = (int32_t)rh_int * 10 + (int32_t)rh_dec;
    out->flags = 0u;
    return OWL_DHT11_OK;
}

static void fill_invalid_samples(uint32_t boot_id, uint32_t seq, uint32_t t_mono_ms,
                                 uint32_t flags, OwlSample *temp_out, OwlSample *rh_out,
                                 OwlDht11Reading *raw_out)
{
    if (temp_out) {
        memset(temp_out, 0, sizeof(*temp_out));
        temp_out->boot_id = boot_id;
        temp_out->seq = seq;
        temp_out->t_mono_ms = t_mono_ms;
        temp_out->kind = OWL_AIR_TEMP;
        temp_out->unit = OWL_CENTI_C;
        temp_out->flags = flags;
    }
    if (rh_out) {
        memset(rh_out, 0, sizeof(*rh_out));
        rh_out->boot_id = boot_id;
        rh_out->seq = seq;
        rh_out->t_mono_ms = t_mono_ms;
        rh_out->kind = OWL_HUMIDITY;
        rh_out->unit = OWL_PERCENT_RH;
        rh_out->flags = flags;
    }
    if (raw_out) {
        memset(raw_out, 0, sizeof(*raw_out));
        raw_out->flags = flags;
    }
}

static void fill_samples(OwlDht11 *dev, uint32_t t_mono_ms,
                         const OwlDht11Reading *reading,
                         OwlSample *temp_out, OwlSample *rh_out)
{
    uint32_t seq = dev->seq++;
    if (temp_out) {
        temp_out->boot_id = dev->boot_id;
        temp_out->seq = seq;
        temp_out->t_mono_ms = t_mono_ms;
        temp_out->kind = OWL_AIR_TEMP;
        temp_out->value = reading->temp_centi_c;
        temp_out->unit = OWL_CENTI_C;
        temp_out->flags = reading->flags;
    }
    if (rh_out) {
        rh_out->boot_id = dev->boot_id;
        rh_out->seq = seq;
        rh_out->t_mono_ms = t_mono_ms;
        rh_out->kind = OWL_HUMIDITY;
        rh_out->value = reading->rh_percent;
        rh_out->unit = OWL_PERCENT_RH;
        rh_out->flags = reading->flags;
    }
}

OwlDht11Status OwlDht11Read(OwlDht11 *dev,
                            uint32_t t_mono_ms,
                            OwlSample *temp_out,
                            OwlSample *rh_out,
                            OwlDht11Reading *raw_out)
{
    if (!dev || !hal_valid(&dev->hal)) {
        fill_invalid_samples(dev ? dev->boot_id : 0u,
                             dev ? dev->seq++ : 0u,
                             t_mono_ms,
                             OWL_INVALID | OWL_IO_ERROR,
                             temp_out, rh_out, raw_out);
        if (dev) {
            dev->stats.io_error_count++;
            dev->stats.consecutive_failures++;
        }
        return OWL_DHT11_IO_ERROR;
    }
    if (dev->has_triggered) {
        uint32_t dt_ms = (uint32_t)(t_mono_ms - dev->last_trigger_ms);
        if (dt_ms >= 0x80000000u) {
            OwlDht11Reading bad;
            memset(&bad, 0, sizeof(bad));
            bad.flags = OWL_INVALID | OWL_BAD_TIME;
            dev->stats.io_error_count++;
            dev->stats.consecutive_failures++;
            fill_samples(dev, t_mono_ms, &bad, temp_out, rh_out);
            if (raw_out) {
                *raw_out = bad;
            }
            return OWL_DHT11_IO_ERROR;
        }
        if (dt_ms < dev->min_interval_ms) {
            return OWL_DHT11_NOT_READY;
        }
    }

    dev->has_triggered = true;
    dev->last_trigger_ms = t_mono_ms;

    OwlDht11Reading reading;
    memset(&reading, 0, sizeof(reading));
    OwlDht11Status st = OWL_DHT11_OK;

    /* 1. Host start signal: pull low >= 18 ms (yield CPU via delay_ms). */
    dev->hal.set_output_low(dev->hal.ctx);
    dev->hal.delay_ms(dev->hal.ctx, dev->start_low_ms);
    dev->hal.set_input_pullup(dev->hal.ctx);

    /* 2. Confirm bus releases high, then validate sensor 80 us low + 80 us high. */
    uint32_t dur_us = 0u;
    int rc = wait_for_level(&dev->hal, 1, DHT11_WAIT_HIGH_TIMEOUT_US, NULL);
    if (rc == 0) {
        rc = wait_for_level(&dev->hal, 0, DHT11_WAIT_RELEASE_TIMEOUT_US, NULL);
    }
    if (rc == 0) {
        rc = wait_for_level(&dev->hal, 1, DHT11_RESP_LOW_TIMEOUT_US, &dur_us);
        if (rc == 0 && dur_us < DHT11_RESP_LOW_MIN_US) {
            rc = -3; /* malformed short response low */
        }
    }
    if (rc == 0) {
        rc = wait_for_level(&dev->hal, 0, DHT11_RESP_HIGH_TIMEOUT_US, &dur_us);
        if (rc == 0 && dur_us < DHT11_RESP_HIGH_MIN_US) {
            rc = -3; /* malformed short response high */
        }
    }

    uint32_t high_us[40];
    memset(high_us, 0, sizeof(high_us));

    /* 3. Capture 40 bits (each bit: ~50 us low + 26..70 us high). */
    if (rc == 0) {
        for (unsigned i = 0; i < 40u; ++i) {
            rc = wait_for_level(&dev->hal, 1, DHT11_BIT_LOW_TIMEOUT_US, &dur_us);
            if (rc != 0) {
                break;
            }
            if (dur_us < DHT11_BIT_LOW_MIN_US) {
                rc = -3; /* malformed short bit low */
                break;
            }
            rc = wait_for_level(&dev->hal, 0, DHT11_BIT_HIGH_TIMEOUT_US, &high_us[i]);
            if (rc != 0) {
                break;
            }
        }
    }

    if (rc == -2) {
        st = OWL_DHT11_IO_ERROR;
        reading.flags = OWL_INVALID | OWL_IO_ERROR;
        dev->stats.io_error_count++;
        dev->stats.consecutive_failures++;
    } else if (rc == -3) {
        st = OWL_DHT11_BAD_DATA;
        reading.flags = OWL_INVALID | OWL_IO_ERROR;
        dev->stats.io_error_count++;
        dev->stats.consecutive_failures++;
    } else if (rc == -1) {
        st = OWL_DHT11_TIMEOUT;
        reading.flags = OWL_INVALID | OWL_TIMEOUT;
        dev->stats.timeout_count++;
        dev->stats.consecutive_failures++;
    } else {
        st = OwlDht11DecodePulsesWithMin(high_us, dev->bit_zero_min_us, reading.raw);
        if (st == OWL_DHT11_TIMEOUT) {
            reading.flags = OWL_INVALID | OWL_TIMEOUT;
            dev->stats.timeout_count++;
            dev->stats.consecutive_failures++;
        } else if (st == OWL_DHT11_BAD_DATA || st == OWL_DHT11_IO_ERROR) {
            reading.flags = OWL_INVALID | OWL_IO_ERROR;
            dev->stats.io_error_count++;
            dev->stats.consecutive_failures++;
        } else {
            st = OwlDht11DecodeFrame(reading.raw, &reading);
            if (st == OWL_DHT11_OK) {
                dev->stats.ok_count++;
                dev->stats.consecutive_failures = 0u;
            } else if ((reading.flags & OWL_CHECKSUM) != 0u) {
                dev->stats.checksum_count++;
                dev->stats.consecutive_failures++;
            } else if ((reading.flags & OWL_OUT_OF_RANGE) != 0u) {
                dev->stats.range_count++;
                dev->stats.consecutive_failures++;
            } else {
                dev->stats.io_error_count++;
                dev->stats.consecutive_failures++;
            }
        }
    }

    fill_samples(dev, t_mono_ms, &reading, temp_out, rh_out);
    if (raw_out) {
        *raw_out = reading;
    }
    return st;
}
