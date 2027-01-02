<template>
  <ConfigProvider :theme="antdTheme">
    <section class="bot-page" :class="`persona-${persona}`">
      <div class="bot-layout">
        <!-- Main Stage: Dot / Gemini / GrokBot Inspired Companion -->
        <main class="hig-card bot-stage">
          <!-- Single-row refined header -->
          <div class="stage-head">
            <div class="bot-id">
              <OwlMascot :size="40" />
              <div class="bot-id-txt">
                <strong class="bot-name">OwlBot</strong>
                <span class="bot-mood">{{ activePersonaMeta.tagline }}</span>
              </div>
            </div>

            <!-- Persona / Response Style Switcher -->
            <div class="persona-seg" role="tablist" aria-label="回答风格">
              <button
                v-for="p in personas"
                :key="p.id"
                type="button"
                class="p-btn"
                :class="{ 'is-active': persona === p.id }"
                @click="switchPersona(p.id)"
              >
                <i class="p-dot" :style="{ background: p.color }"></i>
                <span>{{ p.label }}</span>
              </button>
            </div>

            <div class="head-actions">
              <button
                type="button"
                class="pro-pill"
                :class="{ 'is-on': proactiveOn }"
                @click="proactiveOn = !proactiveOn"
              >
                <i class="pro-dot"></i>
                <span>{{ proactiveOn ? '总管巡检 (SIM)' : '巡检已静默' }}</span>
              </button>
              <button type="button" class="nudge-btn" @click="triggerProactiveGift('功率模块温度骤升 +3.8°C')">
                模拟突发
              </button>
            </div>
          </div>

          <!-- Centered Reading Column -->
          <div ref="feedRef" class="bot-feed" aria-live="polite">
            <div class="feed-inner">
              <div v-for="msg in messages" :key="msg.id" class="msg-block">
                <!-- Proactive Gift Card (Dot-style unprompted insight) -->
                <div v-if="msg.isGift" class="gift-card">
                  <div class="gift-head">
                    <span class="gift-badge">主动洞察 · {{ activePersonaMeta.label }}</span>
                    <span class="gift-time">{{ msg.time }}</span>
                  </div>
                  <p class="gift-text">{{ msg.content }}</p>
                  <div class="gift-actions">
                    <button type="button" class="ac-btn ac-btn--ok" @click="sendPrompt('全系统联合会诊')">
                      发起联合会诊
                    </button>
                    <button type="button" class="ac-btn" @click="sendPrompt('生成实验体检报告')">
                      导出报告
                    </button>
                  </div>
                  <div class="tapback-wrap">
                    <div v-if="msg.reactions && msg.reactions.length" class="react-pills">
                      <button
                        v-for="em in msg.reactions"
                        :key="em"
                        type="button"
                        class="react-pill"
                        @click="toggleReaction(msg, em)"
                      >
                        {{ em }}
                      </button>
                    </div>
                    <div class="tapback-bar glass3d" role="group" aria-label="表情回应">
                      <button
                        v-for="em in reactionPalette"
                        :key="em"
                        type="button"
                        class="tb-btn"
                        :class="{ 'is-on': msg.reactions?.includes(em) }"
                        @click="toggleReaction(msg, em)"
                      >
                        {{ em }}
                      </button>
                    </div>
                  </div>
                </div>

                <!-- Standard Stream Message -->
                <template v-else>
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

                  <!-- Inline Memory Learned / Referenced Tag -->
                  <div v-if="msg.memoryRef" class="mem-ref-chip">
                    <LucideIcon name="database" :size="11" />
                    <span>{{ msg.memoryRef }}</span>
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
                    <div class="gate-meta">SIM 演示门禁（未连接真实云台，未执行真实限位校验）· 目标 {{ msg.actionGate.target }}</div>
                    <div v-if="msg.actionGate.status === 'pending'" class="ac-actions">
                      <button type="button" class="ac-btn ac-btn--ok" @click="resolveGate(msg.actionGate, true)">
                        批准执行
                      </button>
                      <button type="button" class="ac-btn ac-btn--danger" @click="resolveGate(msg.actionGate, false)">
                        拒绝
                      </button>
                    </div>
                  </div>
                  <!-- Inline Reaction Bar (appears on hover) -->
                  <div class="tapback-wrap" :class="{ 'is-user': msg.role === 'user' }">
                    <div v-if="msg.reactions && msg.reactions.length" class="react-pills">
                      <button
                        v-for="em in msg.reactions"
                        :key="em"
                        type="button"
                        class="react-pill"
                        @click="toggleReaction(msg, em)"
                      >
                        {{ em }}
                      </button>
                    </div>
                    <div v-if="msg.role === 'assistant'" class="tapback-bar glass3d" role="group" aria-label="表情回应">
                      <button
                        v-for="em in reactionPalette"
                        :key="em"
                        type="button"
                        class="tb-btn"
                        :class="{ 'is-on': msg.reactions?.includes(em) }"
                        @click="toggleReaction(msg, em)"
                      >
                        {{ em }}
                      </button>
                    </div>
                  </div>
                </template>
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
                placeholder="聊聊当前实验、让我「记住」你的偏好、编译规则或导出报告…"
                @submit="onSubmit"
              />
              <div class="privacy-row">
                <label class="privacy-chk">
                  <input v-model="shareContextOn" type="checkbox" />
                  <span>向后端附带记忆与规则（默认关闭）</span>
                </label>
                <span class="privacy-hint">SIM 预演模式</span>
              </div>
            </div>
          </div>
        </main>

        <!-- Right Rail: Memory Cards / Rules / Chronicle -->
        <aside class="hig-card rail-right">
          <div class="mini-seg seg-3" role="tablist">
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'memory' }" @click="rightTab = 'memory'">
              记忆 ({{ memories.length }})
            </button>
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'rules' }" @click="rightTab = 'rules'">
              规则 ({{ rules.length }})
            </button>
            <button type="button" class="mini-seg-btn" :class="{ 'is-active': rightTab === 'chronicle' }" @click="rightTab = 'chronicle'">
              编年史
            </button>
          </div>

          <!-- Living Memory Cards (autonomously distilled by OwlBot) -->
          <div v-if="rightTab === 'memory'" class="tab-body">
            <div class="mem-head-row">
              <div class="mem-caption">自动总结（本地 SIM 存储）</div>
              <label class="ios-switch ios-switch--sm" title="暂停/开启自动总结记忆">
                <input v-model="autoMemoryOn" type="checkbox" />
                <span class="ios-switch-track"></span>
              </label>
            </div>

            <div
              v-for="m in sortedMemories"
              :key="m.id"
              class="mem-card"
              :class="{ 'is-pinned': m.pinned }"
            >
              <div class="mc-head">
                <span class="mc-cat">{{ m.category }}</span>
                <div class="mc-acts">
                  <button
                    type="button"
                    class="mc-icon-btn"
                    :title="m.pinned ? '取消置顶' : '置顶记忆'"
                    @click="togglePinMemory(m)"
                  >
                    {{ m.pinned ? '置顶中' : '置顶' }}
                  </button>
                  <button type="button" class="mc-icon-btn mc-del" title="遗忘" @click="forgetMemory(m.id)">×</button>
                </div>
              </div>
              <p class="mc-text">{{ m.text }}</p>
              <div class="mc-foot">
                <span class="mc-src">{{ m.source || '自动总结' }}</span>
              </div>
              <div class="mc-bar">
                <span class="mc-bar-fill" :style="{ width: `${m.weight}%` }"></span>
              </div>
            </div>
          </div>

          <!-- Active Automation Rules -->
          <div v-else-if="rightTab === 'rules'" class="tab-body">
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
          </div>

          <!-- Living Chronicle Journal -->
          <div v-else class="tab-body">
            <div v-for="item in chronicle" :key="item.id" class="chr-item">
              <span class="chr-ts">{{ item.ts }}</span>
              <span class="chr-txt">{{ item.text }}</span>
            </div>
          </div>
        </aside>
      </div>
    </section>
  </ConfigProvider>
