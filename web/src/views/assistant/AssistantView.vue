<template>
  <ConfigProvider :theme="antdTheme">
    <section class="bot-page">
      <div class="bot-layout">
        <!-- Left Rail: Sessions & Live Context Mounts -->
        <aside class="hig-card rail-left">
          <button type="button" class="new-btn" @click="newSession">
            <span>+ 新建 OwlBot 任务</span>
          </button>

          <div class="rail-sec">
            <span class="rail-lbl">会话记录</span>
            <button
              v-for="s in sessions"
              :key="s.id"
              type="button"
              class="sess-item"
              :class="{ 'is-active': activeSessionId === s.id }"
              @click="switchSession(s.id)"
            >
              <span class="sess-title">{{ s.title }}</span>
              <span class="sess-time">{{ s.time }}</span>
            </button>
          </div>

          <div class="rail-sec rail-sec--mt">
            <span class="rail-lbl">实时上下文挂载</span>
            <button
              v-for="ctx in contextMounts"
              :key="ctx.key"
              type="button"
              class="ctx-pill"
              :class="{ 'is-on': ctx.enabled }"
              @click="ctx.enabled = !ctx.enabled"
            >
              <span class="ctx-dot"></span>
              <span>{{ ctx.label }}</span>
            </button>
          </div>
        </aside>

        <!-- Center Stage: OwlBot Autonomous Agent Stream -->
        <main class="hig-card bot-stage">
          <div class="stage-head">
            <div class="bot-id">
              <span class="bot-orb" aria-hidden="true"></span>
              <div class="bot-id-meta">
                <strong class="bot-name">OwlBot</strong>
                <span class="bot-sub">多智能体会诊 · 联动规则编译 · 报告生成</span>
              </div>
            </div>
            <div class="council-badges">
              <span class="c-badge">🌡️ 环境官</span>
              <span class="c-badge">⚙️ 内核官</span>
              <span class="c-badge">🔥 热场官</span>
              <span class="status-pill-sm" :class="{ 'is-live': aiOnline }">
                {{ aiOnline ? 'DeepSeek 在线' : '本地回退引擎' }}
              </span>
            </div>
          </div>

          <div ref="feedRef" class="bot-feed" aria-live="polite">
            <div v-for="msg in activeMessages" :key="msg.id" class="msg-block">
              <!-- Multi-Agent Council ThoughtChain -->
              <div v-if="msg.council && msg.council.length" class="council-box">
                <ThoughtChain :items="msg.council" size="small" />
              </div>

              <!-- Message Bubble -->
              <Bubble
                class="antx-bubble"
                :placement="msg.role === 'user' ? 'end' : 'start'"
                :variant="msg.role === 'user' ? 'filled' : 'outlined'"
                :content="msg.content"
                :typing="msg.role === 'assistant' ? { step: 2, interval: 18 } : false"
              />

              <!-- Evidence Citation Chips -->
              <div v-if="msg.evidenceIds && msg.evidenceIds.length" class="ev-row">
                <button
                  v-for="eid in msg.evidenceIds"
                  :key="eid"
                  type="button"
                  class="ev-chip"
                  @click="openEvidence(eid)"
                >
                  📎 {{ eid }}
                </button>
              </div>

              <!-- Feature 2: NL -> IF-THEN Automation Rule Card -->
              <div v-if="msg.ruleDraft" class="artifact-card artifact-card--rule">
                <div class="ac-head">
                  <strong>⚙️ 编译联动规则草案</strong>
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
                    ✓ 批准并启用
                  </button>
                  <button type="button" class="ac-btn" @click="dismissRule(msg.ruleDraft)">
                    ✕ 放弃
                  </button>
                </div>
              </div>

              <!-- Feature 3: Exportable Markdown Report Card -->
              <div v-if="msg.report" class="artifact-card artifact-card--report">
                <div class="ac-head">
                  <strong>📄 {{ msg.report.title }}</strong>
                  <button type="button" class="ac-btn ac-btn--ok" @click="downloadReport(msg.report)">
                    ↓ 导出 .md
                  </button>
                </div>
                <pre class="report-pre">{{ msg.report.preview }}</pre>
              </div>

              <!-- Human-in-the-Loop Action Gate Card -->
              <div v-if="msg.actionGate" class="artifact-card artifact-card--gate">
                <div class="ac-head">
                  <strong>🛡️ 硬件动作人工确认门禁</strong>
                  <span class="ac-tag" :class="msg.actionGate.status">
                    {{ msg.actionGate.status === 'approved' ? '已批准执行' : msg.actionGate.status === 'rejected' ? '已拒绝' : '待审批' }}
                  </span>
                </div>
                <div class="gate-desc">{{ msg.actionGate.summary }}</div>
                <div class="gate-meta">限位校验：通过 · 目标：{{ msg.actionGate.target }}</div>
                <div v-if="msg.actionGate.status === 'pending'" class="ac-actions">
                  <button type="button" class="ac-btn ac-btn--ok" @click="resolveGate(msg.actionGate, true)">
                    ✓ 批准执行
                  </button>
                  <button type="button" class="ac-btn ac-btn--danger" @click="resolveGate(msg.actionGate, false)">
                    ✕ 拒绝
                  </button>
                </div>
              </div>
            </div>

            <Bubble
              v-if="loading"
              class="antx-bubble"
              placement="start"
              variant="outlined"
              :loading="true"
              content=""
            />
          </div>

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
        </main>

        <!-- Right Rail: Tabbed Inspector (Rules / Evidence / Audit) -->
        <aside class="hig-card rail-right">
          <div class="mini-seg seg-3" role="tablist">
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'rules' }" @click="rightTab = 'rules'">
              规则({{ rules.length }})
            </button>
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'evidence' }" @click="rightTab = 'evidence'">
              证据
            </button>
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'audit' }" @click="rightTab = 'audit'">
              审计
            </button>
          </div>

          <!-- Rules Tab -->
          <div v-if="rightTab === 'rules'" class="tab-body">
            <div v-for="r in rules" :key="r.id" class="rule-item">
              <div class="ri-head">
                <strong>{{ r.name }}</strong>
                <label class="ios-switch ios-switch--sm">
                  <input v-model="r.enabled" type="checkbox" />
                  <span class="ios-switch-track"></span>
                </label>
              </div>
              <div class="ri-text">IF {{ r.condition }}</div>
              <div class="ri-text">THEN {{ r.action }}</div>
            </div>
            <div v-if="rules.length === 0" class="empty-hint">暂无运行中规则，试试在中间输入「如果超过29°C自动加密扫温」</div>
          </div>

          <!-- Evidence Tab -->
          <div v-else-if="rightTab === 'evidence'" class="tab-body">
            <div v-if="selectedEvidence" class="ev-card">
              <span class="ev-id">{{ selectedEvidence.id }}</span>
              <div class="ev-kv"><span>来源</span><strong>{{ selectedEvidence.source }}</strong></div>
              <div class="ev-kv"><span>时间窗</span><strong>{{ selectedEvidence.window }}</strong></div>
              <div class="ev-kv"><span>关键指标</span><strong>{{ selectedEvidence.metric }}</strong></div>
              <p class="ev-note">{{ selectedEvidence.note }}</p>
            </div>
            <div v-else class="empty-hint">点击对话中的 <code>📎 EV-*</code> 证据胶囊即可在此核验原始快照。</div>
          </div>

          <!-- Audit Tab -->
          <div v-else class="tab-body">
            <div v-for="log in auditLogs" :key="log.id" class="audit-item">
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
    borderRadius: 12,
    fontSize: 12,
  },
}))

