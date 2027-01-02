<template>
  <ConfigProvider :theme="antdTheme">
    <section class="bot-page">
      <div class="bot-layout">
        <!-- Main Stage: Spacious Centered Gemini / Apple Intelligence Style -->
        <main class="hig-card bot-stage">
          <!-- Single-row refined header -->
          <div class="stage-head">
            <div class="bot-id">
              <span class="bot-orb" aria-hidden="true">
                <LucideIcon name="sparkles" :size="14" :stroke-width="2.2" />
              </span>
              <strong class="bot-name">OwlBot</strong>
              <select
                v-model="activeSessionId"
                class="sess-select"
                aria-label="切换会话"
              >
                <option v-for="s in sessions" :key="s.id" :value="s.id">{{ s.title }}</option>
              </select>
              <button type="button" class="new-pill" title="新建任务" @click="newSession">
                + 新任务
              </button>
            </div>

            <div class="ctx-strip">
              <button
                v-for="ctx in contextMounts"
                :key="ctx.key"
                type="button"
                class="ctx-pill"
                :class="{ 'is-on': ctx.enabled }"
                @click="ctx.enabled = !ctx.enabled"
              >
                <i class="ctx-dot"></i>{{ ctx.short }}
              </button>
              <span class="status-pill-sm" :class="{ 'is-live': aiOnline }">
                {{ aiOnline ? '在线' : '本地引擎' }}
              </span>
            </div>
          </div>

          <!-- Centered Reading Column -->
          <div ref="feedRef" class="bot-feed" aria-live="polite">
            <div class="feed-inner">
              <div v-for="msg in activeMessages" :key="msg.id" class="msg-block">
                <div v-if="msg.council && msg.council.length" class="council-box">
                  <ThoughtChain :items="msg.council" size="small" />
                </div>

                <Bubble
                  class="antx-bubble"
                  :placement="msg.role === 'user' ? 'end' : 'start'"
                  :variant="msg.role === 'user' ? 'filled' : 'borderless'"
                  :content="msg.content"
                  :typing="msg.role === 'assistant' ? { step: 2, interval: 18 } : false"
                />

                <div v-if="msg.evidenceIds && msg.evidenceIds.length" class="ev-row">
                  <button
                    v-for="eid in msg.evidenceIds"
                    :key="eid"
                    type="button"
                    class="ev-chip"
                    @click="openEvidence(eid)"
                  >
                    <LucideIcon name="database" :size="11" :stroke-width="2" />
                    <span>{{ eid }}</span>
                  </button>
                </div>

                <!-- Feature 2: NL -> IF-THEN Rule Compiler Card -->
                <div v-if="msg.ruleDraft" class="artifact-card artifact-card--rule">
                  <div class="ac-head">
                    <span class="ac-title">
                      <LucideIcon name="cpu" :size="14" />
                      联动规则草案 · {{ msg.ruleDraft.name }}
                    </span>
                    <span class="ac-tag" :class="msg.ruleDraft.status">
                      {{ msg.ruleDraft.status === 'enabled' ? '已启用' : msg.ruleDraft.status === 'dismissed' ? '已放弃' : '待确认' }}
                    </span>
                  </div>
                  <div class="rule-logic">
                    <div><span class="rl-k">IF</span> {{ msg.ruleDraft.condition }}</div>
                    <div><span class="rl-k rl-k--then">THEN</span> {{ msg.ruleDraft.action }}</div>
                  </div>
                  <div v-if="msg.ruleDraft.status === 'pending'" class="ac-actions">
                    <button type="button" class="ac-btn ac-btn--ok" @click="approveRule(msg.ruleDraft)">
                      批准并启用
                    </button>
                    <button type="button" class="ac-btn" @click="dismissRule(msg.ruleDraft)">
                      放弃
                    </button>
                  </div>
                </div>

                <!-- Feature 3: Exportable Markdown Report Card -->
                <div v-if="msg.report" class="artifact-card artifact-card--report">
                  <div class="ac-head">
                    <span class="ac-title">
                      <LucideIcon name="activity" :size="14" />
                      {{ msg.report.title }}
                    </span>
                    <button type="button" class="ac-btn ac-btn--ok" @click="downloadReport(msg.report)">
                      导出 .md
                    </button>
                  </div>
                  <pre class="report-pre">{{ msg.report.preview }}</pre>
                </div>

                <!-- Human-in-the-Loop Action Gate Card -->
                <div v-if="msg.actionGate" class="artifact-card artifact-card--gate">
                  <div class="ac-head">
                    <span class="ac-title">
                      <LucideIcon name="shield-check" :size="14" />
                      硬件动作确认门禁
                    </span>
                    <span class="ac-tag" :class="msg.actionGate.status">
                      {{ msg.actionGate.status === 'approved' ? '已批准' : msg.actionGate.status === 'rejected' ? '已拒绝' : '待审批' }}
                    </span>
                  </div>
                  <div class="gate-desc">{{ msg.actionGate.summary }}</div>
                  <div class="gate-meta">限位校验通过 · 目标 {{ msg.actionGate.target }}</div>
                  <div v-if="msg.actionGate.status === 'pending'" class="ac-actions">
                    <button type="button" class="ac-btn ac-btn--ok" @click="resolveGate(msg.actionGate, true)">
                      批准执行
                    </button>
                    <button type="button" class="ac-btn ac-btn--danger" @click="resolveGate(msg.actionGate, false)">
                      拒绝
                    </button>
                  </div>
                </div>
              </div>

              <Bubble
                v-if="loading"
                class="antx-bubble"
                placement="start"
                variant="borderless"
                :loading="true"
                content=""
              />
            </div>
          </div>

          <!-- Bottom Composer Dock -->
          <div class="composer-dock">
            <div class="composer-inner">
              <Prompts
                class="antx-prompts"
                :items="promptItems"
                wrap
                @item-click="(info) => sendPrompt(info?.data?.label)"
              />
              <Sender
                v-model:value="inputText"
                class="antx-sender"
                :loading="loading"
                placeholder="给 OwlBot 下达联合会诊、创建联动规则或生成实验报告…"
                @submit="onSubmit"
              />
            </div>
          </div>
        </main>

        <!-- Clean Right Inspector Rail -->
        <aside class="hig-card rail-right">
          <div class="mini-seg seg-3" role="tablist">
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'rules' }" @click="rightTab = 'rules'">
              规则 ({{ rules.length }})
            </button>
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'evidence' }" @click="rightTab = 'evidence'">
              证据
            </button>
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'audit' }" @click="rightTab = 'audit'">
              审计
            </button>
          </div>

          <div v-if="rightTab === 'rules'" class="tab-body">
            <div v-for="r in rules" :key="r.id" class="insp-card">
              <div class="ri-head">
                <strong>{{ r.name }}</strong>
                <label class="ios-switch ios-switch--sm">
                  <input v-model="r.enabled" type="checkbox" />
                  <span class="ios-switch-track"></span>
                </label>
              </div>
              <div class="ri-text"><span class="ri-k">IF</span> {{ r.condition }}</div>
              <div class="ri-text"><span class="ri-k ri-k--ok">THEN</span> {{ r.action }}</div>
            </div>
            <div v-if="rules.length === 0" class="empty-hint">
              暂无运行中规则。直接输入「如果超过 29°C 且强光，自动加密扫温」即可编译。
            </div>
          </div>

          <div v-else-if="rightTab === 'evidence'" class="tab-body">
            <div v-if="selectedEvidence" class="insp-card">
              <span class="ev-id">{{ selectedEvidence.id }}</span>
              <div class="ev-kv"><span>来源</span><strong>{{ selectedEvidence.source }}</strong></div>
              <div class="ev-kv"><span>时间窗</span><strong>{{ selectedEvidence.window }}</strong></div>
              <div class="ev-kv"><span>关键指标</span><strong>{{ selectedEvidence.metric }}</strong></div>
              <p class="ev-note">{{ selectedEvidence.note }}</p>
            </div>
            <div v-else class="empty-hint">点击对话中的证据编号胶囊即可在此核验原始快照。</div>
          </div>

          <div v-else class="tab-body">
            <div v-for="log in auditLogs" :key="log.id" class="insp-card audit-item">
              <span class="audit-ts">{{ log.ts }}</span>
              <span class="audit-txt">{{ log.text }}</span>
            </div>
          </div>
        </aside>
      </div>
    </section>
  </ConfigProvider>
