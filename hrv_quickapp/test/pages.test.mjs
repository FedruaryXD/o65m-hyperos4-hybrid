import assert from 'node:assert/strict'
import test from 'node:test'
import { loadPage } from '../../scripts/quickapp_test_page.mjs'

test('incremental export sends only records beyond the last successful timestamp', async () => {
  const batches = []
  const { page } = loadPage(new URL('../src/pages/export/index.ux', import.meta.url), {
    fetch: { fetch(req) {
      if (req.url.endsWith('/start')) batches.push(JSON.parse(req.data))
      req.success({ code: 200 })
    } }
  })
  page.lastExportTs = 1700000000000
  page.historyList = [{ ts: 1700000001 }, { ts: 1700000000000 }, { ts: 1699999999 }]
  page.refreshCounts()
  await page.startWifiExport(false)
  assert.equal(batches[0].totalRecords, 1)
  assert.deepEqual(batches[0].history.map(r => r.ts), [1700000001000])
  assert.equal(page.newRecords, 0)
  await page.startWifiExport(true)
  assert.equal(batches[1].history.length, 3)
})

test('late channel and schedule acknowledgements do not restart hidden timers', () => {
  const { page, timers } = loadPage(new URL('../src/pages/index/index.ux', import.meta.url))
  const done = []
  page.$app = { sendCmd: (_, fn) => done.push(fn) }
  page.pageVisible = true
  page.cycleSchedMode()
  page.cycleChannel()
  page.onHide()
  for (const fn of done) fn(true)
  assert.equal(timers.size, 0)
})

test('failed history deletion preserves the list and destroy cancels confirmation', () => {
  const { page, timers } = loadPage(new URL('../src/pages/history/index.ux', import.meta.url), {
    file: { delete: req => req.fail() }
  })
  page.records = [{ ts: 1700000000 }]
  page.handleClearTap()
  page.handleClearTap()
  assert.equal(page.records.length, 1)
  assert.equal(page.clearFailed, true)
  page.handleClearTap()
  page.onDestroy()
  assert.equal(timers.size, 0)
})

test('history reader excludes non-records before display and full retransmission', () => {
  const text = ['{"ts":1700000000}', '[]', '{}', '{"ts":true}', '{"ts":"bad"}', '{"ts":0}', '{"ts":1e30}',
    '{"ts":1700000001}', '{'].join('\n')
  const { page } = loadPage(new URL('../src/app.ux', import.meta.url), {
    file: { readText: req => req.success({ text }) }
  })
  let history
  page.readHistory(rows => { history = rows })
  assert.deepEqual(Array.from(history, r => r.ts), [1700000001, 1700000000])
})
