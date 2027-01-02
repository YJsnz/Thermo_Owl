import { describe, expect, it, vi } from 'vitest'
import { sanitizeSettings, workbenchStore } from '../src/stores/workbenchStore.js'
import { computeNextMemoryId } from '../src/views/assistant/memoryHelpers.js'

describe('PR #55 review fixes', () => {
  it('strips legacy deepseekApiKey/deepseekBaseUrl and enforces requireHumanGate=true', () => {
    const { settings, hadLegacySecret } = sanitizeSettings({
      deepseekApiKey: 'sk-legacy-should-be-removed',
      deepseekBaseUrl: 'https://example.invalid',
      deepseekModel: 'deepseek-reasoner',
      requireHumanGate: false,
      tempWarnC: 31,
    })

    expect(hadLegacySecret).toBe(true)
    expect('deepseekApiKey' in settings).toBe(false)
    expect('deepseekBaseUrl' in settings).toBe(false)
    expect(settings.deepseekModel).toBe('deepseek-reasoner')
    expect(settings.requireHumanGate).toBe(true)
    expect(settings.tempWarnC).toBe(31)
  })

  it('starts with empty notifications and prevents success from masking active alert mascot state', () => {
    workbenchStore.setMascotState('idle')
    workbenchStore.setMascotState('alert', '高温告警')
    workbenchStore.setMascotState('success', '回复就绪')
    expect(workbenchStore.mascotState).toBe('alert')
    workbenchStore.setMascotState('idle')
    expect(workbenchStore.mascotState).toBe('idle')
  })

  it('computes next memory id safely without NaN across empty, default, and persisted lists', () => {
    expect(computeNextMemoryId([], 20)).toBe(20)
    expect(computeNextMemoryId([{ id: 1 }, { id: 2 }, { id: 3 }], 20)).toBe(20)
    expect(computeNextMemoryId([{ id: 20 }, { id: 21 }], 20)).toBe(22)
    expect(computeNextMemoryId([{ id: null }, { id: 'bad' }, { id: 25 }], 20)).toBe(26)
  })

  it('maps device online status independently instead of lighting both boards from total count', () => {
    workbenchStore.applyDevicesSnapshot([
      { device_id: 'bearpi-hi3861-01', online: true },
    ])
    expect(workbenchStore.hi3861Online).toBe(true)
    expect(workbenchStore.esp32Online).toBe(false)

    workbenchStore.applyDevicesSnapshot([
      { device_id: 'esp32-display-01', online: true },
    ])
    expect(workbenchStore.hi3861Online).toBe(false)
    expect(workbenchStore.esp32Online).toBe(true)
  })

  it('distinguishes backend-accepted STOP with device_confirmed=false from confirmed stop', async () => {
    workbenchStore.backendOnline = true
    const unconfirmedFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ ok: true, device_confirmed: false }),
    })
    const res1 = await workbenchStore.triggerEmergencyStop({ fetchImpl: unconfirmedFetch })
    expect(res1).toEqual({ ok: true, deviceConfirmed: false })
    expect(workbenchStore.toastMsg).toContain('未确认')

    const confirmedFetch = vi.fn().mockResolvedValue({
      ok: true,
      json: async () => ({ ok: true, device_confirmed: true }),
    })
    const res2 = await workbenchStore.triggerEmergencyStop({ fetchImpl: confirmedFetch })
    expect(res2).toEqual({ ok: true, deviceConfirmed: true })
    expect(workbenchStore.toastMsg).toContain('确认')

    workbenchStore.backendOnline = false
  })
})
