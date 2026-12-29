import assert from 'node:assert/strict'
import test from 'node:test'
import { loadHelper } from '../../scripts/quickapp_test_page.mjs'
import * as core from '../src/common/store_core.js'
import { sha256Hex } from '../src/common/sha256.js'

const ioUrl = new URL('../src/common/store_io.js', import.meta.url)

test('a valid sliced file read is checked using just the returned view', () => {
  const bytes = Uint8Array.of(1, 2, 3, 4).subarray(1, 3)
  const mod = { id: 'sample', version: '1.0.0', size: 2, sha256: sha256Hex(bytes), filename: 'sample.canopus' }
  const file = {
    get: req => req.success({ length: bytes.length }),
    readArrayBuffer: req => req.success(bytes),
    mkdir: req => req.complete(),
    delete: req => req.complete(),
    move: req => req.success(),
    writeText: req => req.success()
  }
  const fetch = { fetch: req => req.success({ code: 200, data: 'internal://cache/tmp' }) }
  const io = loadHelper(ioUrl, { ...core, file, fetch }, ['downloadAndStageModule'])
  let result
  io.downloadAndStageModule(mod, null, {}, 'req1', null, res => { result = res })
  assert.equal(result.cmdWritten, true)
})

test('a consumer exception cannot replay a cache callback or start another manifest fetch', () => {
  const names = ['loadPrefs', 'loadInstalledCache', 'readStoreStatus', 'readCachedManifest',
    'fetchManifestWithFallback', 'fetchOtaManifestWithFallback']
  const data = { release_tag: 'v1', modules: [], packages: [] }
  const text = JSON.stringify(data)
  const io = loadHelper(ioUrl, {
    ...core, storage: { get: req => req.success(text) },
    file: { readText: req => req.success({ text }), delete: req => req.complete(), writeText: req => req.success() },
    fetch: { fetch: req => req.success({ code: 200, data }) }
  }, names)
  for (const name of names) {
    let count = 0
    const callback = () => {
      count++
      throw new Error('consumer error')
    }
    assert.throws(() => name.startsWith('fetch') ? io[name]({}, callback) : io[name](callback), /consumer error/)
    assert.equal(count, 1, name)
  }
})
