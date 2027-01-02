import { afterEach, describe, expect, it, vi } from 'vitest'
import { workbenchStore } from '../src/stores/workbenchStore.js'
import { buildLiveEnvSeries } from '../src/views/environment/liveEnvTransform.js'
import { parseThermalScanState, createScanLifecycleController } from '../src/views/map/thermalScanHelpers.js'

afterEach(() => {
  workbenchStore.stopLiveTelemetry()
  vi.unstubAllGlobals()
  vi.restoreAllMocks()
})

describe('liveTelemetry store routing and bounds', () => {
  it('routes env, os, and point events and advances seq even after ring buffer is full', () => {
    workbenchStore.liveEnvEvents.splice(0)
    workbenchStore.liveOsEvents.splice(0)
    workbenchStore.livePointEvents.splice(0)
    workbenchStore.lastEventId = 0
    const envSeqBefore = workbenchStore.liveEnvSeq
    const osSeqBefore = workbenchStore.liveOsSeq

    for (let i = 0; i < 245; i += 1) {
      workbenchStore.ingestTelemetryEvent({
        event_id: i + 1,
        message_type: 'env',
        payload: { device: 'bearpi-01', boot_id: 'b1', kind: 'air_temperature', value: 2000 + i, unit: 'centi_celsius', flags: 0, t_mono_ms: i * 1000 },
      })
    }
    expect(workbenchStore.liveEnvEvents).toHaveLength(240)
    expect(workbenchStore.liveEnvSeq).toBe(envSeqBefore + 245)

    for (let i = 0; i < 125; i += 1) {
      workbenchStore.ingestTelemetryEvent({
        event_id: 245 + i + 1,
        message_type: 'os',
        payload: { task: 'sensor', reason: 'ok', start_ms: i, finish_ms: i + 1 },
      })
    }
    expect(workbenchStore.liveOsEvents).toHaveLength(120)
    expect(workbenchStore.liveOsSeq).toBe(osSeqBefore + 125)
  })

  it('cancels pending startLiveTelemetry when stopLiveTelemetry is called during initSession', async () => {
    let resolveSession
    vi.stubGlobal(
      'fetch',
      vi.fn(() => new Promise((resolve) => { resolveSession = resolve })),
    )
    const wsCtor = vi.fn()
    vi.stubGlobal('WebSocket', wsCtor)

    const p1 = workbenchStore.startLiveTelemetry()
    const p2 = workbenchStore.startLiveTelemetry() // concurrent call must be ignored
    workbenchStore.stopLiveTelemetry()

    resolveSession({ ok: true, status: 200, json: async () => ({ token: 't' }) })
    await Promise.all([p1, p2])

    expect(wsCtor).not.toHaveBeenCalled()
    expect(workbenchStore.streamStatus).toBe('idle')
  })

  it('deduplicates replayed event_id across stop/start cycles using lastEventId', () => {
    workbenchStore.liveEnvEvents.splice(0)
    workbenchStore.lastEventId = 0
    workbenchStore.ingestTelemetryEvent({
      event_id: 100,
      message_type: 'env',
      payload: { device: 'bearpi-01', boot_id: 'b1', kind: 'air_temperature', value: 2300, unit: 'centi_celsius', flags: 0, t_mono_ms: 1000 },
    })
    workbenchStore.ingestTelemetryEvent({
      event_id: 100,
      message_type: 'env',
      payload: { device: 'bearpi-01', boot_id: 'b1', kind: 'air_temperature', value: 2300, unit: 'centi_celsius', flags: 0, t_mono_ms: 1000 },
    })
    workbenchStore.ingestTelemetryEvent({
      event_id: 99,
      message_type: 'env',
      payload: { device: 'bearpi-01', boot_id: 'b1', kind: 'air_temperature', value: 2200, unit: 'centi_celsius', flags: 0, t_mono_ms: 500 },
    })
    expect(workbenchStore.lastEventId).toBe(100)
    expect(workbenchStore.liveEnvEvents).toHaveLength(1)
  })
})

