/**
 * Transform raw contracts/v1 env telemetry events into per-channel readings
 * and a temperature-only series anchored on real monotonic timestamps.
 *
 * Rules:
 * - Follows the latest event's (device, boot_id) track so cross-device/reboot
 *   streams are never mixed together.
 * - Only air_temperature / air_temp events emit temperature series points;
 *   humidity and illuminance events NEVER duplicate temperature observations.
 * - flags & 0x01 (INVALID): value becomes null, missing=true, does not revive
 *   prior valid temperature.
 * - flags & 0x02 (STALE): flagged stale=true and missing=true so downstream
 *   Kalman never treats stale cache values as fresh observations.
 * - Legal 0 °C (value === 0 && flags === 0) is preserved as numeric 0.
 */
export function buildLiveEnvSeries(events, maxPoints = 120, bootFirstSeen = null) {
  if (!Array.isArray(events) || events.length === 0) {
    return {
      series: [],
      device: null,
      bootId: null,
      latestTemp: null,
      latestHumidity: null,
      latestLux: null,
      latestTempQuality: 'missing',
      latestHumidityQuality: 'missing',
      latestLuxQuality: 'missing',
    }
  }

  // Anchor on the (device, boot_id) with the highest FIRST-seen event_id so a
  // late packet from an older boot (e.g. old@1, new@2, old@3) never hijacks it.
  // When persistent bootFirstSeen is supplied from the store, ring eviction
  // cannot erase the fact that an older boot was already seen earlier.
  const firstSeen = bootFirstSeen instanceof Map && bootFirstSeen.size > 0
    ? bootFirstSeen
    : new Map()
  if (firstSeen.size === 0) {
    for (let i = 0; i < events.length; i += 1) {
      const ev = events[i]
      const p = ev?.payload || ev || {}
      const d = p.device ?? ev?.device ?? ''
      const b = p.boot_id ?? ev?.boot_id ?? ''
      const key = `${d}\u0000${b}`
      if (!firstSeen.has(key)) {
        const id = Number(ev?.event_id ?? ev?.id ?? i)
        firstSeen.set(key, {
          device: p.device ?? ev?.device ?? null,
          bootId: p.boot_id ?? ev?.boot_id ?? null,
          firstOrder: Number.isFinite(id) ? id : i,
        })
      }
    }
  }
  let chosen = { device: null, bootId: null, firstOrder: -Infinity }
  for (const entry of firstSeen.values()) {
    if (entry.firstOrder >= chosen.firstOrder) {
      chosen = entry
    }
  }
  const device = chosen.device
  const bootId = chosen.bootId

  const filtered = events.filter((ev) => {
    const p = ev?.payload || ev || {}
    const d = p.device ?? ev?.device ?? null
    const b = p.boot_id ?? ev?.boot_id ?? null
    if (device !== null && d !== device) return false
    if (bootId !== null && b !== bootId) return false
    return true
  })

  let latestTemp = null
  let latestHumidity = null
  let latestLux = null
  let latestTempQuality = 'missing'
  let latestHumidityQuality = 'missing'
  let latestLuxQuality = 'missing'

  let t0Ms = null
  const series = []

  for (let i = 0; i < filtered.length; i += 1) {
    const ev = filtered[i]
    const p = ev?.payload || ev || {}
    const kind = p.kind
    const flags = typeof p.flags === 'number' ? p.flags : 0
    const isInvalid = Boolean(flags & 0x01)
    const isStale = !isInvalid && Boolean(flags & 0x02)
    const rawVal = typeof p.value === 'number' && Number.isFinite(p.value) ? p.value : null
    const isTemp = kind === 'air_temperature' || kind === 'air_temp'
    const isRh = kind === 'humidity'
    const isLux = kind === 'illuminance'
    const tMono = typeof p.t_mono_ms === 'number' && Number.isFinite(p.t_mono_ms) ? p.t_mono_ms : null

    if (isTemp) {
      const tempVal =
        rawVal !== null && p.unit === 'centi_celsius' ? rawVal / 100 : rawVal
      if (isInvalid || tempVal === null) {
        latestTemp = null
        latestTempQuality = 'invalid'
      } else if (isStale) {
        latestTemp = null
        latestTempQuality = 'stale'
      } else {
        latestTemp = tempVal
        latestTempQuality = 'ok'
      }

      if (t0Ms === null && tMono !== null) t0Ms = tMono
      const tSec = tMono !== null && t0Ms !== null ? (tMono - t0Ms) / 1000 : series.length

      series.push({
        t: Number(tSec.toFixed(2)),
        tMonoMs: tMono,
        temp: isInvalid || isStale || tempVal === null ? null : tempVal,
        humidity: latestHumidity,
        lux: latestLux,
        missing: isInvalid || isStale || tempVal === null,
        stale: isStale,
        quality: latestTempQuality,
        label: isInvalid ? 'INVALID' : isStale ? 'STALE' : null,
      })
    } else if (isRh) {
      if (isInvalid || rawVal === null) {
        latestHumidity = null
        latestHumidityQuality = 'invalid'
      } else if (isStale) {
        latestHumidity = null
        latestHumidityQuality = 'stale'
      } else {
        latestHumidity = rawVal
        latestHumidityQuality = 'ok'
      }
    } else if (isLux) {
      if (isInvalid || rawVal === null) {
        latestLux = null
        latestLuxQuality = 'invalid'
      } else if (isStale) {
        latestLux = null
        latestLuxQuality = 'stale'
      } else {
        latestLux = rawVal
        latestLuxQuality = 'ok'
      }
    }
  }

  return {
    series: series.slice(-maxPoints),
    device,
    bootId,
    latestTemp,
    latestHumidity,
    latestLux,
    latestTempQuality,
    latestHumidityQuality,
    latestLuxQuality,
  }
}
