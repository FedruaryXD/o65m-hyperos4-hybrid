// Run with Node >= 22.13 (built-in SQLite). Exercise the actual Pages output.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { DatabaseSync } from 'node:sqlite'
import { after, test } from 'node:test'
import { pathToFileURL } from 'node:url'
import vm from 'node:vm'

const site = mkdtempSync(join(tmpdir(), 'feedback-site-'))
after(() => rmSync(site, { recursive: true, force: true }))
execFileSync('python3', ['scripts/build_docs_site.py', '--out-dir', site], {
  cwd: new URL('../', import.meta.url)
})
writeFileSync(join(site, 'package.json'), '{"type":"module"}')
const { default: worker } = await import(pathToFileURL(join(site, '_worker.js')))
const page = readFileSync(join(site, 'feedback/index.html'), 'utf8')
const origin = 'https://feedback.example'
const ip = '192.0.2.10'

function setup(t) {
  const db = new DatabaseSync(':memory:')
  t.after(() => db.close())
  const objects = new Map()
  const env = {
    FEEDBACK_DB: {
      prepare(sql) {
        const stmt = db.prepare(sql)
        let args = []
        return {
          bind(...values) { args = values; return this },
          first() { return stmt.get(...args) ?? null },
          all() { return { results: stmt.all(...args) } },
          run() { return { meta: { last_row_id: stmt.run(...args).lastInsertRowid } } }
        }
      },
      batch(statements) {
        db.exec('BEGIN')
        try {
          const results = statements.map(stmt => stmt.all())
          db.exec('COMMIT')
          return results
        } catch (err) {
          db.exec('ROLLBACK')
          throw err
        }
      }
    },
    FEEDBACK_BUCKET: {
      put(key, body, metadata) { objects.set(key, { body, ...metadata }) },
      get(key) { return objects.get(key) },
      delete(key) { objects.delete(key) }
    }
  }
  const request = (path, init) => worker.fetch(new Request(origin + path, init), env)
  async function upload(batch, { name = 'boot.log', data = 'log', client = ip, ...params } = {}) {
    const query = new URLSearchParams({ source: 'watch', batch, firmware: 'os4', ...params })
    const response = await request('/api/feedback/upload/' + name + '?' + query, {
      method: 'PUT', headers: client ? { 'CF-Connecting-IP': client } : {}, body: data
    })
    const result = await response.json()
    assert.equal(response.status, 201, JSON.stringify(result))
    return result
  }
  async function list(sort = 'newest') {
    const response = await request('/api/feedback?sort=' + sort)
    const data = await response.json()
    assert.equal(response.status, 200, JSON.stringify(data))
    assert.doesNotMatch(JSON.stringify(data), /client_hash|"watch_client"|r2_key/)
    return data.items
  }
  return { db, objects, request, upload, list }
}

test('merges watch batches, preserves edits and records each batch exactly once', async t => {
  const { db, objects, upload, request, list } = setup(t)
  const first = await upload('w_1')
  db.exec(`UPDATE feedback_items SET title='[手表日志] 用户补充', body=body || '备注',
           votes=9, admin_reply='请再测试'`)
  const retry = await upload('w_10')
  assert.equal(retry.id, first.id)
  assert.equal(retry.url, first.url)
  assert.equal(retry.batch_id, 'w_10')
  assert.equal(objects.size, 1)
  const second = await upload('w_10', { name: 'power.log' })
  assert.equal(second.feedback_id, first.feedback_id)
  const changed = await upload('w_10', { data: 'new' })
  assert.notEqual(changed.id, first.id)
  assert.equal(await (await request(first.url)).text(), 'log')
  assert.equal(await (await request(changed.url)).text(), 'new')
  assert.equal(objects.size, 3)
  const items = await list()
  assert.equal(items.length, 1)
  assert.equal(items[0].title, '[手表日志] 用户补充')
  assert.equal(items[0].admin_reply, '请再测试')
  assert.equal(items[0].votes, 9)
  assert.match(items[0].body, /批次号：w_1｜.*备注\n合并批次：w_10。$/)
  assert.equal(items[0].attachments.length, 3)
  assert.deepEqual(db.prepare('SELECT batch_id FROM feedback_attachments ORDER BY rowid').all()
    .map(a => a.batch_id), ['w_1', 'w_10', 'w_10'])
})

test('simultaneous uploads create one card and one copy of an identical file', async t => {
  const { upload, list, objects } = setup(t)
  const uploads = await Promise.all(['w_1', 'w_2', 'w_3'].map(batch => upload(batch)))
  assert.equal(new Set(uploads.map(a => a.id)).size, 1)
  const items = await list()
  assert.equal(items.length, 1)
  assert.equal(items[0].attachments.length, 1)
  assert.equal(objects.size, 1)
  for (const batch of ['w_1', 'w_2', 'w_3']) assert.ok(items[0].body.includes(batch))
})

