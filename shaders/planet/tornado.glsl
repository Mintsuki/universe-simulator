// Tornadoes, waterspouts and dust devils: a turning funnel of condensation or
// dust marched on its own (it is far narrower than the steps through the clouds).
// For the cloud pass: uses its uniforms and the cloud noise.
uniform int uTwCount;
uniform vec4 uTwA[4];     // foot on the ground (body frame, m), radius there
uniform vec4 uTwB[4];     // radius at the cloud, height, angle turned (rad), how far grown 0..1
uniform vec4 uTwC[4];     // offset of the top (m); kind: 0 tornado, 1 waterspout, 2 dust devil
uniform vec3 uTwDust;     // colour of the soil

bool gTwOut;   // clear of it all
float gTwFoot; // width of a pixel there (m)
float gTwStep; // how far one may go before anything changes much, for the last tornadoDensity() call

// Density of cloud (x) and of dust or spray (y) at a body-frame point.
vec2 tornadoDensity(int i, vec3 pb) {
    vec3 G = uTwA[i].xyz, up = normalize(G), q = pb - G;
    float h = dot(q, up), H = uTwB[i].y, s = h / H, r0 = uTwA[i].w, grow = uTwB[i].w;
    gTwStep = r0;
    gTwOut = false;
    if (s < -0.02 || s > 1.03) return vec2(0.0);
    s = clamp(s, 0.0, 1.0);
    int kind = int(uTwC[i].w + 0.5);
    vec3 e1 = normalize(cross(up, vec3(0.31, 0.72, 0.62))), e2 = cross(up, e1);
    // Leaning, and snaking slowly.
    float snake = sin(s * 6.0 + uTwB[i].z * 0.05) * s * (1.0 - s) * 4.0;
    vec3 axis = uTwC[i].xyz * pow(s, 1.4) + (e1 * snake + e2 * sin(s * 4.0 - uTwB[i].z * 0.04) * s) * r0 * 1.1;
    q -= up * h + axis;
    float rho = length(q);
    float R = kind == 2 ? r0 * (1.0 + 1.6 * s) : r0 + (uTwB[i].x - r0) * pow(s, 3.6) + r0 * 0.7 * s;
    // Fine steps in the wall of the funnel, long ones outside. (The dust round the
    // foot reaches out farther than the funnel.)
    float hd = clamp(r0 * (kind == 1 ? 2.5 : 3.0), 50.0, 320.0), sd = h / hd;
    float outer = kind == 2 ? R * 2.0 : max(R * 1.5, sd < 3.5 ? r0 * (3.0 + 1.5 * sd) : 0.0);
    gTwStep = max(0.13 * R, (rho - outer) * 0.6);
    gTwOut = rho > outer;
    if (gTwOut) return vec2(0.0);
    // Everything turns with the wind and winds upwards. (All heights turn as one: with
    // different speeds the pattern would wind up into ever tighter rings. The factors
    // keep it whole when the angle starts over after a thousand turns.)
    float th = atan(dot(q, e2), dot(q, e1)) - uTwB[i].z * (kind == 2 ? 1.0 : 0.7) + 1.6 * log(rho / R + 0.15) - h / (R * 1.1 + 25.0);
    // (Long, steep streaks: the frames blended together smear the pattern
    // sideways as it turns, and anything shorter would be left as stacked rings.)
    float tile = R * 24.0 + 400.0;
    vec3 nc = vec3(cos(th) * 0.32, sin(th) * 0.32, h / tile - uTwB[i].z * 0.0100268);
    float lod = max(log2(gTwFoot * 128.0 / (R * 6.0)), 0.0);
    float n = textureLod(uCloudNoise, nc, lod).g * 0.6 + textureLod(uCloudNoise, vec3(nc.xy * 2.7, nc.z * 2.0) + 0.31, lod + 1.4).b * 0.4;
    // (A slim one spins too fast for its streaks to be seen, but for flicker.)
    if (kind != 2) n = mix(0.5, n, mix(0.25, 1.0, smoothstep(12.0, 80.0, R)));
    vec2 d = vec2(0.0);
    if (kind == 2) {
        // A dust devil: a hollow, wispy column, thinning out upwards, with a
        // skirt of sand hopping round its foot.
        float x = rho / (R * (0.45 + 1.1 * n));
        float wisp = smoothstep(0.25, 0.75, n);
        d.y = smoothstep(1.6, 0.5, x) * (0.3 + 0.7 * smoothstep(0.1, 0.7, x)) * (1.0 - smoothstep(0.35, 1.0, s)) * exp(-2.2 * s) * (0.12 + 0.5 * wisp) * grow;
        d.y += 0.5 * smoothstep(2.0, 0.6, rho / r0) * exp(-h / (r0 * 0.5)) * wisp * grow;
        return d;
    }
    // The funnel comes down from the cloud as it forms.
    float reach = smoothstep(1.0 - grow * 1.08, 1.0 - grow * 1.08 + 0.12, s);
    float x = rho / (R * (0.75 + 0.55 * n));
    // (At the top it dissolves into the base of the cloud.)
    d.x = smoothstep(1.15, 0.75, x) * (0.5 + 0.8 * n) * reach * (1.0 - smoothstep(0.62, 0.98, s + (n - 0.5) * 0.25));
    // Debris, or spray torn from the water, boiling round the foot.
    float xd = rho / (r0 * (1.8 + 0.9 * sd) * (0.6 + 0.8 * n));
    d.y = smoothstep(1.25, 0.6, xd) * exp(-2.4 * sd) * smoothstep(0.75, 1.0, grow) * (0.8 + 1.0 * n);
    return d;
}