</template>

<script setup>
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import { ConfigProvider, theme as antdThemeTokens } from 'ant-design-vue'
import { Bubble, Prompts, Sender, ThoughtChain } from 'ant-design-x-vue'
import LucideIcon from '../../components/LucideIcon.vue'
import OwlMascot from '../../components/OwlMascot.vue'
import { requestAssistantAgent } from '../../api/telemetryClient.js'
import { workbenchStore } from '../../stores/workbenchStore.js'
import { computeNextMemoryId } from './memoryHelpers.js'

const STORAGE_KEY = 'owllab_memories_v1'

const personas = [
  { id: 'warm', label: '温暖伙伴', color: '#f97316', tagline: '像 Dot 一样记住你的习惯与节奏' },
  { id: 'witty', label: '毒舌极客', color: '#8b5cf6', tagline: '像 Grok 一样犀利直接、少废话' },
  { id: 'precision', label: '严谨科研', color: '#007aff', tagline: '像 Gemini 一样用证据说话' },
]

const persona = ref(workbenchStore.settings.aiDefaultPersona || 'warm')
const proactiveOn = ref(true)
const autoMemoryOn = ref(true)
const shareContextOn = ref(false)
const rightTab = ref('memory')
const loading = ref(false)
const inputText = ref('')
const feedRef = ref(null)
let isUnmounted = false

const activePersonaMeta = computed(
  () => personas.find((p) => p.id === persona.value) || personas[0],
)

