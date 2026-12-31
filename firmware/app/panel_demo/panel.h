#ifndef OWL_PANEL_H
#define OWL_PANEL_H

#include "input_task.h"
#include "air_handoff.h"
#include "kalman_temp.h"
#include "input_dispatch.h"
#include "ssd1309.h"

#define OWL_COLUMNS 100
#define OWL_PERIOD_MS 3000u

typedef struct {
    uint8_t low, high; /* plot heights 1..31, zero means missing */
    bool gap;
} OwlBand;

typedef struct {
    OwlBand channel[3][OWL_COLUMNS];
    unsigned head, samples, light_head, light_samples;
} OwlPlot;

typedef struct {
    OwlPlot plots[4];
    OwlAirHandoff handoff;
    OwlKalmanTemp filter;
    bool simulated, valid[3], dirty;
    OwlSignalResult air, light;
    int values[3];
    OwlOledRequest view;
    OwlInputAction notice;
    OwlMapLayer layer;
    uint32_t notice_ms, seq;
} OwlPanel;

bool OwlPanelInit(OwlPanel *p);
bool OwlPanelInitSensor(OwlPanel *p, uint32_t boot);
bool OwlPanelFeed(OwlPanel *p, OwlSample temp, OwlSample rh, uint32_t now);
bool OwlPanelMissing(OwlPanel *p, uint32_t slot, uint32_t now);
void OwlPanelRecordLight(OwlPanel *p, OwlSignalResult result, uint32_t skipped);
bool OwlPanelNeedsRefresh(OwlPanel *p, uint32_t now);
void OwlPanelSample(OwlPanel *p, uint32_t now);
void OwlPanelEvent(OwlPanel *p, OwlInputEvent event);
void OwlPanelRender(const OwlPanel *p, uint32_t now, uint8_t *frame);
#endif
