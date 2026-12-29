import {test} from "node:test";
import assert from "node:assert/strict";
import worker from "./worker.mjs";

const url = "https://private.invalid/lab/v1/orbits";
const read = "r".repeat(64), write = "w".repeat(64);
const now = Math.floor((Date.now()/1000 - 315964800 + 18)/21600)*21600;
function product(epoch = now) {
    const src = {url:"https://isdc-data.gfz.de/gnss/products/ultra/mock", sha256:"a".repeat(64)};
    return {experimental:true, watch_compatible:false, schema:"o65m.orbits.lab.v1",
        start_gps_s:epoch, step_s:900, columns:"x_m y_m z_m vx_m_s vy_m_s vz_m_s clock_us".split(" "),
        coverage:{G:1,R:0,E:0,C:0}, previous_6h:{G:{position_m:{n:72}}}, sources:[src, src],
        states:{G02:Array(96).fill([26000000,0,0,0,1000,0,null])}};
}
const env = {LAB_READ:read, LAB_WRITE:write, LAB:{
    async head(){return this.obj}, async get(){return this.obj},
    async put(k,body,opts) {
        return this.obj = {...opts, body, checksums:{sha256:opts.sha256}, httpEtag:'"test"'};
    }
}};
function send(key, value, endpoint=url) {
    const headers = {Authorization:"Bearer "+key, "Content-Type":"application/json"};
    const body = JSON.stringify(value);
    if (body) headers["Content-Length"] = String(body.length);
    return worker.fetch(new Request(endpoint, {headers, method:body ? "PUT" : "GET", body}),env);
}
test("deny public and cross-role access, refuse stale, malformed and conflicting products", async () => {
    for (const response of [send(""),send(write),send(read,product()),send(read,undefined,"https://private.invalid/api/ephemeris/gps")])
        assert.equal((await response).status,404);
    for (const bad of [product(now+21600),product(now-86400),{...product(),watch_compatible:true},
                       {...product(),states:{}},{...product(),coverage:{G:2}}])
        assert.equal((await send(write,bad)).status,422);
    assert.equal((await send(write,product())).status,201);
    assert.equal((await send(write,product())).status,204);
    assert.equal((await send(write,product(now-21600))).status,409);
    assert.equal((await send(write,{...product(),extra:1})).status,409);
    const ok = await send(read);
    assert.match(ok.headers.get("Cache-Control"), /no-store/);
    assert.deepEqual(await ok.json(),product());
    env.LAB.obj.customMetadata.epoch = String(now-86400);
    assert.equal((await send(read)).status,410);
});
