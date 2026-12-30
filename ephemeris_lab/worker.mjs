// Private research API. Deliberately no firmware endpoints, CDN cache or CORS.

// Application memory guard, independent of R2's object limit.
const maxSize = version => (version === "v2" ? 4 : 2) * 1024 * 1024;
const headers = {"Cache-Control": "private, no-store", "Content-Type": "application/json",
                 "X-Content-Type-Options": "nosniff"};
const binHeaders = {"Cache-Control": "private, no-store", "Content-Type": "application/octet-stream",
                    "X-Content-Type-Options": "nosniff"};
const publicBinHeaders = {"Cache-Control": "public, max-age=1800", "Content-Type": "application/octet-stream",
                          "X-Content-Type-Options": "nosniff"};
const reply = status => new Response(null, {status, headers});
const nowGPS = () => Math.floor(Date.now()/1000) - 315964800 + 18;
const validTime = t => Number.isSafeInteger(t) && t % 21600 === 0 &&
    t <= nowGPS() && nowGPS() < t + 86400;

const ELPO_MAX_BYTES = 131072;
const ELPO_HEADER_MAGIC = {bds: 0xff000003, gal: 0xfe000000};
const ELPO_LIMIT = {bds: 54, gal: 36};

function xorRecordOk(view, byteOffset) {
    let x = 0;
    for (let i = 0; i < 18; i++) x ^= view.getUint32(byteOffset + i * 4, true);
    return x === 0;
}

function validateElpoBinary(body, kind) {
    if (body.byteLength < 72 || body.byteLength > ELPO_MAX_BYTES || body.byteLength % 72 !== 0)
        return null;
    const view = new DataView(body);
    const slots = [];
    let firstRecOff = 0;
    if (kind === "gps") {
        for (let i = 0; i < 56; ++i) slots.push(i < 32 ? i + 1 : i + 33);
        if (body.byteLength !== 12 * 56 * 72) return null;
    } else {
        if (!xorRecordOk(view, 0)) return null;
        if (view.getUint32(0, true) !== ELPO_HEADER_MAGIC[kind]) return null;
        const w1 = view.getUint32(4, true);
        const w4 = view.getUint32(16, true);
        const lim = ELPO_LIMIT[kind];
        for (let i = 0; i < 64; i++) {
            const bit = ((i < 32 ? w1 : w4) >>> (i % 32)) & 1;
            if (bit) {
                if (i >= lim) return null;
                slots.push((kind === "bds" ? 201 : 101) + i);
            }
        }
        if (!slots.length || body.byteLength !== (1 + 12 * slots.length) * 72) return null;
        firstRecOff = 72;
    }
    const nsat = slots.length;
    const gh0 = view.getUint32(firstRecOff, true) & 0xffffff;
    if (gh0 < 350000 || gh0 > 600000 || gh0 % 6 !== 0) return null;
    // Match the watch's full check before replacing the last usable R2 object.
    for (let i = 0; i < 12 * nsat; ++i) {
        const offset = firstRecOff + i * 72;
        const word = view.getUint32(offset, true);
        if ((word >>> 24) !== slots[i % nsat] ||
            (word & 0xffffff) !== gh0 + 6 * Math.floor(i / nsat) ||
            !xorRecordOk(view, offset)) return null;
    }
    const epoch = gh0 * 3600;
    if (!validTime(epoch)) return null;
    return {gh0, epoch, nsat};
}

function whuSource(epoch) {
    const week = Math.floor(epoch / 604800);
    const date = new Date((315964800 + epoch)*1000);
    const year = date.getUTCFullYear();
    const day = String(1 + Math.floor((date.getTime()-Date.UTC(year,0,1))/86400000)).padStart(3,"0");
    const hour = String(date.getUTCHours()).padStart(2,"0");
    return `ftp://igs.gnsswhu.cn/pub/gnss/products/mgex/${week}/WUM0MGXNRT_${year}${day}${hour}00_02D_05M_ORB.SP3.gz`;
}

