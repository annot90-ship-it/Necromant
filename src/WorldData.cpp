#include "WorldData.hpp"
#include <algorithm>
#include <cstdio>

namespace necro {

const std::vector<float>& WorldData::get_terrain_ring_radii() {
    static const std::vector<float> radii = [] {
        std::vector<float> v = {0.0f, 22.0f, 44.0f, 66.0f, 86.0f, 98.0f, 120.0f};
        for (float r = 148.0f; r < 6240.0f; r += (r < 600.0f ? 32.0f : 80.0f)) v.push_back(r);
        v.push_back(6240.0f);
        return v;
    }();
    return radii;
}

const std::vector<LakeSpec>& WorldData::get_lakes() {
    static const std::vector<LakeSpec> lakes = {
        {"Озеро Светлых Вод", 1, 256.0f, -184.0f, 96.0f, 76.0f, 0.45f, 0.35f, 2.5f, false},
        {"Тихая Заводь", 1, -264.0f, 224.0f, 88.0f, 72.0f, -0.52f, 0.35f, 2.4f, false},
        {"Топь Мёртвых Вод", 2, 736.0f, 696.0f, 296.0f, 252.0f, 0.35f, 0.15f, 3.0f, true},
        {"Изумрудный Омут", 2, -724.0f, -704.0f, 304.0f, 256.0f, -0.40f, 0.15f, 3.1f, true},
        {"Гнилой Плёс", 2, -704.0f, 736.0f, 284.0f, 244.0f, 0.72f, 0.15f, 2.9f, true},
        {"Трясина Забвения", 2, 716.0f, -728.0f, 292.0f, 248.0f, -0.68f, 0.15f, 3.0f, true},
        {"Ледяная Бухта", 6, 3440.0f, 3380.0f, 212.0f, 172.0f, 0.65f, 0.25f, 2.8f, false},
        {"Глубокий Фьорд", 6, -3400.0f, -3360.0f, 208.0f, 168.0f, -0.55f, 0.25f, 2.8f, false}
    };
    return lakes;
}

const std::vector<RiverSpec>& WorldData::get_rivers() {
    static const std::vector<RiverSpec> rivers = {
        // 4 majestic winding rivers flowing from valley/highland corridors between cardinal roads to the sea
        {"Серебряный Поток", 0.42f, 155.0f, 5910.0f, 20.0f, 64.0f, 0.085f, 0.0019f, 0.3f, 2.2f, false},
        {"Изумрудная Река", 1.98f, 175.0f, 5910.0f, 22.0f, 68.0f, 0.095f, 0.0017f, 1.4f, 2.4f, true},
        {"Хрустальный Рукав", -2.68f, 165.0f, 5910.0f, 20.0f, 66.0f, 0.088f, 0.0020f, 2.6f, 2.3f, false},
        {"Мглистая Протока", -1.12f, 185.0f, 5910.0f, 21.0f, 64.0f, 0.082f, 0.0018f, 4.1f, 2.3f, true}
    };
    return rivers;
}

float WorldData::get_cardinal_road_factor(float theta, float half_width_rad) {
    const float quarter = PI_F * 0.5f;
    const float nearest = std::round(theta / quarter) * quarter;
    const float diff = std::fabs(theta - nearest);
    return 1.0f - smoothstep_val(half_width_rad * 0.45f, half_width_rad, diff);
}

float WorldData::get_mountain_trail_factor(float r, float theta) {
    const float cardinal = get_cardinal_road_factor(theta, 0.14f);
    const float quarter = PI_F * 0.5f;
    const float diag_shift = theta - PI_F * 0.25f + std::sin(r * 0.0055f) * 0.065f;
    const float nearest_diag = std::round(diag_shift / quarter) * quarter;
    const float diff_diag = std::fabs(diag_shift - nearest_diag);
    const float diag = 1.0f - smoothstep_val(0.036f, 0.095f, diff_diag);
    return std::max(cardinal, diag);
}

float WorldData::get_canyon_factor(float r, float theta) {
    const float sector = PI_F * 0.25f;
    const float shifted = theta - PI_F * 0.125f + std::sin(r * 0.0065f) * 0.048f;
    const float nearest = std::round(shifted / sector) * sector;
    const float diff = std::fabs(shifted - nearest);
    return 1.0f - smoothstep_val(0.018f, 0.062f, diff);
}

float WorldData::get_shore_radius(float theta) {
    // Bold organic continent silhouette: sweeping peninsulas, deep coves, and headlands
    const float lobe = std::sin(theta * 3.0f + 0.55f) * 290.0f +
                       std::cos(theta * 5.0f - 0.90f) * 195.0f +
                       std::sin(theta * 7.0f + 1.40f) * 110.0f +
                       std::cos(theta * 11.0f - 0.35f) * 58.0f +
                       std::sin(theta * 16.0f + 2.10f) * 26.0f;
    // Keep cardinal boss arenas cleanly inland on solid headlands
    const float card = get_cardinal_road_factor(theta, 0.24f);
    return ISLAND_SHORE_RADIUS + lobe * (1.0f - card * 0.72f);
}

float WorldData::get_zone_border_radius(float base_r, float theta, int zone_idx) {
    if (base_r <= SAFE_ZONE_RADIUS + 4.0f) return base_r;
    const float ph = static_cast<float>(zone_idx) * 1.17f;
    const float amp = base_r * 0.085f;
    const float wave = std::sin(theta * 3.0f + ph) * 0.48f +
                       std::cos(theta * 5.0f - ph * 0.72f) * 0.30f +
                       std::sin(theta * 8.0f + ph * 1.31f) * 0.14f +
                       std::cos(theta * 13.0f - ph * 0.44f) * 0.08f;
    // Gently pull back near cardinal roads so zone transitions never pinch boss arenas
    const float card = get_cardinal_road_factor(theta, 0.20f);
    return base_r + wave * amp * (1.0f - card * 0.45f);
}

float WorldData::get_river_angle(const RiverSpec& rv, float r) {
    const float drift = std::sin(r * rv.meander_freq + rv.phase) * rv.meander_amp +
                        std::sin(r * rv.meander_freq * 2.15f - rv.phase * 0.7f) * (rv.meander_amp * 0.34f);
    const float bends = (std::sin(r * 0.0105f + rv.phase * 2.3f) * 26.0f + std::sin(r * 0.023f - rv.phase) * 10.0f) *
                        smoothstep_val(rv.r_start, rv.r_start + 300.0f, r) / std::max(120.0f, r);
    return rv.base_angle + drift + bends;
}

float WorldData::get_river_half_width(const RiverSpec& rv, float r) {
    const float t = clampf((r - rv.r_start) / std::max(1.0f, rv.r_end - rv.r_start), 0.0f, 1.0f);
    const float estuary = smoothstep_val(0.84f, 1.0f, t) * 42.0f;
    const float head_open = smoothstep_val(rv.r_start, rv.r_start + 110.0f, r);
    const float channel_width = lerpf(rv.width_start * 0.42f, lerpf(rv.width_start, rv.width_end, t), head_open);
    const float uneven = 1.0f + std::sin(r * 0.0137f + rv.phase) * 0.17f + std::sin(r * 0.031f - rv.phase * 1.9f) * 0.09f;
    return channel_width * uneven + estuary;
}

float WorldData::get_river_water_y(float r) {
    // Gentle valley river elevation descending cleanly to sea level (-0.35f) near the coast
    if (r < 1496.0f) return 0.28f;
    if (r < 2456.0f) return lerpf(0.28f, 4.4f, smoothstep_val(1496.0f, 2456.0f, r));
    if (r < 3416.0f) return lerpf(4.4f, 6.2f, smoothstep_val(2456.0f, 3416.0f, r));
    if (r < 4376.0f) {
        const float t = smoothstep_val(3416.0f, 4376.0f, r);
        return lerpf(6.2f, 5.4f, t) + std::sin(t * PI_F) * 2.2f;
    }
    return lerpf(5.4f, -0.35f, smoothstep_val(4376.0f, ISLAND_SHORE_RADIUS - 20.0f, r));
}

float WorldData::get_boss_arena_factor(float x, float z) {
    const float arena_r = 5568.0f;
    float best_f = 0.0f;
    for (int k = 0; k < 4; ++k) {
        const float ang = static_cast<float>(k) * PI_F * 0.5f;
        const float ax = std::cos(ang) * arena_r;
        const float az = std::sin(ang) * arena_r;
        const float dx = x - ax;
        const float dz = z - az;
        const float d = std::sqrt(dx * dx + dz * dz);
        const float f = 1.0f - smoothstep_val(92.0f, 165.0f, d);
        if (f > best_f) best_f = f;
    }
    return best_f;
}

LakeEval WorldData::get_lake_eval(float x, float z) {
    const float r = std::sqrt(x * x + z * z);
    size_t start_idx = 0;
    size_t end_idx = 0;
    if (r <= 580.0f) {
        start_idx = 0;
        end_idx = 2;
    } else if (r >= 540.0f && r <= 1520.0f) {
        start_idx = 2;
        end_idx = 6;
    } else if (r >= 4320.0f && r <= 5360.0f) {
        start_idx = 6;
        end_idx = 8;
    } else {
        return LakeEval{};
    }

    const auto& lakes = get_lakes();
    LakeEval best;
    for (size_t i = start_idx; i < end_idx && i < lakes.size(); ++i) {
        const auto& lk = lakes[i];
        const float dx = x - lk.cx;
        const float dz = z - lk.cz;
        const float max_r = std::max(lk.rx, lk.rz) * 1.48f;
        if (std::fabs(dx) > max_r || std::fabs(dz) > max_r) continue;
        const float cs = std::cos(lk.rot);
        const float sn = std::sin(lk.rot);
        const float lx = dx * cs + dz * sn;
        const float lz = -dx * sn + dz * cs;
        const float nx = lx / lk.rx;
        const float nz = lz / lk.rz;
        const float base_d = std::sqrt(nx * nx + nz * nz);
        const float ang = std::atan2(nz, nx);
        const float wobble = 1.0f + std::sin(ang * 3.0f + lk.rot * 2.0f) * 0.10f +
                             std::cos(ang * 5.0f - lk.rot) * 0.065f +
                             std::sin(ang * 7.0f + lk.rot * 1.3f) * 0.045f +
                             std::cos(ang * 2.0f + lk.rot * 0.6f) * 0.035f +
                             std::sin(ang * 11.0f - lk.rot * 1.7f) * 0.018f;
        const float d_norm = base_d / wobble;
        if (d_norm < best.d_norm) {
            best.d_norm = d_norm;
            best.water_y = lk.water_y;
            best.depth = lk.depth;
            best.swamp = lk.swamp;
        }
    }
    return best;
}

RiverEval WorldData::get_river_eval(float x, float z) {
    const float r = std::sqrt(x * x + z * z);
    if (r < 120.0f || r > ISLAND_SHORE_RADIUS + 140.0f) {
        return RiverEval{};
    }
    const float theta = std::atan2(z, x);
    const auto& rivers = get_rivers();
    RiverEval best;
    for (size_t i = 0; i < rivers.size(); ++i) {
        const auto& rv = rivers[i];
        if (r < rv.r_start - 35.0f || r > rv.r_end) continue;
        const float ang = get_river_angle(rv, r);
        float d_ang = std::fmod(theta - ang, TAU_F);
        if (d_ang > PI_F) d_ang -= TAU_F;
        if (d_ang < -PI_F) d_ang += TAU_F;
        const float arc_dist = std::fabs(d_ang) * r;
        const float hw = get_river_half_width(rv, r);
        const float head_fade = (r < rv.r_start) ? (1.0f + (rv.r_start - r) / 35.0f) : 1.0f;
        const float d_norm = (arc_dist / std::max(4.0f, hw)) * head_fade;
        if (d_norm < best.d_norm) {
            best.d_norm = d_norm;
            best.water_y = get_river_water_y(r);
            best.depth = rv.depth;
            best.swamp = rv.swamp && (r > 540.0f && r < 1520.0f);
            best.river_idx = static_cast<int>(i);
        }
    }
    return best;
}

float WorldData::get_water_level_at(float x, float z) {
    const float r = std::sqrt(x * x + z * z);
    const float theta = std::atan2(z, x);
    const float shore_r = get_shore_radius(theta);
    if (r >= shore_r - 36.0f) {
        return -0.35f;
    }
    const LakeEval lk = get_lake_eval(x, z);
    if (lk.d_norm <= 1.04f) {
        return lk.water_y;
    }
    const RiverEval rv = get_river_eval(x, z);
    if (rv.d_norm <= 1.02f) {
        return rv.water_y;
    }
    return -999.0f;
}

float WorldData::get_height_at(float x, float z) {
    return ground_height_at(x, z);
}

bool WorldData::is_water_cell(int ri, int si) {
    static const std::vector<char> cells = [] {
        const auto& radii = get_terrain_ring_radii();
        const int rings = static_cast<int>(radii.size()) - 1;
        std::vector<char> out(static_cast<size_t>(rings * TERRAIN_SEGMENTS), 0);
        for (int i = 1; i < rings; ++i) {
            for (int j = 0; j < TERRAIN_SEGMENTS; ++j) {
                for (int k = 0; k < 49; ++k) {
                    const float r = lerpf(radii[static_cast<size_t>(i)], radii[static_cast<size_t>(i + 1)], (k / 7) / 6.0f);
                    const float a = (static_cast<float>(j) + (k % 7) / 6.0f) / TERRAIN_SEGMENTS * TAU_F;
                    const float x = std::cos(a) * r, z = std::sin(a) * r;
                    if (get_river_eval(x, z).d_norm < 1.25f || get_lake_eval(x, z).d_norm < 1.15f) {
                        out[static_cast<size_t>(i * TERRAIN_SEGMENTS + j)] = 1;
                        break;
                    }
                }
            }
        }
        return out;
    }();
    const int rings = static_cast<int>(get_terrain_ring_radii().size()) - 1;
    if (ri < 0 || ri >= rings) return false;
    const int j = (si + TERRAIN_SEGMENTS) % TERRAIN_SEGMENTS;
    return cells[static_cast<size_t>(ri * TERRAIN_SEGMENTS + j)] != 0;
}

irr::core::vector3df WorldData::get_cell_vertex(int ri, int si, int i, int j) {
    const auto& radii = get_terrain_ring_radii();
    const float r0 = radii[static_cast<size_t>(ri)];
    const float r1 = radii[static_cast<size_t>(ri + 1)];
    const float a0 = static_cast<float>(si % TERRAIN_SEGMENTS) / TERRAIN_SEGMENTS * TAU_F;
    const float a1 = static_cast<float>((si + 1) % TERRAIN_SEGMENTS) / TERRAIN_SEGMENTS * TAU_F;
    const float u = static_cast<float>(i) / WATER_SUBDIV;
    const float v = static_cast<float>(j) / WATER_SUBDIV;
    const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
    const float x = lerpf(lerpf(c0 * r0, c0 * r1, u), lerpf(c1 * r0, c1 * r1, u), v);
    const float z = lerpf(lerpf(s0 * r0, s0 * r1, u), lerpf(s1 * r0, s1 * r1, u), v);
    // на стыке с крупной ячейкой край повторяет её прямую, чтобы не было щелей
    const bool edge_v = (j == 0 && !is_water_cell(ri, si - 1)) || (j == WATER_SUBDIV && !is_water_cell(ri, si + 1));
    const bool edge_u = (i == 0 && !is_water_cell(ri - 1, si)) || (i == WATER_SUBDIV && !is_water_cell(ri + 1, si));
    float y;
    if (edge_v) {
        const float c = j == 0 ? c0 : c1, s = j == 0 ? s0 : s1;
        y = lerpf(get_height_at(c * r0, s * r0), get_height_at(c * r1, s * r1), u);
    } else if (edge_u) {
        const float r = i == 0 ? r0 : r1;
        y = lerpf(get_height_at(c0 * r, s0 * r), get_height_at(c1 * r, s1 * r), v);
    } else {
        y = get_height_at(x, z);
    }
    return irr::core::vector3df(x, y, z);
}

float WorldData::get_mesh_ground_height(float x, float z) {
    const float r = std::sqrt(x * x + z * z);
    if (r <= SAFE_ZONE_RADIUS + 0.5f) {
        return 0.0f;
    }

    const auto& radii = get_terrain_ring_radii();
    if (radii.size() < 2 || r >= radii.back()) {
        return get_height_at(x, z);
    }

    auto it = std::upper_bound(radii.begin(), radii.end(), r);
    int ri = static_cast<int>(it - radii.begin()) - 1;
    if (ri < 0) ri = 0;
    if (ri >= static_cast<int>(radii.size()) - 1) ri = static_cast<int>(radii.size()) - 2;

    float theta = std::atan2(z, x);
    if (theta < 0.0f) theta += TAU_F;
    const int segs = TERRAIN_SEGMENTS;
    const float seg_f = (theta / TAU_F) * static_cast<float>(segs);
    const int si = clampi(static_cast<int>(std::floor(seg_f)), 0, segs - 1);
    const int si_next = (si + 1) % segs;

    const float r0 = radii[static_cast<size_t>(ri)];
    const float r1 = radii[static_cast<size_t>(ri + 1)];
    const float a0 = (static_cast<float>(si) / static_cast<float>(segs)) * TAU_F;
    const float a1 = (static_cast<float>(si_next) / static_cast<float>(segs)) * TAU_F;

    if (is_water_cell(ri, si)) {
        const int n = WATER_SUBDIV;
        const int ei = clampi(static_cast<int>((r - r0) / (r1 - r0) * n), 0, n - 1);
        const int ej = clampi(static_cast<int>((seg_f - static_cast<float>(si)) * n), 0, n - 1);
        float best_w = -1e9f, best_y = 0.0f;
        for (int k = 0; k < 9; ++k) {
            const int off[3] = {0, -1, 1};
            const int i = ei + off[k / 3], j = ej + off[k % 3];
            if (i < 0 || j < 0 || i >= n || j >= n) continue;
            const irr::core::vector3df a = get_cell_vertex(ri, si, i, j), b = get_cell_vertex(ri, si, i + 1, j);
            const irr::core::vector3df c = get_cell_vertex(ri, si, i + 1, j + 1), d = get_cell_vertex(ri, si, i, j + 1);
            const irr::core::vector3df* tris[2][3] = {{&a, &d, &b}, {&b, &d, &c}};
            for (const auto& t : tris) {
                const auto &p0 = *t[0], &p1 = *t[1], &p2 = *t[2];
                const float den = (p1.Z - p2.Z) * (p0.X - p2.X) + (p2.X - p1.X) * (p0.Z - p2.Z);
                if (std::fabs(den) < 1e-6f) continue;
                const float w0 = ((p1.Z - p2.Z) * (x - p2.X) + (p2.X - p1.X) * (z - p2.Z)) / den;
                const float w1 = ((p2.Z - p0.Z) * (x - p2.X) + (p0.X - p2.X) * (z - p2.Z)) / den;
                const float w = std::min(w0, std::min(w1, 1.0f - w0 - w1));
                if (w > best_w) {
                    best_w = w;
                    best_y = w0 * p0.Y + w1 * p1.Y + (1.0f - w0 - w1) * p2.Y;
                }
            }
            if (best_w >= -1e-3f) break;
        }
        return best_y;
    }

    auto vert_at = [](float vr, float va) -> irr::core::vector3df {
        const float vx = std::cos(va) * vr;
        const float vz = std::sin(va) * vr;
        return irr::core::vector3df(vx, get_height_at(vx, vz), vz);
    };

    const irr::core::vector3df va = vert_at(r0, a0);
    const irr::core::vector3df vb = vert_at(r1, a0);
    const irr::core::vector3df vc = vert_at(r1, a1);
    const irr::core::vector3df vd = vert_at(r0, a1);

    auto tri_bary = [&](const irr::core::vector3df& p0, const irr::core::vector3df& p1, const irr::core::vector3df& p2, float& out_y) -> float {
        const float denom = (p1.Z - p2.Z) * (p0.X - p2.X) + (p2.X - p1.X) * (p0.Z - p2.Z);
        if (std::fabs(denom) < 1e-6f) return -1e9f;
        const float w0 = ((p1.Z - p2.Z) * (x - p2.X) + (p2.X - p1.X) * (z - p2.Z)) / denom;
        const float w1 = ((p2.Z - p0.Z) * (x - p2.X) + (p0.X - p2.X) * (z - p2.Z)) / denom;
        const float w2 = 1.0f - w0 - w1;
        out_y = w0 * p0.Y + w1 * p1.Y + w2 * p2.Y;
        return std::min(w0, std::min(w1, w2));
    };

    // Match exact triangulation of GameWorld::create_terrain_mesh: (a,d,b) for ri>0 and (b,d,c).
    float y1 = 0.0f;
    float y2 = 0.0f;
    const float m2 = tri_bary(vb, vd, vc, y2);
    if (ri > 0) {
        const float m1 = tri_bary(va, vd, vb, y1);
        if (m1 >= m2) return y1;
    }
    if (m2 > -1e8f) return y2;
    return get_height_at(x, z);
}

float WorldData::get_terrain_height(float x, float z) {
    return get_mesh_ground_height(x, z);
}

irr::core::vector3df WorldData::get_terrain_normal_at(float x, float z) {
    const float eps = 1.4f;
    const float h_l = get_height_at(x - eps, z);
    const float h_r = get_height_at(x + eps, z);
    const float h_d = get_height_at(x, z - eps);
    const float h_u = get_height_at(x, z + eps);
    irr::core::vector3df n(h_l - h_r, 2.0f * eps, h_d - h_u);
    n.normalize();
    return n;
}

namespace {
float hash2(int ix, int iz) {
    const float v = std::sin(static_cast<float>(ix) * 127.1f + static_cast<float>(iz) * 311.7f) * 43758.55f;
    return v - std::floor(v);
}
// значение 0..1, без повторяющихся полос
float vnoise(float x, float z) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    float tx = x - fx, tz = z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = hash2(ix, iz) + (hash2(ix + 1, iz) - hash2(ix, iz)) * tx;
    const float b = hash2(ix, iz + 1) + (hash2(ix + 1, iz + 1) - hash2(ix, iz + 1)) * tx;
    return a + (b - a) * tz;
}
float fbm(float x, float z) {
    return vnoise(x, z) * 0.67f + vnoise(x * 2.1f + 17.3f, z * 2.1f - 9.1f) * 0.33f;
}
// сдвиг радиуса, чтобы границы зон и террасы не выглядели кольцами
float warp_radius(float x, float z, float r) {
    return r + (fbm(x / 420.0f, z / 420.0f) - 0.5f) * 300.0f * smoothstep_val(250.0f, 900.0f, r) *
               (1.0f - smoothstep_val(5000.0f, 5300.0f, r));
}
} // namespace