describe('buildLiveEnvSeries contract semantics', () => {
  it('converts centi_celsius, preserves legal 0 C, isolates devices, and never revives after INVALID/STALE', () => {
    const events = [
      // Foreign device must be filtered out when anchor is bearpi-01
      { event_id: 1, message_type: 'env', payload: { device: 'other-node', boot_id: 'b9', t_mono_ms: 500, kind: 'air_temperature', value: 9999, unit: 'centi_celsius', flags: 0 } },
      { event_id: 2, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 1000, kind: 'air_temperature', value: 2350, unit: 'centi_celsius', flags: 0 } },
      { event_id: 3, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 3000, kind: 'air_temperature', value: 0, unit: 'centi_celsius', flags: 0 } },
      { event_id: 4, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 5000, kind: 'air_temperature', value: 0, unit: 'centi_celsius', flags: 1 } },
      // Humidity event must NOT emit a temperature point or revive previous temperature
      { event_id: 5, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 6000, kind: 'humidity', value: 50, unit: 'percent_rh', flags: 0 } },
      { event_id: 6, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 7000, kind: 'air_temperature', value: 2000, unit: 'centi_celsius', flags: 2 } },
      { event_id: 7, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 7500, kind: 'illuminance', value: 120, unit: 'lux', flags: 0 } },
    ]

    const res = buildLiveEnvSeries(events)
    expect(res.device).toBe('bearpi-01')
    expect(res.bootId).toBe('b1')
    expect(res.series).toHaveLength(4)

    expect(res.series[0]).toMatchObject({ t: 0, temp: 23.5, missing: false, quality: 'ok' })
    expect(res.series[1]).toMatchObject({ t: 2, temp: 0, missing: false, quality: 'ok' })
    expect(res.series[2]).toMatchObject({ t: 4, temp: null, missing: true, quality: 'invalid', label: 'INVALID' })
    expect(res.series[3]).toMatchObject({ t: 6, temp: null, missing: true, stale: true, quality: 'stale', label: 'STALE' })

    expect(res.latestTemp).toBeNull()
    expect(res.latestTempQuality).toBe('stale')
    expect(res.latestHumidity).toBe(50)
    expect(res.latestLux).toBe(120)
  })

  it('keeps independent latest RH and lux updated even after temperature events', () => {
    const events = [
      { event_id: 1, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 1000, kind: 'humidity', value: 50, unit: 'percent_rh', flags: 0 } },
      { event_id: 2, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 2000, kind: 'air_temperature', value: 2400, unit: 'centi_celsius', flags: 0 } },
      { event_id: 3, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 3000, kind: 'humidity', value: 70, unit: 'percent_rh', flags: 0 } },
      { event_id: 4, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'b1', t_mono_ms: 4000, kind: 'illuminance', value: 120, unit: 'lux', flags: 0 } },
    ]
    const res = buildLiveEnvSeries(events)
    expect(res.latestHumidity).toBe(70)
    expect(res.latestLux).toBe(120)
    expect(res.latestTemp).toBe(24)
  })

  it('does not switch back to an older boot on late out-of-order packets', () => {
    const events = [
      { event_id: 1, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'old-boot', t_mono_ms: 1000, kind: 'air_temperature', value: 2100, unit: 'centi_celsius', flags: 0 } },
      { event_id: 2, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'new-boot', t_mono_ms: 1000, kind: 'air_temperature', value: 2500, unit: 'centi_celsius', flags: 0 } },
      { event_id: 3, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'old-boot', t_mono_ms: 2000, kind: 'air_temperature', value: 2150, unit: 'centi_celsius', flags: 0 } },
    ]
    const res = buildLiveEnvSeries(events)
    expect(res.bootId).toBe('new-boot')
    expect(res.latestTemp).toBe(25)
    expect(res.series).toHaveLength(1)
  })

  it('stays locked to new-boot even after old-boot is evicted from the 240-event ring buffer', () => {
    workbenchStore.liveEnvEvents.splice(0)
    workbenchStore.lastEventId = 0
    workbenchStore.bootFirstSeen.clear()
    workbenchStore.ingestTelemetryEvent({ event_id: 1, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'old-boot', t_mono_ms: 1000, kind: 'air_temperature', value: 2100, unit: 'centi_celsius', flags: 0 } })
    for (let id = 2; id <= 241; id += 1) {
      workbenchStore.ingestTelemetryEvent({ event_id: id, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'new-boot', t_mono_ms: id * 1000, kind: 'air_temperature', value: 2500, unit: 'centi_celsius', flags: 0 } })
    }
    // Late old-boot packet arrives after id=1 was evicted from the 240-slot ring
    workbenchStore.ingestTelemetryEvent({ event_id: 242, message_type: 'env', payload: { device: 'bearpi-01', boot_id: 'old-boot', t_mono_ms: 2000, kind: 'air_temperature', value: 2150, unit: 'centi_celsius', flags: 0 } })

    const res = buildLiveEnvSeries(workbenchStore.liveEnvEvents, 120, workbenchStore.bootFirstSeen)
    expect(res.bootId).toBe('new-boot')
    expect(res.latestTemp).toBe(25)
  })
})

