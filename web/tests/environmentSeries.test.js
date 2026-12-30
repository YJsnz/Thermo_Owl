import { describe, expect, it } from 'vitest'
import {
  buildEnvironmentSeries,
  collectQualityEvents,
  formatMonotonic,
  formatReading,
  isInvalidFlags,
  isStaleFlags,
  summarizeLatestByKind,
} from '../src/views/environment/environmentSeries.js'

function envSample(overrides = {}) {
  return {
    schema: 'ts/v1/env',
    device: 'dev-1',
    boot_id: 'boot-1',
    seq: 1,
    t_mono_ms: 0,
    kind: 'air_temperature',
    value: 2412,
    unit: 'centi_celsius',
    flags: 0,
    ...overrides,
  }
}

describe('environment series helpers', () => {
  it('distinguishes invalid, stale and valid flag combinations', () => {
    expect(isInvalidFlags(0)).toBe(false)
    expect(isStaleFlags(0)).toBe(false)
    expect(isInvalidFlags(1)).toBe(true)
    expect(isStaleFlags(1)).toBe(false)
    expect(isStaleFlags(2)).toBe(true)
    expect(isInvalidFlags(2)).toBe(false)
    expect(isInvalidFlags(3)).toBe(true)
    expect(isStaleFlags(3)).toBe(false)
  })

  it('formats raw fixed-point readings and legal zero readings', () => {
    expect(formatReading('air_temperature', 2412)).toBe('24.12')
    expect(formatReading('air_temperature', 0)).toBe('0.00')
    expect(formatReading('air_temperature', -500)).toBe('-5.00')
    expect(formatReading('humidity', 54)).toBe('54')
    expect(formatReading('illuminance', 320)).toBe('320')
  })

  it('formats monotonic timestamps as elapsed time', () => {
    expect(formatMonotonic(0)).toBe('0:00')
    expect(formatMonotonic(65000)).toBe('1:05')
    expect(formatMonotonic(3661000)).toBe('1:01:01')
    expect(formatMonotonic(-1)).toBe('—')
  })

  it('breaks the line for invalid points and marks stale points separately', () => {
    const samples = [
      envSample({ seq: 1, t_mono_ms: 0, value: 2412, flags: 0 }),
      envSample({ seq: 2, t_mono_ms: 3000, value: 0, flags: 0 }),
      envSample({ seq: 3, t_mono_ms: 6000, value: 0, flags: 1 }),
      envSample({ seq: 4, t_mono_ms: 9000, value: 2412, flags: 2 }),
    ]

    const series = buildEnvironmentSeries(samples, 'air_temperature', 10000)

    expect(series.lineData[0]).toEqual([0, 24.12])
    expect(series.lineData[1]).toEqual([3000, 0])
    expect(series.lineData[2]).toEqual([6000, null])
    expect(series.lineData[3]).toEqual([9000, null])
    expect(series.staleData).toEqual([[9000, 24.12]])
    expect(series.validMarkerData).toEqual([])
    expect(series.windowStart).toBe(0)
    expect(series.windowEnd).toBe(9000)
  })

  it('marks isolated valid samples, including legal zero, for visible markers', () => {
    const samples = [
      envSample({ seq: 1, t_mono_ms: 0, value: 0, flags: 1 }),
      envSample({ seq: 2, t_mono_ms: 3000, value: 0, flags: 0 }),
      envSample({ seq: 3, t_mono_ms: 6000, value: 0, flags: 1 }),
    ]

    const series = buildEnvironmentSeries(samples, 'air_temperature', 10000)

    expect(series.lineData).toEqual([
      [0, null],
      [3000, 0],
      [6000, null],
    ])
    expect(series.validMarkerData).toEqual([[3000, 0]])
    expect(series.staleData).toEqual([])
  })

  it('limits the series to the requested time window', () => {
    const samples = [
      envSample({ seq: 1, t_mono_ms: 0, value: 2412, flags: 0 }),
      envSample({ seq: 2, t_mono_ms: 3000, value: 0, flags: 0 }),
      envSample({ seq: 3, t_mono_ms: 6000, value: 0, flags: 1 }),
      envSample({ seq: 4, t_mono_ms: 9000, value: 2412, flags: 2 }),
    ]

    const series = buildEnvironmentSeries(samples, 'air_temperature', 3000)

    expect(series.lineData).toEqual([
      [6000, null],
      [9000, null],
    ])
    expect(series.staleData).toEqual([[9000, 24.12]])
    expect(series.validMarkerData).toEqual([])
    expect(series.windowStart).toBe(6000)
  })

  it('summarizes the latest value with its quality state', () => {
    const messages = [
      envSample({ seq: 1, t_mono_ms: 0 }),
      envSample({ seq: 2, t_mono_ms: 3000, flags: 2 }),
      envSample({
        seq: 3,
        t_mono_ms: 4000,
        kind: 'humidity',
        unit: 'percent_rh',
        value: 0,
        flags: 1,
      }),
      envSample({
        seq: 4,
        t_mono_ms: 5000,
        kind: 'illuminance',
        unit: 'lux',
        value: 0,
        flags: 0,
      }),
    ]

    const summary = summarizeLatestByKind(messages)
    expect(summary.air_temperature).toMatchObject({
      state: 'stale',
      rawValue: 2412,
      t_mono_ms: 3000,
    })
    expect(summary.humidity).toMatchObject({
      state: 'invalid',
      rawValue: null,
    })
    expect(summary.illuminance).toMatchObject({
      state: 'valid',
      rawValue: 0,
    })
  })

  it('returns the newest quality events first', () => {
    const messages = [
      envSample({ seq: 1, t_mono_ms: 0, flags: 1 }),
      envSample({ seq: 2, t_mono_ms: 3000, flags: 2 }),
      envSample({ seq: 3, t_mono_ms: 6000, flags: 0 }),
      envSample({ seq: 4, t_mono_ms: 9000, flags: 1 }),
    ]

    const events = collectQualityEvents(messages, 2)
    expect(events).toHaveLength(2)
    expect(events.map((event) => event.t_mono_ms)).toEqual([9000, 3000])
    expect(events.map((event) => event.status)).toEqual(['invalid', 'stale'])
    expect(events.map((event) => event.statusLabel)).toEqual(['缺测', '过期'])
  })
})