float WorldData::base_ground_height(float x, float z, float r, float theta) {
    const float road_zone1 = get_cardinal_road_factor(theta, 0.088f);
    const float trail_mtn = get_mountain_trail_factor(r, theta);
    const float canyon_f = get_canyon_factor(r, theta);
    const float shore_r = get_shore_radius(theta);

    // Zone 1 (56..536m) — Sunlit rolling Elwynn/Tirisfal hills
    const float hill_base = 1.25f + std::sin(x * 0.015f) * std::cos(z * 0.015f) * 1.95f +
                            std::sin(x * 0.008f - z * 0.009f) * 1.4f +
                            std::sin(r * 0.021f) * 0.55f;
    const float z1_ledge = std::floor((hill_base + 0.8f) * 0.65f) * 0.42f;
    const float z1_raw = lerpf(hill_base, hill_base + z1_ledge * 0.30f, 0.45f);
    const float zone1_h = z1_raw * (1.0f - road_zone1 * 0.86f) + 0.35f * road_zone1;

    // Zone 2 (548..1496m) — Lush misty wetlands & mossy hummocks
    const float hummock = std::max(0.0f, std::sin(x * 0.024f) * std::cos(z * 0.022f)) * 1.25f;
    const float swamp_raw = 0.42f + std::sin(x * 0.011f) * std::cos(z * 0.011f) * 0.32f +
                            hummock * 0.85f + std::sin(theta * 8.0f + r * 0.0075f) * 0.16f;
    const float zone2_h = swamp_raw * (1.0f - road_zone1 * 0.85f) + 0.52f * road_zone1;

    // Zone 3 (1508..2456m) — Grizzly Hills terraced foothills
    const float z3_t = smoothstep_val(1496.0f, 2456.0f, warp_radius(x, z, r));
    const float z3_slope = 0.95f + z3_t * 8.4f;
    const float z3_terrace_phase = z3_t * 6.0f;
    const float z3_frac = z3_terrace_phase - std::floor(z3_terrace_phase);
    const float z3_terrace_step = (std::floor(z3_terrace_phase) + smoothstep_val(0.32f, 0.84f, z3_frac)) / 6.0f;
    const float z3_ridge = fbm(x / 190.0f, z / 190.0f) * 3.4f;
    const float z3_hillmass = std::sin(x * 0.0055f + z * 0.0042f) * 2.65f +
                              std::cos(x * 0.0088f - z * 0.0072f) * 1.85f +
                              std::sin(x * 0.017f + z * 0.013f) * 0.72f;
    const float z3_terraced = 0.95f + z3_terrace_step * 8.4f + std::sin(x * 0.0125f) * std::cos(z * 0.0125f) * 1.55f + z3_ridge + z3_hillmass;
    const float z3_trail_h = z3_slope + std::sin(r * 0.011f) * 0.24f;
    const float zone3_h = lerpf(z3_terraced, z3_trail_h, trail_mtn * 0.86f);

    // Zone 4 (2468..3416m) — Dragonblight high plateau with sculpted canyons
    const float z4_t = smoothstep_val(2456.0f, 3416.0f, r);
    const float z4_plateau_base = 9.4f + z4_t * 5.2f + std::sin(x * 0.007f) * std::cos(z * 0.007f) * 1.7f +
                                   std::sin(x * 0.0048f - z * 0.0036f) * 2.2f;
    const float z4_ridge = std::pow(1.0f - std::fabs(fbm(x / 330.0f, z / 330.0f) * 2.0f - 1.0f), 2.0f) * 6.4f * (1.0f - trail_mtn * 0.92f) +
                              std::pow(fbm(x / 210.0f + 31.0f, z / 210.0f), 2.0f) * 5.0f * (1.0f - trail_mtn * 0.86f);
    const float z4_canyon_carve = canyon_f * (1.0f - trail_mtn) * 5.4f * std::sin(smoothstep_val(2490.0f, 3380.0f, r) * PI_F);
    const float z4_raw = z4_plateau_base + z4_ridge - z4_canyon_carve;
    const float z4_trail_h = 9.4f + z4_t * 5.2f + std::sin(r * 0.01f) * 0.25f;
    const float zone4_h = lerpf(z4_raw, z4_trail_h, trail_mtn * 0.90f);

    // Zone 5 (3428..4376m) — Dramatic alpine Storm Peaks with ridged crests
    const float z5_t = smoothstep_val(3416.0f, 4376.0f, r);
    const float z5_env = std::sin(z5_t * PI_F);
    const float ridge_primary = 1.0f - std::fabs(fbm(x / 300.0f, z / 300.0f) * 2.0f - 1.0f);
    const float ridge_secondary = 1.0f - std::fabs(fbm(x / 170.0f + 11.0f, z / 170.0f) * 2.0f - 1.0f);
    const float ridge_tertiary = 1.0f - std::fabs(fbm(x / 520.0f, z / 520.0f + 23.0f) * 2.0f - 1.0f);
    const float z5_crags = 0.65f + 0.72f * ridge_primary * ridge_primary + 0.42f * ridge_secondary +
                           0.48f * ridge_tertiary * ridge_tertiary;
    const float z5_canyon_carve = canyon_f * (1.0f - trail_mtn) * 10.5f * z5_env;
    const float z5_raw = 14.2f + z5_env * 28.0f * z5_crags - z5_canyon_carve;
    const float z5_pass_h = lerpf(14.2f, 9.8f, z5_t) + std::sin(z5_t * PI_F) * 3.8f;
    const float zone5_h = lerpf(z5_raw, z5_pass_h, trail_mtn * 0.92f);

    // Zone 6 (4388..5336m) — Glacial coastal terraces descending to sandy shores
    const float z6_t = smoothstep_val(4376.0f, 5336.0f, warp_radius(x, z, r));
    const float z6_steps = 5.0f;
    const float z6_p = z6_t * z6_steps;
    const float z6_step_t = (std::floor(z6_p) + smoothstep_val(0.24f, 0.76f, z6_p - std::floor(z6_p))) / z6_steps;
    const float z6_start = lerpf(19.0f, 10.8f, trail_mtn * 0.58f);
    const float z6_end = 3.2f;
    const float glacier_ridges = (fbm(x / 380.0f, z / 380.0f) - 0.5f) * 8.0f;
    const float z6_raw = lerpf(z6_start, z6_end, z6_step_t) +
                         (fbm(x / 160.0f + 5.0f, z / 160.0f) - 0.5f) * 4.4f * (1.0f - trail_mtn * 0.75f) +
                         glacier_ridges * (1.0f - trail_mtn * 0.65f) -
                         canyon_f * 5.6f * (1.0f - trail_mtn);
    const float z6_trail_h = lerpf(9.4f, 4.4f, z6_t) + std::sin(r * 0.01f) * 0.2f;
    const float zone6_h = lerpf(z6_raw, z6_trail_h, trail_mtn * 0.84f);

    // Zone 7 (5344..shore_r) — Broad Citadel Boss Beach with coves and gentle sand shelf
    const float z7_edge = smoothstep_val(shore_r - 170.0f, shore_r + 12.0f, r);
    const float arena_f = get_boss_arena_factor(x, z);
    const float z7_plateau = 4.2f + arena_f * 1.9f + std::sin(theta * 12.0f) * 0.28f * (1.0f - arena_f);
    const float zone7_h = lerpf(z7_plateau, -0.45f, z7_edge);

    const float b1 = get_zone_border_radius(536.0f, theta, 1);
    const float b2 = get_zone_border_radius(1496.0f, theta, 2);
    const float b3 = get_zone_border_radius(2456.0f, theta, 3);
    const float b4 = get_zone_border_radius(3416.0f, theta, 4);
    const float b5 = get_zone_border_radius(4376.0f, theta, 5);
    const float b6 = get_zone_border_radius(5336.0f, theta, 6);

    const float rw = warp_radius(x, z, r);
    if (rw < b1) {
        const float w = smoothstep_val(SAFE_ZONE_RADIUS + 1.0f, SAFE_ZONE_RADIUS + 32.0f, r);
        const float w_next = smoothstep_val(b1 - 74.0f, b1, rw);
        return zone1_h * w * (1.0f - w_next) + zone2_h * w_next;
    }
    if (rw < b2) {
        const float w_next = smoothstep_val(b2 - 86.0f, b2, rw);
        return zone2_h * (1.0f - w_next) + zone3_h * w_next;
    }
    if (rw < b3) {
        const float w_next = smoothstep_val(b3 - 86.0f, b3, rw);
        return zone3_h * (1.0f - w_next) + zone4_h * w_next;
    }
    if (rw < b4) {
        const float w_next = smoothstep_val(b4 - 86.0f, b4, rw);
        return zone4_h * (1.0f - w_next) + zone5_h * w_next;
    }
    if (rw < b5) {
        const float w_next = smoothstep_val(b5 - 86.0f, b5, rw);
        return zone5_h * (1.0f - w_next) + zone6_h * w_next;
    }
    if (rw < b6) {
        const float w_next = smoothstep_val(b6 - 86.0f, b6, rw);
        return zone6_h * (1.0f - w_next) + zone7_h * w_next;
    }
    if (r <= shore_r + 24.0f) {
        return zone7_h;
    }

    const float sea_drop = smoothstep_val(shore_r + 24.0f, shore_r + 280.0f, r);
    return -0.45f - sea_drop * 6.0f;
}

