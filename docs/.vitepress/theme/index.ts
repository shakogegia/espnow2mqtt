import DefaultTheme from 'vitepress/theme'
import { onContentUpdated, useData, useRouter, withBase } from 'vitepress'
import type { Theme } from 'vitepress'
import { onMounted, watch } from 'vue'
import './style.css'
import BoardCurrents from './BoardCurrents.vue'
import ConvertConfig from './ConvertConfig.vue'
import FlashButton from './FlashButton.vue'
import WifiButton from './WifiButton.vue'
import { movedTo } from './moved'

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
    // The bridge, the app and old release notes link to sections that are on another page now.
    const router = useRouter()
    onMounted(() => {
      const target = movedTo(location.pathname.slice(withBase('/').length), location.hash)
      if (target) router.go(withBase(target))
    })
    onContentUpdated(update)
    watch(isDark, update)
  },
  enhanceApp({ app }) {
    app.component('BoardCurrents', BoardCurrents)
    app.component('ConvertConfig', ConvertConfig)
    app.component('FlashButton', FlashButton)
    app.component('WifiButton', WifiButton)
  },
} satisfies Theme
