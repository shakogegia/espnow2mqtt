import DefaultTheme from 'vitepress/theme'
import type { Theme } from 'vitepress'
import './style.css'
import Landing from './Landing.vue'

export default {
  extends: DefaultTheme,
  enhanceApp({ app }) {
    // index.md picks it with "layout: landing".
    app.component('landing', Landing)
  },
} satisfies Theme