namespace {
// Слой крупных форм рельефа: горы, уступы, овраги, холмы. Одинаков при каждом запуске.
struct Landform {
    int kind; // 0 гора/холм, 1 уступ с обрывом, 2 овраг
    float x, z, rx, rz, cs, sn, h, seed;
};

float land_rand(int a, int b) {
    const float v = std::sin(static_cast<float>(a) * 127.1f + static_cast<float>(b) * 311.7f) * 43758.55f;
    return v - std::floor(v);
}

const std::vector<Landform>& landforms() {
    static const std::vector<Landform> list = [] {
        struct ZoneLand { float r0, r1, mountain_h, mesa_h, ravine_d, size; int mountains, mesas, ravines; };
        const ZoneLand zones[6] = {
            {150.0f,  500.0f, 24.0f,  8.0f, 2.5f, 105.0f, 2, 1, 1}, // 1: мягкие холмы
            {620.0f, 1440.0f, 38.0f, 12.0f, 3.0f, 180.0f, 2, 1, 1}, // 2: кочки и гряды болот
            {1600.0f, 2380.0f, 52.0f, 18.0f, 8.0f, 240.0f, 2, 2, 1}, // 3: лесные предгорья
            {2560.0f, 3340.0f, 40.0f, 18.0f, 10.0f, 260.0f, 2, 2, 2}, // 4: плато и каньоны
            {3520.0f, 4300.0f, 78.0f, 24.0f, 14.0f, 300.0f, 3, 1, 2}, // 5: высокогорье
            {4480.0f, 5240.0f, 44.0f, 14.0f, 9.0f, 260.0f, 2, 2, 1}  // 6: ледяные террасы
        };
        std::vector<Landform> out;
        for (int zi = 0; zi < 6; ++zi) {
            const ZoneLand& zl = zones[zi];
            const int per_sector = zl.mountains + zl.mesas + zl.ravines;
            for (int sec = 0; sec < 8; ++sec) { // 8 секторов между дорогами и тропами
                for (int i = 0; i < per_sector; ++i) {
                    const int id = zi * 100 + sec * 10 + i;
                    const int kind = i < zl.mountains ? 0 : (i < zl.mountains + zl.mesas ? 1 : 2);
                    const float ang = (static_cast<float>(sec) + 0.28f + 0.44f * land_rand(id, 1)) * PI_F * 0.25f;
                    const float r = lerpf(zl.r0, zl.r1, (static_cast<float>(i) + land_rand(id, 2)) / per_sector);
                    const float k = 0.75f + 0.5f * land_rand(id, 3);
                    Landform f;
                    f.kind = kind;
                    f.x = std::cos(ang) * r;
                    f.z = std::sin(ang) * r;
                    f.rx = zl.size * k * (kind == 2 ? 1.9f : 1.0f);
                    f.rz = zl.size * k * (kind == 2 ? 0.42f : (kind == 1 ? 0.8f : 0.72f));
                    const float rot = land_rand(id, 4) * TAU_F;
                    f.cs = std::cos(rot);
                    f.sn = std::sin(rot);
                    f.h = (kind == 0 ? zl.mountain_h : (kind == 1 ? zl.mesa_h : zl.ravine_d)) * k;
                    f.seed = land_rand(id, 5) * TAU_F;
                    out.push_back(f);
                }
            }
        }
        return out;
    }();
    return list;
}

float apply_landforms(float x, float z, float r, float h, float road) {
    const float open = 1.0f - road * 0.95f; // дороги и тропы остаются проходимыми
    if (r < SAFE_ZONE_RADIUS + 46.0f || open <= 0.05f) return h;
    float raise = 0.0f;
    float carve = 0.0f;
    for (const Landform& f : landforms()) {
        const float dx = x - f.x;
        const float dz = z - f.z;
        const float reach = f.rx * 1.35f;
        if (std::fabs(dx) > reach || std::fabs(dz) > reach) continue;
        const float u = dx * f.cs + dz * f.sn;
        float v = -dx * f.sn + dz * f.cs;
        if (f.kind == 2) v += std::sin(u / f.rx * 3.4f + f.seed) * f.rz * 0.55f; // извилистое дно
        const float nu = u / f.rx;
        const float nv = v / f.rz;
        const float wob = 1.0f + 0.14f * std::sin(std::atan2(nv, nu) * 5.0f + f.seed);
        const float d = std::sqrt(nu * nu + nv * nv) / wob;
        if (d >= 1.25f) continue;
        if (f.kind == 0) {
            const float t = std::max(0.0f, 1.0f - d);
            const float crest = 1.0f + 0.22f * std::sin(u * 0.031f + f.seed) * std::cos(v * 0.037f);
            raise = std::max(raise, f.h * std::pow(t, 1.45f) * crest);
        } else if (f.kind == 1) {
            // обрыв с трёх сторон, пологий подъём со стороны +u
            const float side = smoothstep_val(0.35f, 0.9f, nu / std::max(0.05f, d));
            const float inner = lerpf(0.72f, 0.25f, side);
            const float outer = lerpf(0.98f, 1.22f, side);
            raise = std::max(raise, f.h * (1.0f - smoothstep_val(inner, outer, d)));
        } else {
            // края оврага приподняты, концы плавно сходят на нет — всегда есть выход
            const float ends = 1.0f - smoothstep_val(0.45f, 1.0f, std::fabs(nu));
            const float across = std::fabs(nv);
            carve = std::max(carve, f.h * ends * (1.0f - smoothstep_val(0.25f, 0.85f, across)));
            raise = std::max(raise, f.h * 0.45f * ends * std::max(0.0f, 1.0f - std::fabs(across - 0.95f) * 2.6f));
        }
    }
    h += raise * open;
    // дно не опускаем ниже уровня моря, чтобы овраги оставались сухими
    return std::max(h - carve * open, std::min(h, 0.15f));
}
} // namespace

