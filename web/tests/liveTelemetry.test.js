import { describe, expect, it } from 'vitest'
import { workbenchStore } from '../src/stores/workbenchStore.js'

describe('liveTelemetry store routing', () => {
  it('routes env, os, and point events into separate bounded arrays', () => {
    workbenchStore.liveEnvEvents.splice(0)
    workbenchStore.liveOsEvents.splice(0)
    workbenchStore.livePointEvents.splice(0)
    const before = workbenchStore.liveEventCount

    workbenchStore.ingestTelemetryEvent({
      event_id: 1,
      message_type: 'env',
      payload: { kind: 'air_temp', value: 24.5, flags: 0 },
    })
    workbenchStore.ingestTelemetryEvent({
      event_id: 2,
      message_type: 'os',
      payload: { task: 'SensorTask', reason: 'done', start_ms: 10, finish_ms: 14 },
    })
    workbenchStore.ingestTelemetryEvent({
      event_id: 3,
      message_type: 'point',
      payload: { x_mm: 10, y_mm: 20, T_centi: 3150 },
    })

    expect(workbenchStore.liveEnvEvents).toHaveLength(1)
    expect(workbenchStore.liveOsEvents).toHaveLength(1)
    expect(workbenchStore.livePointEvents).toHaveLength(1)
    expect(workbenchStore.liveEventCount).toBe(before + 3)
    expect(workbenchStore.lastLiveEventAt).toMatch(/^\d{2}:\d{2}:\d{2}$/)
  })
})
