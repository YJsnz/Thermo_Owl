#include <stdio.h>
#include "cmsis_os2.h"
#include "ohos_init.h"
#include "panel.h"
#include "oled_i2c.h"

#ifdef OWL_PANEL_DHT11
#include "panel_dht11.h"
static OwlDht11 device;
#define SOURCE_NAME "DHT"
#else
#define SOURCE_NAME "SIM"
#endif

#ifdef OWL_PANEL_LIGHT
#include "panel_light.h"
static OwlPanelLight light;
#endif
static OwlPanel panel;
static OwlSsd1309 oled;
static uint8_t frame[OWL_SSD1309_BYTES];
static osMessageQueueId_t requests;
static uint32_t hz, epoch;

/* Extend differences rather than multiplying a wrapped tick counter. */
typedef struct {
    uint32_t last, ms, remainder;
} Clock;

static uint32_t Now(Clock *c)
{
    uint32_t tick = osKernelGetTickCount();
    uint64_t elapsed = (uint64_t)(tick - c->last) * 1000u + c->remainder;
    c->last = tick;
    c->ms += (uint32_t)(elapsed / hz);
    c->remainder = (uint32_t)(elapsed % hz);
    return c->ms;
}

static bool Wait(uint32_t ms)
{
    return osDelay((uint32_t)(((uint64_t)ms * hz + 999) / 1000)) == osOK;
}

static bool QueueView(void *context, OwlOledRequest view, bool need_cal)
{
    OwlInputEvent e = {.action = need_cal ? OWL_NEED_CALIBRATION : OWL_OLED_REQUEST,
                       .oled = view, .time_ms = *(uint32_t *)context};
    return osMessageQueuePut(requests, &e, 0, 0) == osOK;
}

static bool QueueLayer(void *context, OwlMapLayer layer)
{
    OwlInputEvent e = {.action = OWL_TFT_REQUEST, .layer = layer,
                       .time_ms = *(uint32_t *)context};
    return osMessageQueuePut(requests, &e, 0, 0) == osOK;
}

static void Keys(void *arg)
{
    (void)arg;
    Clock clock = {.last = epoch};
    OwlInputDispatch keys;
    OwlDispatchInit(&keys);
    uint32_t now;
    const OwlInputPorts ports = {.ctx = &now, .oled = QueueView, .tft = QueueLayer};
    for (;;) {
        unsigned mask = 0;
        bool ok = OwlButtonsRead(&mask) == 0;
        /* This build has no calibration and no actuator interface. */
        now = Now(&clock);
        OwlDispatchPoll(&keys, &ports, now, ok, mask, (OwlScanSnapshot){0});
        if (!Wait(OWL_INPUT_POLL_MS)) return;
    }
}

static bool StartOled(void)
{
#if OWL_OLED_EXTERNAL_RESET
    if (OwlOledResetLevel(0) || !Wait(10) || OwlOledResetLevel(1) || !Wait(20)) return false;
#else
    if (!Wait(50)) return false;
#endif
    return OwlSsd1309Init(&oled, OwlOledBusWrite, NULL) == 0;
}

static void Dashboard(void *arg)
{
    (void)arg;
    Clock clock = {.last = epoch};
    bool ready = false;
    uint32_t sample_ms = 0, retry_ms = 0;
    for (;;) {
        uint32_t now = Now(&clock);
        OwlInputEvent e;
        for (unsigned n = 0; n < 8 && osMessageQueueGet(requests, &e, NULL, 0) == osOK; ++n) {
            OwlPanelEvent(&panel, e);
            printf("[panel] action=%u page=%u window=%u layer=%u\n",
                   (unsigned)e.action, (unsigned)panel.view.page,
                   (unsigned)panel.view.window_seconds, (unsigned)panel.layer);
        }
#ifdef OWL_PANEL_LIGHT
        /* This task owns both OLED and BH1750 transactions. No conversion wait. */
        if (OwlPanelLightPoll(&light, &panel, now))
            printf("[panel] lux=%d flags=%u change=%d\n", (int)panel.light.sample.value,
                   (unsigned)panel.light.sample.flags, (int)panel.light.change);
#endif
        if (now - sample_ms <= INT32_MAX) {
#ifdef OWL_PANEL_DHT11
            /* One read per scheduled slot. A delayed previous transaction may
             * still be rate-limited. Settle the missed deadline only once. */
            if (!OwlPanelReadDht11(&panel, &device, now))
                OwlPanelMissing(&panel, now, now);
#else
            OwlPanelSample(&panel, now);
#endif
            sample_ms += ((now - sample_ms) / OWL_PERIOD_MS + 1) * OWL_PERIOD_MS;
            printf("[panel] " SOURCE_NAME " seq=%u raw=%d flags=%u change=%d\n",
                   (unsigned)panel.air.sample.seq, (int)panel.air.sample.value,
                   (unsigned)panel.air.sample.flags, (int)panel.air.change);
        }
        if (!ready && now - retry_ms <= INT32_MAX) {
            ready = StartOled();
            panel.dirty = true;
            if (!ready) {
                retry_ms = now + 3000;
                printf("[panel] OLED init failed\n");
            }
        }
        if (ready && OwlPanelNeedsRefresh(&panel, now)) {
            OwlPanelRender(&panel, now, frame);
            if (OwlSsd1309Refresh(&oled, frame) != 0) {
                ready = false;
                retry_ms = now + 3000;
                printf("[panel] OLED refresh failed\n");
            } else {
                panel.dirty = false;
            }
        }
        if (!Wait(20)) return;
    }
}

static bool InitSource(void)
{
#ifdef OWL_PANEL_DHT11
    OwlDht11Hal hal = {0};
    uint32_t boot = 0;
    if (!OwlPanelDht11Platform(&hal, &boot) || !boot ||
        OwlDht11Init(&device, &hal, boot, 0) || !OwlPanelInitSensor(&panel, boot)) return false;
#ifdef OWL_PANEL_LIGHT
    OwlBh1750Hal bus = {0};
    uint8_t address = OWL_BH1750_ADDR_LOW;
    if (!OwlPanelLightPlatform(&bus, &address) ||
        !OwlPanelLightInit(&light, &panel, &bus, address, 0)) {
        light = (OwlPanelLight){0};
        printf("[panel] light unavailable, continuing with DHT11\n");
    }
#endif
    return true;
#else
    return OwlPanelInit(&panel);
#endif
}

static void StartPanel(void)
{
    hz = osKernelGetTickFreq();
    /* Bus init owns GpioInit. Repeating it may reset the I2C pin mux. */
    if (hz < 100 || OwlOledBusInit() || OwlButtonsConfigure() || !InitSource()) {
        printf("[panel] check clock, I2C, GPIO and source\n");
        return;
    }
    requests = osMessageQueueNew(8, sizeof(OwlInputEvent), NULL);
    if (!requests) {
        printf("[panel] cannot create queue\n");
        return;
    }
    const osThreadAttr_t keys = {
        .name = "owl_keys", .stack_size = 3072, .priority = osPriorityAboveNormal
    };
    const osThreadAttr_t screen = {
        .name = "owl_screen", .stack_size = 6144, .priority = osPriorityNormal
    };
    epoch = osKernelGetTickCount();
    printf("[panel] BearPi " SOURCE_NAME ", F1/F2, no motion\n");
    if (!osThreadNew(Dashboard, NULL, &screen)) {
        printf("[panel] cannot create display task\n");
        return;
    }
    if (!osThreadNew(Keys, NULL, &keys)) printf("[panel] keys unavailable\n");
}

APP_FEATURE_INIT(StartPanel);