float WorldData::ground_height_at(float x, float z) {
    const float r = std::sqrt(x * x + z * z);
    if (r <= SAFE_ZONE_RADIUS + 0.8f) {
        return 0.0f;
    }

    const float theta = std::atan2(z, x);
    float h = base_ground_height(x, z, r, theta);

    const float shore_edge = get_shore_radius(theta);
    if (r < 5300.0f) {
        h = apply_landforms(x, z, r, h, get_mountain_trail_factor(r, theta));
    } else if (r < shore_edge - 60.0f) {
        // 7: пляжные дюны, ровные площадки боссов не трогаем
        const float fade = smoothstep_val(5300.0f, 5390.0f, r) * (1.0f - smoothstep_val(shore_edge - 220.0f, shore_edge - 60.0f, r));
        const float dune = std::pow(std::max(0.0f, std::sin(x * 0.021f + z * 0.009f) * std::cos(z * 0.019f - x * 0.006f)), 1.5f);
        h += dune * 6.0f * fade * (1.0f - get_boss_arena_factor(x, z)) * (1.0f - get_cardinal_road_factor(theta, 0.088f));
    }

    // Carve graceful winding river valleys with sandy banks
    const RiverEval rv = get_river_eval(x, z);
    if (rv.d_norm < 2.25f) {
        const float bank_level = rv.water_y + 0.16f;
        const float bed_level = rv.water_y - rv.depth;
        const float outer_blend = 1.0f - smoothstep_val(0.88f, 1.92f, rv.d_norm);
        const float channel_blend = 1.0f - smoothstep_val(0.48f, 1.02f, rv.d_norm);
        const float river_profile = lerpf(bank_level, bed_level, channel_blend);
        h = lerpf(h, river_profile, outer_blend);
    }

    // Carve lakes smoothly (lakes take priority where they meet rivers)
    const LakeEval lk = get_lake_eval(x, z);
    if (lk.d_norm < 1.42f) {
        const float shore_level = lk.water_y + 0.10f;
        const float bottom_level = lk.water_y - lk.depth;
        const float outer_blend = 1.0f - smoothstep_val(0.82f, 1.50f, lk.d_norm);
        const float basin_blend = 1.0f - smoothstep_val(0.52f, 1.02f, lk.d_norm);
        float lake_profile = lerpf(shore_level, bottom_level, basin_blend);
        if (lk.swamp && lk.d_norm < 0.55f) {
            const float islet_noise = std::sin(x * 0.055f + z * 0.045f) * std::cos(x * 0.04f - z * 0.06f);
            if (islet_noise > 0.36f) {
                const float islet_t = smoothstep_val(0.36f, 0.72f, islet_noise) * (1.0f - smoothstep_val(0.28f, 0.55f, lk.d_norm));
                lake_profile = lerpf(lake_profile, lk.water_y + 0.52f, islet_t);
            }
        }
        h = lerpf(h, lake_profile, outer_blend);
    }

    return h;
}

