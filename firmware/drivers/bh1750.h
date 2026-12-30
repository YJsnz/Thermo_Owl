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

typedef enum {
    OWL_BH1750_OK = 0,
    OWL_BH1750_NOT_READY = 1,
    OWL_BH1750_TIMEOUT = 2,
    OWL_BH1750_BAD_DATA = 3,
    OWL_BH1750_IO_ERROR = 4
} OwlBh1750Status;

typedef enum {
    OWL_BH1750_CONT_HIGH_RES     = 0x10u,
    OWL_BH1750_ONE_TIME_HIGH_RES = 0x20u,
    OWL_BH1750_ONE_TIME_HIGH_RES2 = 0x21u,
    OWL_BH1750_ONE_TIME_LOW_RES  = 0x23u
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
    uint32_t io_error_count;
    uint32_t consecutive_failures;
} OwlBh1750Stats;

typedef struct {
    OwlBh1750Hal hal;
    uint8_t addr7;
    OwlBh1750Mode mode;
    uint8_t mtreg;
    bool detect_occlusion;
    uint32_t boot_id;
    uint32_t seq;
    bool pending;
    uint32_t start_ms;
    uint32_t conv_ms;
    OwlBh1750Stats stats;
} OwlBh1750;

int OwlBh1750Init(OwlBh1750 *dev, const OwlBh1750Hal *hal,
                  uint8_t addr7, OwlBh1750Mode mode, uint32_t boot_id);

OwlBh1750Status OwlBh1750SetMtreg(OwlBh1750 *dev, uint8_t mtreg);

OwlBh1750Status OwlBh1750DecodeRaw(uint16_t raw16, OwlBh1750Mode mode,
                                   uint8_t mtreg, bool detect_occlusion,
                                   OwlBh1750Reading *out);

/* Split command and read so the I2C bus is released during conversion. */
OwlBh1750Status OwlBh1750Start(OwlBh1750 *dev, uint32_t t_mono_ms, uint32_t *due_ms);

OwlBh1750Status OwlBh1750Read(OwlBh1750 *dev, uint32_t t_mono_ms,
                              OwlSample *sample_out, OwlBh1750Reading *reading_out);

#ifdef __cplusplus
}
#endif

#endif /* OWL_BH1750_H */