// Light (rgb) and transmittance of all of them along the ray, and their distance.
vec4 marchTornadoes(vec3 ro, vec3 rd, float tStop, mat3 toBody, float jitter, out float dist) {
    vec3 L = vec3(0.0);
    float T = 1.0, ws = 0.0, ts = 0.0;
    vec3 o = toBody * ro, d = toBody * rd, sunB = toBody * uSunDir;
    for (int i = 0; i < uTwCount; i++) {
        vec3 G = uTwA[i].xyz, up = normalize(G);
        float H = uTwB[i].y, r0 = uTwA[i].w;
        float Rb = max(uTwB[i].x * 1.5, r0 * 7.0) + length(uTwC[i].xyz) * 0.5 + r0 * 1.5;
        // Bounding upright cylinder.
        vec3 a = o - (G + uTwC[i].xyz * 0.5);
        vec3 ap = a - up * dot(a, up), dp = d - up * dot(d, up);
        float A = max(dot(dp, dp), 1e-8), B = dot(ap, dp), C = dot(ap, ap) - Rb * Rb;
        float disc = B * B - A * C;
        if (disc <= 0.0) continue;
        float t0 = (-B - sqrt(disc)) / A, t1 = (-B + sqrt(disc)) / A;
        // Between ground and cloud.
        float ha = dot(o - G, up), hd = dot(d, up);
        if (abs(hd) > 1e-5) {
            float x0 = (-0.02 * H - ha) / hd, x1 = (1.03 * H - ha) / hd;
            t0 = max(t0, min(x0, x1));
            t1 = min(t1, max(x0, x1));
        }
        t0 = max(t0, 0.0);
        t1 = min(t1, tStop);
        if (t1 <= t0) continue;
        const int N = 110;
        float coarse = (t1 - t0) / 40.0, t = t0;
        vec4 W = max(textureLod(uWeather, up, 0.0), vec4(0.75, 0.0, 0.0, 0.0)); // (its storm is overhead)
        float mu = dot(up, sunB);
        vec3 Tsun = uHasAtm == 1 ? transmittanceToTop(length(G) + H * 0.5, mu) : vec3(1.0);
        Tsun *= smoothstep(-0.1, 0.05, mu) * (1.0 - 0.85 * smoothstep(0.2, 0.85, W.r));
        vec3 amb = mix(overcastAmbient(length(G) + H * 0.5, mu), skyAmbient(length(G) + H * 0.5, mu), 0.4);
        for (int k = 0; k < N; k++) {
            if (t >= t1) break;
            // (Steps follow the last place looked at, each jittered on its own.)
            gTwFoot = t * 0.0026;
            vec2 q = tornadoDensity(i, o + d * t);
            // (Of random length, or the layers they fall into would show as rings.)
            float vary = 0.6 + 0.8 * fract(jitter * 13.7 + float(k) * 0.7549);
            float dt = min(clamp(gTwStep, (t1 - t0) / 500.0, coarse * 1.5) * vary, t1 - t);
            float tq = t + dt * fract(jitter + float(k) * 0.618034);
            t += dt;
            if (gTwOut) continue;
            vec3 pb = o + d * tq;
            q = tornadoDensity(i, pb);
            if (q.x + q.y < 0.004) continue;
            float sigma = q.x * 7.0 / max(r0, 25.0) + q.y * 2.6 / max(r0, 25.0);
            // Lit side and shaded side, from the density towards the sun.
            vec2 sh = tornadoDensity(i, pb + sunB * r0 * 0.7);
            float shade = exp(-(sh.x + sh.y * 0.5) * 1.6);
            int kind = int(uTwC[i].w + 0.5);
            vec3 tint = kind == 1 ? vec3(0.85) : uTwDust;
            vec3 alb = mix(vec3(0.55), tint, q.y / max(q.x + q.y, 1e-3));
            float up01 = clamp(dot(pb - G, up) / H, 0.0, 1.0);
            vec3 S = alb * (Tsun * shade * 0.32 + amb * mix(1.15, 0.55, up01) * (0.6 + 0.4 * shade));
            float st = exp(-sigma * dt);
            L += T * S * (1.0 - st);
            ws += T * (1.0 - st);
            ts += T * (1.0 - st) * tq;
            T *= st;
            if (T < 0.02) break;
        }
    }
    dist = ws > 1e-4 ? ts / ws : 1e30;
    return vec4(L, T);
}