irr::video::SColor WorldData::get_biome_color(float r, float x, float z, float y, float slope_steepness) {
    const float theta = std::atan2(z, x);
    const float road_zone1 = get_cardinal_road_factor(theta, 0.088f);
    const float trail_mtn = get_mountain_trail_factor(r, theta);
    const float canyon_f = get_canyon_factor(r, theta);
    const float shore_r = get_shore_radius(theta);
    const float noise = (fbm(x / 130.0f, z / 130.0f) - 0.5f) * 0.09f;
    const float cobble_var = std::sin(x * 0.85f) * std::cos(z * 0.85f) * 0.045f;

    const auto safe_col = color_f(0.36f, 0.40f, 0.48f);

    // Zone 1: rich warm sunlit WoW meadow grass + cobbled golden-stone avenues
    const auto meadow_deep = color_f(0.21f, 0.45f, 0.16f);
    const auto meadow_sun = color_f(0.38f, 0.58f, 0.22f);
    const auto grass_raw = lerp_color(meadow_deep, meadow_sun, clampf(0.5f + noise * 7.5f, 0.0f, 1.0f));
    const auto road_col = color_f(0.54f + cobble_var, 0.47f + cobble_var, 0.35f + cobble_var * 0.8f);
    const float rocky = clampf((slope_steepness - 0.012f) * 11.0f, 0.0f, 0.85f);
    const auto near_rock = color_f(0.46f + noise, 0.43f + noise, 0.37f + noise);
    const auto z1_col = lerp_color(lerp_color(grass_raw, near_rock, rocky), road_col, road_zone1 * 0.85f);

    // Zone 2: emerald-moss marshes with warm mud trails
    const auto swamp_base = color_f(0.16f + noise * 0.6f, 0.35f + noise, 0.20f + noise * 0.5f);
    const auto swamp_mud = color_f(0.34f + noise, 0.31f + noise, 0.20f + noise);
    const auto z2_col = lerp_color(lerp_color(swamp_base, near_rock, rocky), swamp_mud, road_zone1 * 0.68f + clampf(0.95f - y, 0.0f, 0.5f) * 0.42f);

    // Zone 3: Grizzly Hills pine grass + layered slate rock
    const float f_t = smoothstep_val(1496.0f, 2456.0f, r);
    const auto fjord_grass = color_f(0.24f + noise, 0.42f + noise, 0.22f + noise * 0.6f);
    const auto fjord_rock = color_f(0.38f + noise, 0.39f + noise, 0.43f + noise);
    const auto fjord_base = lerp_color(fjord_grass, fjord_rock, clampf(slope_steepness * 1.55f + f_t * 0.24f, 0.0f, 0.90f));
    const auto trail_col = color_f(0.51f + cobble_var + noise * 0.4f, 0.46f + cobble_var + noise * 0.4f, 0.37f + cobble_var * 0.8f + noise * 0.3f);
    const auto z3_col = lerp_color(fjord_base, trail_col, trail_mtn * 0.80f);

    // Zone 4: snowy alpine plateau + deep canyon stone
    const auto plateau_snow = color_f(0.76f + noise * 0.6f, 0.81f + noise * 0.5f, 0.88f + noise * 0.4f);
    const auto tundra_earth = color_f(0.35f + noise, 0.37f + noise, 0.42f + noise);
    const auto gorge_dark = color_f(0.20f + noise, 0.24f + noise, 0.31f + noise);
    const auto z4_top = lerp_color(tundra_earth, plateau_snow, clampf(smoothstep_val(9.0f, 13.5f, y) * (1.0f - slope_steepness * 1.35f), 0.0f, 1.0f));
    const auto z4_base = lerp_color(z4_top, gorge_dark, clampf(canyon_f * (1.0f - trail_mtn) * 0.85f + slope_steepness * 0.82f, 0.0f, 0.92f));
    const auto z4_col = lerp_color(z4_base, trail_col, trail_mtn * 0.74f);

    // Zone 5: dramatic Storm Peaks rock + crisp bright snowcaps
    const float snow_peak = smoothstep_val(19.0f, 29.0f, y) * (1.0f - trail_mtn * 0.90f) * (1.0f - slope_steepness * 0.82f);
    const auto ridge_rock = color_f(0.30f + noise, 0.25f + noise * 0.7f, 0.33f + noise);
    const auto peak_snow = color_f(0.84f + noise * 0.3f, 0.89f + noise * 0.3f, 0.95f + noise * 0.2f);
    const auto ridge_crystal = color_f(0.66f + noise * 0.4f, 0.46f + noise * 0.4f, 0.68f + noise * 0.4f);
    const auto z5_rock_snow = lerp_color(ridge_rock, peak_snow, clampf(snow_peak, 0.0f, 0.92f));
    const auto z5_base = lerp_color(z5_rock_snow, ridge_crystal, clampf(smoothstep_val(15.0f, 21.0f, y) * (1.0f - snow_peak) * 0.28f, 0.0f, 0.35f));
    const auto z5_col = lerp_color(z5_base, trail_col, trail_mtn * 0.84f);

    // Zone 6: glacial ice terraces + coastal cliff slate
    const auto ice_obsidian = color_f(0.44f + noise, 0.50f + noise, 0.57f + noise);
    const auto ice_glacier = color_f(0.72f + noise, 0.81f + noise, 0.88f + noise);
    const auto z6_base = lerp_color(ice_obsidian, ice_glacier, clampf(slope_steepness * 1.15f + smoothstep_val(0.42f, 0.72f, fbm(x / 320.0f, z / 320.0f)) * 0.34f, 0.0f, 1.0f));
    const auto z6_col = lerp_color(z6_base, color_f(0.40f, 0.46f, 0.54f), trail_mtn * 0.65f);

    // Zone 7: warm golden WoW beach, wet shoreline pebbles, shallow turquoise shelf
    const float arena_f = get_boss_arena_factor(x, z);
    const auto arena_stone = color_f(0.41f + cobble_var * 0.6f, 0.37f + cobble_var * 0.6f, 0.32f + cobble_var * 0.5f);
    const float shore_wet = smoothstep_val(shore_r - 135.0f, shore_r - 12.0f, r);
    const auto warm_sand = color_f(0.78f - shore_wet * 0.26f + noise, 0.68f - shore_wet * 0.24f + noise, 0.46f - shore_wet * 0.14f + noise);
    const auto shallow_sea = color_f(0.14f, 0.52f, 0.62f);
    const auto z7_land = lerp_color(warm_sand, arena_stone, clampf(arena_f * 0.92f + (1.0f - smoothstep_val(shore_r - 240.0f, shore_r - 120.0f, r)) * 0.45f, 0.0f, 1.0f));
    const auto z7_col = lerp_color(z7_land, shallow_sea, smoothstep_val(shore_r - 18.0f, shore_r + 36.0f, r));
    const auto sea_col = color_f(0.06f, 0.28f, 0.44f);

    const float b1 = get_zone_border_radius(536.0f, theta, 1);
    const float b2 = get_zone_border_radius(1496.0f, theta, 2);
    const float b3 = get_zone_border_radius(2456.0f, theta, 3);
    const float b4 = get_zone_border_radius(3416.0f, theta, 4);
    const float b5 = get_zone_border_radius(4376.0f, theta, 5);
    const float b6 = get_zone_border_radius(5336.0f, theta, 6);

    const float rw = warp_radius(x, z, r);
    irr::video::SColor base_col;
    if (r <= SAFE_ZONE_RADIUS) {
        base_col = safe_col;
    } else if (rw < b1) {
        const auto c0 = lerp_color(safe_col, z1_col, smoothstep_val(SAFE_ZONE_RADIUS, SAFE_ZONE_RADIUS + 32.0f, r));
        base_col = lerp_color(c0, z2_col, smoothstep_val(b1 - 78.0f, b1, rw));
    } else if (rw < b2) {
        base_col = lerp_color(z2_col, z3_col, smoothstep_val(b2 - 88.0f, b2, rw));
    } else if (rw < b3) {
        base_col = lerp_color(z3_col, z4_col, smoothstep_val(b3 - 88.0f, b3, rw));
    } else if (rw < b4) {
        base_col = lerp_color(z4_col, z5_col, smoothstep_val(b4 - 88.0f, b4, rw));
    } else if (rw < b5) {
        base_col = lerp_color(z5_col, z6_col, smoothstep_val(b5 - 88.0f, b5, rw));
    } else if (rw < b6) {
        base_col = lerp_color(z6_col, z7_col, smoothstep_val(b6 - 88.0f, b6, rw));
    } else if (r <= shore_r + 45.0f) {
        base_col = lerp_color(z7_col, sea_col, smoothstep_val(shore_r + 8.0f, shore_r + 45.0f, r));
    } else {
        base_col = sea_col;
    }

    // Golden sandy banks & smooth wet riverbeds along rivers
    const RiverEval rv = get_river_eval(x, z);
    if (rv.d_norm < 1.95f) {
        const auto sand_col = rv.swamp ? color_f(0.49f, 0.46f, 0.33f) : color_f(0.80f, 0.72f, 0.50f);
        const auto pebble_col = rv.swamp ? color_f(0.29f, 0.35f, 0.28f) : color_f(0.44f, 0.50f, 0.48f);
        const auto deep_col = rv.swamp ? color_f(0.10f, 0.24f, 0.20f) : color_f(0.11f, 0.32f, 0.41f);
        irr::video::SColor river_col;
        if (rv.d_norm > 0.96f) {
            river_col = lerp_color(pebble_col, sand_col, smoothstep_val(0.96f, 1.38f, rv.d_norm));
        } else {
            river_col = lerp_color(deep_col, pebble_col, smoothstep_val(0.42f, 0.96f, rv.d_norm));
        }
        const float bank_w = 1.0f - smoothstep_val(1.22f, 1.95f, rv.d_norm);
        base_col = lerp_color(base_col, river_col, bank_w);
    }

    // Golden sand & pebbles along lake shores
    const LakeEval lk = get_lake_eval(x, z);
    if (lk.d_norm < 1.38f) {
        const auto sand_col = lk.swamp ? color_f(0.48f, 0.45f, 0.33f) : color_f(0.81f, 0.73f, 0.51f);
        const auto pebble_col = lk.swamp ? color_f(0.28f, 0.35f, 0.28f) : color_f(0.44f, 0.51f, 0.49f);
        const auto deep_col = lk.swamp ? color_f(0.10f, 0.22f, 0.19f) : color_f(0.10f, 0.30f, 0.39f);
        irr::video::SColor lake_col;
        if (lk.d_norm > 0.94f) {
            lake_col = lerp_color(pebble_col, sand_col, smoothstep_val(0.94f, 1.15f, lk.d_norm));
        } else {
            lake_col = lerp_color(deep_col, pebble_col, smoothstep_val(0.44f, 0.94f, lk.d_norm));
        }
        const float edge_w = 1.0f - smoothstep_val(1.08f, 1.38f, lk.d_norm);
        return lerp_color(base_col, lake_col, edge_w);
    }

    return base_col;
}

irr::video::SColor WorldData::get_atlas_color(float x, float z, bool borders) {
    const float r = std::sqrt(x * x + z * z);
    const float theta = std::atan2(z, x);
    const float shore_r = get_shore_radius(theta);
    const float paper = (fbm(x / 260.0f, z / 260.0f) - 0.5f) * 22.0f;
    const auto pack = [](float cr, float cg, float cb) {
        return irr::video::SColor(255, static_cast<irr::u32>(clampf(cr, 0.0f, 255.0f)),
                                  static_cast<irr::u32>(clampf(cg, 0.0f, 255.0f)),
                                  static_cast<irr::u32>(clampf(cb, 0.0f, 255.0f)));
    };
    if (r > shore_r + 30.0f) { // море со светлой каймой у берега
        const float foam = 1.0f - smoothstep_val(shore_r + 30.0f, shore_r + 330.0f, r);
        return pack(52.0f + foam * 60.0f + paper, 82.0f + foam * 66.0f + paper, 98.0f + foam * 52.0f + paper);
    }
    if (r > shore_r - 25.0f) return pack(74.0f, 56.0f, 36.0f); // контур побережья
    const float y = get_height_at(x, z);
    const float step = 26.0f;
    const float hx = get_height_at(x + step, z);
    const float hz = get_height_at(x, z + step);
    // Approximate slope from the same 3 height samples (3 calls instead of 7).
    const float dx = hx - y;
    const float dz = hz - y;
    const float ny = step / std::sqrt(dx * dx + dz * dz + step * step);
    const irr::video::SColor c = get_biome_color(r, x, z, y, clampf(1.0f - ny, 0.0f, 1.0f));
    float cr = static_cast<float>(c.getRed());
    float cg = static_cast<float>(c.getGreen());
    float cb = static_cast<float>(c.getBlue());
    if (get_water_level_at(x, z) > y) {
        cr = 78.0f; cg = 122.0f; cb = 142.0f;
    } else {
        // Warm parchment tint and NW relief shading from cached samples.
        const float shade = clampf(1.0f + (dx + dz) * 0.056f, 0.58f, 1.34f);
        cr = lerpf(cr, 196.0f, 0.34f) * shade;
        cg = lerpf(cg, 166.0f, 0.34f) * shade;
        cb = lerpf(cb, 112.0f, 0.34f) * shade;
    }
    if (borders) {
        const float zone_r[6] = {536.0f, 1496.0f, 2456.0f, 3416.0f, 4376.0f, 5336.0f};
        const float rw = warp_radius(x, z, r);
        for (int i = 0; i < 6; ++i) {
            const float b = get_zone_border_radius(zone_r[i], theta, i + 1);
            if (std::fabs(rw - b) < 17.0f && std::sin(theta * b / 55.0f) > -0.25f) {
                cr = 92.0f; cg = 52.0f; cb = 30.0f;
                break;
            }
        }
    }
    return pack(cr + paper, cg + paper, cb + paper);
}