function validModel(data) {
    const m = data.model;
    if (m?.schema !== "o65m.fit.lab.v2" || m.experimental !== true ||
        m.watch_compatible !== false || m.start_gps_s !== data.start_gps_s ||
        m.interval_s !== 21600 || m.segments !== 4 || m.mode !== "prediction" ||
        m.last_sample_s !== 86100 || m.source_hashes?.gfz !== data.sources[0].sha256 ||
        m.source_hashes?.whu !== data.sources[2].sha256 || !m.fits || !m.rejected) return false;
    const counts = {G:0, R:0, E:0, C:0};
    const finite = (v,n) => Array.isArray(v) && v.length === n && v.every(Number.isFinite);
    if (Object.keys(m.fits).length + Object.keys(m.rejected).length !== Object.keys(data.states).length)
        return false;
    for (const sv of Object.keys(data.states)) {
        if (Object.hasOwn(m.rejected,sv)) {
            if (Object.hasOwn(m.fits,sv) || typeof m.rejected[sv] !== "string") return false;
            continue;
        }
        const blocks = m.fits[sv], score = m.previous?.[sv];
        if (!score || !Number.isInteger(score.samples) || score.samples < 60 || score.samples > 72 ||
            !Number.isFinite(score.clock_ns) || score.clock_ns < 0 || score.clock_ns > 100 ||
            !Number.isFinite(score.pos_m) || score.pos_m < 0 || score.pos_m > 10 ||
            !Array.isArray(blocks) || blocks.length !== 4) return false;
        for (const [i, block] of blocks.entries()) {
            const n = block?.xyz_m?.[0]?.length;
            if (block?.last_sample_s !== (i === 3 ? 21300 : 21600) ||
                !Number.isFinite(block.holdout_m) || block.holdout_m < 0 || block.holdout_m > 1 ||
                !Number.isFinite(block.holdout_ns) || block.holdout_ns < 0 || block.holdout_ns > 10 ||
                !finite(block.clock_us,3) || !Array.isArray(block.xyz_m) ||
                ![15,23].includes(n) || block.xyz_m.length !== 3 ||
                !block.xyz_m.every(axis => finite(axis,n))) return false;
        }
        counts[sv[0]]++;
    }
    return Object.keys(counts).every(s => counts[s] > 0 && counts[s] === m.coverage?.[s]);
}

function acceptable(data, version) {
    const multi = version === "v2";
    if (multi && (data?.bds_source !== "WUM0MGXNRT" || data.bds_transport !== "anonymous-ftp" ||
        !(data.previous_6h?.C?.position_m?.n > 0))) return false;
    if (data?.schema !== "o65m.orbits.lab." + version || data.experimental !== true ||
        data.watch_compatible !== false || !validTime(data.start_gps_s) ||
        data.step_s !== 900 || !data.states || !data.coverage ||
        data.columns?.join?.(",") !== "x_m,y_m,z_m,vx_m_s,vy_m_s,vz_m_s,clock_us" ||
        !Array.isArray(data.sources) || data.sources.length !== (multi ? 4 : 2) ||
        !data.sources.every((s, i) => (i < 2 ?
            s?.url?.startsWith?.("https://isdc-data.gfz.de/gnss/products/ultra/") :
            s?.url === whuSource(data.start_gps_s-86400-(i-2)*21600))
            && /^[a-f0-9]{64}$/.test(s.sha256)) ||
        !(data.previous_6h?.G?.position_m?.n > 0)) return false;
    const counts = {G: 0, R: 0, E: 0, C: 0};
    for (const [id, series] of Object.entries(data.states)) {
        if (!/^[GREC][0-9]{2}$/.test(id) || !Array.isArray(series) || series.length !== 96)
            return false;
        counts[id[0]]++;
        for (const v of series) {
            if (!Array.isArray(v) || v.length !== 7) return false;
            for (let i = 0; i < 7; i++)
                if (!(i === 6 && v[i] === null) && !Number.isFinite(v[i])) return false;
        }
    }
    return counts.G > 0 && (!multi || validModel(data)) && Object.keys(counts).every(s => data.coverage[s] === counts[s]);
}

function currentState(m, gps) {
    const offset = gps - m.start_gps_s;
    if (offset < 0 || offset > m.last_sample_s) return reply(410);
    const index = Math.floor(offset/m.interval_s);
    const seconds = offset % m.interval_s;
    const t = 2*seconds/m.interval_s - 1;
    // Clenshaw recurrence for the same Chebyshev coefficients used by fit.evaluate.
    function at(a) {
        let next = 0, second = 0;
        for (let i=a.length-1; i>0; --i) {
            const v = 2*t*next - second + a[i];
            second = next;
            next = v;
        }
        return t*next - second + a[0];
    }
    const states = {};
    for (const [sat, blocks] of Object.entries(m.fits)) {
        const b = blocks[index];
        if (!b || seconds > b.last_sample_s) return reply(410);
        states[sat] = [...b.xyz_m.map(at), at(b.clock_us)];
    }
    return Response.json({experimental:true, watch_compatible:false, gps_s:gps,
        start_gps_s:m.start_gps_s, columns:["x_m","y_m","z_m","clock_us"],
        frame:"ECEF", states, rejected:m.rejected}, {headers});
}

function summary(batch) {
    return {coverage:batch.coverage, fitted:batch.model.coverage,
            rejected:batch.model.rejected, previous_6h:batch.previous_6h};
}

