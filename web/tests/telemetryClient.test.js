import { describe, expect, it, vi } from 'vitest'
import {
  buildApiUrl,
  createTelemetryStream,
  fetchEnv,
  fetchHealth,
} from '../src/api/telemetryClient.js'

describe('telemetryClient', () => {
  it('builds clean query URLs skipping empty values', () => {
    expect(buildApiUrl('/api/v1/env', { kind: 'air_temp', limit: 100, empty: '' }))
      .toBe('/api/v1/env?kind=air_temp&limit=100')
    expect(buildApiUrl('api/v1/health')).toBe('/api/v1/health')
  })

  it('returns JSON payload on HTTP 200 and throws on error status', async () => {
    const okFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ status: 'ok' }),
    })
    expect(await fetchHealth({ fetchImpl: okFetch })).toEqual({ status: 'ok' })

    const errFetch = vi.fn().mockResolvedValue({ ok: false, status: 503 })
    await expect(fetchEnv({}, { fetchImpl: errFetch })).rejects.toThrow('HTTP 503')
  })

  it('deduplicates events, tracks cursor, and replays missed items on reconnect', async () => {
    const sockets = []
    const wsFactory = () => {
      const sock = {
        onopen: null,
        onmessage: null,
        onerror: null,
        onclose: null,
        close: vi.fn(),
      }
      sockets.push(sock)
      return sock
    }
    const replayFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({
        items: [
          { event_id: 2, type: 'env' }, // duplicate
          { event_id: 3, type: 'point' }, // missed during disconnect
        ],
      }),
    })
    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      baseDelayMs: 5,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 2, type: 'env' }) })
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 2, type: 'env' }) })
    expect(events).toEqual([2])
    expect(stream.getCursor()).toBe(2)

    // Simulate drop & reconnect
    sockets[0].onclose()
    await new Promise((r) => setTimeout(r, 20))
    expect(sockets.length).toBe(2)
    sockets[1].onopen()
    await new Promise((r) => setTimeout(r, 10))
    expect(replayFetch).toHaveBeenCalledTimes(1)
    expect(events).toEqual([2, 3])
    expect(stream.getCursor()).toBe(3)
    expect(statuses).toContain('live')
    stream.stop()
  })
})
