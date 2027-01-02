#ifndef OWL_DHT11_H
#define OWL_DHT11_H

#include <stdbool.h>
#include <stdint.h>
#include "sample.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OWL_DHT11_DEFAULT_MIN_INTERVAL_MS 2000u
#define OWL_DHT11_HARD_MIN_INTERVAL_MS 1500u
#define OWL_DHT11_DEFAULT_START_LOW_MS 20u
#define OWL_DHT11_DEFAULT_ZERO_MIN_US 16u
#define OWL_DHT11_HI3861_ZERO_MIN_US 10u
#define OWL_DHT11_MIN_ZERO_MIN_US 10u
#define OWL_DHT11_MAX_ZERO_MIN_US 40u

typedef enum {
    OWL_DHT11_OK = 0,
    OWL_DHT11_NOT_READY = 1,
    OWL_DHT11_TIMEOUT = 2,
    OWL_DHT11_BAD_DATA = 3,
    OWL_DHT11_IO_ERROR = 4
} OwlDht11Status;

/*
 * Platform-independent HAL injected by ESP32 or BearPi Hi3861.
 * No vendor headers are included by this driver.
 */
typedef struct {
    void (*set_output_low)(void *ctx);
    void (*set_input_pullup)(void *ctx);
    int (*read_pin)(void *ctx);        /* 0 or 1; negative means IO error */
    void (*delay_ms)(void *ctx, uint32_t ms);
    uint32_t (*now_us)(void *ctx);     /* monotonic microsecond counter (wraps at 2^32) */
    void *ctx;
} OwlDht11Hal;

typedef struct {
    uint8_t raw[5];
    int32_t temp_centi_c;    /* 0.01 C; valid 0 C is preserved with flags == 0 */
    int32_t rh_percent;      /* integer %RH matching OwlUnit OWL_PERCENT_RH */
    int32_t rh_deci_percent; /* 0.1 %RH from b0 + b1 */
    uint32_t flags;          /* OwlQuality flags (0 when usable) */
} OwlDht11Reading;

typedef struct {
    uint32_t ok_count;
    uint32_t timeout_count;
    uint32_t checksum_count;
    uint32_t range_count;
    uint32_t io_error_count;
    uint32_t consecutive_failures;
} OwlDht11Stats;

typedef struct {
    OwlDht11Hal hal;
    uint32_t boot_id;
    uint32_t seq;
    uint32_t min_interval_ms;
    uint32_t start_low_ms;
    uint32_t bit_zero_min_us;
    bool has_triggered;
    uint32_t last_trigger_ms;
    OwlDht11Stats stats;
} OwlDht11;

int OwlDht11Init(OwlDht11 *dev, const OwlDht11Hal *hal,
                 uint32_t boot_id, uint32_t min_interval_ms);
/*
 * Overrides the minimum logic-0 high-pulse width (default 16 us).
 * Only verified polling HALs with measured edge-capture lag (e.g. Hi3861
 * LOS_GetCpuCycle using OWL_DHT11_HI3861_ZERO_MIN_US = 10 us) should lower it.
 * Returns 0 on success, -1 if dev is NULL or min_us is outside [10, 40] us.
 */
int OwlDht11SetBitZeroMinUs(OwlDht11 *dev, uint32_t min_us);

OwlDht11Status OwlDht11DecodePulses(const uint32_t high_us[40], uint8_t out_raw[5]);
OwlDht11Status OwlDht11DecodePulsesWithMin(const uint32_t high_us[40],
                                           uint32_t zero_min_us,
                                           uint8_t out_raw[5]);
OwlDht11Status OwlDht11DecodeFrame(const uint8_t raw[5], OwlDht11Reading *out);

/*
 * Performs one bounded DHT11 transaction when min_interval_ms has elapsed.
 * - OWL_DHT11_NOT_READY: no new event (seq/stats/outputs untouched); callers
 *   MUST check status before reading outputs or recording history.
 * - All other failures (including NULL dev / invalid HAL): temp_out, rh_out,
 *   and raw_out (when non-NULL) are explicitly initialized with OWL_INVALID.
 */
OwlDht11Status OwlDht11Read(OwlDht11 *dev,
                            uint32_t t_mono_ms,
                            OwlSample *temp_out,
                            OwlSample *rh_out,
                            OwlDht11Reading *raw_out);

#ifdef __cplusplus
}
#endif

#endif /* OWL_DHT11_H */
