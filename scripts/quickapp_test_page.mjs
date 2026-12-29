// Exercise the actual Vela page script with injected system APIs and manual timers.
import { readFileSync } from 'node:fs'
import vm from 'node:vm'

export function loadPage(url, services = {}) {
  const script = readFileSync(url, 'utf8').split('<script>')[1].split('</script>')[0]
    .replace(/^import [^'"]+ from ['"][^'"]+['"]\s*$/gm, '')
    .replace('export default', 'const page =')
  const timers = new Map()
  let id = 0
  const add = fn => {
    timers.set(++id, fn)
    return id
  }
  const clear = key => timers.delete(key)
  const page = vm.runInNewContext(script + '\npage', {
    setTimeout: add, setInterval: add, clearTimeout: clear, clearInterval: clear,
    o65mCore: {
      cancelPageEffects() {}, saveTombstone() {}, async consumePendingAction() {}
    },
    ...services
  }, { filename: url.pathname })
  return { page: Object.assign(page, page.private), timers }
}

// Load named functions from a QuickApp helper that imports @system services.
export function loadHelper(url, services, names) {
  const script = readFileSync(url, 'utf8')
    .replace(/^import [^'"]+ from ['"][^'"]+['"]\s*$/gm, '')
    .replace(/^export /gm, '')
  return vm.runInNewContext(script + '\n({' + names.join(',') + '})', { ...services }, { filename: url.pathname })
}
