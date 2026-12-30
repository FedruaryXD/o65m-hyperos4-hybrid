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
    reads:[],
    async head(){return this.obj},
    async get(k,opts) {
        this.reads.push(opts);
        if (this.misses > 0) { this.misses--; return {...this.obj,body:undefined}; }
        if (!opts?.range) return this.obj;
        assert.equal(opts.onlyIf.etagMatches,this.obj.etag);
        const {offset,length} = opts.range;
        return {...this.obj,body:this.obj.body.slice(offset,offset+length)};
    },
    async put(k,body,opts) {
        return this.obj = {k, ...opts, body, size:body.byteLength, etag:"test", checksums:{sha256:opts.sha256}, httpEtag:'"test"'};
    }
}};
function send(key, value, endpoint=url) {
    const headers = {Authorization:"Bearer "+key, "Content-Type":"application/json"};
    const body = JSON.stringify(value);
    if (body) headers["Content-Length"] = String(Buffer.byteLength(body));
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

test("v2 is isolated from v1 and requires both BeiDou cycles", async () => {
    const url2 = url.replace("v1","v2");
    const v2 = {...product(), note:"北斗", schema:"o65m.orbits.lab.v2", bds_source:"WUM0MGXNRT",
                bds_transport:"anonymous-ftp", coverage:{G:1,R:1,E:1,C:1}};
    for (const id of ["R01","C01","E01"]) v2.states[id] = v2.states.G02;
    v2.previous_6h.C = v2.previous_6h.G;
    for (const t of [now-86400,now-108000]) {
        const dt = new Date(Date.UTC(1980,0,6)+1000*t);
        const yyyy = dt.getUTCFullYear();
        const ddd = String(1+Math.floor((dt-Date.UTC(yyyy,0,1))/86400000)).padStart(3,"0");
        const stamp = yyyy+ddd+dt.toISOString().slice(11,13)+"00";
        v2.sources.push({url:"ftp://igs.gnsswhu.cn/pub/gnss/products/mgex/"+Math.floor(t/604800)+
            "/WUM0MGXNRT_"+stamp+"_02D_05M_ORB.SP3.gz",sha256:"b".repeat(64)});
    }
    assert.equal((await send(write,v2)).status,422);
    assert.equal((await send(write,product(),url2)).status,422);
    assert.equal((await send(write,v2,url2)).status,422);
    const block = {last_sample_s:21600, xyz_m:Array(3).fill(Array(15).fill(0)), clock_us:[0,0,0],
                   holdout_ns:0.1, holdout_m:0.01};
    v2.model = {schema:"o65m.fit.lab.v2", experimental:true,watch_compatible:false,
        start_gps_s:now, interval_s:21600, segments:4, mode:"prediction", last_sample_s:86100,
        source_hashes:{gfz:"a".repeat(64),whu:"b".repeat(64)}, fits:{}, rejected:{},
        coverage:v2.coverage, previous:{}};
    for (const sv of Object.keys(v2.states)) {
        v2.model.fits[sv] = [block,block,block,{...block,last_sample_s:21300}];
        v2.model.previous[sv] = {samples:72,clock_ns:1,pos_m:0.1};
    }
    v2.model.previous.C01.clock_ns = 1e6;
    assert.equal((await send(write,v2,url2)).status,422);
    v2.model.previous.C01.clock_ns = 1;
    assert.equal((await send(write,v2,url2)).status,201);
    const status = url2.replace("orbits","status");
    const model = url2.replace("orbits","model");
    assert.equal((await send(write,v2,model)).status,404);
    assert.equal((await send("",undefined,status)).status,404);
    const lab = env.LAB;
    lab.reads.length = 0;
    assert.deepEqual((await (await send(read,undefined,status)).json()).fitted,v2.coverage);
    assert.equal(lab.reads.length,0);
    assert.deepEqual(await (await send(read,undefined,model)).json(),v2.model);
    const state = await (await send(read,undefined,url2.replace("orbits","now"))).json();
    assert.deepEqual(state.states.G02,[0,0,0,0]);
    assert.equal(state.watch_compatible,false);
    assert.equal(env.LAB.obj.k,"lab/v2/latest.json");
    assert.equal(lab.reads.length,2);
    for (const req of lab.reads)
        assert.equal(req.range.length, Buffer.byteLength(JSON.stringify(v2.model)));
    lab.misses = 1;
    assert.deepEqual(await (await send(read,undefined,model)).json(),v2.model);
    lab.misses = 2;
    assert.equal((await send(read,undefined,model)).status,503);
    // Existing unindexed object: full read until byte-identical reindex.
    delete lab.obj.customMetadata.offset;
    delete lab.obj.customMetadata.stats;
    assert.deepEqual(await (await send(read,undefined,model)).json(),v2.model);
    assert.equal(lab.reads.at(-1).range,undefined);
    assert.equal((await send(write,v2,url2)).status,204);
    assert.ok(lab.obj.customMetadata.offset);
    assert.equal((await send(write,{...v2,note:"different"},url2)).status,409);
    assert.deepEqual(await (await send(read,undefined,url2)).json(),v2);
    lab.obj = undefined;
    const large = {...v2,note:"a".repeat(2*1024*1024)};
    assert.equal((await send(write,large,url2)).status,201);
    assert.equal((await send(write,large,url)).status,413);
    assert.equal((await send(write,{...v2,note:"a".repeat(4*1024*1024)},url2)).status,413);
    assert.deepEqual(await (await send(read,undefined,model)).json(),v2.model);
    v2.sources[3] = v2.sources[2];
    assert.equal((await send(write,v2,url2)).status,422);
});

function buildElpoFixture(kind, firstHour, tweak = 0) {
    const nsat = kind === "gps" ? 56 : 1;
    const hasHeader = kind !== "gps";
    const totalRecs = (hasHeader ? 1 : 0) + 12 * nsat;
    const buf = new ArrayBuffer(totalRecs * 72);
    const dv = new DataView(buf);
    const writeRec = (idx, words) => {
        let x = 0;
        for (let i = 0; i < 17; i++) {
            dv.setUint32(idx * 72 + i * 4, words[i] >>> 0, true);
            x ^= words[i] >>> 0;
        }
        dv.setUint32(idx * 72 + 68, x >>> 0, true);
    };
    let recIdx = 0;
    if (hasHeader) {
        const h = new Uint32Array(17);
        h[0] = kind === "bds" ? 0xff000003 : 0xfe000000;
        h[1] = 1;
        writeRec(recIdx++, h);
    }
    const sv0 = kind === "gps" ? 1 : (kind === "bds" ? 201 : 101);
    for (let seg = 0; seg < 12; seg++) {
        for (let s = 0; s < nsat; s++) {
            const w = new Uint32Array(17);
            const sv = kind === "gps" ? (s < 32 ? s + 1 : s + 33) : sv0;
            w[0] = ((sv & 0xff) << 24) | ((firstHour + 6 * seg) & 0xffffff);
            w[15] = tweak;
            writeRec(recIdx++, w);
        }
    }
    return new Uint8Array(buf);
}

test("private /lab/v2/elpo endpoints validate binaries, roles, rollback and expiry", async () => {
    const store = new Map();
    const elpoEnv = {
        LAB_READ: read, LAB_WRITE: write,
        LAB: {
            async head(k) { return store.get(k) || null; },
            async get(k) { return store.get(k) || null; },
            async put(k, body, opts) {
                const obj = {k, ...opts, body, size: body.byteLength, etag: "e1",
                             checksums: {sha256: opts.sha256}, httpEtag: '"e1"'};
                store.set(k, obj);
                return obj;
            },
        },
    };
    const sendBin = (key, bytes, path) => {
        const hdrs = {Authorization: "Bearer " + key};
        if (bytes) {
            hdrs["Content-Type"] = "application/octet-stream";
            hdrs["Content-Length"] = String(bytes.byteLength);
        }
        return worker.fetch(new Request("https://private.invalid" + path, {
            headers: hdrs, method: bytes ? "PUT" : "GET", body: bytes,
        }), elpoEnv);
    };
    const ghNow = Math.floor(now / 3600);
    const gpsOk = buildElpoFixture("gps", ghNow);
    const galOk = buildElpoFixture("gal", ghNow);
    const badCsum = new Uint8Array(gpsOk);
    badCsum[68] ^= 1;

    // Auth & path isolation.
    assert.equal((await sendBin("", undefined, "/lab/v2/elpo/gps")).status, 404);
    assert.equal((await sendBin(read, gpsOk, "/lab/v2/elpo/gps")).status, 404);
    assert.equal((await sendBin(write, gpsOk, "/lab/v2/elpo/unknown")).status, 404);
    // Reject corrupt checksum and out-of-window epoch.
    assert.equal((await sendBin(write, badCsum, "/lab/v2/elpo/gps")).status, 422);
    assert.equal((await sendBin(write, buildElpoFixture("gps", ghNow + 6), "/lab/v2/elpo/gps")).status, 422);
    for (const kind of ["gps", "bds", "gal"]) {
        const bytes = buildElpoFixture(kind, ghNow);
        for (const field of [0, 3, 20]) {
            const broken = bytes.slice();
            const mid = 7 * 72;
            broken[mid + field] ^= 1;
            // A valid XOR must not hide a wrong hour or satellite ID.
            if (field < 4) broken[mid + 68 + field] ^= 1;
            assert.equal((await sendBin(write, broken, "/lab/v2/elpo/" + kind)).status, 422);
        }
    }
    assert.equal(store.size, 0);
    assert.equal((await sendBin(write, buildElpoFixture("bds", ghNow), "/lab/v2/elpo/bds")).status, 201);
    // Accept valid GPS and Galileo binaries, idempotent replay -> 204, conflict -> 409.
    assert.equal((await sendBin(write, gpsOk, "/lab/v2/elpo/gps")).status, 201);
    assert.equal((await sendBin(write, gpsOk, "/lab/v2/elpo/gps")).status, 204);
    assert.equal((await sendBin(write, buildElpoFixture("gps", ghNow, 1), "/lab/v2/elpo/gps")).status, 409);
    assert.equal((await sendBin(write, galOk, "/lab/v2/elpo/gal")).status, 201);

    const got = await sendBin(read, undefined, "/lab/v2/elpo/gps");
    assert.equal(got.status, 200);
    assert.equal(got.headers.get("Content-Type"), "application/octet-stream");
    assert.equal(got.headers.get("X-ELPO-First-Hour"), String(ghNow));
    assert.deepEqual(new Uint8Array(await got.arrayBuffer()), gpsOk);

    // Public read-only /v2/elpo/* serves validated binaries without auth, rejects writes.
    const pubGet = await worker.fetch(new Request("https://private.invalid/v2/elpo/gps", {method: "GET"}), elpoEnv);
    assert.equal(pubGet.status, 200);
    assert.match(pubGet.headers.get("Cache-Control"), /public/);
    assert.equal(pubGet.headers.get("X-ELPO-First-Hour"), String(ghNow));
    assert.equal(pubGet.headers.get("Content-Length"), String(gpsOk.byteLength));
    assert.deepEqual(new Uint8Array(await pubGet.arrayBuffer()), gpsOk);

    const pubHead = await worker.fetch(new Request("https://private.invalid/v2/elpo/gal", {method: "HEAD"}), elpoEnv);
    assert.equal(pubHead.status, 200);
    assert.equal(pubHead.headers.get("Content-Length"), String(galOk.byteLength));
    assert.equal((await pubHead.arrayBuffer()).byteLength, 0);

    const pubPut = await sendBin(write, gpsOk, "/v2/elpo/gps");
    assert.equal(pubPut.status, 404);

    // Expired (>72h) returns 410 on both private and public routes.
    store.get("lab/v2/elpo/gps.arh").customMetadata.epoch = String(now - 72 * 3600);
    assert.equal((await sendBin(read, undefined, "/lab/v2/elpo/gps")).status, 410);
    assert.equal((await worker.fetch(new Request("https://private.invalid/v2/elpo/gps"), elpoEnv)).status, 410);
});
