#ifndef OWL_BH1750_H
#define OWL_BH1750_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sample.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OWL_BH1750_ADDR_LOW  0x23u
#define OWL_BH1750_ADDR_HIGH 0x5Cu

#define OWL_BH1750_DEFAULT_MTREG 69u
#define OWL_BH1750_MIN_MTREG     31u
#define OWL_BH1750_MAX_MTREG     254u

/* With default 180 ms conversion wait, 820 ms delay matches a 1000 ms slot. */
#define OWL_BH1750_DEFAULT_MAX_READ_DELAY_MS 820u

typedef enum {
    OWL_BH1750_OK = 0,
    OWL_BH1750_NOT_READY = 1,
    OWL_BH1750_TIMEOUT = 2,
    OWL_BH1750_BAD_DATA = 3,
    OWL_BH1750_IO_ERROR = 4
} OwlBh1750Status;

typedef enum {
    OWL_BH1750_CONT_HIGH_RES      = 0x10u,
    OWL_BH1750_ONE_TIME_HIGH_RES  = 0x20u,
    OWL_BH1750_ONE_TIME_HIGH_RES2 = 0x21u,
    OWL_BH1750_ONE_TIME_LOW_RES   = 0x23u
} OwlBh1750Mode;

/*
 * Platform-independent I2C HAL injected by ESP32 Wire or BearPi Hi3861 IoTI2c.
 * Both callbacks return 0 on success, non-zero on bus error.
 */
typedef struct {
    int (*i2c_write)(void *ctx, uint8_t addr7, const uint8_t *data, size_t len);
    int (*i2c_read)(void *ctx, uint8_t addr7, uint8_t *data, size_t len);
    void *ctx;
} OwlBh1750Hal;

typedef struct {
    uint16_t raw;
    int32_t lux;
    uint32_t flags; /* OwlQuality flags (0 when usable) */
} OwlBh1750Reading;

typedef struct {
    uint32_t ok_count;
    uint32_t occluded_count;
    uint32_t saturated_count;
    uint32_t stale_count;
    uint32_t io_error_count;
    uint32_t consecutive_failures;
} OwlBh1750Stats;

typedef struct {
    OwlBh1750Hal hal;
    uint8_t addr7;
    OwlBh1750Mode mode;
    uint8_t mtreg;
    bool config_dirty;   /* true until known MTreg is written to device */
    bool config_unknown; /* true after partial/failed MTreg write; blocks Start */
    bool occlusion_enabled;
    uint16_t occlusion_raw_max;
    uint8_t occlusion_min_streak;
    uint8_t dark_streak;
    uint32_t max_read_delay_ms;
    uint32_t boot_id;
    uint32_t seq;
    bool pending;
    OwlBh1750Mode active_mode;
    uint8_t active_mtreg;
    uint32_t start_ms;
    uint32_t conv_ms;
    OwlBh1750Stats stats;
} OwlBh1750;

int OwlBh1750Init(OwlBh1750 *dev, const OwlBh1750Hal *hal,
                  uint8_t addr7, OwlBh1750Mode mode, uint32_t boot_id);

/*
 * Only allowed when idle (pending == false). Any partial/failed write sets
 * config_unknown = true and blocks sampling until a full rewrite succeeds.
 */
OwlBh1750Status OwlBh1750SetMtreg(OwlBh1750 *dev, uint8_t mtreg);

int OwlBh1750SetMaxReadDelay(OwlBh1750 *dev, uint32_t max_delay_ms);

/*
 * Explicit occlusion policy. Disabled by default so real 0 lx darkness
 * stays valid (flags == 0) per ROHM BH1750FVI datasheet and env v1 contract.
 */
int OwlBh1750SetOcclusionPolicy(OwlBh1750 *dev, bool enable,
                                uint16_t raw_max, uint8_t min_streak);

OwlBh1750Status OwlBh1750DecodeRaw(uint16_t raw16, OwlBh1750Mode mode,
                                   uint8_t mtreg, bool mark_zero_occluded,
                                   OwlBh1750Reading *out);

/* Split command and read so the I2C bus is released during conversion. */
OwlBh1750Status OwlBh1750Start(OwlBh1750 *dev, uint32_t t_mono_ms, uint32_t *due_ms);

/*
 * Returns OWL_BH1750_NOT_READY without modifying outputs when no conversion
 * is pending or conversion is not yet complete.
 * On completion, sample_out->t_mono_ms is the scheduled measurement completion
 * timestamp (start_ms + conv_ms). Late reads beyond max_read_delay_ms return
 * OWL_BH1750_TIMEOUT with OWL_STALE | OWL_TIMEOUT.
 */
OwlBh1750Status OwlBh1750Read(OwlBh1750 *dev, uint32_t t_mono_ms,
                              OwlSample *sample_out, OwlBh1750Reading *reading_out);

#ifdef __cplusplus
}
#endif

#endif /* OWL_BH1750_H */
