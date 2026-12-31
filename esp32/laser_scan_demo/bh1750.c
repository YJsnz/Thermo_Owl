#include "bh1750.h"

#include <string.h>

#define BH1750_CMD_POWER_ON 0x01u
#define BH1750_CMD_MTREG_HI 0x40u
#define BH1750_CMD_MTREG_LO 0x60u

static bool hal_valid(const OwlBh1750Hal *hal)
{
    return hal && hal->i2c_write && hal->i2c_read;
}

static bool addr_valid(uint8_t addr7)
{
    return addr7 == OWL_BH1750_ADDR_LOW || addr7 == OWL_BH1750_ADDR_HIGH;
}

static bool mode_valid(OwlBh1750Mode mode)
{
    return mode == OWL_BH1750_CONT_HIGH_RES ||
           mode == OWL_BH1750_ONE_TIME_HIGH_RES ||
           mode == OWL_BH1750_ONE_TIME_HIGH_RES2 ||
           mode == OWL_BH1750_ONE_TIME_LOW_RES;
}

static uint32_t base_conv_ms(OwlBh1750Mode mode, uint8_t mtreg)
{
    uint32_t base = (mode == OWL_BH1750_ONE_TIME_LOW_RES) ? 24u : 180u;
    uint32_t scaled = (base * (uint32_t)mtreg + (OWL_BH1750_DEFAULT_MTREG - 1u)) /
                      OWL_BH1750_DEFAULT_MTREG;
    return scaled < 16u ? 16u : scaled;
}

static int write_mtreg_full(OwlBh1750 *dev, uint8_t mtreg)
{
    uint8_t pwr = BH1750_CMD_POWER_ON;
    uint8_t hi = (uint8_t)(BH1750_CMD_MTREG_HI | (mtreg >> 5u));
    uint8_t lo = (uint8_t)(BH1750_CMD_MTREG_LO | (mtreg & 0x1Fu));
    if (dev->hal.i2c_write(dev->hal.ctx, dev->addr7, &pwr, 1u) != 0) {
        return -1;
    }
    if (dev->hal.i2c_write(dev->hal.ctx, dev->addr7, &hi, 1u) != 0) {
        return -2;
    }
    if (dev->hal.i2c_write(dev->hal.ctx, dev->addr7, &lo, 1u) != 0) {
        return -3;
    }
    return 0;
}

int OwlBh1750Init(OwlBh1750 *dev, const OwlBh1750Hal *hal,
                  uint8_t addr7, OwlBh1750Mode mode, uint32_t boot_id)
{
    if (!dev || !hal_valid(hal) || !addr_valid(addr7) || !mode_valid(mode)) {
        return -1;
    }
    memset(dev, 0, sizeof(*dev));
    dev->hal = *hal;
    dev->addr7 = addr7;
    dev->mode = mode;
    dev->mtreg = OWL_BH1750_DEFAULT_MTREG;
    dev->config_dirty = true;
    dev->config_unknown = false;
    dev->occlusion_enabled = false;
    dev->occlusion_raw_max = 0u;
    dev->occlusion_min_streak = 0u;
    dev->dark_streak = 0u;
    dev->max_read_delay_ms = OWL_BH1750_DEFAULT_MAX_READ_DELAY_MS;
    dev->boot_id = boot_id;
    dev->seq = 1u;
    return 0;
}

OwlBh1750Status OwlBh1750SetMtreg(OwlBh1750 *dev, uint8_t mtreg)
{
    if (!dev || !hal_valid(&dev->hal)) {
        return OWL_BH1750_IO_ERROR;
    }
    if (dev->pending) {
        return OWL_BH1750_NOT_READY;
    }
    if (mtreg < OWL_BH1750_MIN_MTREG || mtreg > OWL_BH1750_MAX_MTREG) {
        return OWL_BH1750_BAD_DATA;
    }
    if (write_mtreg_full(dev, mtreg) != 0) {
        dev->config_unknown = true;
        dev->config_dirty = true;
        dev->stats.io_error_count++;
        dev->stats.consecutive_failures++;
        return OWL_BH1750_IO_ERROR;
    }
    dev->mtreg = mtreg;
    dev->config_unknown = false;
    dev->config_dirty = false;
    return OWL_BH1750_OK;
}

