import { afterEach, describe, expect, it, vi } from 'vitest'
import {
  createMockEnvironmentStream,
  generateMockEnvMessages,
} from '../src/api/mockEnvironment.js'

describe('mock environment messages', () => {
  it('emits deterministic samples in sequence and time order', () => {
    const messages = generateMockEnvMessages({ toMs: 2000 })

    expect(messages.map((message) => message.kind)).toEqual([
      'air_temperature',
      'humidity',
      'illuminance',
      'illuminance',
      'illuminance',
    ])
    expect(messages.map((message) => message.seq)).toEqual([0, 1, 2, 3, 4])
    expect(messages.map((message) => message.t_mono_ms)).toEqual([
      0, 0, 0, 1000, 2000,
    ])

    for (const message of messages) {
      expect(message.schema).toBe('ts/v1/env')
      expect(message.device).toBe('bearpi-sim-01')
      expect(message.boot_id).toBe('sim-boot-01')
      expect(message.flags).toBe(0)
      expect(Number.isInteger(message.value)).toBe(true)
    }
    expect(messages[0]).toMatchObject({
      kind: 'air_temperature',
      unit: 'centi_celsius',
    })
    expect(messages[1]).toMatchObject({
      kind: 'humidity',
      unit: 'percent_rh',
    })
    expect(messages[2]).toMatchObject({
      kind: 'illuminance',
      unit: 'lux',
    })
  })

  it('marks invalid and stale samples with the env v1 flags', () => {
    const messages = generateMockEnvMessages({ toMs: 51000 })
    const sampleAt = (kind, t) =>
      messages.find(
        (message) => message.kind === kind && message.t_mono_ms === t,
      )

    expect(sampleAt('air_temperature', 15000)).toMatchObject({
      flags: 1,
      value: 0,
    })
    expect(sampleAt('humidity', 15000)).toMatchObject({ flags: 1, value: 0 })
    expect(sampleAt('illuminance', 7000)).toMatchObject({ flags: 1, value: 0 })

    const staleTemperature = sampleAt('air_temperature', 51000)
    const previousValidTemperature = sampleAt('air_temperature', 48000)
    expect(staleTemperature.flags).toBe(2)
    expect(previousValidTemperature.flags).toBe(0)
    expect(staleTemperature.value).toBe(previousValidTemperature.value)

    const staleIlluminance = sampleAt('illuminance', 19000)
    const previousValidIlluminance = sampleAt('illuminance', 18000)
    expect(staleIlluminance.flags).toBe(2)
    expect(previousValidIlluminance.flags).toBe(0)
    expect(staleIlluminance.value).toBe(previousValidIlluminance.value)
  })

  afterEach(() => {
    vi.useRealTimers()
  })

  it('emits live updates after the initial prefill and stops cleanly', () => {
    vi.useFakeTimers()
    const stream = createMockEnvironmentStream({
      prefillMs: 0,
      tickMs: 1000,
    })
    expect(stream.initialMessages).toHaveLength(3)

    const batches = []
    const unsubscribe = stream.subscribe((batch) => batches.push(batch))
    stream.start()

    vi.advanceTimersByTime(1000)
    expect(batches).toHaveLength(1)
    expect(batches[0][0]).toMatchObject({
      kind: 'illuminance',
      seq: 3,
      t_mono_ms: 1000,
    })

    vi.advanceTimersByTime(2000)
    expect(batches).toHaveLength(3)
    expect(batches[1][0]).toMatchObject({
      kind: 'illuminance',
      seq: 4,
      t_mono_ms: 2000,
    })
    expect(batches[2].map((message) => message.kind)).toEqual([
      'air_temperature',
      'humidity',
      'illuminance',
    ])
    expect(batches[2].map((message) => message.seq)).toEqual([5, 6, 7])

    stream.stop()
    unsubscribe()
    vi.advanceTimersByTime(5000)
    expect(batches).toHaveLength(3)
  })
})