const std::vector<ZoneSpec>& WorldData::get_zone_specs() {
    static const std::vector<ZoneSpec> specs = {
        {
            1, 1, 5, "steppe_beast", "Тирисфальские холмы", "Степной хищник", "Король грибов",
            80.0f, 10.0f, 4.4f, 2.0f, 1.25f, false, color_f(0.85f, 0.47f, 0.02f),
            100.0f, 536.0f, 2, 180, {"bunny", "frog", "birb"}, "mushroom_king"
        },
        {
            2, 6, 10, "bog_crawler", "Болото", "Болотный ползун", "Топкий прародитель",
            115.0f, 14.0f, 4.4f, 2.15f, 1.30f, false, color_f(0.52f, 0.80f, 0.09f),
            548.0f, 1496.0f, 2, 720, {"frog", "fish", "cactoro", "tribal"}, "fish"
        },
        {
            3, 11, 15, "fjord_raider", "Предгорье", "Налётчик предгорий", "Вождь Кровавого Топора",
            155.0f, 17.0f, 4.4f, 2.2f, 1.35f, false, color_f(0.98f, 0.45f, 0.09f),
            1508.0f, 2456.0f, 3, 1050, {"tribal", "orc", "dino", "monkroose"}, "orc_skull"
        },
        {
            4, 16, 20, "crag_golem", "Драконье Плато", "Страж каньонов", "Демон ущелий",
            210.0f, 21.0f, 4.2f, 2.4f, 1.55f, false, color_f(0.22f, 0.74f, 0.97f),
            2468.0f, 3416.0f, 3, 1020, {"ninja", "alien", "orc"}, "demon"
        },
        {
            5, 21, 25, "mountain_dragon", "Грозовые Хребты", "Горный страж", "Владыка вершин",
            195.0f, 24.0f, 4.7f, 9.5f, 1.65f, true, color_f(0.96f, 0.25f, 0.37f),
            3428.0f, 4376.0f, 3, 980, {"yeti", "blue_demon", "ninja", "alien"}, "demon"
        },
        {
            6, 26, 30, "coastal_reaver", "Ледяные Террасы", "Рыцарь льда", "Хранитель Ледяной Короны",
            255.0f, 28.0f, 4.5f, 2.35f, 1.45f, false, color_f(0.18f, 0.83f, 0.75f),
            4388.0f, 5336.0f, 3, 1020, {"blue_demon", "yeti", "fish"}, "blue_demon"
        }
    };
    return specs;
}

const std::unordered_map<std::string, MonsterDef>& WorldData::get_monster_defs() {
    static const std::unordered_map<std::string, MonsterDef> defs = {
        {"bunny", {"bunny", "assets/models/monsters/Bunny.gltf", "Кролик", 1.35f, 0.0f, color_f(0.92f, 0.88f, 0.84f)}},
        {"frog", {"frog", "assets/models/monsters/Frog.gltf", "Лягушка", 1.30f, 0.0f, color_f(0.30f, 0.78f, 0.32f)}},
        {"birb", {"birb", "assets/models/monsters/Birb.gltf", "Птиц", 1.25f, 0.0f, color_f(0.36f, 0.78f, 0.96f)}},
        {"mushroom_king", {"mushroom_king", "assets/models/monsters/MushroomKing.gltf", "Король грибов", 2.60f, 0.0f, color_f(0.92f, 0.32f, 0.30f)}},
        {"cactoro", {"cactoro", "assets/models/monsters/Cactoro.gltf", "Какторо", 1.70f, 0.0f, color_f(0.30f, 0.76f, 0.34f)}},
        {"tribal", {"tribal", "assets/models/monsters/Tribal.gltf", "Племенной воин", 1.80f, 0.0f, color_f(0.45f, 0.62f, 0.18f)}},
        {"dino", {"dino", "assets/models/monsters/Dino.gltf", "Динозавр", 2.00f, 0.0f, color_f(0.32f, 0.76f, 0.34f)}},
        {"monkroose", {"monkroose", "assets/models/monsters/Monkroose.gltf", "Монкруз", 1.85f, 0.0f, color_f(0.44f, 0.62f, 0.42f)}},
        {"orc", {"orc", "assets/models/monsters/Orc.gltf", "Орк", 2.10f, 0.0f, color_f(0.44f, 0.64f, 0.20f)}},
        {"orc_skull", {"orc_skull", "assets/models/monsters/Orc_Skull.gltf", "Орк-череп", 2.50f, 0.0f, color_f(0.88f, 0.84f, 0.78f)}},
        {"yeti", {"yeti", "assets/models/monsters/Yeti.gltf", "Йети", 2.30f, 0.0f, color_f(0.93f, 0.96f, 0.99f)}},
        {"blue_demon", {"blue_demon", "assets/models/monsters/BlueDemon.gltf", "Синий демон", 2.15f, 0.0f, color_f(0.14f, 0.56f, 0.94f)}},
        {"ninja", {"ninja", "assets/models/monsters/Ninja.gltf", "Ниндзя", 1.80f, 0.0f, color_f(0.47f, 0.56f, 0.62f)}},
        {"alien", {"alien", "assets/models/monsters/Alien.gltf", "Пришелец", 1.70f, 0.0f, color_f(0.45f, 0.85f, 0.80f)}},
        {"demon", {"demon", "assets/models/monsters/Demon.gltf", "Демон вершин", 2.65f, 0.0f, color_f(0.84f, 0.16f, 0.16f)}},
        {"fish", {"fish", "assets/models/monsters/Fish.gltf", "Рыба-хищник", 1.25f, 0.0f, color_f(0.32f, 0.76f, 0.95f)}}
    };
    return defs;
}

const std::unordered_map<std::string, TierSpec>& WorldData::get_tier_specs() {
    static const std::unordered_map<std::string, TierSpec> tiers = {
        {"light", {"light", "Лёгкий", 0.75f, 0.75f, 0.92f, 18, color_f(0.58f, 0.64f, 0.72f)}},
        {"medium", {"medium", "Средний", 1.10f, 1.00f, 1.04f, 30, color_f(0.13f, 0.77f, 0.37f)}},
        {"heavy", {"heavy", "Тяжёлый", 1.65f, 1.30f, 1.18f, 48, color_f(0.22f, 0.74f, 0.97f)}},
        {"elite", {"elite", "Элитный", 2.35f, 1.60f, 1.32f, 85, color_f(0.66f, 0.33f, 0.97f)}},
        {"miniboss", {"miniboss", "Мини-босс", 3.40f, 1.95f, 1.50f, 155, color_f(0.98f, 0.45f, 0.09f)}},
        {"boss", {"boss", "Босс", 5.50f, 2.40f, 1.78f, 380, color_f(0.96f, 0.62f, 0.04f)}}
    };
    return tiers;
}