</template>

<script setup>
import { computed, nextTick, reactive, ref } from 'vue'
import { ConfigProvider, theme as antdThemeTokens } from 'ant-design-vue'
import { Bubble, Prompts, Sender, ThoughtChain } from 'ant-design-x-vue'
import LucideIcon from '../../components/LucideIcon.vue'
import { requestAssistantAgent } from '../../api/telemetryClient.js'
import { workbenchStore } from '../../stores/workbenchStore.js'

const antdTheme = computed(() => ({
  algorithm:
    workbenchStore.theme === 'dark'
      ? antdThemeTokens.darkAlgorithm
      : antdThemeTokens.defaultAlgorithm,
  token: {
    colorPrimary: '#007aff',
    fontFamily: 'var(--font-sans)',
    borderRadius: 14,
    fontSize: 13,
  },
}))

const rightTab = ref('rules')
const loading = ref(false)
const aiOnline = ref(false)
const inputText = ref('')
const feedRef = ref(null)

const contextMounts = reactive([
  { key: 'env', short: '环境', enabled: true },
  { key: 'ads', short: 'ADS', enabled: true },
  { key: 'thermal', short: '热场', enabled: true },
  { key: 'serial', short: '串口', enabled: false },
])

const evidenceDb = {
  'EV-ENV-1042': {
    id: 'EV-ENV-1042',
    source: 'env_telemetry / RTS+Kalman',
    window: '最近 120s（+30s 预测）',
    metric: 'T̂=24.6°C · RH=51% · 820lx',
    note: '光照阶跃后出现缓慢升温，缺测 7s 已断线处理不补零；反例检查：无传感器卡死。',
  },
  'EV-ADS-09': {
    id: 'EV-ADS-09',
    source: 'ads_v2_scheduler / EDF-VD',
    window: '600ms 实时窗口',
    metric: 'Miss=0 · U(t)=63% · p99=1.2ms',
    note: '9 线程栈高水位峰值 69%（低于 75% 安全线），LO 弹性任务随时可降级。',
  },
  'EV-THERM-03': {
    id: 'EV-THERM-03',
    source: 'calibration_db / 31×21 IDW',
    window: 'cal_id=#3 (desktop_v3)',
    metric: 'Tmax=39.2°C @ (0.68, 0.38)',
    note: '单应标定 RMSE=14.2mm（≤35mm 阈值），热点位于功率模块区域。',
  },
}
const selectedEvidence = ref(evidenceDb['EV-ENV-1042'])

