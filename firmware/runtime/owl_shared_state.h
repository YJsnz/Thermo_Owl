/**
 * @file    owl_shared_state.h
 * @brief   九线程共享只读快照与 I2C 总线互斥（零动态分配）。
 */
#ifndef OWL_SHARED_STATE_H
#define OWL_SHARED_STATE_H

#include "thermo_owl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t seq;
    uint32_t ts_ms;
    int32_t  temp_mc;   /* 毫摄氏度，合法 0°C = 0 */
    uint32_t rh_permil; /* 相对湿度千分比 */
    uint32_t lux;       /* 照度 lux */
    uint8_t  valid;
} owl_sensor_snapshot_t;

typedef struct {
    uint32_t seq;
    uint32_t ts_ms;
    int32_t  filtered_temp_mc;
    int32_t  trend_mc_per_s;
    uint8_t  anomaly;
    uint8_t  valid;
} owl_algo_snapshot_t;

int  owl_shared_state_init(void);
void owl_shared_state_deinit(void);

int owl_shared_write_sensor(const owl_sensor_snapshot_t *snap);
int owl_shared_read_sensor(owl_sensor_snapshot_t *out);

int owl_shared_write_algo(const owl_algo_snapshot_t *snap);
int owl_shared_read_algo(owl_algo_snapshot_t *out);

int owl_shared_bus_lock(uint32_t timeout_ms);
int owl_shared_bus_unlock(void);

#ifdef __cplusplus
}
#endif
#endif /* OWL_SHARED_STATE_H */