const std::unordered_map<std::string, NatureSpec>& WorldData::get_nature_specs() {
    static const std::unordered_map<std::string, NatureSpec> nature = {
        {"CommonTree_1", {"CommonTree_1", "assets/models/nature/CommonTree_1.fbx", 6.4f, 0.04f, color_f(0.47f, 0.33f, 0.23f), color_f(0.25f, 0.56f, 0.26f)}},
        {"CommonTree_2", {"CommonTree_2", "assets/models/nature/CommonTree_2.fbx", 6.8f, 0.04f, color_f(0.47f, 0.33f, 0.23f), color_f(0.30f, 0.62f, 0.27f)}},
        {"CommonTree_3", {"CommonTree_3", "assets/models/nature/CommonTree_3.fbx", 7.2f, 0.04f, color_f(0.47f, 0.33f, 0.23f), color_f(0.22f, 0.52f, 0.28f)}},
        {"DeadTree_1", {"DeadTree_1", "assets/models/nature/DeadTree_1.fbx", 6.8f, 0.05f, color_f(0.44f, 0.30f, 0.22f), color_f(0.44f, 0.30f, 0.22f)}},
        {"DeadTree_2", {"DeadTree_2", "assets/models/nature/DeadTree_2.fbx", 7.4f, 0.05f, color_f(0.42f, 0.28f, 0.20f), color_f(0.42f, 0.28f, 0.20f)}},
        {"TwistedTree_1", {"TwistedTree_1", "assets/models/nature/TwistedTree_1.fbx", 7.5f, 0.04f, color_f(0.38f, 0.28f, 0.22f), color_f(0.20f, 0.48f, 0.26f)}},
        {"TwistedTree_2", {"TwistedTree_2", "assets/models/nature/TwistedTree_2.fbx", 7.8f, 0.04f, color_f(0.38f, 0.28f, 0.22f), color_f(0.24f, 0.52f, 0.28f)}},
        {"Pine_1", {"Pine_1", "assets/models/nature/Pine_1.fbx", 6.6f, 0.04f, color_f(0.45f, 0.31f, 0.21f), color_f(0.18f, 0.48f, 0.25f)}},
        {"Pine_2", {"Pine_2", "assets/models/nature/Pine_2.fbx", 6.8f, 0.04f, color_f(0.45f, 0.31f, 0.21f), color_f(0.20f, 0.52f, 0.27f)}},
        {"Pine_3", {"Pine_3", "assets/models/nature/Pine_3.fbx", 7.0f, 0.04f, color_f(0.45f, 0.31f, 0.21f), color_f(0.24f, 0.56f, 0.34f)}},
        {"Bush_Common", {"Bush_Common", "assets/models/nature/Bush_Common.fbx", 1.35f, 0.14f, color_f(0.24f, 0.55f, 0.25f), color_f(0.26f, 0.58f, 0.27f)}},
        {"Bush_Common_Flowers", {"Bush_Common_Flowers", "assets/models/nature/Bush_Common_Flowers.fbx", 1.40f, 0.14f, color_f(0.26f, 0.58f, 0.27f), color_f(0.92f, 0.72f, 0.31f)}},
        {"Grass_Common_Short", {"Grass_Common_Short", "assets/models/nature/Grass_Common_Short.fbx", 0.72f, 0.05f, color_f(0.30f, 0.62f, 0.26f), color_f(0.30f, 0.62f, 0.26f)}},
        {"Grass_Common_Tall", {"Grass_Common_Tall", "assets/models/nature/Grass_Common_Tall.fbx", 1.05f, 0.05f, color_f(0.32f, 0.65f, 0.27f), color_f(0.32f, 0.65f, 0.27f)}},
        {"Grass_Wispy_Tall", {"Grass_Wispy_Tall", "assets/models/nature/Grass_Wispy_Tall.fbx", 1.00f, 0.05f, color_f(0.48f, 0.66f, 0.32f), color_f(0.48f, 0.66f, 0.32f)}},
        {"Fern_1", {"Fern_1", "assets/models/nature/Fern_1.fbx", 1.15f, 0.09f, color_f(0.22f, 0.54f, 0.28f), color_f(0.22f, 0.54f, 0.28f)}},
        {"Flower_3_Group", {"Flower_3_Group", "assets/models/nature/Flower_3_Group.fbx", 0.82f, 0.05f, color_f(0.92f, 0.74f, 0.28f), color_f(0.92f, 0.74f, 0.28f)}},
        {"Mushroom_Common", {"Mushroom_Common", "assets/models/nature/Mushroom_Common.fbx", 0.65f, 0.06f, color_f(0.91f, 0.87f, 0.78f), color_f(0.86f, 0.31f, 0.29f)}},
        {"Rock_Medium_1", {"Rock_Medium_1", "assets/models/nature/Rock_Medium_1.fbx", 1.75f, 0.16f, color_f(0.52f, 0.54f, 0.56f), color_f(0.52f, 0.54f, 0.56f)}},
        {"Rock_Medium_2", {"Rock_Medium_2", "assets/models/nature/Rock_Medium_2.fbx", 1.65f, 0.12f, color_f(0.46f, 0.48f, 0.52f), color_f(0.46f, 0.48f, 0.52f)}}
    };
    return nature;
}

ZoneRadiusInfo WorldData::get_zone_info_by_radius(float r) {
    if (r <= SAFE_ZONE_RADIUS) {
        return {0, "Безопасная зона (Святилище)", true};
    }
    const auto& specs = get_zone_specs();
    for (const auto& spec : specs) {
        if (r <= spec.max_radius + 3.0f) {
            char buf[256];
            std::snprintf(buf, sizeof(buf), "Зона %d · %s (%d–%d ур.)",
                spec.level, spec.biome_name.c_str(), spec.min_mob_level, spec.max_mob_level);
            return {spec.level, std::string(buf), false};
        }
    }
    return {7, "Зона 7 · Плато Цитадели (Боссы 31–32 ур.)", false};
}

const std::vector<TalentDef>& WorldData::get_talent_defs() {
    static const std::vector<TalentDef> defs = {
        // Branch 1: Повелитель нежити ("army") — 34 ranks total, up to 25 skeletons
        {"minion_ranks", "army", 0, 1, "Призыв миньонов", "Ранг 1 даёт 3 воина, далее +1 скелет-воин за ранг (до 7).", "+1 скелет-воин к строю", 5, 1, "", 0},
        {"tank_ranks", "army", 1, 0, "Авангард: Танки", "Открывает 1, затем 2 скелетов-танков: -15% входящего урона, высокий приоритет угроз и возврат 15% урона шипами.", "+1 танк (щит -15% и 15% шипов)", 2, 2, "minion_ranks", 1},
        {"crossbow_ranks", "army", 1, 2, "Арбалетчики Плети", "Открывает от 1 до 5 арбалетчиков: пробивные болты наносят +15% урона по проклятым или замедленным врагам.", "+1 арбалетчик и пробитие проклятых", 5, 3, "minion_ranks", 1},
        {"mage_ranks", "army", 2, 1, "Скелеты-маги", "Открывает от 1 до 5 скелетов-магов: ледяные тёмные залпы замедляют врагов на 30% (1.8 с).", "+1 маг и ледяное замедление", 5, 4, "minion_ranks", 2},
        {"unholy_might", "army", 3, 0, "Нечестивая мощь", "Увеличивает силу атаки всей призванной нежити на +15% за ранг и даёт +4% шанса крита армии.", "+15% урона и +4% крита армии", 4, 6, "tank_ranks", 1},
        {"skeletal_swiftness", "army", 3, 2, "Проворство костей", "Повышает скорость бега (+12%) и скорость атаки (+10%) всех миньонов за ранг.", "+12% скорости бега, +10% ск. атаки", 3, 8, "crossbow_ranks", 1},
        {"curse_weakness", "army", 4, 0, "Проклятие немощи", "Активное заклинание (10.5 м, 5 с): враги наносят на 15%/20% меньше урона, получают на 10%/15% больше урона (+10% от армии).", "Открывает / усиливает Проклятие немощи", 2, 10, "unholy_might", 1},
        {"cavalry_ranks", "army", 4, 1, "Кавалерия Плети", "Открывает от 1 до 4 скелетов-всадников с длинной рапирой: высокий урон, выпады по росту монстров и стремительная скорость.", "+1 всадник с рапирой (до 4)", 4, 14, "mage_ranks", 3},
        {"grave_resilience", "army", 4, 2, "Могильная стойкость", "Снижает входящий по миньонам урон на 10% за ранг, даёт +6% крита и регенерацию 2%/4%/6% ОЗ/с.", "-10% урона, +6% крита и реген ОЗ", 3, 12, "skeletal_swiftness", 1},
        {"legion", "army", 5, 1, "Легион Нежити", "+2 воина (до 25 всего), +35% урона и +15% скорости атаки армии; ближние атаки рассекают врагов в 3.4 м (40% урона).", "+2 воина, +35% урона, +15% ск. и клив", 1, 18, "cavalry_ranks", 2},

        // Branch 2: Тёмная магия ("magic") — 30 ranks total
        {"skull_mastery", "magic", 0, 1, "Власть синего черепа", "+16% к силе заклинаний и -1.5 маны за бросок Синего черепа за ранг.", "+16% силы магии и -1.5 маны черепа", 4, 1, "", 0},
        {"mana_well", "magic", 1, 0, "Источник Бездны", "+45 к макс. мане и +25% к скорости восстановления маны за ранг.", "+45 маны и +25% регена", 4, 1, "skull_mastery", 1},
        {"dark_crit", "magic", 1, 2, "Леденящий крит", "+6% к шансу критического удара заклинаний и посоха за ранг.", "+6% крит. удара", 5, 2, "skull_mastery", 1},
        {"bone_nova_power", "magic", 2, 1, "Мощь Костяного взрыва", "+22% к урону Костяного взрыва и +0.5 м к радиусу поражения за ранг.", "+22% урона и +0.5 м взрыва", 4, 3, "mana_well", 1},
        {"arcane_imbue", "magic", 3, 0, "Рунный посох", "Напитывает посох некроманта: +14% урона ближних ударов посохом и разрядов и +10% к магии посоха за ранг.", "+14% урона посоха за ранг", 3, 5, "bone_nova_power", 1},
        {"mana_efficiency", "magic", 3, 2, "Тёмная экономия", "Снижает затраты маны на все умения на 8% и ускоряет их перезарядку на 7% за ранг.", "-8% расхода маны, -7% перезарядки", 4, 4, "dark_crit", 2},
        {"corpse_explosion", "magic", 4, 1, "Взрыв трупа", "Активное заклинание: подрывает до 3 павших врагов в 14 м (или цель), нанося тяжёлый тёмный АоЕ-урон.", "Открывает / усиливает Взрыв трупа", 2, 8, "bone_nova_power", 2},
        {"soul_conduit", "magic", 4, 2, "Проводник душ", "Критические удары восстанавливают +8/+16/+24 маны и наносят на +12% больше критического урона за ранг.", "+8 маны с крита, +12% крит-урона", 3, 10, "mana_efficiency", 1},
        {"frost_nova_skull", "magic", 5, 1, "Леденящий череп", "Синий череп взрывается при попадании в радиусе 4.5 м (55% урона) и замедляет врагов на 3 с.", "АоЕ-взрыв черепа 4.5 м и замедление", 1, 12, "corpse_explosion", 1},

        // Branch 3: Кровь и Кость ("blood") — 30 ranks total
        {"bone_armor", "blood", 0, 1, "Костяной бастион", "+8% макс. ОЗ и +16 брони некроманту, а также +15% ОЗ всей нежити за ранг.", "+8% ОЗ, +16 брони, +15% ОЗ армии", 5, 1, "", 0},
        {"bone_shield", "blood", 1, 1, "Костяной щит", "Активное умение: снижает входящий урон на 45%/52%/60% и ускоряет бег на +18%/+22%/+26% на 6.5 с.", "Открывает / усиливает Щит", 3, 2, "bone_armor", 1},
        {"soul_harvest", "blood", 2, 0, "Жатва душ", "Каждое убийство врага восполняет +14 маны и +18 ОЗ за ранг.", "+14 маны и +18 ОЗ за убийство", 4, 3, "bone_shield", 1},
        {"heal_mastery", "blood", 2, 2, "Узы смерти", "Усиливает Тёмное лечение на +20% и сокращает его перезарядку на 0.8 с за ранг.", "+20% лечения, -0.8 с кд", 4, 3, "bone_shield", 1},
        {"death_grip", "blood", 3, 0, "Хватка смерти", "Активное заклинание (до 26 м): притягивает врага перед вами, обездвиживает на 2.5/4.0 с и направляет на него армию.", "Открывает / усиливает Хватку смерти", 2, 6, "soul_harvest", 1},
        {"crimson_fortitude", "blood", 3, 2, "Багровая стойкость", "+45 к макс. ОЗ за ранг и отражение 15%/30%/45% получаемого ближнего урона обратно в атакующего.", "+45 ОЗ, 15% шипов за ранг", 3, 6, "heal_mastery", 1},
        {"minion_vampirism", "blood", 4, 1, "Кровавый пакт", "Некромант исцеляется на 6% от урона армии, а сами миньоны вампирят 8% своего урона за ранг.", "+6% хила герою, +8% вампиризма армии", 4, 5, "bone_shield", 1},
        {"blood_frenzy", "blood", 4, 2, "Кровавое неистовство", "Активное умение (10 с): ускоряет атаки армии и посоха на 25%/35%/45% и даёт +15% вампиризма всей нежити.", "Открывает / усиливает Неистовство", 3, 10, "crimson_fortitude", 1},
        {"dark_pact", "blood", 5, 1, "Тёмный властелин", "Заклинания лечат на 20%/35% от нанесённого урона и навсегда дают +120/+220 макс. ОЗ.", "20%/35% вампиризма закл., +120/+220 ОЗ", 2, 12, "minion_vampirism", 2}
    };
    return defs;
}

