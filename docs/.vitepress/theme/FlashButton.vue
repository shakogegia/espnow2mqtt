<script setup lang="ts">
import { onMounted, onUnmounted, ref } from 'vue'
import { withBase } from 'vitepress'

const props = defineProps<{ firmware: 'bridge' | 'bridge-usb' | 'test-device' | 'sensor'; label: string }>()

// The Docs workflow puts the firmware of the latest release there.
const manifest = withBase(
  props.firmware === 'bridge-usb' ? '/firmware/bridge/manifest-usb.json' : `/firmware/${props.firmware}/manifest.json`,
)

const state = ref<'loading' | 'ready' | 'unsupported' | 'missing'>('loading')
const version = ref('')

// VitePress opens its search with "/". It can't see that somebody types into the installer's window, because the field
// is in a shadow tree, so it swallowed each slash of a Wi-Fi password.
function keepKeys(event: KeyboardEvent) {
  if ((event.target as Element).localName === 'ewt-install-dialog') event.stopPropagation()
}
onUnmounted(() => document.removeEventListener('keydown', keepKeys))

onMounted(async () => {
  document.addEventListener('keydown', keepKeys)
  // Safari, Firefox and phones have no Web Serial.
  if (!('serial' in navigator)) {
    state.value = 'unsupported'
    return
  }
  try {
    const response = await fetch(manifest)
    version.value = (await response.json()).version
    await import('esp-web-tools')
    state.value = 'ready'
  } catch {
    state.value = 'missing'
  }
})
</script>

<template>
  <div class="flash" aria-live="polite">
    <template v-if="state === 'ready'">
      <esp-web-install-button :manifest="manifest">
        <button slot="activate" class="flash-button">{{ label }}</button>
      </esp-web-install-button>
      <p>
        Version {{ version }} (<a :href="withBase('/changelog')">what’s new</a>). The installer finds out which chip your board has.
      </p>
    </template>
    <p v-else-if="state === 'unsupported'">
      <strong>This browser can't reach USB devices.</strong> Open this page on a computer, in the newest
      Chrome, Edge or Firefox.
    </p>
    <p v-else-if="state === 'missing'">
      <strong>There is no ready-made firmware right now.</strong> You can
      <a :href="withBase('/install')">install it with ESPHome</a> instead.
    </p>
    <p v-else>Looking for the latest version…</p>
  </div>
</template>
