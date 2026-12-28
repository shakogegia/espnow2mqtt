import { markDiff, withTabs } from './diff'
import type { Plugin } from 'vite'
import { defineConfig } from 'vitepress'

const REPO = 'https://github.com/shakogegia/espnow2mqtt'

// The installer only says "Your ESP8266 board is not supported". An ESP8266 can be a device, so the bridge's
// installer says that instead. The text is in the library's code, and nothing on the page can change it.
const esp8266Message: Plugin = {
  name: 'esp8266-message',
  transform(code, id) {
    if (!/esp-web-tools\/dist\/flash\.js$/.test(id)) return
    const message = 'message: `Your ${chipFamily} board is not supported.`'
    if (!code.includes(message)) this.error('ESP Web Tools has another message for boards without a build')
    const better =
      "An ESP8266 can't be the bridge, because the bridge needs an ESP32. It can be a device: use " +
      '"Try a test device" in the menu of this website.'
    return code.replace(
      message,
      () =>
        `message: chipFamily === "ESP8266" && manifest.name === "ESP-NOW Bridge" ? ${JSON.stringify(better)} : ` +
        message.slice('message: '.length),
    )
  },
}

// The installer's window hides the password while you type, and on failure it only says "Unable to connect". A board
// can't tell a wrong password from other trouble, so people have to see what they typed. Browsers may also fill in a
// saved password by themselves, unless the field shows it.
const visiblePassword: Plugin = {
  name: 'visible-password',
  transform(code, id) {
    if (!/esp-web-tools\/dist\/install-dialog\.js$/.test(id)) return
    const changes = [
      ['type="password"', 'type="text" autocomplete="off"'],
      [
        'error = "Unable to connect"',
        'error = "The board couldn\'t connect. Check the password. If it is right, close this window and use the button ' +
          '\\"Connect to Wi-Fi\\" on this page, which says why it fails."',
      ],
    ]
    for (const [from, to] of changes) {
      if (code.split(from).length !== 2) this.error(`ESP Web Tools has no single ${from}`)
      code = code.replace(from, () => to)
    }
    return code
  },
}