const std::vector<QuestDef>& WorldData::get_quest_defs() {
    static const std::vector<QuestDef> quests = {
        {
            "q1_meadow_pest", 1, 1, 5, 1,
            "Зачистка первых рубежей",
            "На подступах к Святилищу расплодились одичавшие кролики и болотные жабы. Сдержите натиск и соберите образцы костей.",
            "Выйдите в Зону 1 (Тирисфальские холмы): уничтожьте 30 кроликов и 20 жаб (лягушек), а также соберите 10 степных клыков с павших кроликов.",
            {
                {"kill", {"bunny"}, 1, 7, 30, 1.0f, "Убить кроликов"},
                {"kill", {"frog"}, 1, 7, 20, 1.0f, "Убить жаб (лягушек)"},
                {"collect", {"bunny"}, 1, 7, 10, 0.70f, "Собрать степные клыки (с кроликов)"}
            },
            320, 65, "uncommon", 3
        },
        {
            "q2_feather_spore", 2, 2, 6, 1,
            "Перья чумы и Король грибов",
            "Хищные птицы разносят ядовитые споры от границ леса, а Король грибов подпитывает стаю. Принесите железы жаб и сокрушите главаря.",
            "В Зоне 1 уничтожьте 18 птиц, выбейте 8 ядовитых желёз из жаб и одолейте 1 Короля грибов у границы зоны.",
            {
                {"kill", {"birb"}, 1, 7, 18, 1.0f, "Убить птиц"},
                {"collect", {"frog"}, 1, 7, 8, 0.65f, "Собрать ядовитые железы (с жаб)"},
                {"kill", {"mushroom_king"}, 1, 7, 1, 1.0f, "Убить Короля грибов"}
            },
            460, 110, "rare", 5
        },
        {
            "q3_bog_thorns", 3, 6, 10, 2,
            "Колючки гиблой топи",
            "Дальше по тракту лежит Болото. Ожившие кактусы Какторо и крупные жабы заполонили тропы — соберите проклятые иглы для алхимии некроманта.",
            "Перейдите в Зону 2 (Болото, 548–1496 м): убейте 25 Какторо, 20 жаб и соберите 12 проклятых игл с Какторо.",
            {
                {"kill", {"cactoro"}, 2, 7, 25, 1.0f, "Убить Какторо"},
                {"kill", {"frog"}, 2, 7, 20, 1.0f, "Убить болотных жаб (Зона 2+)"},
                {"collect", {"cactoro"}, 2, 7, 12, 0.72f, "Собрать проклятые иглы (с Какторо)"}
            },
            980, 160, "uncommon", 8
        },
        {
            "q4_swamp_ancients", 4, 7, 11, 2,
            "Тотемы тёмной заводи",
            "Племенные воины и хищные рыбы охраняют болотные омуты. Выбейте древние тотемы и ослабьте стражей топей.",
            "В Зоне 2 (Болото) победите 22 племенных воина и 18 рыб-хищников, собирая с них ритуальные болотные тотемы.",
            {
                {"kill", {"tribal"}, 2, 7, 22, 1.0f, "Убить племенных воинов (Зона 2+)"},
                {"kill", {"fish"}, 2, 7, 18, 1.0f, "Убить рыб-хищников (Зона 2+)"},
                {"collect", {"tribal", "fish"}, 2, 7, 10, 0.68f, "Собрать болотные тотемы (с воинов и рыб)"}
            },
            1480, 230, "rare", 10
        },
        {
            "q5_foothill_beasts", 5, 11, 15, 3,
            "Охота в предгорьях",
            "На террасах Предгорья хозяйничают свирепые динозавры и орочьи отряды. Добудьте трофейные клыки для усиления костяной брони.",
            "Дойдите до Зоны 3 (Предгорье, 1508–2456 м): убейте 24 динозавра, 24 орка и соберите 12 клыков предгорья.",
            {
                {"kill", {"dino"}, 3, 7, 24, 1.0f, "Убить динозавров"},
                {"kill", {"orc"}, 3, 7, 24, 1.0f, "Убить орков (Зона 3+)"},
                {"collect", {"dino", "orc"}, 3, 7, 12, 0.72f, "Собрать клыки предгорья (с динозавров и орков)"}
            },
            2700, 340, "uncommon", 13
        },
        {
            "q6_monkroose_chief", 6, 12, 16, 3,
            "Клан Кровавого Топора",
            "Духи-монкрузы и вожди орков-черепов проводят обряды на горных уступах. Разгромите их элиту и заберите обереги.",
            "В Зоне 3 (Предгорье) уничтожьте 20 монкрузов, 3 орков-черепов и соберите 10 ритуальных амулетов.",
            {
                {"kill", {"monkroose"}, 3, 7, 20, 1.0f, "Убить монкрузов"},
                {"kill", {"orc_skull"}, 3, 7, 3, 1.0f, "Сразить орков-черепов"},
                {"collect", {"monkroose", "tribal"}, 3, 7, 10, 0.74f, "Собрать ритуальные амулеты"}
            },
            3800, 480, "rare", 15
        },
        {
            "q7_plateau_shadows", 7, 16, 20, 4,
            "Тени Драконьего Плато",
            "На высоком плато затаились скрытные ниндзя и тяжёлые орки-стражи. Прорвите их оборону и захватите теневые клинки.",
            "Продвиньтесь в Зону 4 (Драконье Плато, 2468–3416 м): убейте 25 ниндзя, 20 орков и соберите 12 знаков тени с ниндзя.",
            {
                {"kill", {"ninja"}, 4, 7, 25, 1.0f, "Убить ниндзя (Зона 4+)"},
                {"kill", {"orc"}, 4, 7, 20, 1.0f, "Убить орков плато (Зона 4+)"},
                {"collect", {"ninja"}, 4, 7, 12, 0.75f, "Собрать знаки тени (с ниндзя)"}
            },
            6000, 650, "rare", 18
        },
        {
            "q8_void_cores", 8, 17, 21, 4,
            "Ядра тёмного разлома",
            "Пришельцы Бездны и демоны ущелий стягивают энергию на верхние кряжи. Выбейте их силовые ядра до начала наступления.",
            "В Зоне 4 (Драконье Плато) убейте 22 пришельцев, 6 демонов вершин и соберите 10 ядер Бездны.",
            {
                {"kill", {"alien"}, 4, 7, 22, 1.0f, "Убить пришельцев (Зона 4+)"},
                {"kill", {"demon"}, 4, 7, 6, 1.0f, "Сразить демонов (Зона 4+)"},
                {"collect", {"alien", "demon"}, 4, 7, 10, 0.78f, "Собрать ядра Бездны"}
            },
            7900, 860, "epic", 20
        },
        {
            "q9_storm_yeti", 9, 21, 25, 5,
            "Морозные стражи перевалов",
            "Грозовые Хребты кишат огромными йети и отрядами разведчиков. Соберите ледяные шкуры и очистите перевал.",
            "Войдите в Зону 5 (Грозовые Хребты, 3428–4376 м): победите 25 йети, 20 пришельцев и соберите 12 морозных шкур йети.",
            {
                {"kill", {"yeti"}, 5, 7, 25, 1.0f, "Убить йети (Зона 5+)"},
                {"kill", {"alien"}, 5, 7, 20, 1.0f, "Убить горных пришельцев (Зона 5+)"},
                {"collect", {"yeti"}, 5, 7, 12, 0.78f, "Собрать морозные шкуры (с йети)"}
            },
            11500, 1100, "rare", 23
        },
        {
            "q10_ridge_demons", 10, 22, 26, 5,
            "Руны Грозовых вершин",
            "Синие демоны и владыки вершин обрушивают залпы огня с утёсов. Уничтожьте демонов и заберите их рунические сердца.",
            "В Зоне 5 (Грозовые Хребты) сразите 22 синих демонов, 8 демонов вершин и соберите 10 рун вершин.",
            {
                {"kill", {"blue_demon"}, 5, 7, 22, 1.0f, "Убить синих демонов (Зона 5+)"},
                {"kill", {"demon"}, 5, 7, 8, 1.0f, "Убить демонов вершин (Зона 5+)"},
                {"collect", {"blue_demon", "demon"}, 5, 7, 10, 0.78f, "Собрать руны Грозовых вершин"}
            },
            14800, 1400, "epic", 25
        },
        {
            "q11_ice_legion", 11, 26, 30, 6,
            "Легион Ледяных Террас",
            "На подступах к Цитадели стоят отборные синие демоны, йети и глубинные хищники. Прорубите дорогу к последнему кольцу острова.",
            "В Зоне 6 (Ледяные Террасы, 4388–5336 м): убейте 26 синих демонов, 20 йети и соберите 14 осколков вечного льда.",
            {
                {"kill", {"blue_demon"}, 6, 7, 26, 1.0f, "Убить синих демонов (Зона 6+)"},
                {"kill", {"yeti"}, 6, 7, 20, 1.0f, "Убить йети (Зона 6+)"},
                {"collect", {"blue_demon", "yeti", "fish"}, 6, 7, 14, 0.82f, "Собрать осколки вечного льда"}
            },
            19800, 1850, "epic", 28
        },
        {
            "q12_citadel_reckoning", 12, 27, 30, 7,
            "Падение Цитадели",
            "Последний завет некроманта: одолейте верховных боссов и верните Реликвии Ледяной Короны с внешнего Плато Цитадели.",
            "Отправляйтесь в Зону 7 (Плато Цитадели, 5344+ м) или сражайтесь с боссами зон: убейте 4 боссов и соберите 4 Реликвии Короны.",
            {
                {"kill", {"any_boss"}, 1, 7, 4, 1.0f, "Сразить верховных боссов"},
                {"collect", {"any_boss", "blue_demon", "yeti"}, 6, 7, 4, 0.40f, "Собрать Реликвии Короны (с боссов и элиты Зон 6–7)"}
            },
            26500, 3200, "legendary", 30
        }
    };
    return quests;
}

} // namespace necro