const rules = ref([
  {
    id: 1,
    name: '强光过热联动',
    condition: 'T̂ ≥ 29°C 且 Lux ≥ 750lx',
    action: '对主热源执行 5×5 加密扫描，并弹性降频 OledUi',
    enabled: true,
  },
])

const auditLogs = ref([
  { id: 1, ts: '16:08:12', text: '系统初始化：OwlBot 三专家会诊引擎就绪（本地引擎）' },
  { id: 2, ts: '16:09:04', text: '规则加载：启用「强光过热联动」' },
])

const promptItems = [
  { key: 'council', label: '全系统联合会诊' },
  { key: 'rule', label: '创建规则：超 29°C 且强光时加密扫温' },
  { key: 'report', label: '生成实验体检报告' },
  { key: 'cusum', label: 'CUSUM 升温溯因' },
]

let nextId = 10
const sessions = ref([
  { id: 's1', title: '全系统联合会诊' },
  { id: 's2', title: '自动化联动规则' },
])
const activeSessionId = ref('s1')

const sessionMessages = reactive({
  s1: [
    {
      id: 1,
      role: 'assistant',
      content: '你好，我是 OwlBot。已挂载环境预测、ADS v2 九线程调度与 31×21 热场上下文。可以让我发起三专家联合会诊、编译自然语言联动规则，或一键导出课设实验报告。',
      evidenceIds: ['EV-ENV-1042', 'EV-ADS-09', 'EV-THERM-03'],
    },
  ],
  s2: [
    {
      id: 2,
      role: 'assistant',
      content: '用自然语言描述触发条件和动作，例如：「如果温度超过 29°C 且光照大于 750lx，自动对主热源加密扫温并降频 OLED」。',
    },
  ],
})

