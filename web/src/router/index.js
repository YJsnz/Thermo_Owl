import { createRouter, createWebHistory } from 'vue-router'

const routes = [
  {
    path: '/',
    redirect: '/environment',
  },
  {
    path: '/environment',
    name: 'environment',
    component: () => import('../views/environment/EnvironmentView.vue'),
    meta: { title: '环境曲线' },
  },
  {
    path: '/map',
    name: 'map',
    component: () => import('../views/map/MapView.vue'),
    meta: { title: '热场地图' },
  },
  {
    path: '/diagnostics',
    name: 'diagnostics',
    component: () => import('../views/diagnostics/DiagnosticsView.vue'),
    meta: { title: '诊断与实验' },
  },
  {
    path: '/assistant',
    name: 'assistant',
    component: () => import('../views/assistant/AssistantView.vue'),
    meta: { title: 'AI 助手' },
  },
  {
    path: '/:pathMatch(.*)*',
    redirect: '/environment',
  },
]

const router = createRouter({
  history: createWebHistory(import.meta.env.BASE_URL),
  routes,
})

export default router