test('batch IDs cannot override client, firmware, core, category or status boundaries', async t => {
  const { upload, list, db } = setup(t)
  const first = await upload('same')
  await upload('same', { client: '192.0.2.11' })
  await upload('same', { firmware: 'os3' })
  await upload('same', { core_version: '1.5.31' })
  const sample = await upload('same', { name: 'elpo_gps_gr.arh' })
  assert.equal((await upload('next', { name: 'elpo_bds.arh' })).feedback_id, sample.feedback_id)
  assert.equal((await upload('more')).feedback_id, first.feedback_id)
  db.prepare("UPDATE feedback_items SET status='done' WHERE id=?").run(first.feedback_id)
  await upload('same')
  const items = await list()
  assert.equal(items.length, 6)
  assert.equal(items.find(it => it.id === sample.feedback_id).attachments.length, 2)
  assert.equal(items.filter(it => it.title.startsWith('[星历样本]')).length, 1)
})

test('15 minute window starts at card creation, even for the same batch', async t => {
  const { db, upload, list } = setup(t)
  const first = await upload('first')
  const age = db.prepare("UPDATE feedback_items SET created_at=strftime('%Y-%m-%dT%H:%M:%SZ','now',?)")
  age.run('-14 minutes')
  assert.equal((await upload('second')).feedback_id, first.feedback_id)
  age.run('-16 minutes')
  assert.notEqual((await upload('second')).feedback_id, first.feedback_id)
  assert.equal((await list()).length, 2)
})

test('absent client identity never groups unrelated watches', async t => {
  const { upload } = setup(t)
  const a = await upload('a', { client: '' })
  const b = await upload('b', { client: '' })
  assert.notEqual(a.feedback_id, b.feedback_id)
})

test('multipart watch uploads join legacy cards without changing original file links', async t => {
  const { upload, objects, db, request, list } = setup(t)
  const first = await upload('legacy')
  const [key, object] = objects.entries().next().value
  const legacyKey = 'uploads/2026-12-29/' + first.id + '_boot.log'
  db.prepare('UPDATE feedback_attachments SET r2_key=?').run(legacyKey)
  objects.set(legacyKey, object)
  objects.delete(key)
  const form = new FormData()
  form.append('source', 'watch')
  form.append('batch_id', 'next')
  form.append('firmware', 'os4')
  form.append('file', new Blob(['new']), 'new.log')
  const response = await request('/api/feedback/upload', {
    method: 'POST', headers: { 'CF-Connecting-IP': ip }, body: form
  })
  assert.equal(response.status, 201)
  assert.equal((await response.json()).feedback_id, first.feedback_id)
  assert.equal(await (await request(first.url)).text(), 'log')
  assert.equal((await list())[0].attachments.length, 2)
})

test('manual form with matching title, firmware and batch keeps its own web attachment', async t => {
  const { request, upload, list } = setup(t)
  const web = await upload('manual', { source: 'web' })
  assert.equal(web.feedback_id, 0)
  const submit = () => request('/api/feedback', {
    method: 'POST', headers: { 'CF-Connecting-IP': ip, 'Content-Type': 'application/json' },
    body: JSON.stringify({ kind: 'bug', title: '[手表日志] 批次 manual', body: '手写说明',
      firmware: 'os4', batch_id: 'manual', attachment_ids: [web.id] })
  })
  const manual = await (await submit()).json()
  const linked = await upload('manual', { feedback_id: manual.id })
  assert.equal(linked.feedback_id, manual.id)
  const watch = await upload('manual')
  assert.notEqual(watch.feedback_id, manual.id)
  assert.equal((await submit()).status, 201)
  const items = await list()
  assert.equal(items.length, 3)
  assert.deepEqual(items[0].attachments, [])
  assert.deepEqual(items[1].attachments.map(a => a.id), [watch.id])
  assert.deepEqual(items[2].attachments.map(a => a.id).sort(), [web.id, linked.id].sort())
  assert.equal(items[2].body, '手写说明')
  assert.ok(items.every(it => !it.same_watch_client))
})

// Run the inline feedback script with the list endpoint's real JSON and a minimal DOM.
async function render(items) {
  const list = { querySelectorAll: () => [] }
  const document = {
    getElementById: id => id === 'fb-list' ? list : { addEventListener() {} },
    querySelectorAll: () => []
  }
  const script = page.match(/<script>([\s\S]*?fb-list[\s\S]*?)<\/script>/)[1]
  vm.runInNewContext(script, { document, fetch: async () => Response.json({ items }) })
  await new Promise(resolve => setImmediate(resolve))
  return list.innerHTML
}