const activeMessages = computed(() => sessionMessages[activeSessionId.value] || [])

function nowStr() {
  const d = new Date()
  return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}:${String(d.getSeconds()).padStart(2, '0')}`
}

function addAudit(text) {
  auditLogs.value.unshift({ id: nextId++, ts: nowStr(), text })
}

function newSession() {
  const id = `s${nextId++}`
  sessions.value.unshift({ id, title: `新任务 ${sessions.value.length + 1}` })
  sessionMessages[id] = [
    {
      id: nextId++,
      role: 'assistant',
      content: '新任务会话已创建，当前挂载上下文已同步。',
    },
  ]
  activeSessionId.value = id
}

function openEvidence(eid) {
  if (evidenceDb[eid]) {
    selectedEvidence.value = evidenceDb[eid]
    rightTab.value = 'evidence'
  }
}

function approveRule(draft) {
  draft.status = 'enabled'
  rules.value.unshift({
    id: nextId++,
    name: draft.name,
    condition: draft.condition,
    action: draft.action,
    enabled: true,
  })
  rightTab.value = 'rules'
  addAudit(`批准并启用联动规则：「${draft.name}」`)
  workbenchStore.showToast(`联动规则「${draft.name}」已启用`)
}

function dismissRule(draft) {
  draft.status = 'dismissed'
  addAudit(`已放弃规则草案：「${draft.name}」`)
}

function resolveGate(gate, approved) {
  gate.status = approved ? 'approved' : 'rejected'
  rightTab.value = 'audit'
  addAudit(`${approved ? '批准执行' : '拒绝'}硬件动作：${gate.summary}`)
  workbenchStore.showToast(approved ? '已通过人工门禁并下发计划' : '已拦截该硬件动作')
}

function downloadReport(report) {
  const blob = new Blob([report.markdown], { type: 'text/markdown;charset=utf-8' })
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = `OwlLAB_Report_${Date.now()}.md`
  a.click()
  addAudit(`导出实验报告：${report.title}`)
  workbenchStore.showToast('已导出 Markdown 实验报告')
}

async function scrollBottom() {
  await nextTick()
  if (feedRef.value) feedRef.value.scrollTop = feedRef.value.scrollHeight
}

function buildLocalAgentResponse(prompt) {
  const q = prompt.trim()

  if (/规则|如果|超过|当.*自动|联动/.test(q)) {
    return {
      council: [
        { key: '1', title: '意图解析', status: 'success', description: '识别为 IF-THEN 自动化联动规则编译任务' },
        { key: '2', title: '安全边界校验', status: 'success', description: '已加入云台限位检查与 HI-CRIT 保护前提' },
      ],
      content: '已将指令编译为结构化联动规则草案。确认条件与动作后即可一键启用：',
      ruleDraft: {
        name: '高温强光自动巡检',
        condition: 'T̂ ≥ 29.0°C 且 BH1750 ≥ 750 lx（持续 10s）',
        action: '主热源 5×5 加密扫温 + OledUiTask 弹性降频 1.6×',
        status: 'pending',
      },
      evidenceIds: ['EV-ENV-1042', 'EV-ADS-09'],
    }
  }

  if (/报告|摘要|导出|体检报告/.test(q)) {
    const md = `# OwlLAB 系统联合体检报告\n\n- 生成时间：${new Date().toLocaleString()}\n- 调度引擎：ADS v2 (EDF-VD 混合关键)\n\n## 1. 环境监测与预测\n- 温度 T̂：24.6°C（RTS 双向平滑），+30s 预测区间稳定\n- 相对湿度：51% RH，光照：820 lx\n\n## 2. 实时操作系统指标\n- 关键期限错过（Miss）：0\n- CPU 利用率 U(t)：63%\n- SensorTask p99 抖动：1.2 ms\n- 最大栈高水位：69%（安全线 75%）\n\n## 3. 红外热场与标定\n- 标定版本：cal_id=#3（3×3 射线单应，RMSE=14.2mm）\n- 主热源峰值：39.2°C @ (u=0.68, v=0.38)\n`
    return {
      council: [
        { key: '1', title: '汇总环境与预测统计', status: 'success', description: '已读取 RTS 平滑与 CUSUM 窗口' },
        { key: '2', title: '汇总 ADS v2 内核指标', status: 'success', description: 'Miss=0, U(t)=63%, MaxStack=69%' },
        { key: '3', title: '生成 Markdown 报告', status: 'success', description: '支持一键下载 .md 文件' },
      ],
      content: '已汇总环境、九线程实时性与红外热场的最新指标，生成可导出报告：',
      report: {
        title: 'OwlLAB 系统联合体检报告',
        preview: md.slice(0, 260) + '…',
        markdown: md,
      },
      evidenceIds: ['EV-ENV-1042', 'EV-ADS-09', 'EV-THERM-03'],
    }
  }

  return {
    council: [
      { key: 'env', title: '环境分析官', status: 'success', description: '光照升至 820lx，温度平稳抬升，未见传感器卡死' },
      { key: 'ads', title: '内核调度官', status: 'success', description: 'EDF-VD 运行健康：Miss=0，U(t)=63%，余量充足' },
      { key: 'therm', title: '热场光学官', status: 'success', description: '主热源 39.2°C 位于功率模块，cal_id=#3 RMSE=14.2mm' },
    ],
    content: '三专家联合会诊结论：当前光照增强引发轻微环境升温，但系统实时调度稳健（Miss=0，p99=1.2ms）。建议对功率模块热点执行一次 5×5 局部加密复测：',
    evidenceIds: ['EV-ENV-1042', 'EV-ADS-09', 'EV-THERM-03'],
    actionGate: {
      summary: '对主热源 (u=0.68, v=0.38) 执行 5×5 局部加密红外复测',
      target: 'ESP32 云台 · cal_id=#3',
      status: 'pending',
    },
  }
}

