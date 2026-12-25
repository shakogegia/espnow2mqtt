import DefaultTheme from 'vitepress/theme'
import { onContentUpdated, useData } from 'vitepress'
import type { Theme } from 'vitepress'
import { watch } from 'vue'
import './style.css'
import FlashButton from './FlashButton.vue'
import WifiButton from './WifiButton.vue'

export default {
  extends: DefaultTheme,
  setup() {
    // A <picture> follows the system. Here it has to follow the light and dark switch.
    const { isDark } = useData()
    const update = () =>
      document.querySelectorAll<HTMLSourceElement>('.vp-doc picture source').forEach((source) => {
        const written = (source.dataset.media ??= source.media)
        source.media = written.replace('(prefers-color-scheme: dark)', isDark.value ? '(min-width: 0)' : '(max-width: 0)')
      })
    onContentUpdated(update)
    watch(isDark, update)
  },
  enhanceApp({ app }) {
    app.component('FlashButton', FlashButton)
    app.component('WifiButton', WifiButton)
  },
} satisfies Theme
