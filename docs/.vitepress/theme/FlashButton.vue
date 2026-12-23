<script setup lang="ts">
import { onMounted, ref } from 'vue'
import { withBase } from 'vitepress'

const props = defineProps<{ firmware: 'bridge' | 'test-device'; label: string }>()

// The Docs workflow puts the firmware of the latest release there.
const manifest = withBase(`/firmware/${props.firmware}/manifest.json`)

const state = ref<'loading' | 'ready' | 'unsupported' | 'missing'>('loading')
const version = ref('')

onMounted(async () => {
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
      <p>Version {{ version }}. The installer finds out which chip your board has.</p>
    </template>
    <p v-else-if="state === 'unsupported'">
      <strong>This browser can't reach USB devices.</strong> Open this page on a computer, in Chrome
      or Edge.
    </p>
    <p v-else-if="state === 'missing'">
      <strong>There is no ready-made firmware right now.</strong>
      <a :href="withBase('/install')">Install it with ESPHome</a> instead.
    </p>
    <p v-else>Looking for the latest version…</p>
  </div>
</template>

<style scoped>
.flash {
  margin: 24px 0;
  padding: 24px;
  border: 1px solid var(--vp-c-divider);
  border-radius: 12px;
  background: var(--vp-c-bg-soft);
}
.flash p {
  margin: 0;
  color: var(--vp-c-text-2);
}
.flash p + p,
.flash esp-web-install-button + p {
  margin-top: 12px;
}
.flash-button {
  padding: 12px 24px;
  border-radius: 8px;
  background: var(--vp-c-brand-3);
  color: #fff;
  font-size: 17px;
  font-weight: 600;
  cursor: pointer;
}
.flash-button:hover {
  background: var(--vp-c-brand-2);
}
.flash-button:focus-visible {
  outline: 3px solid var(--vp-c-brand-1);
  outline-offset: 3px;
}
</style>
