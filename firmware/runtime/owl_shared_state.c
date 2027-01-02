/**
 * @file    owl_shared_state.c
 * @brief   九线程共享快照与总线互斥实现。
 */
#include "owl_shared_state.h"
#include "osal.h"
#include <string.h>

static int g_inited = 0;
static osal_mutex_t *g_snap_lock = NULL;
static osal_mutex_t *g_bus_lock = NULL;
static owl_sensor_snapshot_t g_sensor;
static owl_algo_snapshot_t g_algo;
static owl_os_trace_snapshot_t g_os_trace;

int owl_shared_state_init(void)
{
    if (g_inited) return OWL_OK;
    g_snap_lock = osal_mutex_create();
    if (g_snap_lock == NULL) return OWL_ERR_NOMEM;
    g_bus_lock = osal_mutex_create();
    if (g_bus_lock == NULL) {
        osal_mutex_destroy(g_snap_lock);
        g_snap_lock = NULL;
        return OWL_ERR_NOMEM;
    }
    memset(&g_sensor, 0, sizeof(g_sensor));
    memset(&g_algo, 0, sizeof(g_algo));
    memset(&g_os_trace, 0, sizeof(g_os_trace));
    g_inited = 1;
    return OWL_OK;
}

void owl_shared_state_deinit(void)
{
    if (!g_inited) return;
    if (g_bus_lock != NULL) {
        osal_mutex_destroy(g_bus_lock);
        g_bus_lock = NULL;
    }
    if (g_snap_lock != NULL) {
        osal_mutex_destroy(g_snap_lock);
        g_snap_lock = NULL;
    }
    memset(&g_sensor, 0, sizeof(g_sensor));
    memset(&g_algo, 0, sizeof(g_algo));
    memset(&g_os_trace, 0, sizeof(g_os_trace));
    g_inited = 0;
}

int owl_shared_write_sensor(const owl_sensor_snapshot_t *snap)
{
    int rc;
    if (snap == NULL) return OWL_ERR_PARAM;
    if (!g_inited) return OWL_ERR_STATE;
    rc = osal_mutex_lock(g_snap_lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    g_sensor = *snap;
    (void)osal_mutex_unlock(g_snap_lock);
    return OWL_OK;
}

int owl_shared_read_sensor(owl_sensor_snapshot_t *out)
{
    int rc;
    if (out == NULL) return OWL_ERR_PARAM;
    if (!g_inited) return OWL_ERR_STATE;
    rc = osal_mutex_lock(g_snap_lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    *out = g_sensor;
    (void)osal_mutex_unlock(g_snap_lock);
    return OWL_OK;
}

int owl_shared_write_algo(const owl_algo_snapshot_t *snap)
{
    int rc;
    if (snap == NULL) return OWL_ERR_PARAM;
    if (!g_inited) return OWL_ERR_STATE;
    rc = osal_mutex_lock(g_snap_lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    g_algo = *snap;
    (void)osal_mutex_unlock(g_snap_lock);
    return OWL_OK;
}

int owl_shared_read_algo(owl_algo_snapshot_t *out)
{
    int rc;
    if (out == NULL) return OWL_ERR_PARAM;
    if (!g_inited) return OWL_ERR_STATE;
    rc = osal_mutex_lock(g_snap_lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    *out = g_algo;
    (void)osal_mutex_unlock(g_snap_lock);
    return OWL_OK;
}

int owl_shared_write_os_trace(const owl_os_trace_snapshot_t *trace)
{
    int rc;
    if (trace == NULL) return OWL_ERR_PARAM;
    if (!g_inited) return OWL_ERR_STATE;
    rc = osal_mutex_lock(g_snap_lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    g_os_trace = *trace;
    (void)osal_mutex_unlock(g_snap_lock);
    return OWL_OK;
}

int owl_shared_read_os_trace(owl_os_trace_snapshot_t *out)
{
    int rc;
    if (out == NULL) return OWL_ERR_PARAM;
    if (!g_inited) return OWL_ERR_STATE;
    rc = osal_mutex_lock(g_snap_lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    *out = g_os_trace;
    (void)osal_mutex_unlock(g_snap_lock);
    return OWL_OK;
}

int owl_shared_bus_lock(uint32_t timeout_ms)
{
    if (!g_inited) return OWL_ERR_STATE;
    return osal_mutex_lock(g_bus_lock, timeout_ms);
}

int owl_shared_bus_unlock(void)
{
    if (!g_inited) return OWL_ERR_STATE;
    return osal_mutex_unlock(g_bus_lock);
}