const antdTheme = computed(() => ({
  algorithm:
    workbenchStore.theme === 'dark'
      ? antdThemeTokens.darkAlgorithm
      : antdThemeTokens.defaultAlgorithm,
  token: {
    colorPrimary: activePersonaMeta.value.color,
    fontFamily: 'var(--font-sans)',
    borderRadius: 14,
    fontSize: 13,
  },
}))

const defaultMemories = [
  { id: 1, category: '课设目标', text: '正在打磨 OwlLAB 操作系统课设，答辩重点是 ADS v2 (EDF-VD) 九线程调度。', pinned: true, weight: 95, source: 'SIM 预置示例' },
  { id: 2, category: '硬件基线', text: '主控 Hi3861，彩屏终端 ESP32 + ST7796S，标定版本示例 cal_id=#3 (RMSE 14.2mm)。', pinned: true, weight: 88, source: 'SIM 预置示例' },
  { id: 3, category: '审美偏好', text: '偏好 Apple HIG + 液态玻璃极简风格，反感多余按钮和花哨表情。', pinned: false, weight: 76, source: 'SIM 预置示例' },
]

function loadMemories() {
  try {
    const raw = localStorage.getItem(STORAGE_KEY)
    if (raw === null) {
      return defaultMemories.map((m) => ({ ...m }))
    }
    const parsed = JSON.parse(raw)
    if (Array.isArray(parsed)) return parsed
  } catch {
    // ignore storage errors
  }
  return defaultMemories.map((m) => ({ ...m }))
}

const memories = ref(loadMemories())
const sortedMemories = computed(() =>
  [...memories.value].sort((a, b) => Number(b.pinned) - Number(a.pinned) || b.weight - a.weight),
)

watch(
  () => workbenchStore.memoryClearSeq,
  () => {
    memories.value = []
    addChronicle('已清空全部长期记忆')
  },
)

watch(
  memories,
  (val) => {
    try {
      localStorage.setItem(STORAGE_KEY, JSON.stringify(val))
    } catch {
      // ignore storage errors
    }
  },
  { deep: true },
)

const rules = ref([
  {
    id: 1,
    name: '强光过热联动',
    condition: 'T̂ ≥ 29°C 且 Lux ≥ 750lx',
    action: '对主热源执行 5×5 加密扫描，并弹性降频 OledUi',
    enabled: true,
  },
])

const chronicle = ref([
  { id: 1, ts: '16:10', text: 'OwlBot 初始化完成，载入 3 条长期记忆卡片。' },
  { id: 2, ts: '16:12', text: '关联硬件上下文：ADS v2 Miss=0 · 主热源 39.2°C。' },
])

const promptItems = [
  { key: 'council', label: '全系统联合会诊' },
  { key: 'rule', label: '创建规则：超 29°C 且强光时加密扫温' },
  { key: 'report', label: '生成实验体检报告' },
  { key: 'chat', label: '今天调课设有点累，答辩时我打算切深色模式演示' },
]

const reactionPalette = ['💗', '👍', '👎', '‼️', '😂', '✅']

let nextId = computeNextMemoryId(memories.value, 20)
let giftTimer = null
const lastPatrolCheck = ref(nowStr())

const messages = ref([
  {
    id: 1,
    role: 'assistant',
    content: '嗨，我一直在留意你的 OwlLAB 实验台。记得你正在冲刺 ADS v2 (EDF-VD) 课设——目前 9 线程 Miss=0，热场主热源稳在 39.2°C。想让我换种风格陪你聊，或者直接说「记住…」让我更新长期记忆都可以。',
    memoryRef: '引用记忆：正在打磨 OwlLAB 操作系统课设 · 偏好极简风格',
  },
])