describe('parseThermalScanState', () => {
  it('uses explicit done/total instead of pre-allocated points array length', () => {
    const parsed = parseThermalScanState({
      running: true,
      done: 1,
      total: 49,
      points: new Array(49).fill(null),
    })
    expect(parsed).toEqual({ phase: 'running', done: 1, total: 49, error: null })
  })

  it('distinguishes partial, completed, cancelled, failed, and idle terminal states', () => {
    expect(parseThermalScanState({ running: false, status: 'partial', done: 49, total: 49 }).phase).toBe('partial')
    expect(parseThermalScanState({ running: false, status: 'completed', done: 49, total: 49 }).phase).toBe('completed')
    expect(parseThermalScanState({ running: false, status: 'cancelled', done: 12, total: 49 }).phase).toBe('cancelled')
    expect(parseThermalScanState({ running: false, status: 'failed', done: 5, total: 49, error: 'timeout' }).phase).toBe('failed')
    expect(parseThermalScanState({ running: false, done: 0, total: 49 }).phase).toBe('idle')
  })
})

describe('createScanLifecycleController', () => {
  it('blocks new start B while compensating STOP for cancelled start A is still in flight', async () => {
    let phase = 'IDLE'
    let resolveStartA
    let resolveStopA
    const startApi = vi.fn(() => new Promise((r) => { resolveStartA = r }))
    const stopApi = vi.fn(() => new Promise((r) => { resolveStopA = r }))
    const ctrl = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi,
      stopApi,
    })

    const startAPromise = ctrl.start({ rows: 7 })
    expect(phase).toBe('STARTING')

    const stopPromise = ctrl.stop()
    expect(phase).toBe('STOPPING')

    resolveStartA({ ok: true })
    await Promise.resolve()
    await Promise.resolve()
    expect(stopApi).toHaveBeenCalledTimes(1)
    expect(phase).toBe('STOPPING')

    // B must be refused while A's compensating STOP is awaiting confirmation
    const bRes = await ctrl.start({ rows: 7 })
    expect(bRes.ok).toBe(false)
    expect(bRes.reason).toBe('busy')
    expect(startApi).toHaveBeenCalledTimes(1)

    resolveStopA({ stop_requested: true, device_confirmed: true })
    await Promise.all([startAPromise, stopPromise])
    expect(phase).toBe('IDLE')
  })

  it('requires device_confirmed === true on STOP response and locks UNKNOWN otherwise', async () => {
    let phase = 'RUNNING'
    const ctrl = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi: vi.fn(),
      stopApi: vi.fn(() => Promise.resolve({ stop_requested: true, device_confirmed: false, delivery: 'not_connected' })),
    })
    const stopRes = await ctrl.stop()
    expect(stopRes.ok).toBe(false)
    expect(stopRes.reason).toBe('unconfirmed')
    expect(phase).toBe('UNKNOWN')
    const startRes = await ctrl.start({})
    expect(startRes.ok).toBe(false)
    expect(startRes.reason).toBe('busy')
  })

  it('deduplicates concurrent stop() calls and transitions to IDLE only after confirmation', async () => {
    let phase = 'RUNNING'
    let resolveStop
    const stopApi = vi.fn(() => new Promise((r) => { resolveStop = r }))
    const ctrl = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi: vi.fn(),
      stopApi,
    })
    const p1 = ctrl.stop()
    const p2 = ctrl.stop()
    expect(stopApi).toHaveBeenCalledTimes(1)
    expect(p1).toBe(p2)
    expect(phase).toBe('STOPPING')
    resolveStop({ stop_requested: true, device_confirmed: true })
    await Promise.all([p1, p2])
    expect(phase).toBe('IDLE')
  })

  it('locks phase to UNKNOWN on start timeout/network error, but returns IDLE on 4xx rejection', async () => {
    let phase = 'IDLE'
    const ctrlTimeout = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi: vi.fn(() => Promise.reject(new Error('timeout'))),
      stopApi: vi.fn(),
    })
    const rTimeout = await ctrlTimeout.start({})
    expect(rTimeout.ok).toBe(false)
    expect(phase).toBe('UNKNOWN')

    phase = 'IDLE'
    const err422 = Object.assign(new Error('invalid'), { status: 422 })
    const ctrl4xx = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi: vi.fn(() => Promise.reject(err422)),
      stopApi: vi.fn(),
    })
    const r4xx = await ctrl4xx.start({})
    expect(r4xx.ok).toBe(false)
    expect(phase).toBe('IDLE')
  })

  it('keeps phase STOPPING on repeated STOP clicks while start A is still in flight', async () => {
    let phase = 'IDLE'
    let resolveStartA
    let resolveStopA
    const startApi = vi.fn(() => new Promise((r) => { resolveStartA = r }))
    const stopApi = vi.fn(() => new Promise((r) => { resolveStopA = r }))
    const ctrl = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi,
      stopApi,
    })

    const pStartA = ctrl.start({ rows: 7 })
    const pStop1 = ctrl.stop()
    const pStop2 = ctrl.stop()
    expect(pStop1).toBe(pStop2)
    expect(phase).toBe('STOPPING')
    expect(stopApi).toHaveBeenCalledTimes(0)

    const bRes = await ctrl.start({ rows: 7 })
    expect(bRes.ok).toBe(false)
    expect(bRes.reason).toBe('busy')

    resolveStartA({ ok: true })
    await Promise.resolve()
    await Promise.resolve()
    expect(stopApi).toHaveBeenCalledTimes(1)
    expect(phase).toBe('STOPPING')

    resolveStopA({ stop_requested: true, device_confirmed: true })
    await Promise.all([pStartA, pStop1, pStop2])
    expect(phase).toBe('IDLE')
  })

  it('does not clear UNKNOWN from syncPhaseFromBackend without explicit device_stop_confirmed', () => {
    let phase = 'UNKNOWN'
    const ctrl = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi: vi.fn(),
      stopApi: vi.fn(),
    })

    ctrl.syncPhaseFromBackend({ status: 'cancelled', running: false })
    expect(phase).toBe('UNKNOWN')

    ctrl.syncPhaseFromBackend({ status: 'cancelled', running: false }, { device_stop_confirmed: true, sync_uncertain: true })
    expect(phase).toBe('UNKNOWN')

    ctrl.syncPhaseFromBackend({ status: 'cancelled', running: false }, { device_stop_confirmed: true, sync_uncertain: false })
    expect(phase).toBe('IDLE')
  })

  it('keeps UNKNOWN locked when offline and blocks start before mode branch', async () => {
    let phase = 'UNKNOWN'
    const startApi = vi.fn()
    const stopApi = vi.fn(() => Promise.resolve({ stop_requested: true, device_confirmed: false, delivery: 'not_connected' }))
    const ctrl = createScanLifecycleController({
      getPhase: () => phase,
      setPhase: (p) => { phase = p },
      startApi,
      stopApi,
    })

    // Offline retry: start must remain locked and unconfirmed stop keeps UNKNOWN
    const startRes = await ctrl.start({ rows: 7 })
    expect(startRes).toEqual({ ok: false, reason: 'busy', phase: 'UNKNOWN' })
    expect(startApi).not.toHaveBeenCalled()

    const stopRes = await ctrl.stop()
    expect(stopRes.ok).toBe(false)
    expect(phase).toBe('UNKNOWN')

    // Only explicit terminal scan + device_stop_confirmed clears UNKNOWN
    ctrl.syncPhaseFromBackend({ status: 'idle', running: false }, { device_stop_confirmed: false })
    expect(phase).toBe('UNKNOWN')
    ctrl.syncPhaseFromBackend({ status: 'idle', running: false }, { device_stop_confirmed: true, sync_uncertain: false })
    expect(phase).toBe('IDLE')
  })
})
