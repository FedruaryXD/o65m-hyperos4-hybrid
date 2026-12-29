// Offline regression for #39. No host filesystem, network or process APIs
// are exposed to the guests. Stop at the import boundary before spawning.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");

function checkGuest(name) {
    const file = path.join(__dirname, "..", "debug_bridge", name + ".wasm");
    const mod = new WebAssembly.Module(fs.readFileSync(file));
    const stop = new Error("finished mock hostcall");
    const sentinel = 0x1122334455667788n;
    let memory, calls = 0, attempts = 0, timed = false;
    const env = {
        open(ptr, flags) {
            const file = memory.toString("utf8", ptr, memory.indexOf(0, ptr));
            if (file.endsWith("/auto_connect") || (flags & 2)) return 4;
            return -1;
        },
        write(fd, buf, count) { return count; },
        send(fd, buf, count) { return count; },
        connect() { return attempts++ === 0 ? -1 : 0; }, // trigger backoff clock
        recv(fd, ptr) { memory[ptr] = 32; return 1; }, // dummy input
        time(ptr) {
            timed = true;
            assert.equal(ptr % 8, 0);
            // WAMR with bounds checks translates even offset 0 to base + offset.
            memory.writeBigInt64LE(0x6b33ad25n, ptr);
            assert.equal(memory.readBigUInt64LE(0), sentinel);
            if (name === "hrv_daemon") throw stop;
            return 0x6b33ad25n;
        },
        posix_spawn(pid, command, actions, attrs, argv, envp) {
            assert.equal(timed, name === "debug_agent");
            assert.ok(pid && command);
            for (const [ptr, size] of [[actions, 4], [attrs, 20], [argv, 4], [envp, 4]]) {
                assert.ok(ptr > 0 && ptr + size <= memory.length);
                assert.ok(memory.subarray(ptr, ptr + size).every(byte => byte === 0));
            }
            assert.equal(memory.readBigUInt64LE(0), sentinel);
            throw stop;
        }
    };
    const imports = {};
    for (const imp of WebAssembly.Module.imports(mod)) {
        assert.equal(imp.module, "env");
        imports[imp.name] = (...args) => {
            assert.ok(++calls < 200, "guest did not reach expected import");
            return env[imp.name] ? env[imp.name](...args) : 0;
        };
    }
    const guest = new WebAssembly.Instance(mod, {env: imports});
    memory = Buffer.from(guest.exports.memory.buffer);
    memory.writeBigUInt64LE(sentinel, 0);
    assert.throws(() => guest.exports.main(0, 0), err => err === stop);
    console.log(name + " passed");
}

for (const name of ["debug_agent", "hrv_daemon", "ui_boost"]) checkGuest(name);