function nowStr() {
  const d = new Date()
  return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`
}

function addChronicle(text) {
  chronicle.value.unshift({ id: nextId++, ts: nowStr(), text })
}

function switchPersona(id) {
  persona.value = id
  const meta = personas.find((p) => p.id === id)
  addChronicle(`切换人格风格为「${meta.label}」`)
  workbenchStore.showToast(`已切换至「${meta.label}」风格`)
}

function togglePinMemory(m) {
  m.pinned = !m.pinned
  m.weight = m.pinned ? 98 : 75
}

function forgetMemory(id) {
  memories.value = memories.value.filter((m) => m.id !== id)
  addChronicle('遗忘了一条记忆卡片')
}

function autoDistillMemory(prompt) {
  if (!autoMemoryOn.value) return null
  const q = prompt.trim()
  if (/不要记|别记|不用记|别存|不喜欢|不打算|不想|不要用/.test(q)) {
    return null
  }
  let candidate = null
  if (/深色|暗色|dark/i.test(q)) {
    candidate = { category: '显示偏好', text: '用户计划在答辩或演示时优先使用深色模式界面。' }
  } else if (/累|熬夜|困|休息|压力/.test(q)) {
    candidate = { category: '状态观察', text: '近期连续调试课设较疲劳，建议交互保持简洁并适当提醒休息。' }
  } else if (/喜欢|偏好|习惯|常用|打算/.test(q)) {
    candidate = { category: '行为偏好', text: `从对话中总结：${q.slice(0, 32)}${q.length > 32 ? '…' : ''}` }
  }
  if (!candidate) return null
  if (memories.value.some((m) => m.text === candidate.text)) return null
  memories.value.unshift({
    id: nextId++,
    ...candidate,
    pinned: false,
    weight: 84,
    source: `自动总结于 ${nowStr()}`,
  })
  addChronicle(`自动总结新记忆：「${candidate.text}」`)
  return `已自动总结记忆：${candidate.text}`
}

function approveRule(draft) {
  draft.status = 'enabled'
  rules.value.unshift({ id: nextId++, name: draft.name, condition: draft.condition, action: draft.action, enabled: true })
  rightTab.value = 'rules'
  addChronicle(`[SIM] 本地启用规则草案：「${draft.name}」（未下发后端）`)
  workbenchStore.showToast(`[SIM] 规则「${draft.name}」仅在本地启用`)
}

function dismissRule(draft) {
  draft.status = 'dismissed'
}

function resolveGate(gate, approved) {
  gate.status = approved ? 'approved' : 'rejected'
  addChronicle(`[SIM] ${approved ? '批准演示' : '拒绝'}动作：${gate.summary}`)
  workbenchStore.showToast(approved ? '[SIM] 已记录本地确认（未下发真实硬件）' : '[SIM] 已拦截该动作')
}

function downloadReport(report) {
  const blob = new Blob([report.markdown], { type: 'text/markdown;charset=utf-8' })
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = `OwlLAB_Report_${Date.now()}.md`
  a.click()
  addChronicle(`导出实验报告：${report.title}`)
  workbenchStore.showToast('已导出 Markdown 报告')
}

async function scrollBottom() {
  await nextTick()
  if (feedRef.value) feedRef.value.scrollTop = feedRef.value.scrollHeight
}

function styleText(warm, witty, precision) {
  if (persona.value === 'witty') return witty
  if (persona.value === 'precision') return precision
  return warm
}

function toggleReaction(msg, emoji) {
  if (!Array.isArray(msg.reactions)) msg.reactions = []
  const idx = msg.reactions.indexOf(emoji)
  if (idx >= 0) {
    msg.reactions.splice(idx, 1)
  } else {
    msg.reactions.push(emoji)
    addChronicle(`对消息回应了表情 ${emoji}`)
  }
}

function pickBotReaction(prompt) {
  if (/累|熬夜|困|休息|压力/.test(prompt)) return '💗'
  if (/急停|异常|告警|突发|过热|危险/.test(prompt)) return '‼️'
  if (/规则|报告|导出|会诊|创建|生成/.test(prompt)) return '✅'
  if (/哈哈|笑|逗|毒舌/.test(prompt)) return '😂'
  return '👍'
}

function triggerProactiveGift(reason = '功率模块温度骤升 +3.8°C') {
  const text = styleText(
    `[SIM 演示突发] ${reason}。平时我都静默待命，这是手动触发的突发提醒示例——要不要看看联合会诊或报告样例？`,
    `[SIM 演示突发] ${reason}。这是本地演示告警，不代表真实硬件异常。`,
    `[SIM 演示突发] 触发本地提醒示例：${reason}（非板端实测事件）。`,
  )
  messages.value.push({ id: nextId++, role: 'assistant', isGift: true, time: nowStr(), content: text, reactions: [] })
  workbenchStore.setMascotState('alert', '突发提醒（SIM）', 5000)
  addChronicle(`[SIM] 演示突发提醒：${reason}`)
  scrollBottom()
}

function buildPersonaReply(prompt) {
  const q = prompt.trim()
  const distilled = autoDistillMemory(q)

  // Feature 2: Rule Compiler (SIM template with basic intent reflection)
  if (/规则|如果|超过|当.*自动|联动/.test(q)) {
    const notifyOnly = /只提醒|仅提醒|不执行|不要动作|别执行/.test(q)
    const condMatch = q.match(/(?:如果|当)([^，。,.]+)/)
    const condition = condMatch ? condMatch[1].trim() : 'T̂ ≥ 29.0°C 且 BH1750 ≥ 750 lx（持续 10s）'
    const action = notifyOnly
      ? '仅发送提醒通知（不执行任何硬件动作）'
      : '主热源 5×5 加密扫温 + OledUiTask 弹性降频 1.6×（SIM 草案）'
    return {
      council: [
        { key: '1', title: '意图解析（SIM）', status: 'success', description: notifyOnly ? '识别为仅提醒规则' : '识别为 IF-THEN 联动规则草案' },
        { key: '2', title: '本地模板校验', status: 'success', description: '未连接后端，不会自动下发硬件' },
      ],
      content: styleText(
        '我已经按你的意思整理成一条本地规则草案啦（SIM 模板，未下发后端）：',
        '大白话整理成规则草案了——仅在前端本地演示，不会真动板子：',
        '已按用户输入生成结构化 IF-THEN 规则草案（SIM 预演，未下发后端）：',
      ),
      ruleDraft: {
        name: notifyOnly ? '条件提醒规则（SIM）' : '自动巡检规则草案（SIM）',
        condition,
        action,
        status: 'pending',
      },
    }
  }

  // Feature 3: Report Export (clearly marked SIM sample)
  if (/报告|摘要|导出|体检报告/.test(q)) {
    const md = `# OwlLAB 系统联合体检报告（SIM 演示样例）\n\n> ⚠️ **注意**：以下指标为前端离线演示样例，非真实数据库实测数据，不可直接作为正式实验或答辩实测依据。\n\n- 生成时间：${new Date().toLocaleString()}\n- 回答风格：${activePersonaMeta.value.label}\n- 调度引擎：ADS v2 (EDF-VD 混合关键)\n\n## 1. 环境监测 [SIM 示例]\n- 温度 T̂：24.6°C（RTS 双向平滑），湿度 51%，光照 820 lx\n\n## 2. 实时内核 [SIM 示例]\n- Miss：0 · U(t)：63% · p99 抖动：1.2 ms · 最大栈水位：69%\n\n## 3. 热场与标定 [SIM 示例]\n- cal_id=#3（RMSE 14.2mm）· 主热源峰值：39.2°C\n`
    return {
      council: [
        { key: '1', title: '采集环境样例（SIM）', status: 'success', description: '离线演示数据' },
        { key: '2', title: '汇总内核样例（SIM）', status: 'success', description: '非板端实测轨迹' },
      ],
      content: styleText(
        '帮你生成了 Markdown 报告样例（已标注 SIM 演示数据，正式答辩请替换为真实实验记录）：',
        '报告样例给你码好了，上面标明了是 SIM 演示数据，别直接当实测用哦：',
        '已生成 Markdown 演示报告模板（所有数值均标注 [SIM 示例]）：',
      ),
      report: { title: 'OwlLAB 体检报告（SIM 样例）', preview: md.slice(0, 240) + '…', markdown: md },
    }
  }

  // Feature 1: Multi-Agent Council (only attach actionGate when scan/council explicitly requested)
  const needsGate = /会诊|复测|扫描|检查热源/.test(q)
  if (!needsGate) {
    return {
      content: styleText(
        `收到～「${q.slice(0, 40)}」。当前我在离线 SIM 演示模式陪你调试，你可以让我发起「全系统联合会诊」、写一条规则或导出报告样例。`,
        `听到了：「${q.slice(0, 40)}」。离线演示模式中，有事直接点快捷提示或喊我做会诊。`,
        `已收到输入（离线 SIM 模式）。如需分析演示指标，请发起「全系统联合会诊」或「生成实验体检报告」。`,
      ),
      memoryRef: distilled || undefined,
    }
  }

  return {
    council: [
      { key: 'env', title: '环境分析官 (SIM)', status: 'success', description: '光照 820lx，温度平稳抬升（示例）' },
      { key: 'ads', title: '内核调度官 (SIM)', status: 'success', description: 'EDF-VD 演示参数：Miss=0，U(t)=63%' },
      { key: 'therm', title: '热场光学官 (SIM)', status: 'success', description: '主热源示例 39.2°C，cal_id=#3 RMSE=14.2mm' },
    ],
    content: styleText(
      '[SIM 演示会诊] 三位专家的演示结论：当前示例指标稳健，主热源 39.2°C。如需演练确认流程，可点击下方模拟门禁：',
      '[SIM 演示会诊] 示例数据里内核挺稳、热场有块 39.2°C 热点。想走一遍审批流就点下面：',
      '[SIM 演示会诊] 离线示例指标：Miss=0，p99=1.2ms，U(t)=63%，热源峰值 39.2°C（非实测）。下方为模拟门禁卡片：',
    ),
    memoryRef: distilled || '引用记忆：SIM 预置示例',
    actionGate: {
      summary: '对主热源 (u=0.68, v=0.38) 执行 5×5 局部加密红外复测（SIM 演练）',
      target: 'ESP32 云台 · cal_id=#3（未连接）',
      status: 'pending',
    },
  }
}

