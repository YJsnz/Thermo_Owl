import { describe, expect, it } from 'vitest'
import {
  appendEnvironmentMessages,
  createEnvironmentHistory,
  HISTORY_MAX_WINDOW_MS,
} from '../src/views/environment/environmentHistory.js'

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

describe('environment history', () => {
  it('deduplicates a retransmitted seq within the same boot session', () => {
    let history = createEnvironmentHistory()
    const first = envSample({ seq: 1, t_mono_ms: 3000 })
    const second = envSample({ seq: 2, t_mono_ms: 0 })

    history = appendEnvironmentMessages(history, [first])
    history = appendEnvironmentMessages(history, [first, second])
    history = appendEnvironmentMessages(history, [second])

    expect(history.messages.map((sample) => sample.seq)).toEqual([2, 1])
    expect(history.messages.map((sample) => sample.t_mono_ms)).toEqual([0, 3000])
  })

  it('starts a new session when boot_id changes', () => {
    let history = createEnvironmentHistory()
    history = appendEnvironmentMessages(history, [
      envSample({ seq: 1, boot_id: 'boot-1' }),
      envSample({ seq: 2, boot_id: 'boot-1', t_mono_ms: 3000 }),
    ])
    history = appendEnvironmentMessages(history, [
      envSample({ seq: 1, boot_id: 'boot-2', t_mono_ms: 0 }),
    ])

    expect(history.bootId).toBe('boot-2')
    expect(history.messages).toHaveLength(1)
    expect(history.messages[0].boot_id).toBe('boot-2')
  })

  it('prunes messages older than the configured maximum window', () => {
    let history = createEnvironmentHistory(5000)
    history = appendEnvironmentMessages(history, [
      envSample({ seq: 1, t_mono_ms: 0 }),
      envSample({ seq: 2, t_mono_ms: 4000 }),
      envSample({ seq: 3, t_mono_ms: 10000 }),
    ])

    expect(history.messages.map((sample) => sample.t_mono_ms)).toEqual([10000])
    expect(history.seqs.has(1)).toBe(false)
    expect(history.seqs.has(3)).toBe(true)
  })

  it('keeps two hours of raw history by default, including the exact boundary', () => {
    expect(HISTORY_MAX_WINDOW_MS).toBe(2 * 60 * 60 * 1000)
    expect(createEnvironmentHistory().maxWindowMs).toBe(HISTORY_MAX_WINDOW_MS)

    let history = createEnvironmentHistory()
    history = appendEnvironmentMessages(history, [
      envSample({ seq: 1, t_mono_ms: 0 }),
      envSample({ seq: 2, t_mono_ms: HISTORY_MAX_WINDOW_MS }),
    ])
    expect(history.messages.map((sample) => sample.t_mono_ms)).toEqual([
      0,
      HISTORY_MAX_WINDOW_MS,
    ])

    history = appendEnvironmentMessages(history, [
      envSample({ seq: 3, t_mono_ms: HISTORY_MAX_WINDOW_MS + 1000 }),
    ])
    expect(history.messages.map((sample) => sample.t_mono_ms)).toEqual([
      HISTORY_MAX_WINDOW_MS,
      HISTORY_MAX_WINDOW_MS + 1000,
    ])
  })
})
