import { defineConfig } from 'vitepress'

const REPO = 'https://github.com/shakogegia/espnow2mqtt'

export default defineConfig({
  title: 'espnow2mqtt',
  description: 'Battery-powered ESP32 devices in Home Assistant, over ESP-NOW and MQTT',
  lang: 'en',
  base: '/espnow2mqtt/',
  cleanUrls: true,
  srcExclude: ['README.md'],
  head: [
    ['link', { rel: 'icon', type: 'image/svg+xml', href: '/espnow2mqtt/icon.svg' }],
    ['meta', { property: 'og:title', content: 'espnow2mqtt' }],
    [
      'meta',
      {
        property: 'og:description',
        content: 'Battery-powered ESP32 devices in Home Assistant, over ESP-NOW and MQTT',
      },
    ],
  ],

  vue: {
    template: {
      // From ESP Web Tools
      compilerOptions: { isCustomElement: (tag) => tag === 'esp-web-install-button' },
    },
  },

  markdown: {
    config(md) {
      // Vue would run the Home Assistant templates in the text, such as {{ now() }}.
      const code = md.renderer.rules.code_inline!
      md.renderer.rules.code_inline = (tokens, i, ...rest) => {
        tokens[i].attrSet('v-pre', '')
        return code(tokens, i, ...rest)
      }

      // The docs also have to work on GitHub, so they link to files of the repo
      // with relative paths. The site has no such pages, so point those at GitHub.
      md.core.ruler.push('repo-links', (state) => {
        for (const block of state.tokens) {
          for (const token of block.children ?? []) {
            const href = token.type === 'link_open' && token.attrGet('href')
            if (href && href.startsWith('../')) {
              token.attrSet('href', `${REPO}/blob/main/${href.slice(3)}`)
            }
          }
        }
      })
    },
  },

  themeConfig: {
    logo: '/icon.svg',
    search: { provider: 'local' },
    outline: [2, 3],
    nav: [
      { text: 'Install', link: '/flash' },
      { text: 'Make a device', link: '/devices' },
      { text: 'How it works', link: '/design' },
    ],
    sidebar: [
      {
        text: 'Use it',
        items: [
          { text: 'Home', link: '/' },
          { text: 'Install from the browser', link: '/flash' },
          { text: 'Install with ESPHome', link: '/install' },
          { text: 'Make a device', link: '/devices' },
          { text: 'Update a device', link: '/updates' },
          { text: 'Home Assistant', link: '/home-assistant' },
          { text: 'Boards', link: '/boards' },
          { text: 'Print a case', link: '/enclosure' },
          { text: 'Troubleshooting', link: '/troubleshooting' },
          { text: 'Hardware test', link: '/hardware-test' },
        ],
      },
      {
        text: 'Understand it',
        items: [
          { text: 'Design', link: '/design' },
          { text: 'Protocol reference', link: '/protocol' },
          { text: 'Alternatives considered', link: '/alternatives' },
        ],
      },
    ],
    socialLinks: [{ icon: 'github', link: REPO }],
    editLink: { pattern: `${REPO}/edit/main/docs/:path`, text: 'Edit this page on GitHub' },
  },
})