async function sendPrompt(text) {
  const prompt = String(text || '').trim()
  if (!prompt || loading.value) return

  const list = sessionMessages[activeSessionId.value]
  list.push({ id: nextId++, role: 'user', content: prompt })
  await scrollBottom()

  loading.value = true
  try {
    const enabledContexts = contextMounts.filter((c) => c.enabled).map((c) => c.key)
    const data = await requestAssistantAgent({
      prompt,
      contexts: enabledContexts,
      rules: rules.value,
    })
    if (typeof data?.reply === 'string' && data.reply.trim()) {
      aiOnline.value = true
      list.push({
        id: nextId++,
        role: 'assistant',
        content: data.reply.trim(),
        council: data.council || [],
        evidenceIds: data.evidenceIds || [],
        ruleDraft: data.ruleDraft || null,
        report: data.report || null,
        actionGate: data.actionGate || null,
      })
    } else {
      aiOnline.value = false
      list.push({ id: nextId++, role: 'assistant', ...buildLocalAgentResponse(prompt) })
    }
  } catch {
    aiOnline.value = false
    list.push({ id: nextId++, role: 'assistant', ...buildLocalAgentResponse(prompt) })
  } finally {
    loading.value = false
    await scrollBottom()
  }
}

function onSubmit(val) {
  const text = typeof val === 'string' && val.trim() ? val : inputText.value
  inputText.value = ''
  sendPrompt(text)
}
</script>

<style scoped>
.bot-page {
  display: flex;
  flex-direction: column;
}

.bot-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 304px;
  gap: 14px;
  align-items: stretch;
  min-height: calc(100vh - 170px);
}

