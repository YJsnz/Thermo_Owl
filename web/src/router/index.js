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
    meta: {
      title: '环境曲线',
    },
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
