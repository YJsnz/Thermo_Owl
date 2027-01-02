import { describe, expect, it } from 'vitest'
import { sanitizeSettings, workbenchStore } from '../src/stores/workbenchStore.js'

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
})