.bot-stage {
  padding: 0;
  display: flex;
  flex-direction: column;
  overflow: hidden;
}

.stage-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 12px;
  flex-wrap: wrap;
  padding: 12px 18px;
  border-bottom: 1px solid var(--border);
}

.bot-id {
  display: inline-flex;
  align-items: center;
  gap: 9px;
}

.bot-orb {
  width: 26px;
  height: 26px;
  border-radius: 50%;
  display: grid;
  place-items: center;
  color: #ffffff;
  background: linear-gradient(135deg, #0a84ff, #5e5ce6 55%, #bf5af2);
  box-shadow: 0 4px 14px rgba(10, 132, 255, 0.3);
}

.bot-name {
  font-size: 0.92rem;
  font-weight: 600;
  letter-spacing: -0.01em;
}

.sess-select {
  padding: 4px 9px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--ink-soft);
  font-size: 0.72rem;
  outline: none;
  cursor: pointer;
}

.new-pill {
  padding: 4px 10px;
  border-radius: 999px;
  border: 1px solid rgba(0, 122, 255, 0.28);
  background: var(--accent-soft);
  color: var(--ios-blue);
  font-size: 0.7rem;
  font-weight: 600;
  cursor: pointer;
}

.ctx-strip {
  display: inline-flex;
  align-items: center;
  gap: 5px;
  flex-wrap: wrap;
}

.ctx-pill {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 3px 9px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: transparent;
  color: var(--muted);
  font-size: 0.68rem;
  cursor: pointer;
  transition: all 150ms ease;
}
.ctx-dot {
  width: 5px;
  height: 5px;
  border-radius: 50%;
  background: var(--muted);
}
.ctx-pill.is-on {
  border-color: rgba(52, 199, 89, 0.32);
  background: var(--success-soft);
  color: var(--success);
}
.ctx-pill.is-on .ctx-dot {
  background: var(--ios-green);
}

.status-pill-sm {
  margin-left: 4px;
  padding: 3px 9px;
  border-radius: 999px;
  font-size: 0.66rem;
  font-weight: 600;
  background: var(--surface-muted);
  color: var(--muted);
}
.status-pill-sm.is-live {
  background: var(--success-soft);
  color: var(--success);
}

.bot-feed {
  flex: 1;
  overflow-y: auto;
  padding: 18px 20px;
  scrollbar-width: thin;
}