async function sendPrompt(text) {
  const prompt = String(text || '').trim()
  if (!prompt || loading.value) return
  const userMsg = { id: nextId++, role: 'user', content: prompt, reactions: [pickBotReaction(prompt)] }
  messages.value.push(userMsg)
  await scrollBottom()

  loading.value = true
  workbenchStore.setMascotState('thinking', '正在思考分析…')
  try {
    const payload = {
      prompt,
      persona: persona.value,
      ...(shareContextOn.value ? { memories: memories.value, rules: rules.value } : {}),
    }
    const data = await requestAssistantAgent(payload)
    if (isUnmounted) return
    if (typeof data?.reply === 'string' && data.reply.trim()) {
      messages.value.push({ id: nextId++, role: 'assistant', content: data.reply.trim(), council: data.council || [] })
    } else {
      messages.value.push({ id: nextId++, role: 'assistant', ...buildPersonaReply(prompt) })
    }
    workbenchStore.setMascotState('success', '回复已就绪', 3200)
  } catch {
    if (isUnmounted) return
    messages.value.push({ id: nextId++, role: 'assistant', ...buildPersonaReply(prompt) })
    workbenchStore.setMascotState('success', '回复已就绪', 3200)
  } finally {
    if (!isUnmounted) {
      loading.value = false
      await scrollBottom()
    }
  }
}