// The pipeline writes compact JSON with model last. Validate both halves as
// standalone JSON and keep the original bytes (including float spelling).
// Unindexed objects and other valid serializations retain the full-read path.
function decode(body, version) {
    const text = new TextDecoder("utf-8", {fatal:true}).decode(body);
    const marker = ',"model":';
    const split = version === "v2" ? text.lastIndexOf(marker) : -1;
    if (split > 0 && text.endsWith("}}")) {
        const tail = text.slice(split + marker.length, -1);
        try {
            const data = JSON.parse(text.slice(0,split) + "}");
            data.model = JSON.parse(tail);
            const length = new TextEncoder().encode(tail).byteLength;
            return {data, offset:String(body.byteLength - length - 1)};
        } catch {
            // A nested model key need not mark a top-level boundary.
        }
    }
    return {data:JSON.parse(text)};
}

function metadata(data, offset) {
    const meta = {epoch:String(data.start_gps_s)};
    if (offset) {
        meta.offset = offset;
        const stats = JSON.stringify(summary(data));
        // Keep substantial room for other metadata and HTTP header encoding.
        if (stats.length <= 4096 && /^[ -~]+$/.test(stats)) meta.stats = stats;
    }
    return meta;
}

function statusResponse(stats, obj, epoch, gps) {
    return Response.json({experimental:true, watch_compatible:false,
        start_gps_s:epoch, model_end_gps_s:epoch+86100, age_s:gps-epoch,
        ...stats, etag:obj.httpEtag}, {headers});
}

async function view(bucket, key, status, state) {
    // A publisher can replace latest.json between HEAD and GET. Pin the
    // ranged read to the observed ETag and retry once on a concurrent swap.
    for (let attempt=0; attempt<2; attempt++) {
        const head = await bucket.head(key);
        if (!head) return reply(404);
        const meta = head.customMetadata, epoch = Number(meta.epoch);
        if (!validTime(epoch) || nowGPS() > epoch + 86100) return reply(410);
        if (status && meta.stats)
            return statusResponse(JSON.parse(meta.stats), head, epoch, nowGPS());
        const offset = Number(meta.offset);
        const ranged = !status && Number.isSafeInteger(offset) && offset > 0 && offset < head.size-1;
        const opts = {onlyIf:{etagMatches:head.etag}};
        if (ranged) opts.range = {offset, length:head.size-offset-1};
        const obj = await bucket.get(key, opts);
        if (!obj?.body) continue;
        const gps = nowGPS();
        if (gps > epoch+86100) return reply(410);
        if (ranged && !state) return new Response(obj.body, {headers});
        const data = await new Response(obj.body).json();
        const model = ranged ? data : data.model;
        if (!model || model.start_gps_s !== epoch) return reply(503);
        if (status) return statusResponse(summary(data), obj, epoch, gps);
        return state ? currentState(model, gps) : Response.json(model, {headers});
    }
    return reply(503);
}

async function handleElpo(request, env, kind, isPublic = false) {
    const key = `lab/v2/elpo/${kind}.arh`;
    if (request.method === "GET" || (isPublic && request.method === "HEAD")) {
        const obj = isPublic && request.method === "HEAD" ? await env.LAB.head(key) : await env.LAB.get(key);
        if (!obj) return reply(404);
        const epoch = Number(obj.customMetadata?.epoch);
        const gh0 = Number(obj.customMetadata?.first_hour);
        const now = nowGPS();
        const remaining = epoch + 72 * 3600 - now;
        if (!Number.isSafeInteger(epoch) || epoch > now || remaining <= 0 ||
            !Number.isInteger(gh0) || gh0 * 3600 !== epoch) return reply(410);
        const respHeaders = {
            ...(isPublic ? publicBinHeaders : binHeaders),
            ETag: obj.httpEtag,
            "X-ELPO-First-Hour": String(gh0),
        };
        if (isPublic) respHeaders["Cache-Control"] = `public, max-age=${Math.min(1800, remaining)}`;
        if (Number.isSafeInteger(obj.size)) respHeaders["Content-Length"] = String(obj.size);
        return new Response(request.method === "HEAD" ? null : obj.body, {headers: respHeaders});
    }
    if (isPublic) return reply(404);
    const size = Number(request.headers.get("Content-Length"));
    if (!Number.isInteger(size) || size <= 0 || size > ELPO_MAX_BYTES ||
        request.headers.get("Content-Type") !== "application/octet-stream" ||
        request.headers.has("Content-Encoding")) return reply(413);
    const body = await request.arrayBuffer();
    if (body.byteLength !== size) return reply(400);
    const info = validateElpoBinary(body, kind);
    if (!info) return reply(422);
    const old = await env.LAB.head(key);
    if (old && Number(old.customMetadata?.epoch) > info.epoch) return reply(409);
    const sha256 = await crypto.subtle.digest("SHA-256", body);
    const sameEpoch = old && Number(old.customMetadata?.epoch) === info.epoch;
    if (sameEpoch) {
        const previous = old.checksums?.sha256;
        const hash = new Uint8Array(sha256);
        if (!previous || !new Uint8Array(previous).every((b, i) => b === hash[i])) return reply(409);
        return reply(204);
    }
    const saved = await env.LAB.put(key, body, {
        onlyIf: old ? {etagMatches: old.etag} : {etagDoesNotMatch: "*"},
        customMetadata: {epoch: String(info.epoch), first_hour: String(info.gh0), nsat: String(info.nsat)},
        sha256,
    });
    return reply(saved ? 201 : 409);
}