const rightTab = ref('rules')
const loading = ref(false)
const aiOnline = ref(false)
const inputText = ref('')
const feedRef = ref(null)

const contextMounts = reactive([
  { key: 'env', label: '环境时序 + 卡尔曼', enabled: true },
  { key: 'ads', label: 'ADS v2 九线程', enabled: true },
  { key: 'thermal', label: '31×21 热场与标定', enabled: true },
  { key: 'serial', label: '串口日志最近 50 行', enabled: false },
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
  { id: 1, ts: '16:08:12', text: '系统初始化：OwlBot 三专家会诊引擎就绪（本地回退模式）' },
  { id: 2, ts: '16:09:04', text: '规则加载：启用「强光过热联动」' },
])

const promptItems = [
  { key: 'council', label: '全系统联合会诊' },
  { key: 'rule', label: '创建规则：超 29°C 且强光时加密扫温并降频 OLED' },
  { key: 'report', label: '生成课设实验体检报告' },
  { key: 'cusum', label: 'CUSUM 升温溯因并给出复测计划' },
]

let nextId = 10
const sessions = ref([
  { id: 's1', title: '全系统联合会诊', time: '刚刚' },
  { id: 's2', title: '自动化联动规则', time: '15:52' },
])
const activeSessionId = ref('s1')

