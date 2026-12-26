// Turns the .excalidraw files in this folder into pictures for light and dark pages.
//
// To change a picture, open its .excalidraw file on https://excalidraw.com, edit it and save it here again. Keep it
// about 500 wide, so that people can read it on a phone. Then run this, with the packages in a folder of their own:
//
//   mkdir -p /tmp/sketches && cd /tmp/sketches
//   npm install @excalidraw/excalidraw@0.18 react@18 react-dom@18 esbuild playwright && npx playwright install chromium
//   node <this repo>/docs/images/sketches/render.mjs
//
// Without all that, you can also export both SVG files on the website, with the background off.
import { existsSync, readFileSync, readdirSync, writeFileSync } from 'node:fs'
import { createServer } from 'node:http'
import { createRequire } from 'node:module'

const require = createRequire(`${process.cwd()}/`)
const { chromium } = require('playwright')
const HERE = new URL('./', import.meta.url)
const PACKAGE = 'node_modules/@excalidraw/excalidraw/dist/prod'

const { outputFiles } = require('esbuild').buildSync({
  stdin: {
    contents: `import { exportToSvg } from '@excalidraw/excalidraw'
      window.draw = async ({ elements, files }, dark) => {
        const appState = { exportBackground: false, exportWithDarkMode: dark }
        return (await exportToSvg({ elements, files, appState, exportPadding: 12 })).outerHTML
      }`,
    resolveDir: process.cwd(),
  },
  bundle: true,
  write: false,
  format: 'esm',
  outfile: 'draw.js',
  loader: { '.css': 'empty' },
  define: { 'process.env.NODE_ENV': '"production"', 'import.meta.env': '{}' },
})

// The library loads its fonts from here and puts the letters that it needs into each picture.
const PAGE = `<script>window.EXCALIDRAW_ASSET_PATH = location.origin + '/'</script><script type="module" src="/draw.js"></script>`
const server = createServer(({ url }, response) => {
  const send = (type, body) => response.writeHead(200, { 'content-type': type }).end(body)
  if (url === '/') send('text/html', PAGE)
  else if (url === '/draw.js') send('text/javascript', outputFiles[0].text)
  else if (existsSync(PACKAGE + url)) send('font/woff2', readFileSync(PACKAGE + url))
  else response.writeHead(404).end()
})
await new Promise((resolve) => server.listen(0, resolve))
const browser = await chromium.launch()
try {
  const page = await browser.newPage()
  await page.goto(`http://localhost:${server.address().port}/`)
  await page.waitForFunction(() => window.draw)
  for (const file of readdirSync(HERE).filter((name) => name.endsWith('.excalidraw'))) {
    const scene = JSON.parse(readFileSync(new URL(file, HERE), 'utf8'))
    for (const theme of ['light', 'dark']) {
      const svg = await page.evaluate(([s, dark]) => window.draw(s, dark), [scene, theme === 'dark'])
      writeFileSync(new URL(file.replace('.excalidraw', `-${theme}.svg`), HERE), `${svg}\n`)
    }
    console.log(file)
  }
} finally {
  await browser.close()
  server.close()
}