int OwlBh1750SetMaxReadDelay(OwlBh1750 *dev, uint32_t max_delay_ms)
{
    if (!dev || max_delay_ms == 0u || max_delay_ms >= 0x40000000u) {
        return -1;
    }
    dev->max_read_delay_ms = max_delay_ms;
    return 0;
}

int OwlBh1750SetOcclusionPolicy(OwlBh1750 *dev, bool enable,
                                uint16_t raw_max, uint8_t min_streak)
{
    if (!dev) {
        return -1;
    }
    if (enable && min_streak == 0u) {
        return -1;
    }
    dev->occlusion_enabled = enable;
    dev->occlusion_raw_max = raw_max;
    dev->occlusion_min_streak = min_streak;
    dev->dark_streak = 0u;
    return 0;
}

OwlBh1750Status OwlBh1750DecodeRaw(uint16_t raw16, OwlBh1750Mode mode,
                                   uint8_t mtreg, bool mark_zero_occluded,
                                   OwlBh1750Reading *out)
{
    if (!out || !mode_valid(mode) ||
        mtreg < OWL_BH1750_MIN_MTREG || mtreg > OWL_BH1750_MAX_MTREG) {
        return OWL_BH1750_BAD_DATA;
    }
    memset(out, 0, sizeof(*out));
    out->raw = raw16;

    if (raw16 == 0xFFFFu) {
        out->flags = OWL_INVALID | OWL_SATURATED;
        return OWL_BH1750_BAD_DATA;
    }
    if (mark_zero_occluded && raw16 == 0u) {
        out->flags = OWL_INVALID | OWL_OCCLUDED;
        return OWL_BH1750_BAD_DATA;
    }

    /* Default (mtreg=69, H-res): lux = round(raw / 1.2) = (raw * 10 + 6) / 12 */
    uint64_t num = (uint64_t)raw16 * OWL_BH1750_DEFAULT_MTREG * 10u;
    uint64_t den = 12u * (uint64_t)mtreg;
    if (mode == OWL_BH1750_ONE_TIME_HIGH_RES2) {
        den *= 2u;
    }
    out->lux = (int32_t)((num + den / 2u) / den);
    out->flags = 0u;
    return OWL_BH1750_OK;
}

static void fill_sample(OwlBh1750 *dev, uint32_t t_mono_ms,
                        const OwlBh1750Reading *reading, OwlSample *out)
{
    if (!out) {
        return;
    }
    out->boot_id = dev->boot_id;
    out->seq = dev->seq++;
    out->t_mono_ms = t_mono_ms;
    out->kind = OWL_LIGHT;
    out->value = reading->lux;
    out->unit = OWL_LUX;
    out->flags = reading->flags;
}

OwlBh1750Status OwlBh1750Start(OwlBh1750 *dev, uint32_t t_mono_ms, uint32_t *due_ms)
{
    if (!dev || !hal_valid(&dev->hal)) {
        return OWL_BH1750_IO_ERROR;
    }
    if (dev->pending) {
        uint32_t dt_ms = (uint32_t)(t_mono_ms - dev->start_ms);
        if (dt_ms < 0x80000000u && dt_ms <= dev->conv_ms + dev->max_read_delay_ms) {
            return OWL_BH1750_NOT_READY;
        }
        dev->pending = false;
        dev->dark_streak = 0u;
        dev->stats.stale_count++;
    }

    if (dev->config_dirty || dev->config_unknown) {
        if (write_mtreg_full(dev, dev->mtreg) != 0) {
            dev->config_unknown = true;
            dev->config_dirty = true;
            dev->dark_streak = 0u;
            dev->stats.io_error_count++;
            dev->stats.consecutive_failures++;
            return OWL_BH1750_IO_ERROR;
        }
        dev->config_unknown = false;
        dev->config_dirty = false;
    }

    uint8_t pwr = BH1750_CMD_POWER_ON;
    uint8_t cmd = (uint8_t)dev->mode;
    if (dev->hal.i2c_write(dev->hal.ctx, dev->addr7, &pwr, 1u) != 0 ||
        dev->hal.i2c_write(dev->hal.ctx, dev->addr7, &cmd, 1u) != 0) {
        dev->pending = false;
        dev->config_unknown = true;
        dev->config_dirty = true;
        dev->dark_streak = 0u;
        dev->stats.io_error_count++;
        dev->stats.consecutive_failures++;
        return OWL_BH1750_IO_ERROR;
    }
    dev->active_mode = dev->mode;
    dev->active_mtreg = dev->mtreg;
    dev->start_ms = t_mono_ms;
    dev->conv_ms = base_conv_ms(dev->active_mode, dev->active_mtreg);
    dev->pending = true;
    if (due_ms) {
        *due_ms = t_mono_ms + dev->conv_ms;
    }
    return OWL_BH1750_OK;
}