.feed-inner {
  max-width: 720px;
  width: 100%;
  margin: 0 auto;
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.msg-block {
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.council-box {
  padding: 10px 14px;
  border-radius: 14px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}

.ev-row {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.ev-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 2px 8px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--ios-blue);
  font-family: var(--font-pixel);
  font-size: 0.76rem;
  cursor: pointer;
  transition: border-color 140ms ease, background-color 140ms ease;
}
.ev-chip:hover {
  border-color: rgba(0, 122, 255, 0.4);
  background: var(--accent-soft);
}

.artifact-card {
  padding: 12px 14px;
  border-radius: 14px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  border-left-width: 3px;
  display: flex;
  flex-direction: column;
  gap: 7px;
  font-size: 0.76rem;
}
.artifact-card--rule { border-left-color: #007aff; }
.artifact-card--report { border-left-color: #34c759; }
.artifact-card--gate { border-left-color: #ff9500; }

.ac-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 8px;
}

.ac-title {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  font-weight: 600;
  color: var(--ink);
}

.ac-tag {
  padding: 2px 8px;
  border-radius: 999px;
  font-size: 0.64rem;
  font-weight: 600;
  background: var(--warning-soft);
  color: var(--warning);
}
.ac-tag.enabled, .ac-tag.approved { background: var(--success-soft); color: var(--success); }
.ac-tag.dismissed, .ac-tag.rejected { background: var(--surface); color: var(--muted); }

.rule-logic {
  display: flex;
  flex-direction: column;
  gap: 4px;
  font-size: 0.74rem;
  color: var(--ink-soft);
}

.rl-k, .ri-k {
  display: inline-block;
  padding: 0 5px;
  border-radius: 4px;
  background: var(--accent-soft);
  color: var(--ios-blue);
  font-weight: 700;
  font-size: 0.62rem;
  margin-right: 4px;
}
.rl-k--then, .ri-k--ok {
  background: var(--success-soft);
  color: var(--success);
}

.report-pre {
  margin: 0;
  padding: 9px 11px;
  border-radius: 10px;
  background: var(--surface);
  border: 1px solid var(--border);
  font-family: var(--font-mono);
  font-size: 0.67rem;
  line-height: 1.5;
  white-space: pre-wrap;
  color: var(--ink-soft);
}

.gate-desc { font-weight: 600; color: var(--ink); }
.gate-meta { font-size: 0.68rem; color: var(--muted); }
.ac-actions { display: flex; gap: 6px; }
.ac-btn {
  padding: 5px 12px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: var(--surface);
  color: var(--ink);
  font-size: 0.7rem;
  font-weight: 600;
  cursor: pointer;
}
.ac-btn--ok { background: var(--ios-blue); border-color: transparent; color: #fff; }
.ac-btn--danger { background: var(--ios-red); border-color: transparent; color: #fff; }

.composer-dock {
  padding: 12px 18px 16px;
  border-top: 1px solid var(--border);
  background: var(--surface);
}

.composer-inner {
  max-width: 720px;
  width: 100%;
  margin: 0 auto;
  display: flex;
  flex-direction: column;
  gap: 8px;
}

.rail-right {
  padding: 14px;
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.mini-seg {
  display: grid;
  grid-template-columns: repeat(3, 1fr);
  gap: 2px;
  padding: 3px;
  border-radius: 999px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}
.mini-seg-btn {
  border: none;
  background: transparent;
  color: var(--muted);
  font-size: 0.7rem;
  font-weight: 600;
  padding: 5px 6px;
  border-radius: 999px;
  cursor: pointer;
}
.mini-seg-btn.is-active {
  background: var(--surface);
  color: var(--ink);
  box-shadow: 0 1px 4px rgba(15, 23, 42, 0.1);
}

.tab-body {
  display: flex;
  flex-direction: column;
  gap: 9px;
  overflow-y: auto;
}

.insp-card {
  padding: 11px 12px;
  border-radius: 14px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  font-size: 0.72rem;
}

.ri-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  margin-bottom: 6px;
}
.ri-text { color: var(--ink-soft); line-height: 1.48; margin-top: 2px; }
.ios-switch--sm { width: 34px; height: 20px; }
.ios-switch--sm .ios-switch-track::after { width: 16px; height: 16px; }
.ios-switch--sm input:checked + .ios-switch-track::after { transform: translateX(14px); }

.ev-id { display: inline-block; font-family: var(--font-pixel); font-size: 0.9rem; color: var(--ios-blue); margin-bottom: 6px; }
.ev-kv { display: flex; justify-content: space-between; gap: 6px; margin-bottom: 4px; }
.ev-note { margin: 8px 0 0; color: var(--muted); line-height: 1.5; }

.audit-item { display: flex; flex-direction: column; gap: 3px; }
.audit-ts { font-family: var(--font-mono); font-size: 0.64rem; color: var(--muted); }
.audit-txt { color: var(--ink-soft); line-height: 1.4; }
.empty-hint { font-size: 0.72rem; color: var(--muted); line-height: 1.55; padding: 8px 4px; }

.antx-bubble :deep(.ant-bubble-content) {
  font-family: var(--font-sans);
  font-size: 0.82rem;
  line-height: 1.62;
  padding: 9px 14px;
}
.antx-prompts :deep(.ant-prompts-list) { gap: 6px; }
.antx-prompts :deep(.ant-prompts-item) {
  padding: 4px 11px;
  border-radius: 999px;
  font-size: 0.72rem;
  min-height: 0;
}
.antx-sender :deep(.ant-sender-content) { padding: 6px 10px; }

@media (max-width: 1120px) {
  .bot-layout { grid-template-columns: 1fr; min-height: auto; }
}
</style>