function onSubmit(val) {
  const text = typeof val === 'string' && val.trim() ? val : inputText.value
  inputText.value = ''
  sendPrompt(text)
}

watch(
  () => workbenchStore.emergencyStopSeq,
  () => {
    if (proactiveOn.value) {
      triggerProactiveGift('检测到全局 STOP 急停抢占')
    }
  },
)

onMounted(() => {
  // Silent steward patrol respecting user-configured interval
  const intervalMs = Math.max(5, Number(workbenchStore.settings.patrolIntervalSec) || 10) * 1000
  giftTimer = setInterval(() => {
    if (proactiveOn.value) {
      lastPatrolCheck.value = nowStr()
    }
  }, intervalMs)
})

onBeforeUnmount(() => {
  isUnmounted = true
  if (giftTimer) clearInterval(giftTimer)
})
</script>

<style scoped>
.bot-page { display: flex; flex-direction: column; }

.bot-layout {
  display: grid;
  grid-template-columns: minmax(0, 1fr) 312px;
  gap: 14px;
  align-items: stretch;
  height: calc(100vh - 160px);
  min-height: 540px;
  max-height: 760px;
}

.bot-stage { padding: 0; display: flex; flex-direction: column; overflow: hidden; min-height: 0; }

.stage-head {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 10px;
  flex-wrap: wrap;
  padding: 12px 16px;
  border-bottom: 1px solid var(--border);
}

