import assert from 'node:assert/strict'
import test from 'node:test'
import { loadPage } from '../../scripts/quickapp_test_page.mjs'
import * as core from '../src/common/debug_core.js'

test('sleep write completing after hide cannot rearm the acknowledgement timer', async () => {
  let write
  const { page, timers } = loadPage(new URL('../src/pages/index/index.ux', import.meta.url), {
    ...core, file: { writeText(req) { write = req } }
  })
  page.pageVisible = true
  page.isAwake = true
  const pending = page.toggleWakeSleep()
  page.onHide()
  write.success()
  await pending
  assert.equal(timers.size, 0)
})
