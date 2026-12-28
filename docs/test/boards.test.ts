import assert from 'node:assert/strict'
import { test } from 'node:test'
import { MAKERS, boardOf, sleepCurrent } from '../../custom_components/espnow2mqtt/frontend/boards.js'

const generic = MAKERS.at(-1)!
const makers = MAKERS.slice(0, -1)
const all = MAKERS.flatMap(({ boards }) => boards)

test('makers and boards are in alphabetical order, and the generic boards come last', () => {
  const inOrder = (names: string[]) => {
    const lower = names.map((name) => name.toLowerCase())
    assert.deepEqual(lower, [...lower].sort())
    assert.equal(new Set(lower).size, lower.length)
  }
  inOrder(makers.map(({ maker }) => maker))
  for (const { boards } of makers) inOrder(boards.map(({ name }) => name))
  assert.equal(generic.maker, 'Generic')
})

test('each board has an id of its own and a number that the integration takes', () => {
  assert.equal(new Set(all.map(({ id }) => id)).size, all.length)
  for (const { id, name, current } of all) {
    assert.match(id, /^[a-z0-9]+(-[a-z0-9]+)*$/)
    assert.ok(id.length <= 64, id)
    assert.ok(Number.isInteger(current) && current >= 1 && current <= 1_000_000, name)
  }
})

test('each number has a source', () => {
  for (const board of makers.flatMap(({ boards }) => boards)) {
    assert.ok(board.from, board.name)
    assert.equal(new URL(board.source ?? '').protocol, 'https:', board.name)
  }
})

test('a chosen board gives its number from the list, and anything else the saved number', () => {
  const { id, current } = all[0]
  assert.equal(sleepCurrent({ sleep_current: 7, board: id }), current)
  assert.equal(sleepCurrent({ sleep_current: 7 }), 7)
  assert.equal(sleepCurrent({ sleep_current: 7, board: 'from-a-newer-version' }), 7)
  assert.equal(sleepCurrent(undefined), undefined)
  assert.equal(boardOf(null), undefined)
})