.bot-id { display: inline-flex; align-items: center; gap: 9px; }
.bot-orb {
  width: 28px; height: 28px; border-radius: 50%; display: grid; place-items: center; color: #fff;
  background: linear-gradient(135deg, #f97316, #fb7185);
  box-shadow: 0 4px 14px rgba(249, 115, 22, 0.32);
  transition: background 280ms ease, box-shadow 280ms ease;
}
.persona-witty .bot-orb { background: linear-gradient(135deg, #8b5cf6, #06b6d4); box-shadow: 0 4px 14px rgba(139, 92, 246, 0.34); }
.persona-precision .bot-orb { background: linear-gradient(135deg, #007aff, #38bdf8); box-shadow: 0 4px 14px rgba(0, 122, 255, 0.32); }

.bot-id-txt { display: flex; flex-direction: column; line-height: 1.15; }
.bot-name { font-size: 0.9rem; font-weight: 700; }
.bot-mood { font-size: 0.65rem; color: var(--muted); }

.persona-seg {
  display: inline-flex; gap: 2px; padding: 3px; border-radius: 999px;
  background: var(--surface-muted); border: 1px solid var(--border);
}
.p-btn {
  display: inline-flex; align-items: center; gap: 5px;
  border: none; background: transparent; color: var(--muted);
  font-size: 0.7rem; font-weight: 600; padding: 4px 10px; border-radius: 999px; cursor: pointer;
}
.p-btn.is-active { background: var(--surface); color: var(--ink); box-shadow: 0 1px 4px rgba(15, 23, 42, 0.1); }
.p-dot { width: 6px; height: 6px; border-radius: 50%; }

.head-actions { display: inline-flex; align-items: center; gap: 6px; }
.pro-pill {
  display: inline-flex; align-items: center; gap: 5px;
  padding: 4px 9px; border-radius: 999px; border: 1px solid var(--border);
  background: var(--surface-muted); color: var(--muted); font-size: 0.68rem; font-weight: 600; cursor: pointer;
}
.pro-dot { width: 6px; height: 6px; border-radius: 50%; background: var(--muted); }
.pro-pill.is-on { color: var(--success); border-color: rgba(52, 199, 89, 0.32); background: var(--success-soft); }
.pro-pill.is-on .pro-dot { background: var(--ios-green); }

.nudge-btn {
  padding: 4px 10px; border-radius: 999px; border: 1px solid var(--border-strong);
  background: var(--surface); color: var(--ink); font-size: 0.68rem; font-weight: 600; cursor: pointer;
}

.bot-feed { flex: 1; overflow-y: auto; padding: 18px 20px; scrollbar-width: thin; }
.feed-inner { max-width: 700px; width: 100%; margin: 0 auto; display: flex; flex-direction: column; gap: 15px; }
.msg-block { display: flex; flex-direction: column; gap: 7px; }

.gift-card {
  padding: 13px 15px; border-radius: 16px;
  background: linear-gradient(135deg, rgba(249, 115, 22, 0.08), rgba(0, 122, 255, 0.05));
  border: 1px solid rgba(249, 115, 22, 0.25);
  display: flex; flex-direction: column; gap: 7px;
}
.persona-witty .gift-card { background: linear-gradient(135deg, rgba(139, 92, 246, 0.1), rgba(6, 182, 212, 0.06)); border-color: rgba(139, 92, 246, 0.28); }
.persona-precision .gift-card { background: linear-gradient(135deg, rgba(0, 122, 255, 0.08), rgba(56, 189, 248, 0.04)); border-color: rgba(0, 122, 255, 0.25); }
.gift-head { display: flex; justify-content: space-between; font-size: 0.66rem; color: var(--muted); }
.gift-badge { font-weight: 700; color: var(--ink-soft); }
.gift-text { margin: 0; font-size: 0.8rem; line-height: 1.58; color: var(--ink); }
.gift-actions { display: flex; gap: 6px; }

.mem-ref-chip {
  display: inline-flex; align-items: center; gap: 5px; align-self: flex-start;
  padding: 2px 9px; border-radius: 999px; font-size: 0.65rem;
  color: var(--muted); background: var(--surface-muted); border: 1px solid var(--border);
}

.council-box { padding: 10px 14px; border-radius: 14px; background: var(--surface-muted); border: 1px solid var(--border); }

.artifact-card {
  padding: 12px 14px; border-radius: 14px; background: var(--surface-muted);
  border: 1px solid var(--border); border-left-width: 3px;
  display: flex; flex-direction: column; gap: 7px; font-size: 0.76rem;
}
.artifact-card--rule { border-left-color: #007aff; }
.artifact-card--report { border-left-color: #34c759; }
.artifact-card--gate { border-left-color: #ff9500; }

.ac-head { display: flex; justify-content: space-between; align-items: center; gap: 8px; }
.ac-title { display: inline-flex; align-items: center; gap: 6px; font-weight: 600; }
.ac-tag { padding: 2px 8px; border-radius: 999px; font-size: 0.64rem; font-weight: 600; background: var(--warning-soft); color: var(--warning); }
.ac-tag.enabled, .ac-tag.approved { background: var(--success-soft); color: var(--success); }
.ac-tag.dismissed, .ac-tag.rejected { background: var(--surface); color: var(--muted); }
.rule-logic { display: flex; flex-direction: column; gap: 4px; font-size: 0.74rem; color: var(--ink-soft); }
.rl-k, .ri-k { display: inline-block; padding: 0 5px; border-radius: 4px; background: var(--accent-soft); color: var(--ios-blue); font-weight: 700; font-size: 0.62rem; margin-right: 4px; }
.rl-k--then, .ri-k--ok { background: var(--success-soft); color: var(--success); }
.report-pre { margin: 0; padding: 9px 11px; border-radius: 10px; background: var(--surface); border: 1px solid var(--border); font-family: var(--font-mono); font-size: 0.67rem; line-height: 1.5; white-space: pre-wrap; color: var(--ink-soft); }
.gate-desc { font-weight: 600; }
.gate-meta { font-size: 0.68rem; color: var(--muted); }
.ac-actions { display: flex; gap: 6px; }
.ac-btn { padding: 5px 12px; border-radius: 999px; border: 1px solid var(--border-strong); background: var(--surface); color: var(--ink); font-size: 0.7rem; font-weight: 600; cursor: pointer; }
.ac-btn--ok { background: var(--ios-blue); border-color: transparent; color: #fff; }
.ac-btn--danger { background: var(--ios-red); border-color: transparent; color: #fff; }

.composer-dock { padding: 12px 18px 16px; border-top: 1px solid var(--border); background: var(--surface); }
.composer-inner { max-width: 700px; width: 100%; margin: 0 auto; display: flex; flex-direction: column; gap: 8px; }

.rail-right { padding: 14px; display: flex; flex-direction: column; gap: 12px; overflow: hidden; min-height: 0; }
.tapback-wrap {
  display: flex;
  align-items: center;
  gap: 6px;
  min-height: 22px;
}
.tapback-wrap.is-user {
  justify-content: flex-end;
}
.react-pills {
  display: inline-flex;
  gap: 4px;
}
.react-pill {
  padding: 1px 6px;
  border-radius: 999px;
  border: 1px solid var(--border);
  background: var(--surface);
  font-size: 0.72rem;
  cursor: pointer;
  box-shadow: var(--shadow-soft);
}
.tapback-bar {
  display: inline-flex;
  align-items: center;
  gap: 2px;
  padding: 2px 6px;
  border-radius: 999px;
  opacity: 0;
  transform: translateY(2px);
  transition: opacity 150ms ease, transform 150ms ease;
}
.msg-block:hover .tapback-bar,
.gift-card:hover .tapback-bar {
  opacity: 1;
  transform: translateY(0);
}
.tb-btn {
  border: none;
  background: transparent;
  padding: 2px 4px;
  border-radius: 50%;
  font-size: 0.78rem;
  cursor: pointer;
  transition: transform 120ms ease;
}
.tb-btn:hover {
  transform: scale(1.22);
}
.tb-btn.is-on {
  background: rgba(255, 255, 255, 0.2);
}
.mini-seg { display: grid; grid-template-columns: repeat(3, 1fr); gap: 2px; padding: 3px; border-radius: 999px; background: var(--surface-muted); border: 1px solid var(--border); }
.mini-seg-btn { border: none; background: transparent; color: var(--muted); font-size: 0.68rem; font-weight: 600; padding: 5px 4px; border-radius: 999px; cursor: pointer; }
.mini-seg-btn.is-active { background: var(--surface); color: var(--ink); box-shadow: 0 1px 4px rgba(15, 23, 42, 0.1); }

.tab-body { display: flex; flex-direction: column; gap: 9px; overflow-y: auto; }
.mem-caption {
  font-size: 0.67rem;
  color: var(--muted);
  padding: 2px 2px 4px;
}
.mc-foot {
  display: flex;
  justify-content: flex-end;
}
.mc-src {
  font-size: 0.61rem;
  color: var(--muted-light);
}

.mem-card { padding: 10px 12px; border-radius: 13px; background: var(--surface-muted); border: 1px solid var(--border); display: flex; flex-direction: column; gap: 6px; }
.mem-card.is-pinned { border-color: rgba(249, 115, 22, 0.38); }
.mc-head { display: flex; justify-content: space-between; align-items: center; }
.mc-cat { font-size: 0.62rem; font-weight: 700; padding: 1px 6px; border-radius: 999px; background: var(--surface); color: var(--ink-soft); }
.mc-acts { display: inline-flex; gap: 4px; }
.mc-icon-btn { border: none; background: transparent; color: var(--muted); font-size: 0.64rem; cursor: pointer; }
.mc-del:hover { color: var(--ios-red); }
.mc-text { margin: 0; font-size: 0.73rem; line-height: 1.48; color: var(--ink); }
.mc-bar { height: 3px; border-radius: 999px; background: rgba(120, 120, 128, 0.16); overflow: hidden; }
.mc-bar-fill { display: block; height: 100%; background: var(--ios-blue); }

.insp-card { padding: 11px 12px; border-radius: 13px; background: var(--surface-muted); border: 1px solid var(--border); font-size: 0.72rem; }
.ri-head { display: flex; justify-content: space-between; align-items: center; margin-bottom: 5px; }
.ri-text { color: var(--ink-soft); line-height: 1.45; margin-top: 2px; }
.ios-switch--sm { width: 34px; height: 20px; }
.ios-switch--sm .ios-switch-track::after { width: 16px; height: 16px; }
.ios-switch--sm input:checked + .ios-switch-track::after { transform: translateX(14px); }

.chr-item { padding: 9px 11px; border-radius: 11px; background: var(--surface-muted); border-left: 2px solid var(--ios-blue); display: flex; flex-direction: column; gap: 2px; font-size: 0.7rem; }
.chr-ts { font-family: var(--font-mono); font-size: 0.62rem; color: var(--muted); }
.chr-txt { color: var(--ink-soft); line-height: 1.4; }

.antx-bubble :deep(.ant-bubble-content) { font-family: var(--font-sans); font-size: 0.82rem; line-height: 1.62; padding: 9px 14px; }
.antx-prompts :deep(.ant-prompts-list) { gap: 6px; }
.antx-prompts :deep(.ant-prompts-item) { padding: 4px 11px; border-radius: 999px; font-size: 0.72rem; min-height: 0; }
.antx-sender :deep(.ant-sender-content) { padding: 6px 10px; }

@media (max-width: 1120px) {
  .bot-layout { grid-template-columns: 1fr; min-height: auto; }
}
</style>
