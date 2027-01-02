import { describe, expect, it } from 'vitest'
import { runKalmanCusum, seedEnvHistory } from '../src/views/environment/kalmanCusum.js'

describe('kalmanCusum', () => {
  it('seeds history with a missing gap, humidity, and a lux-to-heat step', () => {
    const history = seedEnvHistory(120)
    expect(history).toHaveLength(120)
    expect(history[36].missing).toBe(true)
    expect(history[36].temp).toBeNull()
    expect(history[36].humidity).toBeNull()
    expect(typeof history[10].humidity).toBe('number')
    expect(history[119].temp).toBeGreaterThan(history[20].temp + 2)
  })

  it('tracks step upward and produces widening two-tier forecast fan and hindcasts', () => {
    const history = seedEnvHistory(120)
    const res = runKalmanCusum(history, { R: 0.45, Q: 0.015, kSlack: 0.18, hThresh: 1.6, forecastLen: 30 })

    expect(res.points).toHaveLength(120)
    expect(res.forecast).toHaveLength(30)
    expect(res.summary.latestTemp).toBeGreaterThan(25)
    expect(typeof res.summary.latestHumidity).toBe('number')
    expect(res.forecast[29].std).toBeGreaterThan(res.forecast[0].std)
    expect(res.forecast[29].lower).toBeLessThan(res.forecast[29].lower50)
    expect(res.forecast[29].lower50).toBeLessThan(res.forecast[29].mean)
    expect(res.forecast[29].mean).toBeLessThan(res.forecast[29].upper50)
    expect(res.forecast[29].upper50).toBeLessThan(res.forecast[29].upper)
    expect(res.hindcasts.length).toBeGreaterThan(0)
    expect(res.hindcasts[0].points).toHaveLength(15)
  })

  it('reduces high-frequency roughness with RTS smoothing', () => {
    const history = seedEnvHistory(80)
    const res = runKalmanCusum(history, { R: 0.45, Q: 0.015, forecastLen: 10 })

    let rawDiff = 0
    let smoothDiff = 0
    for (let i = 2; i < 30; i += 1) {
      rawDiff += Math.abs(res.points[i].rawTemp - res.points[i - 1].rawTemp)
      smoothDiff += Math.abs(res.points[i].smoothed - res.points[i - 1].smoothed)
    }
    expect(smoothDiff).toBeLessThan(rawDiff)
  })

  it('breaks cleanly on missing samples without dropping to zero', () => {
    const history = seedEnvHistory(60)
    const res = runKalmanCusum(history, { forecastLen: 10 })

    expect(res.points[35].missing).toBe(true)
    expect(res.points[35].rawTemp).toBeNull()
    expect(res.points[35].humiditySmooth).toBeNull()
    expect(res.points[35].luxSmooth).toBeNull()
    expect(res.points[35].filtered).toBeGreaterThan(20)
    expect(res.summary.missingCount).toBe(7)
  })

  it('preserves valid 0.0°C readings as non-missing measurements', () => {
    const series = [
      { t: 0, temp: 1.0, lux: 100, humidity: 65, missing: false },
      { t: 1, temp: 0.0, lux: 100, humidity: 66, missing: false },
      { t: 2, temp: 0.0, lux: 100, humidity: 66, missing: false },
      { t: 3, temp: 0.0, lux: 100, humidity: 67, missing: false },
    ]
    const res = runKalmanCusum(series, { forecastLen: 5 })

    expect(res.summary.missingCount).toBe(0)
    expect(res.points[1].rawTemp).toBe(0)
    expect(res.points[1].missing).toBe(false)
    expect(res.summary.latestTemp).toBeLessThan(0.5)
  })

  it('triggers upward CUSUM alert on sharp positive temperature step', () => {
    const series = []
    for (let i = 0; i < 30; i += 1) {
      series.push({
        t: i,
        temp: i < 15 ? 22.0 : 26.5,
        lux: i < 15 ? 300 : 900,
        humidity: i < 15 ? 56 : 48,
        missing: false,
      })
    }
    const res = runKalmanCusum(series, { R: 0.2, Q: 0.03, kSlack: 0.15, hThresh: 1.2, forecastLen: 5 })

    const upAlerts = res.points.filter((p) => p.cusumDir === 'up')
    expect(upAlerts.length).toBeGreaterThan(0)
    expect(upAlerts[0].sPosPeak).toBeGreaterThan(1.2)
    expect(res.summary.alertCount).toBeGreaterThan(0)
  })

  it('returns empty forecast and null summary for empty or all-missing input', () => {
    const emptyRes = runKalmanCusum([], { forecastLen: 15 })
    expect(emptyRes.forecast).toEqual([])
    expect(emptyRes.summary.latestTemp).toBeNull()
    expect(emptyRes.summary.forecastEndMean).toBeNull()

    const missingOnly = runKalmanCusum([
      { t: 0, temp: null, lux: null, humidity: null, missing: true },
      { t: 1, temp: null, lux: null, humidity: null, missing: true },
    ], { forecastLen: 15 })
    expect(missingOnly.forecast).toEqual([])
    expect(missingOnly.summary.latestTemp).toBeNull()
    expect(missingOnly.summary.forecastEndMean).toBeNull()
  })

  it('scales velocity estimate using real dt between samples', () => {
    const fast = runKalmanCusum(
      [0, 1, 2, 3, 4, 5].map((i) => ({ t: i, temp: 24 + i, missing: false })),
      { R: 0.25, Q: 0.05 },
    )
    const slow = runKalmanCusum(
      [0, 10, 20, 30, 40, 50].map((t, i) => ({ t, temp: 24 + i, missing: false })),
      { R: 0.25, Q: 0.05 },
    )

    expect(fast.summary.latestVelocity).not.toBeCloseTo(slow.summary.latestVelocity, 2)
    expect(fast.summary.latestVelocity).toBeGreaterThan(slow.summary.latestVelocity * 3)
  })

  it('rejects duplicate timestamps without mutating state or velocity', () => {
    const res = runKalmanCusum([
      { t: 0, temp: 24, missing: false },
      { t: 10, temp: 26, missing: false },
      { t: 10, temp: 30, missing: false },
    ], { R: 0.45, Q: 0.015 })

    expect(res.points[2].missing).toBe(true)
    expect(res.points[2].filtered).toBeCloseTo(res.points[1].filtered, 10)
    expect(res.points[2].velocity).toBeCloseTo(res.points[1].velocity, 10)
    expect(res.points[1].std).toBeGreaterThan(0)
  })

  it('produces finite RTS smoothed estimates over uneven dt (0, 10, 12s)', () => {
    const res = runKalmanCusum([
      { t: 0, temp: 24, missing: false },
      { t: 10, temp: 26, missing: false },
      { t: 12, temp: 26.2, missing: false },
    ], { R: 0.45, Q: 0.015 })
    expect(Number.isFinite(res.points[0].smoothed)).toBe(true)
    expect(Number.isFinite(res.points[1].smoothed)).toBe(true)
    expect(Number.isFinite(res.points[2].smoothed)).toBe(true)
    expect(res.points[0].smoothed).toBeGreaterThanOrEqual(24)
    expect(res.points[0].smoothed).toBeLessThanOrEqual(26)
  })
})
