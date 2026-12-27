import assert from 'node:assert/strict'
import { test } from 'node:test'
import { markDiff, withTabs } from '../.vitepress/diff.ts'

test('a diff is YAML with marked lines', () => {
  assert.deepEqual(markDiff('diff', ' a:\n-  b: 1\n-\n+  c: 2\n+\n d:\n'), {
    info: 'yaml',
    content: 'a:\n  b: 1 # [!code --]\n  c: 2 # [!code ++]\n\nd:\n',
  })
})

test('a diff can name its language and the title of its tab', () => {
  assert.deepEqual(markDiff('diff cpp [Arduino]', '+x();\n'), { info: 'cpp [Arduino]', content: 'x(); // [!code ++]\n' })
  assert.equal(markDiff('diff [ESPHome]', '')?.info, 'yaml [ESPHome]')
})

test('other blocks stay as they are', () => {
  assert.equal(markDiff('yaml', '- a\n'), undefined)
})

test('two comments make tabs', () => {
  assert.equal(withTabs('a\n<!-- tabs -->\nb\n<!-- /tabs -->\n'), 'a\n::: code-group\nb\n:::\n')
})
