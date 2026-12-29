// Private research API. Deliberately no firmware endpoints, CDN cache or CORS.
const path = "/lab/v1/orbits";
const key = "lab/v1/latest.json";
const maxSize = 2 * 1024 * 1024;
const headers = {"Cache-Control": "private, no-store", "Content-Type": "application/json",
                 "X-Content-Type-Options": "nosniff"};
const reply = status => new Response(null, {status, headers});
const nowGPS = () => Math.floor(Date.now()/1000) - 315964800 + 18;
const validTime = t => Number.isSafeInteger(t) && t % 21600 === 0 &&
    t <= nowGPS() && nowGPS() < t + 86400;

function acceptable(data) {
    if (data?.schema !== "o65m.orbits.lab.v1" || data.experimental !== true ||
        data.watch_compatible !== false || !validTime(data.start_gps_s) ||
        data.step_s !== 900 || !data.states || !data.coverage ||
        data.columns?.join?.(",") !== "x_m,y_m,z_m,vx_m_s,vy_m_s,vz_m_s,clock_us" ||
        !Array.isArray(data.sources) || data.sources.length !== 2 ||
        !data.sources.every(s => s?.url?.startsWith?.("https://isdc-data.gfz.de/gnss/products/ultra/")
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
    return counts.G > 0 && Object.keys(counts).every(s => data.coverage[s] === counts[s]);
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
        if (url.protocol !== "https:" || url.pathname !== path || url.search ||
            (!write && request.method !== "GET") || env.LAB_READ === env.LAB_WRITE ||
            !await authorized(request, write ? env.LAB_WRITE : env.LAB_READ)) return reply(404);

        if (!write) {
            const obj = await env.LAB.get(key);
            if (!obj) return reply(404);
            if (!validTime(Number(obj.customMetadata.epoch))) return reply(410);
            return new Response(obj.body, {headers: {...headers, ETag: obj.httpEtag}});
        }

        const size = Number(request.headers.get("Content-Length"));
        if (!Number.isInteger(size) || size <= 0 || size > maxSize ||
            request.headers.get("Content-Type") !== "application/json" ||
            request.headers.has("Content-Encoding")) return reply(413);
        const body = await request.arrayBuffer();
        if (body.byteLength !== size) return reply(400);
        let data;
        try {
            data = JSON.parse(new TextDecoder("utf-8", {fatal: true}).decode(body));
            if (!acceptable(data)) return reply(422);
        } catch {
            return reply(400);
        }
        const epoch = data.start_gps_s;
        const old = await env.LAB.head(key);
        if (old && Number(old.customMetadata.epoch) > epoch) return reply(409);
        if (old && Number(old.customMetadata.epoch) === epoch) {
            const hash = await crypto.subtle.digest("SHA-256", body);
            const previous = old.checksums.sha256;
            return reply(previous && new Uint8Array(previous).every((b,i) => b === new Uint8Array(hash)[i])
                         ? 204 : 409);
        }
        // One bounded object. Readers see the previous complete batch until the CAS succeeds.
        const saved = await env.LAB.put(key, body, {
            onlyIf: old ? {etagMatches: old.etag} : {etagDoesNotMatch: "*"},
            customMetadata: {epoch: String(epoch)},
            sha256: await crypto.subtle.digest("SHA-256", body),
        });
        return reply(saved ? 201 : 409);
    }
};
