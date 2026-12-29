import assert from 'node:assert/strict'
import test from 'node:test'
import { loadPage } from '../../scripts/quickapp_test_page.mjs'
import * as core from '../src/common/store_core.js'

test('module completion while hidden permits retry or bridge recovery without polling', () => {
  for (const ok of [true, false]) {
    let finish
    const { page, timers } = loadPage(new URL('../src/pages/index/index.ux', import.meta.url), {
      ...core, downloadAndStageModule(...args) { finish = args.at(-1) }
    })
    const item = { id: 'fixture', version: '1.0.0', title: 'Fixture' }
    Object.assign(page, { bridgeOnline: true, pageVisible: true, modules: [item] })
    page.installModule(item)
    page.onHide()
    finish({ ok, cmdWritten: ok })
    assert.equal(page.awaitingResult, ok)
    assert.equal(page.busyId, ok ? item.id : '')
    assert.equal(timers.size, 0)
    page.pageVisible = true
    page.recoverBusyState({})
    assert.equal(timers.size, ok ? 1 : 0)
    page.onDestroy()
    assert.equal(timers.size, 0)
  }
})

function settings(services = {}) {
  return loadPage(new URL('../src/pages/settings/index.ux', import.meta.url), {
    ...core, readStoreStatus: cb => cb({}), ...services
  })
}

test('OTA verification resumes for the same request after hiding', () => {
  const { page, timers } = settings({
    readStoreStatus: cb => cb({ last_id: 'fw_ota', last_ver: 'ota7',
      last_msg: 'ota_staged_reboot', last_ok: true, ota_staged: true })
  })
  page.onShow()
  page.otaBusy = true
  page.pollBridgeOtaStageResult('ota7')
  page.onHide()
  assert.equal(timers.size, 0)
  page.onShow()
  assert.ok(timers.has(page.otaPollTimer))
  timers.get(page.otaPollTimer)()
  assert.equal(page.otaBusy, false)
  assert.equal(page.otaStaged, true)
  page.onDestroy()
  assert.equal(timers.size, 0)
})

test('hiding during OTA clear does not leave the controls locked', () => {
  const { page, timers } = settings({ sendOtaClear: cb => cb(true) })
  page.onShow()
  page.onClearOta()
  page.onHide()
  page.onShow()
  assert.equal(page.otaBusy, false)
  page.onDestroy()
  assert.equal(timers.size, 0)
})

test('two taps while reading the battery cannot start two downloads', () => {
  let downloads = 0
  const requests = []
  const { page } = settings({
    battery: { getStatus: req => requests.push(req) },
    downloadAndStageOta() { downloads++ }
  })
  page.onShow()
  page.otaPkg = {}
  page.onDownloadOta()
  requests.shift().success({ level: 15 })
  assert.equal(page.otaBusy, false)
  page.onDownloadOta()
  page.onDownloadOta()
  for (const req of requests) req.success({ level: 90 })
  assert.equal(downloads, 1)
})

test('OTA clear needs bridge confirmation, including when status cannot be read', () => {
  let status = { ota_staged: true }
  const { page, timers } = settings({ readStoreStatus: cb => cb(status), sendOtaClear: cb => cb(true) })
  page.onShow()
  page.onClearOta()
  status = {}
  timers.get(page.otaClearTimer)()
  assert.equal(page.otaStaged, true)
  assert.doesNotMatch(page.otaStatusText, /已取消/)
  page.onClearOta()
  status = { last_msg: 'ota_cleared', ota_staged: false }
  timers.get(page.otaClearTimer)()
  assert.equal(page.otaStaged, false)
  assert.match(page.otaStatusText, /已取消/)
})

test('an OTA download finishing while hidden preserves its failure message or verification request', () => {
  for (const ok of [false, true]) {
    let finish
    const { page, timers } = settings({
      battery: { getStatus: req => req.success({ level: 70 }) },
      downloadAndStageOta(...args) { finish = args.at(-1) }
    })
    page.onShow()
    page.otaPkg = {}
    page.onDownloadOta()
    page.onHide()
    finish({ ok, error: 'offline' })
    assert.equal(timers.size, 0)
    page.onShow()
    assert.equal(page.otaBusy, ok)
    if (ok) assert.ok(timers.has(page.otaPollTimer))
    else assert.match(page.otaStatusText, /offline/)
    page.onDestroy()
  }
})

test('battery errors unlock OTA controls without starting a download', () => {
  for (const battery of [null, { getStatus: req => req.fail() }, { getStatus() { throw new Error('unavailable') } }]) {
    const { page } = settings({ battery })
    page.onShow()
    page.otaPkg = {}
    page.onDownloadOta()
    assert.equal(page.otaBusy, false)
    assert.match(page.otaStatusText, /无法读取电量/)
  }
})