export default defineConfig({
  title: 'espnow2mqtt',
  description: 'ESP-NOW to MQTT bridge (gateway) for Home Assistant, for battery-powered ESP32 and ESP8266 devices',
  lang: 'en',
  base: '/espnow2mqtt/',
  cleanUrls: true,
  srcExclude: ['README.md', 'parts/**'],
  // For search engines. The address ends with the base, because the site is not at the top of its host.
  sitemap: { hostname: 'https://shakogegia.github.io/espnow2mqtt/' },
  head: [
    ['link', { rel: 'icon', type: 'image/svg+xml', href: '/espnow2mqtt/icon.svg' }],
    ['meta', { property: 'og:title', content: 'espnow2mqtt' }],
    [
      'meta',
      {
        property: 'og:description',
        content: 'ESP-NOW to MQTT bridge (gateway) for Home Assistant, for battery-powered ESP32 and ESP8266 devices',
      },
    ],
    // The picture that a link to the site shows on X, Mastodon and in chats
    ['meta', { property: 'og:image', content: 'https://shakogegia.github.io/espnow2mqtt/social.png' }],
    ['meta', { property: 'og:image:alt', content: 'Devices talk to the bridge over ESP-NOW, and the bridge talks to Home Assistant' }],
    ['meta', { name: 'twitter:card', content: 'summary_large_image' }],
  ],

  vite: {
    plugins: [esp8266Message, visiblePassword],
    // The list of boards is a file of the integration
    server: { fs: { allow: ['..'] } },
  },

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

      // The page "What's new" is the changelog without its introduction and what isn't released yet.
      md.core.ruler.before('normalize', 'changelog', (state) => {
        if (state.env.relativePath !== 'changelog.md') return
        state.src = state.src
          .replace(/^# Changelog$[^]*?(?=^## \[\d)/m, '')
          .replace(/^## \[(\d+)\.(\d+)\.(\d+)\] - (.+)$/gm, '## $1.$2.$3 {#v$1-$2-$3}\n\n_$4_')
      })

      md.core.ruler.before('normalize', 'tabs', (state) => {
        state.src = withTabs(state.src)
      })

      md.core.ruler.push('diff', (state) => {
        for (const block of state.tokens) {
          if (block.type === 'fence') Object.assign(block, markDiff(block.info, block.content))
        }
      })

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

  // "Next page" follows the steps, not the order of the menu: after the bridge comes a device, not another bridge.
  transformPageData(page) {
    const next: Record<string, object> = {
      'start.md': { text: 'Set up a bridge', link: '/bridges' },
      'convert.md': { text: 'Pair a device', link: '/pairing' },
      'esphome.md': { text: 'Pair a device', link: '/pairing' },
      'flash.md': { text: 'Connect an ESPHome device', link: '/esphome' },
      'usb.md': { text: 'Connect an ESPHome device', link: '/esphome' },
      'install.md': { text: 'Connect an ESPHome device', link: '/esphome' },
      'ethernet-browser.md': { text: 'Connect an ESPHome device', link: '/esphome' },
      'ethernet.md': { text: 'Connect an ESPHome device', link: '/esphome' },
      'usb-esphome.md': { text: 'Connect an ESPHome device', link: '/esphome' },
    }
    page.frontmatter.next ??= next[page.relativePath]
  },

  themeConfig: {
    logo: '/icon.svg',
    search: { provider: 'local' },
    outline: [2, 3],
    nav: [
      { text: 'Get started', link: '/start' },
      { text: 'Bridge', link: '/bridges' },
      { text: 'Connect your devices', link: '/esphome' },
      { text: 'What’s new', link: '/changelog' },
      {
        text: 'Help',
        items: [
          { text: 'Common questions', link: '/faq' },
          { text: 'Troubleshooting', link: '/troubleshooting' },
          { text: 'Ask a question or report a problem', link: `${REPO}/issues/new/choose` },
        ],
      },
    ],
    sidebar: [
      {
        text: 'Get started',
        items: [
          { text: 'Home', link: '/' },
          { text: 'Getting started', link: '/start' },
          { text: 'Supported boards', link: '/boards' },
        ],
      },
      {
        text: 'Bridge',
        items: [
          { text: 'Set up a bridge', link: '/bridges' },
          {
            text: 'Over Wi-Fi',
            items: [
              { text: 'From the browser', link: '/flash' },
              { text: 'With ESPHome', link: '/install' },
            ],
          },
          {
            text: 'Over USB',
            items: [
              { text: 'From the browser', link: '/usb' },
              { text: 'With ESPHome', link: '/usb-esphome' },
            ],
          },
          {
            text: 'On a network cable',
            items: [
              { text: 'From the browser', link: '/ethernet-browser' },
              { text: 'With ESPHome', link: '/ethernet' },
            ],
          },
          { text: 'Switch between Wi-Fi and USB', link: '/switch-connection' },
          { text: 'Look after the bridge', link: '/bridge' },
          { text: 'Back up and replace it', link: '/backup' },
          { text: 'Its LED', link: '/led' },
        ],
      },
      {
        text: 'Home Assistant',
        items: [
          { text: 'Add the bridge', link: '/integration' },
          { text: 'The ESP-NOW page', link: '/home-assistant' },
        ],
      },
      {
        text: 'Connect your devices',
        items: [
          {
            text: 'With ESPHome',
            link: '/esphome',
            items: [{ text: 'Convert an existing config', link: '/convert' }],
          },
          { text: 'With Arduino', link: '/arduino' },
          { text: 'Pair a device', link: '/pairing' },
          { text: 'Run on a battery', link: '/battery' },
          { text: 'Update over ESP-NOW (OTA)', link: '/updates' },
          { text: 'Device types', link: '/types' },
          { text: 'How devices behave', link: '/devices' },
        ],
      },
      {
        text: 'Examples',
        items: [
          { text: 'All examples', link: '/examples' },
          { text: 'Test device', link: '/test-device' },
          { text: 'Ready-made sensor', link: '/sensor' },
        ],
      },
      {
        text: 'Extend the range',
        items: [
          { text: 'Choose a way', link: '/range' },
          { text: 'Use a relay', link: '/relay' },
          { text: 'Add another bridge', link: '/another-bridge' },
        ],
      },
      {
        text: 'Control things',
        items: [
          { text: 'Choose a way', link: '/actions' },
          { text: 'Start an automation', link: '/button-automation' },
          { text: 'Without Home Assistant', link: '/direct-control' },
          { text: 'Let a device decide', link: '/device-actions' },
        ],
      },
      {
        text: '3D printing',
        items: [{ text: 'Case for the bridge', link: '/enclosure' }],
      },
      {
        text: 'Help',
        items: [
          { text: 'Common questions', link: '/faq' },
          { text: 'Troubleshooting', link: '/troubleshooting' },
        ],
      },
      {
        text: 'Advanced',
        collapsed: true,
        items: [
          { text: 'How it works', link: '/design' },
          { text: 'Protocol reference', link: '/protocol' },
          { text: 'Alternatives considered', link: '/alternatives' },
          { text: 'Hardware test', link: '/hardware-test' },
        ],
      },
    ],
    socialLinks: [{ icon: 'github', link: REPO }],
    editLink: { pattern: `${REPO}/edit/main/docs/:path`, text: 'Edit this page on GitHub' },
  },
})