test('historical cards collapse only in consecutive groups with bounded time span', async t => {
  const { db, upload, list } = setup(t)
  // Simulate cards that were separate before deduplication.
  for (const batch of ['old', 'middle', 'recent']) {
    await upload(batch, { firmware: batch })
  }
  await upload('recent', { firmware: 'recent', name: 'crash.log' })
  db.exec(`UPDATE feedback_items SET firmware='os<4>', admin_reply='check <log>',
    created_at=strftime('%Y-%m-%dT%H:%M:%SZ','now', '-' || ((3-id)*10) || ' minutes')`)
  const items = await list('votes')
  const html = await render(items)
  assert.equal(html.match(/<details/g).length, 1)
  assert.match(html, /<summary>\[手表日志\] os&lt;4&gt;/)
  assert.match(html, /已折叠 2 批重复日志/)
  assert.match(html, /共 3 个附件/)
  assert.match(html, /check &lt;log&gt;/)
  assert.equal(html.match(/class="vote-btn/g).length, 3)
  assert.equal(html.match(/href="\/api\/feedback\/files\//g).length, 4)
  assert.match(html, /<\/details>.*批次 old/)
  const [a, b] = items
  for (const change of [{ firmware: 'new' }, { title: '[星历样本] 批次 middle' },
    { status: 'done' }, { same_watch_client: false }, { created_at: 'invalid' }]) {
    assert.doesNotMatch(await render([a, { ...b, ...change }]), /<details/)
  }
  assert.doesNotMatch(await render([a, { ...b, title: 'manual' }, b]), /<details/)
})

function ephemeris(t) {
  const previous = globalThis.caches
  const state = { hour: 411846, etag: '"v1"', calls: [], status: 200, cache: new Map() }
  t.after(() => { globalThis.caches = previous })
  globalThis.caches = { default: {
    match: async key => state.cache.get(key.url)?.clone(),
    put: async (key, resp) => state.cache.set(key.url, resp)
  } }
  t.mock.method(globalThis, 'fetch', async (url, options) => {
    const { method, headers } = options
    assert.equal(headers['Cache-Control'], 'no-cache')
    assert.match(url, /^https:\/\/o65m-elpo-lab\.kanevincia\.workers\.dev\/v2\/elpo\/(gps|bds|gal)$/)
    state.calls.push(method)
    if (state.status !== 200) return new Response(null, { status: state.status })
    if (method === 'GET') state.onGet?.()
    const body = new Uint8Array(state.short ? 72 : 4032).fill(state.hour % 256)
    return new Response(method === 'HEAD' ? null : body, { headers: {
      'Content-Length': '4032', 'X-ELPO-First-Hour': String(state.hour), ETag: state.etag
    } })
  })
  state.read = (kind, method = 'GET', host = origin) =>
    worker.fetch(new Request(host + '/api/ephemeris/' + kind, { method }), {}, { waitUntil() {} })
  return state
}

test('ephemeris validates each edge hit against the current version without D1', async t => {
  const s = ephemeris(t)
  for (const kind of ['gps', 'bds', 'gal']) {
    const response = await s.read(kind)
    assert.equal(response.status, 200)
    assert.equal(response.headers.get('X-Ephemeris-Kind'), kind)
    assert.equal(response.headers.get('Cache-Control'), 'no-store')
    const bytes = new Uint8Array(await response.arrayBuffer())
    assert.deepEqual(bytes, new Uint8Array(4032).fill(s.hour % 256))
    assert.deepEqual(new Uint8Array(await (await s.read(kind)).arrayBuffer()), bytes)
    const head = await s.read(kind, 'HEAD')
    assert.equal(head.headers.get('ETag'), '"v1"')
    assert.equal(head.body, null)
    assert.deepEqual(s.calls.splice(0), ['HEAD', 'GET', 'HEAD', 'HEAD'])
  }
  assert.equal(s.cache.size, 3)
})

test('a new upload is visible on both hosts immediately, including a HEAD/GET race', async t => {
  const s = ephemeris(t)
  const hosts = [origin, 'https://other.example']
  for (const host of hosts) await s.read('gps', 'GET', host)
  s.hour += 6
  s.etag = '"v2"'
  for (const host of hosts) {
    const resp = await s.read('gps', 'GET', host)
    assert.equal(resp.headers.get('X-ELPO-First-Hour'), String(s.hour))
    assert.equal(new Uint8Array(await resp.arrayBuffer())[0], s.hour % 256)
  }
  s.etag = '"reissued"'
  s.onGet = () => { s.hour += 6; s.etag = '"v3"' }
  const response = await s.read('gps')
  assert.equal(response.headers.get('ETag'), '"v3"')
  s.onGet = () => assert.fail('actual version should already be cached')
  assert.equal((await s.read('gps')).headers.get('ETag'), '"v3"')
})

test('no stale ELPO on expired or failed origin, no caching truncated data', async t => {
  const s = ephemeris(t)
  await s.read('bds')
  s.status = 410
  assert.equal((await s.read('bds')).status, 410)
  s.status = 503
  assert.equal((await s.read('bds')).status, 502)
  s.status = 200
  s.short = true
  s.hour += 6
  assert.equal((await s.read('bds')).status, 502)
  assert.equal(s.cache.size, 1)
})