OwlBh1750Status OwlBh1750Read(OwlBh1750 *dev, uint32_t t_mono_ms,
                              OwlSample *sample_out, OwlBh1750Reading *reading_out)
{
    if (!dev || !hal_valid(&dev->hal)) {
        return OWL_BH1750_IO_ERROR;
    }
    if (!dev->pending) {
        return OWL_BH1750_NOT_READY;
    }

    uint32_t dt_ms = (uint32_t)(t_mono_ms - dev->start_ms);
    uint32_t measure_ms = (uint32_t)(dev->start_ms + dev->conv_ms);

    if (dt_ms >= 0x80000000u) {
        OwlBh1750Reading bad;
        memset(&bad, 0, sizeof(bad));
        bad.flags = OWL_INVALID | OWL_BAD_TIME;
        dev->pending = false;
        dev->dark_streak = 0u;
        dev->stats.io_error_count++;
        dev->stats.consecutive_failures++;
        fill_sample(dev, t_mono_ms, &bad, sample_out);
        if (reading_out) {
            *reading_out = bad;
        }
        return OWL_BH1750_IO_ERROR;
    }
    if (dt_ms < dev->conv_ms) {
        return OWL_BH1750_NOT_READY;
    }

    dev->pending = false;
    if ((dt_ms - dev->conv_ms) > dev->max_read_delay_ms) {
        OwlBh1750Reading stale;
        memset(&stale, 0, sizeof(stale));
        stale.flags = OWL_STALE | OWL_TIMEOUT;
        dev->dark_streak = 0u;
        dev->stats.stale_count++;
        dev->stats.consecutive_failures++;
        fill_sample(dev, measure_ms, &stale, sample_out);
        if (reading_out) {
            *reading_out = stale;
        }
        return OWL_BH1750_TIMEOUT;
    }

    uint8_t buf[2] = {0u, 0u};
    OwlBh1750Reading reading;
    memset(&reading, 0, sizeof(reading));
    OwlBh1750Status st;

    if (dev->hal.i2c_read(dev->hal.ctx, dev->addr7, buf, 2u) != 0) {
        reading.flags = OWL_INVALID | OWL_IO_ERROR;
        dev->config_unknown = true;
        dev->config_dirty = true;
        dev->dark_streak = 0u;
        dev->stats.io_error_count++;
        dev->stats.consecutive_failures++;
        st = OWL_BH1750_IO_ERROR;
    } else {
        uint16_t raw16 = (uint16_t)(((uint16_t)buf[0] << 8u) | buf[1]);
        st = OwlBh1750DecodeRaw(raw16, dev->active_mode, dev->active_mtreg,
                                false, &reading);
        if (st == OWL_BH1750_OK) {
            if (dev->occlusion_enabled && raw16 <= dev->occlusion_raw_max) {
                if (dev->dark_streak < 255u) {
                    dev->dark_streak++;
                }
                if (dev->dark_streak >= dev->occlusion_min_streak) {
                    reading.flags = OWL_INVALID | OWL_OCCLUDED;
                    st = OWL_BH1750_BAD_DATA;
                    dev->stats.occluded_count++;
                    dev->stats.consecutive_failures++;
                } else {
                    dev->stats.ok_count++;
                    dev->stats.consecutive_failures = 0u;
                }
            } else {
                dev->dark_streak = 0u;
                dev->stats.ok_count++;
                dev->stats.consecutive_failures = 0u;
            }
        } else if ((reading.flags & OWL_SATURATED) != 0u) {
            dev->dark_streak = 0u;
            dev->stats.saturated_count++;
            dev->stats.consecutive_failures++;
        }
    }

    fill_sample(dev, measure_ms, &reading, sample_out);
    if (reading_out) {
        *reading_out = reading;
    }
    return st;
}
