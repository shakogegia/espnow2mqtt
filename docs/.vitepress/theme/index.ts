import DefaultTheme from 'vitepress/theme'
import { onContentUpdated, useData } from 'vitepress'
import type { Theme } from 'vitepress'
import { watch } from 'vue'
import './style.css'
import FlashButton from './FlashButton.vue'
import PacketFlow from './PacketFlow.vue'

export default {
  extends: DefaultTheme,
  setup() {
    // A <picture> follows the system. Here it has to follow the light and dark switch.
    const { isDark } = useData()
    const update = () =>
      document.querySelectorAll<HTMLSourceElement>('.vp-doc picture source').forEach((source) => {
        source.media = isDark.value ? 'all' : 'not all'
      })
    onContentUpdated(update)
    watch(isDark, update)
  },
  enhanceApp({ app }) {
    app.component('FlashButton', FlashButton)
    app.component('PacketFlow', PacketFlow)
  },
} satisfies Theme
