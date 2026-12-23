import DefaultTheme from 'vitepress/theme-without-fonts'
import type { Theme } from 'vitepress'
import '@fontsource-variable/archivo/wdth.css'
import './style.css'
import Landing from './Landing.vue'

export default {
  extends: DefaultTheme,
  enhanceApp({ app }) {
    // index.md picks it with "layout: landing".
    app.component('landing', Landing)
  },
} satisfies Theme