const sessionMessages = reactive({
  s1: [
    {
      id: 1,
      role: 'assistant',
      content: '你好，我是 OwlBot。我已挂载环境预测、ADS v2 九线程调度与 31×21 热场上下文。你可以让我发起「三专家联合会诊」、用自然语言编译「IF → THEN 联动规则」，或一键生成「课设实验报告」。',
      evidenceIds: ['EV-ENV-1042', 'EV-ADS-09', 'EV-THERM-03'],
    },
  ],
  s2: [
    {
      id: 2,
      role: 'assistant',
      content: '直接用大白话告诉我触发条件和动作，例如：「如果温度超过 29°C 且光照大于 750lx，自动对主热源加密扫温并降频 OLED」。',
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
  sessions.value.unshift({ id, title: '新 OwlBot 任务', time: '刚刚' })
  sessionMessages[id] = [
    {
      id: nextId++,
      role: 'assistant',
      content: '新任务会话已创建。当前挂载上下文已同步，请直接下达指令。',
    },
  ]
  activeSessionId.value = id
}

function switchSession(id) {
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

  // Feature 2: NL -> Rule Compiler
  if (/规则|如果|超过|当.*自动|联动/.test(q)) {
    return {
      council: [
        { key: '1', title: '意图解析', status: 'success', description: '识别为 IF-THEN 自动化联动规则编译任务' },
        { key: '2', title: '安全边界校验', status: 'success', description: '已加入云台限位检查与 HI-CRIT 保护前提' },
      ],
      content: '已将你的自然语言指令编译为结构化联动规则草案。请确认条件与动作无误后点击「批准并启用」：',
      ruleDraft: {
        name: '高温强光自动巡检',
        condition: 'T̂ ≥ 29.0°C 且 BH1750 ≥ 750 lx（持续 10s）',
        action: '主热源 5×5 加密扫温 + OledUiTask 弹性降频 1.6×',
        status: 'pending',
      },
      evidenceIds: ['EV-ENV-1042', 'EV-ADS-09'],
    }
  }

  // Feature 3: Exportable Markdown Report
  if (/报告|摘要|导出|体检报告/.test(q)) {
    const md = `# OwlLAB 系统联合体检报告\n\n- 生成时间：${new Date().toLocaleString()}\n- 调度引擎：ADS v2 (EDF-VD 混合关键)\n\n## 1. 环境监测与预测\n- 温度 T̂：24.6°C（RTS 双向平滑），+30s 预测区间稳定\n- 相对湿度：51% RH，光照：820 lx\n\n## 2. 实时操作系统指标\n- 关键期限错过（Miss）：0\n- CPU 利用率 U(t)：63%\n- SensorTask p99 抖动：1.2 ms\n- 最大栈高水位：69%（安全线 75%）\n\n## 3. 红外热场与标定\n- 标定版本：cal_id=#3（3×3 射线单应，RMSE=14.2mm）\n- 主热源峰值：39.2°C @ (u=0.68, v=0.38)\n`
    return {
      council: [
        { key: '1', title: '汇总环境与预测统计', status: 'success', description: '已读取 RTS 平滑与 CUSUM 窗口' },
        { key: '2', title: '汇总 ADS v2 内核指标', status: 'success', description: 'Miss=0, U(t)=63%, MaxStack=69%' },
        { key: '3', title: '生成 Markdown 报告', status: 'success', description: '支持一键下载 .md 文件' },
      ],
      content: '已为你汇总环境、九线程实时性与红外热场的最新指标，生成可导出报告：',
      report: {
        title: 'OwlLAB 系统联合体检报告',
        preview: md.slice(0, 260) + '…',
        markdown: md,
      },
      evidenceIds: ['EV-ENV-1042', 'EV-ADS-09', 'EV-THERM-03'],
    }
  }

  // Feature 1: Multi-Agent Council + Action Gate
  return {
    council: [
      { key: 'env', title: '🌡️ 环境分析官', status: 'success', description: '光照升至 820lx，温度平稳抬升，未见传感器卡死' },
      { key: 'ads', title: '⚙️ 内核调度官', status: 'success', description: 'EDF-VD 运行健康：Miss=0，U(t)=63%，余量充足' },
      { key: 'therm', title: '🔥 热场光学官', status: 'success', description: '主热源 39.2°C 位于功率模块，cal_id=#3 RMSE=14.2mm' },
    ],
    content: '三专家联合会诊结论：当前光照增强引发轻微环境升温，但系统实时调度完全稳健（Miss=0，p99=1.2ms）。建议对功率模块热点区域执行一次 5×5 局部加密复测以排除热失控风险（需人工确认）：',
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
  grid-template-columns: 224px minmax(0, 1fr) 292px;
  gap: 14px;
  align-items: stretch;
  min-height: 620px;
}

.rail-left,
.rail-right,
.bot-stage {
  padding: 13px;
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.new-btn {
  padding: 8px 12px;
  border-radius: 12px;
  border: 1px solid rgba(0, 122, 255, 0.35);
  background: var(--accent-soft);
  color: var(--ios-blue);
  font-size: 0.78rem;
  font-weight: 600;
  cursor: pointer;
}

.rail-sec { display: flex; flex-direction: column; gap: 6px; }
.rail-sec--mt { margin-top: auto; padding-top: 10px; border-top: 1px solid var(--border); }
.rail-lbl { font-size: 0.68rem; color: var(--muted); font-weight: 600; }

.sess-item {
  display: flex;
  justify-content: space-between;
  align-items: center;
  padding: 7px 9px;
  border-radius: 10px;
  border: 1px solid transparent;
  background: transparent;
  color: var(--ink-soft);
  font-size: 0.74rem;
  cursor: pointer;
  text-align: left;
}
.sess-item.is-active {
  background: var(--surface-muted);
  border-color: var(--border);
  color: var(--ink);
  font-weight: 600;
}
.sess-time { font-size: 0.62rem; color: var(--muted); }

.ctx-pill {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  padding: 5px 9px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  color: var(--muted);
  font-size: 0.7rem;
  cursor: pointer;
  text-align: left;
}
.ctx-dot { width: 6px; height: 6px; border-radius: 50%; background: var(--muted); }
.ctx-pill.is-on { border-color: rgba(52, 199, 89, 0.4); background: var(--success-soft); color: var(--success); }
.ctx-pill.is-on .ctx-dot { background: var(--ios-green); }

.stage-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 10px;
  flex-wrap: wrap;
  padding-bottom: 8px;
  border-bottom: 1px solid var(--border);
}
.bot-id { display: inline-flex; align-items: center; gap: 9px; }
.bot-orb {
  width: 28px;
  height: 28px;
  border-radius: 50%;
  background: radial-gradient(circle at 30% 30%, #7dd3fc, #007aff 48%, #af52de);
  box-shadow: 0 4px 12px rgba(0, 122, 255, 0.35);
}
.bot-id-meta { display: flex; flex-direction: column; line-height: 1.2; }
.bot-name { font-size: 0.92rem; font-weight: 700; }
.bot-sub { font-size: 0.66rem; color: var(--muted); }

.council-badges { display: inline-flex; gap: 5px; flex-wrap: wrap; align-items: center; }
.c-badge {
  padding: 2px 7px;
  border-radius: 999px;
  font-size: 0.65rem;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  color: var(--ink-soft);
}
.status-pill-sm {
  padding: 2px 8px;
  border-radius: 999px;
  font-size: 0.65rem;
  font-weight: 600;
  background: var(--warning-soft);
  color: var(--warning);
}
.status-pill-sm.is-live { background: var(--success-soft); color: var(--success); }

.bot-feed {
  flex: 1;
  max-height: 440px;
  overflow-y: auto;
  display: flex;
  flex-direction: column;
  gap: 12px;
  padding: 4px 2px;
  scrollbar-width: thin;
}

.msg-block { display: flex; flex-direction: column; gap: 6px; }
.council-box {
  padding: 8px 10px;
  border-radius: 12px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
}

.ev-row { display: flex; flex-wrap: wrap; gap: 5px; }
.ev-chip {
  padding: 2px 7px;
  border-radius: 6px;
  border: 1px solid rgba(0, 122, 255, 0.25);
  background: var(--accent-soft);
  color: var(--ios-blue);
  font-family: var(--font-pixel);
  font-size: 0.72rem;
  cursor: pointer;
}

.artifact-card {
  padding: 10px 12px;
  border-radius: 12px;
  border: 1px solid var(--border);
  background: var(--surface-muted);
  display: flex;
  flex-direction: column;
  gap: 6px;
  font-size: 0.74rem;
}
.artifact-card--rule { border-color: rgba(0, 122, 255, 0.32); }
.artifact-card--gate { border-color: rgba(255, 149, 0, 0.42); background: rgba(255, 149, 0, 0.06); }
.artifact-card--report { border-color: rgba(52, 199, 89, 0.35); }

.ac-head { display: flex; justify-content: space-between; align-items: center; gap: 8px; }
.ac-tag {
  padding: 1px 6px;
  border-radius: 999px;
  font-size: 0.62rem;
  font-weight: 600;
  background: var(--warning-soft);
  color: var(--warning);
}
.ac-tag.enabled, .ac-tag.approved { background: var(--success-soft); color: var(--success); }
.ac-tag.dismissed, .ac-tag.rejected { background: var(--surface); color: var(--muted); }

.rule-logic { display: flex; flex-direction: column; gap: 3px; font-size: 0.72rem; }
.rl-k {
  display: inline-block;
  padding: 0 5px;
  border-radius: 4px;
  background: var(--accent-soft);
  color: var(--ios-blue);
  font-weight: 700;
  margin-right: 4px;
  font-size: 0.64rem;
}
.rl-k--then { background: var(--success-soft); color: var(--success); }

.report-pre {
  margin: 0;
  padding: 7px 9px;
  border-radius: 8px;
  background: var(--surface);
  font-family: var(--font-mono);
  font-size: 0.66rem;
  white-space: pre-wrap;
  color: var(--ink-soft);
}

.gate-desc { font-weight: 600; color: var(--ink); }
.gate-meta { font-size: 0.66rem; color: var(--muted); }
.ac-actions { display: flex; gap: 6px; }
.ac-btn {
  padding: 4px 10px;
  border-radius: 999px;
  border: 1px solid var(--border-strong);
  background: var(--surface);
  color: var(--ink);
  font-size: 0.68rem;
  font-weight: 600;
  cursor: pointer;
}
.ac-btn--ok { background: var(--ios-blue); border-color: transparent; color: #fff; }
.ac-btn--danger { background: var(--ios-red); border-color: transparent; color: #fff; }

.mini-seg { display: grid; grid-template-columns: repeat(3, 1fr); gap: 2px; padding: 2px; border-radius: 999px; background: var(--surface-muted); border: 1px solid var(--border); }
.mini-seg-btn { border: none; background: transparent; color: var(--muted); font-size: 0.68rem; font-weight: 600; padding: 4px 6px; border-radius: 999px; cursor: pointer; }
.mini-seg-btn.is-active { background: var(--surface); color: var(--ink); box-shadow: 0 1px 4px rgba(15, 23, 42, 0.12); }

.tab-body { display: flex; flex-direction: column; gap: 8px; overflow-y: auto; }
.rule-item, .ev-card, .audit-item {
  padding: 9px 10px;
  border-radius: 10px;
  background: var(--surface-muted);
  border: 1px solid var(--border);
  font-size: 0.7rem;
}
.ri-head { display: flex; justify-content: space-between; align-items: center; margin-bottom: 4px; }
.ri-text { color: var(--ink-soft); line-height: 1.4; }
.ios-switch--sm { width: 34px; height: 20px; }
.ios-switch--sm .ios-switch-track::after { width: 16px; height: 16px; }
.ios-switch--sm input:checked + .ios-switch-track::after { transform: translateX(14px); }

.ev-id { display: inline-block; font-family: var(--font-pixel); font-size: 0.85rem; color: var(--ios-blue); margin-bottom: 6px; }
.ev-kv { display: flex; justify-content: space-between; gap: 6px; margin-bottom: 3px; }
.ev-note { margin: 6px 0 0; color: var(--muted); line-height: 1.45; }

.audit-item { display: flex; flex-direction: column; gap: 2px; }
.audit-ts { font-family: var(--font-mono); font-size: 0.62rem; color: var(--muted); }
.audit-txt { color: var(--ink-soft); }
.empty-hint { font-size: 0.7rem; color: var(--muted); line-height: 1.5; padding: 8px 4px; }

.antx-bubble :deep(.ant-bubble-content) { font-family: var(--font-sans); font-size: 0.75rem; line-height: 1.52; padding: 8px 12px; min-height: 0; }
.antx-prompts :deep(.ant-prompts-list) { gap: 5px; }
.antx-prompts :deep(.ant-prompts-item) { padding: 4px 10px; border-radius: 999px; font-size: 0.69rem; min-height: 0; }
.antx-sender :deep(.ant-sender-content) { padding: 4px 8px; }

@media (max-width: 1120px) {
  .bot-layout { grid-template-columns: 1fr; }
}
</style>
