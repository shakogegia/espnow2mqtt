import DefaultTheme from 'vitepress/theme'
import type { Theme } from 'vitepress'
import './style.css'
import PacketFlow from './PacketFlow.vue'

export default {
  extends: DefaultTheme,
  enhanceApp({ app }) {
    app.component('PacketFlow', PacketFlow)
  },
} satisfies Theme
