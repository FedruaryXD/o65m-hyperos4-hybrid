import test from 'node:test'
import assert from 'node:assert/strict'
import { loadHelper, loadPage } from '../../scripts/quickapp_test_page.mjs'

test('stored mute survives preferences reload', async () => {
  const storage = { get: req => req.success(req.key === 'iptv_volume' ? '0' : req.default) }
  const { getPrefs } = loadHelper(new URL('../src/common/iptv_store.js', import.meta.url), { storage }, ['getPrefs'])
  assert.equal((await getPrefs()).volume, 0)
})

test('a failed player probe shows unavailable without rejecting', async () => {
  const { page } = loadPage(new URL('../src/pages/index/index.ux', import.meta.url))
  page.vp = { async probe() { throw new Error('write failed') } }
  page.svcReady = true
  await page.probeService()
  assert.equal(page.svcReady, false)
})

const player = new URL('../src/pages/player/index.ux', import.meta.url)
const playlist = { channels: [{ name: 'Sample', url: 'test.m3u8' }] }
const flush = () => new Promise(resolve => setImmediate(resolve))

function fixture(extra = {}) {
  const screen = []
  const clients = []
  class VideoCapability {
    constructor() { clients.push(this) }
    startPolling() { this.polling = true }
    async play() {}
    destroy() { this.polling = false }
  }
  const { page, timers } = loadPage(player, {
    VideoCapability, WatchGestureEngine: class {},
    getM3uUrl: () => 'list.m3u', getPrefs: () => ({ lastIndex: 0 }),
    loadCachedPlaylist: () => playlist, saveLastIndex() {},
    brightness: { getValue() {}, setKeepScreenOn: req => screen.push(req.keepScreenOn) },
    ...extra
  })
  return { page, timers, screen, clients }
}

test('hiding during preference load cannot turn the screen or polling back on', async () => {
  const { page, screen, clients } = fixture()
  page.onInit()
  page.onHide()
  await flush()
  assert.deepEqual(screen, [false])
  assert.equal(clients[0].polling, false)
})

test('late playlist cannot restart polling, a fresh show can, and hide cancels toast', async () => {
  let finish
  const { page, timers, clients } = fixture({
    loadCachedPlaylist: () => new Promise(resolve => { finish = resolve })
  })
  page.onInit()
  await flush()
  page.onHide()
  const stale = finish
  page.onShow()
  await flush()
  stale(playlist)
  await flush()
  assert.equal(clients[0].polling, false)
  assert.equal(timers.size, 0)
  finish(playlist)
  await flush()
  assert.equal(clients[1].polling, true)
  assert.equal(timers.size, 1)
  page.onHide()
  page.onDestroy()
  assert.equal(timers.size, 0)
  assert.equal(clients[1].polling, false)
})

test('empty playlist does not hold a screen wake request', async () => {
  const { page, screen } = fixture({ loadCachedPlaylist: () => ({ channels: [] }) })
  page.onInit()
  await flush()
  assert.ok(!screen.at(-1))
})