async function authorized(request, secret) {
    if (!secret || secret.length < 32) return false;
    const auth = request.headers.get("Authorization");
    if (!auth || auth.length !== secret.length + 7) return false;
    const hash = s => crypto.subtle.digest("SHA-256", new TextEncoder().encode(s));
    const [a, b] = await Promise.all([hash(auth), hash("Bearer " + secret)]);
    const expected = new Uint8Array(b);
    let mismatch = 0;
    new Uint8Array(a).forEach((byte, i) => { mismatch |= byte ^ expected[i]; });
    return mismatch === 0;
}

export default {
    async fetch(request, env) {
        const url = new URL(request.url);
        const write = request.method === "PUT";
        const publicElpoMatch = /^\/v2\/elpo\/(gps|bds|gal)$/.exec(url.pathname);
        if (publicElpoMatch) {
            if (url.protocol !== "https:" || url.search ||
                (request.method !== "GET" && request.method !== "HEAD")) return reply(404);
            return handleElpo(request, env, publicElpoMatch[1], true);
        }
        const elpoMatch = /^\/lab\/v2\/elpo\/(gps|bds|gal)$/.exec(url.pathname);
        if (elpoMatch) {
            if (url.protocol !== "https:" || url.search ||
                (!write && request.method !== "GET") || env.LAB_READ === env.LAB_WRITE ||
                !await authorized(request, write ? env.LAB_WRITE : env.LAB_READ)) return reply(404);
            return handleElpo(request, env, elpoMatch[1]);
        }
        const state = url.pathname === "/lab/v2/now";
        const status = url.pathname === "/lab/v2/status";
        const model = url.pathname === "/lab/v2/model";
        const version = url.pathname === "/lab/v1/orbits" ? "v1" :
                        (url.pathname === "/lab/v2/orbits" || status || model || state) ? "v2" : null;
        const key = `lab/${version}/latest.json`;
        if (write && (status || model || state)) return reply(404);
        if (url.protocol !== "https:" || !version || url.search ||
            (!write && request.method !== "GET") || env.LAB_READ === env.LAB_WRITE ||
            !await authorized(request, write ? env.LAB_WRITE : env.LAB_READ)) return reply(404);

        if (!write) {
            if (model || status || state) return view(env.LAB, key, status, state);
            const obj = await env.LAB.get(key);
            if (!obj) return reply(404);
            const epoch = Number(obj.customMetadata.epoch);
            if (!validTime(epoch)) return reply(410);
            return new Response(obj.body, {headers: {...headers, ETag: obj.httpEtag}});
        }

        const size = Number(request.headers.get("Content-Length"));
        if (!Number.isInteger(size) || size <= 0 || size > maxSize(version) ||
            request.headers.get("Content-Type") !== "application/json" ||
            request.headers.has("Content-Encoding")) return reply(413);
        const body = await request.arrayBuffer();
        if (body.byteLength !== size) return reply(400);
        let data, offset;
        try {
            ({data,offset} = decode(body,version));
            if (!acceptable(data, version)) return reply(422);
        } catch {
            return reply(400);
        }
        const epoch = data.start_gps_s;
        const old = await env.LAB.head(key);
        if (old && Number(old.customMetadata.epoch) > epoch) return reply(409);
        const sha256 = await crypto.subtle.digest("SHA-256", body);
        const meta = metadata(data, offset);
        const sameEpoch = old && Number(old.customMetadata.epoch) === epoch;
        if (sameEpoch) {
            const previous = old.checksums.sha256;
            const hash = new Uint8Array(sha256);
            if (!previous || !new Uint8Array(previous).every((b,i) => b === hash[i])) return reply(409);
            // Allow a byte-identical replay to add the index to a legacy object.
            if (!offset || old.customMetadata.offset) return reply(204);
        }
        // One bounded object. Readers see the previous complete batch until the CAS succeeds.
        const saved = await env.LAB.put(key, body, {
            onlyIf: old ? {etagMatches: old.etag} : {etagDoesNotMatch: "*"},
            customMetadata: meta, sha256,
        });
        return reply(saved ? (sameEpoch ? 204 : 201) : 409);
    }
};
