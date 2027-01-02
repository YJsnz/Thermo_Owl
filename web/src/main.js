import { createApp } from 'vue'
import MateChat from '@matechat/core'
import '@devui-design/icons/icomoon/devui-icon.css'
import App from './App.vue'
import router from './router/index.js'
import './style.css'

createApp(App).use(router).use(MateChat).mount('#app')
