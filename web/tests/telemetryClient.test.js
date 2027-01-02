import { describe, expect, it, vi } from 'vitest'
import {
  buildApiUrl,
  createTelemetryStream,
  fetchEnv,
  fetchHealth,
  fetchReplay,
} from '../src/api/telemetryClient.js'

function makeWsHarness() {
  const sockets = []
  const urls = []
  const wsFactory = (url) => {
    urls.push(url)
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
  return { sockets, urls, wsFactory }
}

describe('telemetryClient', () => {
  it('builds clean query URLs skipping empty values', () => {
    expect(buildApiUrl('/api/v1/env', { kind: 'air_temp', limit: 100, empty: '' }))
      .toBe('/api/v1/env?kind=air_temp&limit=100')
    expect(buildApiUrl('api/v1/health')).toBe('/api/v1/health')
  })

  it('uses /api/v1/events for cursor replay requests', async () => {
    const okFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ items: [], next_cursor: 10 }),
    })
    await fetchReplay(10, 200, { fetchImpl: okFetch })
    expect(okFetch.mock.calls[0][0]).toBe('/api/v1/events?after_id=10&limit=200')
  })

  it('returns JSON payload on HTTP 200 and throws on error status', async () => {
    const okFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ ok: true }),
    })
    expect(await fetchHealth({ fetchImpl: okFetch })).toEqual({ ok: true })

    const errFetch = vi.fn().mockResolvedValue({ ok: false, status: 503 })
    await expect(fetchEnv({}, { fetchImpl: errFetch })).rejects.toThrow('HTTP 503')
  })

  it('deduplicates events, tracks cursor, and replays missed items on reconnect', async () => {
    const { sockets, urls, wsFactory } = makeWsHarness()
    const replayFetch = vi.fn()
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [], next_cursor: 0 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({
          items: [
            { event_id: 2, type: 'env' }, // duplicate
            { event_id: 3, type: 'point' }, // missed during disconnect
          ],
          next_cursor: 3,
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
    await new Promise((r) => setTimeout(r, 10))
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 2, type: 'env' }) })
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 2, type: 'env' }) })
    expect(events).toEqual([2])
    expect(stream.getCursor()).toBe(2)

    // Simulate drop & reconnect
    sockets[0].onclose()
    await new Promise((r) => setTimeout(r, 20))
    expect(sockets.length).toBe(2)
    expect(urls[1]).toContain('after_id=2')
    sockets[1].onopen()
    await new Promise((r) => setTimeout(r, 10))
    expect(replayFetch).toHaveBeenCalledTimes(2)
    expect(replayFetch.mock.calls[0][0]).toBe('/api/v1/events?after_id=0&limit=200')
    expect(events).toEqual([2, 3])
    expect(stream.getCursor()).toBe(3)
    expect(statuses).toContain('live')
    stream.stop()
  })

  it('paginates >200 event gaps and merges buffered live frames in ascending order', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const makeRange = (start, end) =>
      Array.from({ length: end - start + 1 }, (_, i) => ({ event_id: start + i, type: 'env' }))

    const replayFetch = vi.fn()
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: makeRange(11, 210), next_cursor: 210 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: makeRange(211, 410), next_cursor: 410 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: makeRange(411, 500), next_cursor: 500 }),
      })

    const events = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      onEvent: (e) => events.push(e.event_id),
    })

    stream.start()
    sockets[0].onopen()
    // Live event 500 arrives while replay is still in flight
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 500, type: 'env' }) })
    await new Promise((r) => setTimeout(r, 30))

    expect(replayFetch).toHaveBeenCalledTimes(3)
    expect(events).toHaveLength(490)
    expect(events[0]).toBe(11)
    expect(events[489]).toBe(500)
    expect(stream.getCursor()).toBe(500)
    stream.stop()
  })

  it('cancels in-flight replay delivery after stop()', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    let resolveFetch = null
    const replayFetch = vi.fn().mockImplementation(
      () => new Promise((resolve) => { resolveFetch = resolve }),
    )
    const events = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      onEvent: (e) => events.push(e.event_id),
    })

    stream.start()
    sockets[0].onopen()
    stream.stop()
    resolveFetch({
      ok: true,
      json: async () => ({ items: [{ event_id: 11 }], next_cursor: 11 }),
    })
    await new Promise((r) => setTimeout(r, 20))
    expect(events).toEqual([])
  })

  it('ignores stale socket callbacks after repeated start()', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const emptyFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ items: [], next_cursor: 0 }),
    })
    const events = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: emptyFetch,
      onEvent: (e) => events.push(e.event_id),
    })

    stream.start()
    stream.start()
    expect(sockets).toHaveLength(2)
    expect(sockets[0].close).toHaveBeenCalledTimes(1)

    sockets[0].onopen()
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 99 }) })
    expect(events).toEqual([])

    sockets[1].onopen()
    await new Promise((r) => setTimeout(r, 10))
    sockets[1].onmessage({ data: JSON.stringify({ event_id: 100 }) })
    expect(events).toEqual([100])
    stream.stop()
  })

  it('auto-retries replay after HTTP 500 while WS stays open and recovers buffered events', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const replayFetch = vi.fn()
      .mockResolvedValueOnce({ ok: false, status: 500 })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 11 }, { event_id: 12 }], next_cursor: 12 }),
      })
    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      baseDelayMs: 5,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 11 }) })
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 12 }) })
    await new Promise((r) => setTimeout(r, 40))
    expect(replayFetch.mock.calls.length).toBeGreaterThanOrEqual(2)
    expect(statuses).toContain('degraded')
    expect(statuses[statuses.length - 1]).toBe('live')
    expect(events).toEqual([11, 12])
    expect(stream.getCursor()).toBe(12)
    stream.stop()
  })

  it('continues from verified cursor after maxReplayPages truncation and reaches live', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const replayFetch = vi.fn()
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 11 }, { event_id: 12 }], next_cursor: 12 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 13 }, { event_id: 14 }], next_cursor: 14 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 15 }, { event_id: 16 }], next_cursor: 16 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [], next_cursor: 16 }),
      })
    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      pageLimit: 2,
      maxReplayPages: 2,
      baseDelayMs: 5,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 16 }) })
    await new Promise((r) => setTimeout(r, 45))
    expect(events).toEqual([11, 12, 13, 14, 15, 16])
    expect(stream.getCursor()).toBe(16)
    expect(statuses).toContain('degraded')
    expect(statuses[statuses.length - 1]).toBe('live')
    stream.stop()
  })

  it('marks stream degraded and preserves cursor when replay fails', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const replayFetch = vi.fn().mockResolvedValue({ ok: false, status: 500 })
    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      baseDelayMs: 200,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 50 }) })
    await new Promise((r) => setTimeout(r, 20))
    // Live event arriving after failed replay must NOT jump cursor over 11..50 gap
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 51 }) })
    expect(events).toEqual([])
    expect(statuses).toContain('degraded')
    expect(stream.getCursor()).toBe(10)
    stream.stop()
  })

  it('keeps cursor at verified boundary when replay hits maxReplayPages', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const replayFetch = vi.fn()
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 11 }, { event_id: 12 }], next_cursor: 12 }),
      })
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 13 }, { event_id: 14 }], next_cursor: 14 }),
      })
    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      pageLimit: 2,
      maxReplayPages: 2,
      baseDelayMs: 200,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    sockets[0].onmessage({ data: JSON.stringify({ event_id: 100 }) })
    await new Promise((r) => setTimeout(r, 20))
    expect(events).toEqual([11, 12, 13, 14])
    expect(stream.getCursor()).toBe(14)
    expect(statuses).toContain('degraded')
    expect(statuses).not.toContain('live')
    stream.stop()
  })

  it('ignores stale replay promise after socket closes and reconnects', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    let resolveFirstReplay = null
    const replayFetch = vi.fn()
      .mockImplementationOnce(() => new Promise((resolve) => { resolveFirstReplay = resolve }))
      .mockResolvedValueOnce({
        ok: true,
        json: async () => ({ items: [{ event_id: 11 }, { event_id: 12 }], next_cursor: 12 }),
      })
    const events = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 10,
      baseDelayMs: 5,
      onEvent: (e) => events.push(e.event_id),
    })

    stream.start()
    sockets[0].onopen()
    sockets[0].onclose()
    await new Promise((r) => setTimeout(r, 20))
    expect(sockets.length).toBe(2)

    // Old replay resolves late after reconnect has begun
    resolveFirstReplay({
      ok: true,
      json: async () => ({ items: [{ event_id: 999 }], next_cursor: 999 }),
    })
    sockets[1].onopen()
    await new Promise((r) => setTimeout(r, 20))
    expect(events).toEqual([11, 12])
    expect(stream.getCursor()).toBe(12)
    stream.stop()
  })

  it('delivers >2000 multi-batch replay strictly monotonically without re-delivering stale buffered 1..2000', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    const total = 2600
    const replayFetch = vi.fn().mockImplementation(async (url) => {
      const parsed = new URL(url, 'http://127.0.0.1')
      const afterId = Number(parsed.searchParams.get('after_id') || '0')
      const limit = Number(parsed.searchParams.get('limit') || '500')
      const start = afterId + 1
      const end = Math.min(total, afterId + limit)
      const items = start <= end
        ? Array.from({ length: end - start + 1 }, (_, i) => ({ event_id: start + i }))
        : []
      return {
        ok: true,
        json: async () => ({ items, next_cursor: items.length ? end : afterId }),
      }
    })

    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 0,
      pageLimit: 500,
      maxReplayPages: 4,
      baseDelayMs: 5,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    // Simulate server WS replaying 1..2000 into liveBuffer during multi-batch REST replay
    for (let id = 1; id <= 2000; id += 1) {
      sockets[0].onmessage({ data: JSON.stringify({ event_id: id }) })
    }
    await new Promise((r) => setTimeout(r, 60))

    expect(events).toHaveLength(total)
    for (let i = 0; i < total; i += 1) {
      expect(events[i]).toBe(i + 1)
    }
    expect(stream.getCursor()).toBe(total)
    expect(statuses).toContain('degraded')
    expect(statuses[statuses.length - 1]).toBe('live')
    stream.stop()
  })

  it('retries via REST when liveBuffer overflows during replay instead of skipping events', async () => {
    const { sockets, wsFactory } = makeWsHarness()
    let pass = 0
    const replayFetch = vi.fn().mockImplementation(async (url) => {
      pass += 1
      const parsed = new URL(url, 'http://127.0.0.1')
      const afterId = Number(parsed.searchParams.get('after_id') || '0')
      if (pass === 1) {
        return {
          ok: true,
          json: async () => ({ items: [{ event_id: afterId + 1 }], next_cursor: afterId + 1 }),
        }
      }
      return {
        ok: true,
        json: async () => ({ items: [{ event_id: 2 }, { event_id: 3 }], next_cursor: 3 }),
      }
    })

    const events = []
    const statuses = []
    const stream = createTelemetryStream({
      wsFactory,
      fetchImpl: replayFetch,
      initialCursor: 0,
      pageLimit: 200,
      baseDelayMs: 5,
      onEvent: (e) => events.push(e.event_id),
      onStatus: (s) => statuses.push(s),
    })

    stream.start()
    sockets[0].onopen()
    for (let id = 2; id <= 2010; id += 1) {
      sockets[0].onmessage({ data: JSON.stringify({ event_id: id }) })
    }
    await new Promise((r) => setTimeout(r, 50))
    expect(replayFetch.mock.calls.length).toBeGreaterThanOrEqual(2)
    expect(statuses).toContain('degraded')
    expect(statuses[statuses.length - 1]).toBe('live')
    expect(events).toEqual([1, 2, 3])
    expect(stream.getCursor()).toBe(3)
    stream.stop()
  })
})
