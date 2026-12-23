// Light paths around a spinning mass: null geodesics of the Kerr metric in
// Kerr-Schild coordinates (regular at the horizon, flat far away). Units of the
// gravitational radius M = GM/c^2; the spin axis is +z, the spin a = J/M in [0, 1).
//
//   g_mn = eta_mn + f l_m l_n,   f = 2 r^3 / (r^4 + a^2 z^2),
//   l = (1, (r x + a y)/(r^2 + a^2), (r y - a x)/(r^2 + a^2), z / r)
//
// A photon follows Hamilton's equations of H = 1/2 g^mn p_m p_n with
// g^mn = eta^mn - f l^m l^n (indices of l raised with eta: l^t = -1).
#ifndef KERR_GLSL
#define KERR_GLSL

uniform float uSpin; // a / M

float kerrR2(vec3 x) {
    float a2 = uSpin * uSpin;
    float b = dot(x, x) - a2;
    return 0.5 * (b + sqrt(b * b + 4.0 * a2 * x.z * x.z));
}

float kerrRadius(vec3 x) { return sqrt(max(kerrR2(x), 1e-6)); }

// f and the spatial part of l at x.
void kerrSchild(vec3 x, out float f, out vec3 l, out float r) {
    float a = uSpin, r2 = max(kerrR2(x), 1e-6);
    r = sqrt(r2);
    float d = 1.0 / (r2 + a * a);
    l = vec3((r * x.x + a * x.y) * d, (r * x.y - a * x.x) * d, x.z / r);
    f = 2.0 * r2 * r / (r2 * r2 + a * a * x.z * x.z);
}

struct Photon {
    vec3 x;   // position
    float t;  // coordinate time
    vec3 p;   // covariant momentum p_i; p_t is conserved
    float pt;
};

// dx/ds and dp/ds. The gradient of f (l.p)^2 is analytic: r and f by implicit
// differentiation, l from its definition.
void geodesicRates(Photon g, out vec3 dx, out float dt, out vec3 dp) {
    float a = uSpin, a2 = a * a;
    vec3 x = g.x;
    float r2 = max(kerrR2(x), 1e-6), r = sqrt(r2);
    float d = 1.0 / (r2 + a2);
    vec3 l = vec3((r * x.x + a * x.y) * d, (r * x.y - a * x.x) * d, x.z / r);
    float q = r2 * r2 + a2 * x.z * x.z;
    float f = 2.0 * r2 * r / q;
    // l^m p_m, with l^t = -1.
    float lp = -g.pt + dot(l, g.p);
    dx = g.p - f * lp * l;
    dt = -g.pt + f * lp;
    // Gradient of r: from r^4 - (|x|^2 - a^2) r^2 - a^2 z^2 = 0.
    vec3 gr = r * (x * r2 + vec3(0.0, 0.0, a2 * x.z)) / q;
    // Gradient of f.
    vec3 gf = f * (3.0 * gr / r - (4.0 * r2 * r * gr + vec3(0.0, 0.0, 2.0 * a2 * x.z)) / q);
    // Gradient of l.p for constant p.
    vec3 p = g.p;
    float lx = p.x * x.x + p.y * x.y, ly = p.x * x.y - p.y * x.x;
    // l.p = (r lx + a ly) d + pz z / r
    vec3 glp = (gr * lx + r * vec3(p.x, p.y, 0.0) + a * vec3(-p.y, p.x, 0.0)) * d - (r * lx + a * ly) * d * d * 2.0 * r * gr +
               vec3(0.0, 0.0, p.z / r) - p.z * x.z / r2 * gr;
    dp = 0.5 * lp * (gf * lp + 2.0 * f * glp);
}

// One fourth-order Runge-Kutta step, about h long in space (negative: backwards).
// Traced backwards, momenta grow without bound towards the horizon; measuring
// the step in distance keeps it honest there.
Photon geodesicStep(Photon g, float len) {
    vec3 x1, p1, x2, p2, x3, p3, x4, p4;
    float t1, t2, t3, t4;
    geodesicRates(g, x1, t1, p1);
    float h = len / max(length(x1), 0.05);
    Photon k = g;
    k.x = g.x + 0.5 * h * x1; k.p = g.p + 0.5 * h * p1;
    geodesicRates(k, x2, t2, p2);
    k.x = g.x + 0.5 * h * x2; k.p = g.p + 0.5 * h * p2;
    geodesicRates(k, x3, t3, p3);
    k.x = g.x + h * x3; k.p = g.p + h * p3;
    geodesicRates(k, x4, t4, p4);
    g.x += h / 6.0 * (x1 + 2.0 * x2 + 2.0 * x3 + x4);
    g.p += h / 6.0 * (p1 + 2.0 * p2 + 2.0 * p3 + p4);
    g.t += h / 6.0 * (t1 + 2.0 * t2 + 2.0 * t3 + t4);
    return g;
}

#endif
