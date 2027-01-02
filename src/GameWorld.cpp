#include "GameWorld.hpp"
#include "BoneWingsData.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>

namespace necro {

namespace {

constexpr int BASE_BAG_SLOTS = 30;
constexpr int EXTRA_BAG_SLOTS = 8;
constexpr int MAX_PLAYER_LEVEL = 30;
constexpr float WALK_SPEED = 2.96f;
constexpr float RUN_SPEED = 5.7f;
constexpr float SPRINT_SPEED = 7.25f;
constexpr float TURN_SPEED = 2.6f;
constexpr float JUMP_VELOCITY = 8.2f;
constexpr float GRAVITY = 28.0f;

float hash2_f(int ix, int iy) {
    uint32_t n = static_cast<uint32_t>(ix) * 374761393u + static_cast<uint32_t>(iy) * 668265263u;
    n = (n & 0x7fffffffu);
    n = ((n ^ (n >> 13)) * 1274126177u);
    n = ((n ^ (n >> 16)) & 0x7fffffffu);
    return static_cast<float>(n) / 2147483647.0f;
}

float tile_value_noise(float fx, float fy, int period) {
    auto posmod = [](int a, int m) -> int {
        int r = a % m;
        return (r < 0) ? (r + m) : r;
    };
    const int x0 = posmod(static_cast<int>(std::floor(fx)), period);
    const int y0 = posmod(static_cast<int>(std::floor(fy)), period);
    const int x1 = (x0 + 1) % period;
    const int y1 = (y0 + 1) % period;
    const float tx = fx - std::floor(fx);
    const float ty = fy - std::floor(fy);
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);
    const float n00 = hash2_f(x0, y0);
    const float n10 = hash2_f(x1, y0);
    const float n01 = hash2_f(x0, y1);
    const float n11 = hash2_f(x1, y1);
    return lerpf(lerpf(n00, n10, sx), lerpf(n01, n11, sx), sy);
}

float wrap_deg_360(float deg) {
    float r = std::fmod(deg, 360.0f);
    if (r < 0.0f) r += 360.0f;
    if (r >= 359.999f) r = 0.0f;
    return r;
}

// Боковое смещение, запечённое в клипы Mount/Dismount модели Necromancer.gltf:
// Body.translation.x = 1.384 * (1.70 / 2.948) = ~0.798 м (в LH после yaw+180°: -X = справа, +X = слева).
constexpr float MOUNT_SIDE_OFFSET = 1.384f * (1.70f / 2.948f);
// Масштаб Крылатого льва: при росте некроманта 1.70 м пик головы/ушей в стойке Idle = ровно 2.00 м.
constexpr float WINGED_LION_SCALE = 2.0f / 1.7226f;
// Подъём сидящего некроманта до седла Крылатого льва (совпадает с web-версией wingedLionGlb.ts).
constexpr float WINGED_LION_SEAT_LIFT = 1.458f * WINGED_LION_SCALE - (2.627f - 0.113f) * (1.70f / 2.948f);
constexpr float WINGED_LION_MAX_ALT = 42.0f;

float effective_ground_y(float x, float z) {
    const float ty = WorldData::get_terrain_height(x, z);
    const float r2 = x * x + z * z;
    if (r2 <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS) {
        const float sg = WorldData::get_terrain_height(0.0f, 0.0f);
        if (r2 <= 5.45f * 5.45f) return std::max(ty, sg + 0.14f);
        return std::max(ty, sg + 0.04f);
    }
    return ty;
}

float compute_swim_root_y(float x,
                          float z,
                          const SkinnedModelAsset& asset,
                          float base_scale,
                          float base_y,
                          float pitch_deg,
                          float chest_frac,
                          float bob_offset = 0.0f) {
    const float ground_y = effective_ground_y(x, z);
    const float water_y = WorldData::get_water_level_at(x, z);
    if (water_y <= -500.0f) return ground_y;
    const float chest_local_y = asset.valid
        ? (asset.min_y + asset.height * chest_frac)
        : (1.0f * chest_frac);
    const float chest_rel = chest_local_y * base_scale;
    const float pitch_rad = pitch_deg * (PI_F / 180.0f);
    const float surface_root_y = water_y + bob_offset - base_y - chest_rel * std::cos(pitch_rad);
    return std::max(ground_y, surface_root_y);
}

constexpr float SKELETON_UNIFORM_HEIGHT = 2.0f;
constexpr float CAVALRY_UNIFORM_HEIGHT = 2.85f;
constexpr float LION_RIDER_FORWARD = 0.10f;  // м, сдвиг некроманта вперёд в седле льва
constexpr float CAVALRY_AIR_ENGAGE_RADIUS = 10.0f;  // 3D-расстояние враг — некромант на льве
constexpr float CAVALRY_AIR_LEASH = 40.0f;          // по горизонтали, затем всадник бросает цель
constexpr float CAVALRY_AIR_SPACING = 1.7f;         // строй шире, чтобы крылья не пересекались

irr::core::vector3df compose_model_rotation(float facing_yaw_deg,
                                            const SkinnedModelAsset& asset,
                                            const ModelAdjustment& adj,
                                            float extra_pitch_deg = 0.0f,
                                            float extra_roll_deg = 0.0f) {
    const float rx = adj.rot_x_deg + (asset.flip_x_180 ? 180.0f : 0.0f);
    const float ry = adj.rot_y_deg;
    const float rz = adj.rot_z_deg;
    if (std::fabs(rx) < 0.01f && std::fabs(rz) < 0.01f &&
        std::fabs(extra_pitch_deg) < 0.01f && std::fabs(extra_roll_deg) < 0.01f) {
        return irr::core::vector3df(0.0f, facing_yaw_deg + ry, 0.0f);
    }
    irr::core::matrix4 m_face, m_adj;
    m_face.setRotationDegrees(irr::core::vector3df(extra_pitch_deg, facing_yaw_deg, extra_roll_deg));
    m_adj.setRotationDegrees(irr::core::vector3df(rx, ry, rz));
    return (m_face * m_adj).getRotationDegrees();
}

float model_ground_offset(const SkinnedModelAsset& asset, float scale, const ModelAdjustment& adj) {
    const float rx = adj.rot_x_deg + (asset.flip_x_180 ? 180.0f : 0.0f);
    if (std::fabs(rx) < 0.01f && std::fabs(adj.rot_z_deg) < 0.01f) {
        return -asset.min_y * scale + 0.012f;
    }
    irr::core::matrix4 rm;
    rm.setRotationDegrees(irr::core::vector3df(rx, adj.rot_y_deg, adj.rot_z_deg));
    irr::core::aabbox3df rb = asset.bounds;
    rm.transformBoxEx(rb);
    return -rb.MinEdge.Y * scale + 0.012f;
}

float move_toward_f(float cur, float target, float max_delta) {
    if (std::fabs(target - cur) <= max_delta) return target;
    return cur + ((target > cur) ? max_delta : -max_delta);
}

irr::video::ITexture* make_procedural_texture(irr::video::IVideoDriver* driver,
                                              const char* name,
                                              int tex_size,
                                              bool water_mode) {
    if (!driver) return nullptr;
    irr::video::IImage* img = driver->createImage(
        irr::video::ECF_A8R8G8B8,
        irr::core::dimension2du(static_cast<irr::u32>(tex_size), static_cast<irr::u32>(tex_size))
    );
    if (!img) return nullptr;

    irr::u32* dst = static_cast<irr::u32*>(img->lock());
    if (dst) {
        for (int py = 0; py < tex_size; ++py) {
            const float fy = static_cast<float>(py) / static_cast<float>(tex_size);
            for (int px = 0; px < tex_size; ++px) {
                const float fx = static_cast<float>(px) / static_cast<float>(tex_size);
                irr::u32 r = 255, g = 255, b = 255;
                if (water_mode) {
                    const float w1 = std::sin((fx * 6.0f + fy * 4.0f) * TAU_F) * 0.5f + 0.5f;
                    const float w2 = std::cos((fx * 5.0f - fy * 7.0f) * TAU_F) * 0.5f + 0.5f;
                    const float n_rip = tile_value_noise(fx * 12.0f, fy * 12.0f, 12);
                    const float crest = clampf(0.76f + (w1 * w2) * 0.18f + n_rip * 0.12f, 0.72f, 1.0f);
                    r = static_cast<irr::u32>(clampi(static_cast<int>(crest * 0.94f * 255.0f), 0, 255));
                    g = static_cast<irr::u32>(clampi(static_cast<int>(crest * 255.0f), 0, 255));
                    b = static_cast<irr::u32>(clampi(static_cast<int>(crest * 1.02f * 255.0f), 0, 255));
                } else {
                    const float n_macro = tile_value_noise(fx * 12.0f, fy * 12.0f, 12);
                    const float n_mid = tile_value_noise(fx * 32.0f, fy * 32.0f, 32);
                    const float n_fine = tile_value_noise(fx * 80.0f, fy * 80.0f, 80);
                    const float blade = hash2_f(px, py);
                    const float shade = clampf(0.80f + n_macro * 0.07f + n_mid * 0.08f + n_fine * 0.06f + (blade - 0.5f) * 0.07f, 0.72f, 1.08f);
                    r = static_cast<irr::u32>(clampi(static_cast<int>(shade * 255.0f), 0, 255));
                    g = static_cast<irr::u32>(clampi(static_cast<int>(shade * 1.02f * 255.0f), 0, 255));
                    b = static_cast<irr::u32>(clampi(static_cast<int>(shade * 0.98f * 255.0f), 0, 255));
                }
                dst[py * tex_size + px] = (255u << 24) | (r << 16) | (g << 8) | b;
            }
        }
        img->unlock();
    }

    const bool old_mip = driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
    driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, true);
    irr::video::ITexture* tex = driver->addTexture(name, img);
    driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, old_mip);
    img->drop();
    return tex;
}

float ray_sphere_t(const irr::core::line3df& ray, const irr::core::vector3df& center, float radius) {
    const irr::core::vector3df dir = ray.getVector().normalize();
    const irr::core::vector3df oc = ray.start - center;
    const float b = oc.dotProduct(dir);
    const float c = oc.getLengthSQ() - radius * radius;
    const float disc = b * b - c;
    if (disc < 0.0f) return -1.0f;
    const float t = -b - std::sqrt(disc);
    if (t >= 0.0f && t <= ray.getLength()) return t;
    return -1.0f;
}

struct SquadSlotSpec {
    std::string kind;
    float lx = 0.0f;
    float lz = 0.0f;
};

std::vector<SquadSlotSpec> build_formation_slots(const SquadCaps& caps) {
    std::vector<SquadSlotSpec> slots;
    for (int i = 0; i < caps.tank; ++i) {
        slots.push_back({"tank", (i == 0) ? -2.25f : 2.25f, 1.85f});
    }
    for (int i = 0; i < caps.minion; ++i) {
        const float side = (i % 2 == 0) ? -1.0f : 1.0f;
        const int pair_idx = i / 2;
        if (pair_idx == 0) {
            slots.push_back({"minion", side * 2.15f, -0.35f});
        } else if (pair_idx == 1) {
            slots.push_back({"minion", side * 3.15f, -1.45f});
        } else {
            const float rear = static_cast<float>(pair_idx - 2);
            slots.push_back({"minion", side * (1.25f + rear * 1.1f), -2.35f - rear * 0.45f});
        }
    }
    for (int i = 0; i < caps.crossbow; ++i) {
        const float spread = (caps.crossbow == 1) ? 0.0f : (static_cast<float>(i) - static_cast<float>(caps.crossbow - 1) * 0.5f);
        slots.push_back({"crossbow", spread * 1.5f, -3.2f - std::fabs(spread) * 0.25f});
    }
    for (int i = 0; i < caps.mage; ++i) {
        const float spread = (caps.mage == 1) ? 0.0f : (static_cast<float>(i) - static_cast<float>(caps.mage - 1) * 0.5f);
        slots.push_back({"mage", spread * 1.55f, -4.75f - std::fabs(spread) * 0.25f});
    }
    for (int i = 0; i < caps.cavalry; ++i) {
        const float side = (i % 2 == 0) ? -1.0f : 1.0f;
        const int row = i / 2;
        slots.push_back({"cavalry", side * (3.85f + static_cast<float>(row) * 1.65f), 0.75f - static_cast<float>(row) * 2.15f});
    }
    return slots;
}

irr::core::vector2df find_dry_spawn_xz(float x, float z, float min_r, float max_r) {
    if (WorldData::get_water_level_at(x, z) < -500.0f) {
        return irr::core::vector2df(x, z);
    }
    const float base_r = clampf(std::sqrt(x * x + z * z), min_r + 6.0f, max_r - 6.0f);
    const float base_a = std::atan2(z, x);
    for (int step = 1; step <= 16; ++step) {
        const float try_a = base_a + static_cast<float>(step) * 0.24f;
        const float try_r = clampf(base_r + ((step % 2 == 0) ? 56.0f : -56.0f), min_r + 6.0f, max_r - 6.0f);
        const float tx = std::cos(try_a) * try_r;
        const float tz = std::sin(try_a) * try_r;
        if (WorldData::get_water_level_at(tx, tz) < -500.0f) {
            return irr::core::vector2df(tx, tz);
        }
    }
    return irr::core::vector2df(x, z);
}

int compute_mob_level_for_zone(const ZoneSpec& spec, const std::string& tier_id, float radial_t) {
    const int min_lvl = spec.min_mob_level;
    const int max_lvl = spec.max_mob_level;
    if (tier_id == "miniboss") return max_lvl;
    const int span_lvl = std::max(1, max_lvl - min_lvl);
    int base_lvl = min_lvl + static_cast<int>(std::lround(clampf(radial_t, 0.0f, 1.0f) * static_cast<float>(span_lvl - 1)));
    if (tier_id == "heavy" || tier_id == "elite") base_lvl += 1;
    return clampi(base_lvl, min_lvl, max_lvl);
}

} // namespace

GameWorld::GameWorld(irr::IrrlichtDevice* device, AudioSystem* audio)
    : m_device(device),
      m_driver(device ? device->getVideoDriver() : nullptr),
      m_smgr(device ? device->getSceneManager() : nullptr),
      m_loader(device),
      m_audio(audio) {
    for (const auto& td : WorldData::get_talent_defs()) {
        m_talent_ranks[td.id] = 0;
    }
    for (auto& b : m_bag_slots) b.valid = false;
}

GameWorld::~GameWorld() {
    if (m_rtt_smgr) {
        m_rtt_smgr->drop();
        m_rtt_smgr = nullptr;
    }
    if (m_portrait_smgr) {
        m_portrait_smgr->drop();
        m_portrait_smgr = nullptr;
    }
    m_fishing_line_buf = nullptr;
}

// Тембр голоса по виду монстра.
static EnemyVoice enemy_voice_of(const std::string& id) {
    if (id == "bunny" || id == "birb") return EnemyVoice::Small;
    if (id == "frog" || id == "fish") return EnemyVoice::Wet;
    if (id == "yeti" || id == "dino" || id == "mushroom_king") return EnemyVoice::Beast;
    if (id == "demon" || id == "blue_demon" || id == "orc_skull" || id == "alien") return EnemyVoice::Demon;
    return EnemyVoice::Grunt;
}

int64_t GameWorld::cell_key(float x, float z, float cell_size) {
    const int32_t cx = static_cast<int32_t>(std::floor(x / cell_size));
    const int32_t cz = static_cast<int32_t>(std::floor(z / cell_size));
    return (static_cast<int64_t>(cx) << 32) | static_cast<uint32_t>(cz);
}

void GameWorld::init(void (*progress)(float)) {
    const auto report = [progress](float value) { if (progress) progress(value); };
    {
        std::ifstream admin_settings("admin_settings.ini");
        int saved_multiplier = 1;
        if (admin_settings >> saved_multiplier) m_xp_multiplier = clampi(saved_multiplier, 1, 100);
        std::string key; float value = 1.0f;
        while (admin_settings >> key >> value) {
            const float v = clampf(value, 0.25f, 3.0f);
            if (key == "ability_damage") m_admin_ability_damage = v;
            else if (key == "enemy_damage") m_admin_enemy_damage = v;
            else if (key == "enemy_hp") m_admin_enemy_hp = v;
            else if (key == "player_hp") m_admin_player_hp = v;
            else if (key == "minion_hp") m_admin_minion_hp = v;
            else if (key == "minion_damage") m_admin_minion_damage = v;
        }
    }
    {
        std::ifstream movement_settings("movement_settings.ini");
        int saved_walk_mode = 0;
        if (movement_settings >> saved_walk_mode) m_walk_mode = (saved_walk_mode != 0);
    }
    {
        std::ifstream settings("model_settings.ini");
        std::string line;
        while (std::getline(settings, line)) {
            std::istringstream iss(line);
            std::string id;
            float scale = 1.0f, offset = 0.0f, rx = 0.0f, ry = 0.0f, rz = 0.0f;
            if (iss >> id >> scale >> offset) {
                iss >> rx >> ry >> rz;
                m_model_adjustments[id] = {
                    clampf(scale, 0.35f, 3.0f),
                    clampf(offset, -2.0f, 2.0f),
                    wrap_deg_360(rx),
                    wrap_deg_360(ry),
                    wrap_deg_360(rz)
                };
            }
        }
    }
    {
        std::ifstream settings("model_animations.ini");
        std::string model_id, action, clip_name;
        while (settings >> model_id >> action >> std::quoted(clip_name)) {
            m_model_animation_selections[model_id + "\n" + action] = clip_name;
        }
    }
    {
        std::ifstream settings("model_animation_enabled.ini");
        std::string model_id, action;
        int enabled = 1;
        while (settings >> model_id >> action >> enabled) {
            m_model_animation_enabled[model_id + "\n" + action] = (enabled != 0);
        }
    }
    m_equipped_gear = LootSystem::create_default_equipped();
    sync_inventory_size();
    m_merchant_stock = LootSystem::generate_merchant_stock(m_player_level);

    create_environment_and_lights();
    report(0.14f);
    create_terrain_mesh();
    report(0.24f);
    create_ocean_and_lakes();
    report(0.30f);
    create_sanctuary();
    report(0.50f);
    create_zone_boundary_rings();
    report(0.52f);
    create_ancient_ruins();
    report(0.55f);
    populate_nature();
    report(0.66f);
    create_player();
    report(0.80f);
    setup_paperdoll_preview();
    report(0.82f);

    apply_player_stats(true);
    load_game();
    for (const auto& saved : m_saved_army) {
        const size_t before = m_minions.size();
        summon_unit_type(saved.first, false);
        if (m_minions.size() > before) {
            m_minions.back().hp = clampf(saved.second, 1.0f, m_minions.back().max_hp);
        }
    }
    if (m_saved_army.empty()) summon_unit_type("minion", false);
    m_saved_army.clear();
    spawn_all_zone_encounters();
    update_enemies_and_culling(0.0f);
    report(0.90f);
    {
        std::vector<std::pair<std::string, std::string>> saved_paths;
        std::ifstream path_file("model_paths.ini");
        std::string id, path;
        while (path_file >> id >> std::quoted(path)) {
            m_model_paths[id] = path;
            saved_paths.emplace_back(id, path);
        }
        for (const auto& entry : saved_paths) replace_model_file(entry.first, entry.second);
    }
    refresh_minimap_blips();
}

void GameWorld::create_environment_and_lights() {
    if (!m_smgr || !m_driver) return;

    m_smgr->setAmbientLight(irr::video::SColorf(0.56f, 0.64f, 0.72f, 1.0f));
    m_driver->setFog(
        irr::video::SColor(255, 86, 112, 132),
        irr::video::EFT_FOG_LINEAR,
        30.0f,
        m_render_distance,
        0.015f,
        false,
        false
    );

    m_sun_light = m_smgr->addLightSceneNode(
        nullptr,
        irr::core::vector3df(0.0f, 100.0f, 0.0f),
        irr::video::SColorf(0.92f, 0.91f, 0.86f, 1.0f),
        1000.0f
    );
    if (m_sun_light) {
        irr::video::SLight& ld = m_sun_light->getLightData();
        ld.Type = irr::video::ELT_DIRECTIONAL;
        ld.AmbientColor = irr::video::SColorf(0.18f, 0.20f, 0.24f, 1.0f);
        ld.DiffuseColor = irr::video::SColorf(0.92f, 0.91f, 0.86f, 1.0f);
        ld.SpecularColor = irr::video::SColorf(0.08f, 0.08f, 0.08f, 1.0f);
        m_sun_light->setRotation(irr::core::vector3df(44.0f, 32.0f, 0.0f));
    }
}

void GameWorld::create_terrain_mesh() {
    if (!m_smgr || !m_driver) return;
    m_detail_tex = make_procedural_texture(m_driver, "terrain_detail", 256, false);

    const auto& radii = WorldData::get_terrain_ring_radii();
    const int segs = TERRAIN_SEGMENTS;
    const int ring_count = static_cast<int>(radii.size());
    const float ao_step = 7.5f;
    auto make_vertex = [ao_step](float x, float y, float z, float r) {
        const irr::core::vector3df nrm = WorldData::get_terrain_normal_at(x, z);
        const float slope_steep = clampf(1.0f - nrm.Y, 0.0f, 1.0f);

        const float avg_nb = (
            WorldData::get_height_at(x + ao_step, z) +
            WorldData::get_height_at(x - ao_step, z) +
            WorldData::get_height_at(x, z + ao_step) +
            WorldData::get_height_at(x, z - ao_step)
        ) * 0.25f;
        const float concavity = clampf((avg_nb - y) * 0.16f, -0.05f, 0.34f);
        const float ao_mult = clampf(1.0f - concavity - slope_steep * 0.18f, 0.60f, 1.04f);

        const irr::video::SColor bc = WorldData::get_biome_color(r, x, z, y, slope_steep);
        const irr::video::SColor lit(
            255,
            static_cast<irr::u32>(clampi(static_cast<int>(bc.getRed() * ao_mult), 0, 255)),
            static_cast<irr::u32>(clampi(static_cast<int>(bc.getGreen() * ao_mult), 0, 255)),
            static_cast<irr::u32>(clampi(static_cast<int>(bc.getBlue() * ao_mult), 0, 255))
        );
        return irr::video::S3DVertex(
            irr::core::vector3df(x, y, z),
            nrm,
            lit,
            irr::core::vector2df(x * 0.006f * 88.0f, z * 0.006f * 88.0f)
        );
    };

    irr::video::SMaterial base_mat;
    base_mat.Lighting = true;
    base_mat.GouraudShading = true;
    base_mat.NormalizeNormals = true;
    base_mat.BackfaceCulling = false;
    base_mat.FogEnable = true;
    base_mat.Shininess = 0.0f;
    base_mat.SpecularColor = irr::video::SColor(255, 8, 8, 8);
    base_mat.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
    base_mat.setTexture(0, m_detail_tex);
    base_mat.TextureLayer[0].BilinearFilter = true;
    base_mat.TextureLayer[0].TrilinearFilter = true;
    base_mat.TextureLayer[0].AnisotropicFilter = 4;

    // Split terrain into 8 radial sectors so Irrlicht frustum-culls off-screen sectors.
    constexpr int NUM_SECTORS = 8;
    const int segs_per_sector = segs / NUM_SECTORS;
    const int n = WATER_SUBDIV;

    for (int sec = 0; sec < NUM_SECTORS; ++sec) {
        const int si_start = sec * segs_per_sector;
        const int si_end = (sec == NUM_SECTORS - 1) ? segs : (si_start + segs_per_sector);
        const int sec_segs = si_end - si_start;
        const int sec_stride = sec_segs + 1;

        auto* buf = new irr::scene::SMeshBuffer();
        buf->Material = base_mat;
        buf->Vertices.reallocate(static_cast<irr::u32>(ring_count * sec_stride));
        for (int ri = 0; ri < ring_count; ++ri) {
            const float r = radii[static_cast<size_t>(ri)];
            for (int ls = 0; ls <= sec_segs; ++ls) {
                const int si = (si_start + ls) % segs;
                const float angle = (static_cast<float>(si) / static_cast<float>(segs)) * TAU_F;
                const float x = std::cos(angle) * r;
                const float z = std::sin(angle) * r;
                buf->Vertices.push_back(make_vertex(x, WorldData::get_height_at(x, z), z, r));
            }
        }
        for (int ri = 0; ri < ring_count - 1; ++ri) {
            for (int ls = 0; ls < sec_segs; ++ls) {
                const int si = si_start + ls;
                if (WorldData::is_water_cell(ri, si)) continue;
                const irr::u16 a = static_cast<irr::u16>(ri * sec_stride + ls);
                const irr::u16 b = static_cast<irr::u16>((ri + 1) * sec_stride + ls);
                const irr::u16 c = static_cast<irr::u16>((ri + 1) * sec_stride + (ls + 1));
                const irr::u16 d = static_cast<irr::u16>(ri * sec_stride + (ls + 1));
                if (ri > 0) {
                    buf->Indices.push_back(a);
                    buf->Indices.push_back(d);
                    buf->Indices.push_back(b);
                }
                buf->Indices.push_back(b);
                buf->Indices.push_back(d);
                buf->Indices.push_back(c);
            }
        }
        buf->recalculateBoundingBox();

        auto* smesh = new irr::scene::SMesh();
        smesh->addMeshBuffer(buf);
        buf->drop();

        irr::scene::SMeshBuffer* wb = nullptr;
        for (int ri = 1; ri < ring_count - 1; ++ri) {
            for (int ls = 0; ls < sec_segs; ++ls) {
                const int si = si_start + ls;
                if (!WorldData::is_water_cell(ri, si)) continue;
                if (!wb || wb->Vertices.size() + static_cast<irr::u32>((n + 1) * (n + 1)) > 60000) {
                    if (wb) wb->recalculateBoundingBox();
                    wb = new irr::scene::SMeshBuffer();
                    wb->Material = base_mat;
                    smesh->addMeshBuffer(wb);
                    wb->drop();
                }
                const int base = static_cast<int>(wb->Vertices.size());
                for (int i = 0; i <= n; ++i) {
                    for (int j = 0; j <= n; ++j) {
                        const irr::core::vector3df p = WorldData::get_cell_vertex(ri, si, i, j);
                        wb->Vertices.push_back(make_vertex(p.X, p.Y, p.Z, std::sqrt(p.X * p.X + p.Z * p.Z)));
                    }
                }
                for (int i = 0; i < n; ++i) {
                    for (int j = 0; j < n; ++j) {
                        const irr::u16 a = static_cast<irr::u16>(base + i * (n + 1) + j);
                        const irr::u16 b = static_cast<irr::u16>(a + n + 1);
                        const irr::u16 c = static_cast<irr::u16>(b + 1);
                        const irr::u16 d = static_cast<irr::u16>(a + 1);
                        wb->Indices.push_back(a); wb->Indices.push_back(d); wb->Indices.push_back(b);
                        wb->Indices.push_back(b); wb->Indices.push_back(d); wb->Indices.push_back(c);
                    }
                }
            }
        }
        if (wb) wb->recalculateBoundingBox();
        smesh->recalculateBoundingBox();
        smesh->setHardwareMappingHint(irr::scene::EHM_STATIC);

        irr::scene::IMeshSceneNode* sector_node = m_smgr->addMeshSceneNode(smesh);
        smesh->drop();
        if (sector_node) {
            sector_node->setAutomaticCulling(irr::scene::EAC_BOX);
        }
    }
}

void GameWorld::create_ocean_and_lakes() {
    if (!m_smgr || !m_driver) return;
    m_water_tex = make_procedural_texture(m_driver, "water_ripple", 256, true);

    // Coast-following ocean band split into 8 frustum-culled sectors.
    // Swimming still starts at shore_r - 36m; the visible surface overlaps 1m onto the beach.
    {
        constexpr int ocean_segments = 320;
        constexpr int ocean_sectors = 8;
        constexpr int segs_per_sector = ocean_segments / ocean_sectors;
        constexpr float inner_overlap = 37.0f;
        constexpr float outer_extent = 360.0f;
        const irr::video::SColor oc(215, 22, 110, 160);

        for (int sec = 0; sec < ocean_sectors; ++sec) {
            auto* obuf = new irr::scene::SMeshBuffer();
            const int stride = segs_per_sector + 1;

            for (int ring = 0; ring < 2; ++ring) {
                for (int ls = 0; ls <= segs_per_sector; ++ls) {
                    const int si = sec * segs_per_sector + ls;
                    const float a = (static_cast<float>(si) / static_cast<float>(ocean_segments)) * TAU_F;
                    const float shore_r = WorldData::get_shore_radius(a);
                    const float r = (ring == 0)
                        ? std::max(1.0f, shore_r - inner_overlap)
                        : shore_r + outer_extent;
                    const float px = std::cos(a) * r;
                    const float pz = std::sin(a) * r;
                    obuf->Vertices.push_back(irr::video::S3DVertex(
                        px, 0.0f, pz, 0, 1, 0, oc, px * 0.015f, pz * 0.015f
                    ));
                }
            }

            for (int ls = 0; ls < segs_per_sector; ++ls) {
                const irr::u16 a = static_cast<irr::u16>(ls);
                const irr::u16 b = static_cast<irr::u16>(stride + ls);
                const irr::u16 c = static_cast<irr::u16>(stride + ls + 1);
                const irr::u16 d = static_cast<irr::u16>(ls + 1);
                obuf->Indices.push_back(a);
                obuf->Indices.push_back(d);
                obuf->Indices.push_back(b);
                obuf->Indices.push_back(b);
                obuf->Indices.push_back(d);
                obuf->Indices.push_back(c);
            }

            obuf->recalculateBoundingBox();
            obuf->Material.Lighting = true;
            obuf->Material.FogEnable = true;
            obuf->Material.BackfaceCulling = false;
            obuf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
            obuf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
            obuf->Material.setTexture(0, m_water_tex);

            auto* omesh = new irr::scene::SMesh();
            omesh->addMeshBuffer(obuf);
            omesh->recalculateBoundingBox();
            omesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
            obuf->drop();

            irr::scene::IMeshSceneNode* onode = m_smgr->addMeshSceneNode(omesh);
            omesh->drop();
            if (onode) {
                onode->setPosition(irr::core::vector3df(0.0f, -0.35f, 0.0f));
                onode->setAutomaticCulling(irr::scene::EAC_BOX);
                m_water_nodes.push_back(onode);
            }
        }
    }

    // 8 organic lakes
    const auto& lakes = WorldData::get_lakes();
    for (const auto& lk : lakes) {
        auto* lbuf = new irr::scene::SMeshBuffer();
        const int segs = 40;
        const int rings = 3;
        const float max_d = 1.04f;
        const float cs = std::cos(lk.rot);
        const float sn = std::sin(lk.rot);
        const irr::video::SColor wcol = lk.swamp
            ? irr::video::SColor(196, 34, 118, 94)
            : irr::video::SColor(192, 26, 154, 192);

        const int stride = segs + 1;
        for (int r_idx = 0; r_idx <= rings; ++r_idx) {
            const float d_norm = (static_cast<float>(r_idx) / static_cast<float>(rings)) * max_d;
            for (int s_idx = 0; s_idx < stride; ++s_idx) {
                const float ang = (static_cast<float>(s_idx % segs) / static_cast<float>(segs)) * TAU_F;
                const float wobble = 1.0f + std::sin(ang * 3.0f + lk.rot * 2.0f) * 0.10f +
                                     std::cos(ang * 5.0f - lk.rot) * 0.065f +
                                     std::sin(ang * 7.0f + lk.rot * 1.3f) * 0.045f +
                                     std::cos(ang * 2.0f + lk.rot * 0.6f) * 0.035f +
                                     std::sin(ang * 11.0f - lk.rot * 1.7f) * 0.018f;
                const float r_eff = d_norm * wobble;
                const float lx = std::cos(ang) * r_eff * lk.rx;
                const float lz = std::sin(ang) * r_eff * lk.rz;
                const float dx = lx * cs - lz * sn;
                const float dz = lx * sn + lz * cs;
                lbuf->Vertices.push_back(irr::video::S3DVertex(
                    dx, 0.0f, dz, 0, 1, 0, wcol, dx * 0.045f, dz * 0.045f
                ));
            }
        }
        for (int r_idx = 0; r_idx < rings; ++r_idx) {
            for (int s_idx = 0; s_idx < segs; ++s_idx) {
                const irr::u16 a = static_cast<irr::u16>(r_idx * stride + s_idx);
                const irr::u16 b = static_cast<irr::u16>((r_idx + 1) * stride + s_idx);
                const irr::u16 c = static_cast<irr::u16>((r_idx + 1) * stride + s_idx + 1);
                const irr::u16 d = static_cast<irr::u16>(r_idx * stride + s_idx + 1);
                if (r_idx > 0) {
                    lbuf->Indices.push_back(a);
                    lbuf->Indices.push_back(d);
                    lbuf->Indices.push_back(b);
                }
                lbuf->Indices.push_back(b);
                lbuf->Indices.push_back(d);
                lbuf->Indices.push_back(c);
            }
        }

        lbuf->recalculateBoundingBox();
        lbuf->Material.Lighting = true;
        lbuf->Material.FogEnable = true;
        lbuf->Material.BackfaceCulling = false;
        lbuf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
        lbuf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
        lbuf->Material.setTexture(0, m_water_tex);

        auto* lmesh = new irr::scene::SMesh();
        lmesh->addMeshBuffer(lbuf);
        lmesh->recalculateBoundingBox();
        lmesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
        lbuf->drop();

        irr::scene::IMeshSceneNode* lnode = m_smgr->addMeshSceneNode(lmesh);
        lmesh->drop();
        if (lnode) {
            lnode->setPosition(irr::core::vector3df(lk.cx, lk.water_y, lk.cz));
            lnode->setAutomaticCulling(irr::scene::EAC_BOX);
            m_water_nodes.push_back(lnode);
        }
    }

    // 4 winding river ribbons stop where their channel reaches the existing ocean boundary.
    const auto& rivers = WorldData::get_rivers();
    for (const auto& rv : rivers) {
        float river_mesh_end = rv.r_end;
        float previous_r = rv.r_start;
        constexpr int coast_scan_steps = 256;
        for (int step = 1; step <= coast_scan_steps; ++step) {
            const float scan_r = lerpf(rv.r_start, rv.r_end,
                static_cast<float>(step) / static_cast<float>(coast_scan_steps));
            const float scan_angle = WorldData::get_river_angle(rv, scan_r);
            if (scan_r >= WorldData::get_shore_radius(scan_angle) - 36.0f) {
                float lo = previous_r;
                float hi = scan_r;
                for (int refine = 0; refine < 18; ++refine) {
                    const float mid = (lo + hi) * 0.5f;
                    const float mid_angle = WorldData::get_river_angle(rv, mid);
                    if (mid >= WorldData::get_shore_radius(mid_angle) - 36.0f) hi = mid;
                    else lo = mid;
                }
                river_mesh_end = hi;
                break;
            }
            previous_r = scan_r;
        }

        constexpr int len_segs = 180;
        constexpr int cross_segs = 2;
        constexpr int river_chunks = 4;
        constexpr int chunk_len = len_segs / river_chunks;
        const int stride = cross_segs + 1;
        for (int ch = 0; ch < river_chunks; ++ch) {
            const int li_start = ch * chunk_len;
            const int li_end = (ch == river_chunks - 1) ? len_segs : (li_start + chunk_len);
            const int seg_count = li_end - li_start;

            auto* rbuf = new irr::scene::SMeshBuffer();
            for (int l_off = 0; l_off <= seg_count; ++l_off) {
                const int li = li_start + l_off;
                const float lt = static_cast<float>(li) / static_cast<float>(len_segs);
                const float rr = lerpf(rv.r_start, river_mesh_end, lt);
                const float ang = WorldData::get_river_angle(rv, rr);
                const float hw = WorldData::get_river_half_width(rv, rr) * 1.06f;
                const float wy = WorldData::get_river_water_y(rr);
                const bool is_swamp = rv.swamp && (rr > 540.0f && rr < 1520.0f);
                const irr::video::SColor wcol = is_swamp
                    ? irr::video::SColor(196, 36, 120, 96)
                    : irr::video::SColor(194, 28, 158, 196);
                const float tx = -std::sin(ang);
                const float tz = std::cos(ang);
                const float cx = std::cos(ang) * rr;
                const float cz = std::sin(ang) * rr;
                for (int ci = 0; ci <= cross_segs; ++ci) {
                    const float ct = (static_cast<float>(ci) / static_cast<float>(cross_segs)) * 2.0f - 1.0f;
                    const float px = cx + tx * (ct * hw);
                    const float pz = cz + tz * (ct * hw);
                    rbuf->Vertices.push_back(irr::video::S3DVertex(
                        px, wy, pz, 0, 1, 0, wcol, ct * 2.0f, rr * 0.045f
                    ));
                }
            }
            for (int l_off = 0; l_off < seg_count; ++l_off) {
                for (int ci = 0; ci < cross_segs; ++ci) {
                    const irr::u16 a = static_cast<irr::u16>(l_off * stride + ci);
                    const irr::u16 b = static_cast<irr::u16>((l_off + 1) * stride + ci);
                    const irr::u16 c = static_cast<irr::u16>((l_off + 1) * stride + ci + 1);
                    const irr::u16 d = static_cast<irr::u16>(l_off * stride + ci + 1);
                    rbuf->Indices.push_back(a);
                    rbuf->Indices.push_back(d);
                    rbuf->Indices.push_back(b);
                    rbuf->Indices.push_back(b);
                    rbuf->Indices.push_back(d);
                    rbuf->Indices.push_back(c);
                }
            }
            rbuf->recalculateBoundingBox();
            rbuf->Material.Lighting = true;
            rbuf->Material.FogEnable = true;
            rbuf->Material.BackfaceCulling = false;
            rbuf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
            rbuf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
            rbuf->Material.setTexture(0, m_water_tex);

            auto* rmesh = new irr::scene::SMesh();
            rmesh->addMeshBuffer(rbuf);
            rmesh->recalculateBoundingBox();
            rmesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
            rbuf->drop();

            irr::scene::IMeshSceneNode* rnode = m_smgr->addMeshSceneNode(rmesh);
            rmesh->drop();
            if (rnode) {
                rnode->setAutomaticCulling(irr::scene::EAC_BOX);
                m_water_nodes.push_back(rnode);
            }
        }
    }
}

namespace {

enum class SancTexKind {
    Stone,
    Plaster,
    RoofBlue,
    RoofRed,
    Wood,
    Cobble
};

irr::video::ITexture* make_sanctuary_texture(irr::video::IVideoDriver* driver,
                                             const char* name,
                                             SancTexKind kind,
                                             int tex_size = 256) {
    if (!driver) return nullptr;
    if (auto* existing = driver->findTexture(name)) return existing;
    irr::video::IImage* img = driver->createImage(
        irr::video::ECF_A8R8G8B8,
        irr::core::dimension2du(static_cast<irr::u32>(tex_size), static_cast<irr::u32>(tex_size))
    );
    if (!img) return nullptr;
    irr::u32* dst = static_cast<irr::u32*>(img->lock());
    if (dst) {
        for (int py = 0; py < tex_size; ++py) {
            const float fy = static_cast<float>(py) / static_cast<float>(tex_size);
            for (int px = 0; px < tex_size; ++px) {
                const float fx = static_cast<float>(px) / static_cast<float>(tex_size);
                const float n1 = tile_value_noise(fx * 8.0f, fy * 8.0f, 8);
                const float n2 = tile_value_noise(fx * 24.0f, fy * 24.0f, 24);
                const float grain = (n1 * 0.65f + n2 * 0.35f) - 0.5f;
                float r = 1.0f, g = 1.0f, b = 1.0f;

                if (kind == SancTexKind::Stone) {
                    const float rows = 6.0f;
                    const float row_f = fy * rows;
                    const int row_i = static_cast<int>(std::floor(row_f));
                    const float rv = row_f - static_cast<float>(row_i);
                    const float cols = 3.0f;
                    const float col_shift = (row_i % 2 == 0) ? 0.0f : 0.5f;
                    const float col_f = fx * cols + col_shift;
                    const int col_i = static_cast<int>(std::floor(col_f));
                    const float cv = col_f - static_cast<float>(col_i);
                    const float cell_tint = (hash2_f(col_i % 3, row_i % 6) - 0.5f) * 0.14f;
                    const bool mortar_y = (rv < 0.08f || rv > 0.94f);
                    const bool mortar_x = (cv < 0.045f || cv > 0.955f);
                    if (mortar_y || mortar_x) {
                        r = 0.28f + grain * 0.08f;
                        g = 0.27f + grain * 0.08f;
                        b = 0.26f + grain * 0.08f;
                    } else {
                        const float bevel = (rv > 0.80f ? 0.09f : 0.0f) - (rv < 0.19f ? 0.08f : 0.0f) +
                                            (cv < 0.10f ? 0.05f : 0.0f) - (cv > 0.90f ? 0.06f : 0.0f);
                        const float v = 0.59f + cell_tint + bevel + grain * 0.14f;
                        r = v * 1.03f;
                        g = v * 0.99f;
                        b = v * 0.93f;
                    }
                } else if (kind == SancTexKind::Plaster) {
                    const float v = 0.82f + grain * 0.11f;
                    r = v * 1.03f;
                    g = v * 0.97f;
                    b = v * 0.86f;
                    // Classic WoW Elwynn/Goldshire half-timber framing & subtle X-brace
                    const float frame_edge = 0.085f;
                    const bool edge_x = (fx < frame_edge || fx > 1.0f - frame_edge);
                    const bool edge_y = (fy < frame_edge || fy > 1.0f - frame_edge);
                    const bool mid_x = std::fabs(fx - 0.5f) < 0.045f;
                    const bool mid_y = std::fabs(fy - 0.5f) < 0.045f;
                    const bool diag1 = std::fabs(fx - fy) < 0.045f;
                    const bool diag2 = std::fabs((1.0f - fx) - fy) < 0.045f;
                    if (edge_x || edge_y || mid_x || mid_y || diag1 || diag2) {
                        const float wd = tile_value_noise(fx * 28.0f, fy * 6.0f, 28) * 0.12f;
                        r = 0.30f + wd;
                        g = 0.20f + wd * 0.7f;
                        b = 0.12f + wd * 0.4f;
                    } else {
                        // Subtle painted contact shadow along timbers
                        const float d_border = std::min(std::min(fx - frame_edge, (1.0f - frame_edge) - fx),
                                                        std::min(fy - frame_edge, (1.0f - frame_edge) - fy));
                        const float ao = clampf(d_border / 0.10f, 0.72f, 1.0f);
                        r *= ao; g *= ao; b *= ao;
                    }
                } else if (kind == SancTexKind::RoofBlue || kind == SancTexKind::RoofRed) {
                    const float rows = 8.0f;
                    const float rf = fy * rows;
                    const int ri = static_cast<int>(std::floor(rf));
                    const float rv = rf - static_cast<float>(ri);
                    const float cols = 6.0f;
                    const float cf = fx * cols + ((ri % 2 == 0) ? 0.0f : 0.5f);
                    const int ci = static_cast<int>(std::floor(cf));
                    const float cv = cf - static_cast<float>(ci);
                    const float edge = std::fabs(cv - 0.5f) * 2.0f;
                    const float scallop = edge * edge * 0.16f;
                    const float tint = (hash2_f(ci % 6, ri % 8) - 0.5f) * 0.16f;
                    const float row_ao = (rv < 0.16f + scallop) ? 0.62f : (0.86f + rv * 0.26f);
                    const float seam = (cv < 0.055f || cv > 0.945f) ? 0.68f : 1.0f;
                    const float shade = clampf((row_ao * seam) + tint + grain * 0.12f, 0.38f, 1.20f);
                    if (kind == SancTexKind::RoofBlue) {
                        r = 0.16f * shade;
                        g = 0.29f * shade;
                        b = 0.49f * shade;
                    } else {
                        r = 0.58f * shade;
                        g = 0.22f * shade;
                        b = 0.15f * shade;
                    }
                } else if (kind == SancTexKind::Wood) {
                    const float planks = 5.0f;
                    const float pf = fy * planks;
                    const int pi = static_cast<int>(std::floor(pf));
                    const float pv = pf - static_cast<float>(pi);
                    const float long_grain = tile_value_noise(fx * 5.0f, fy * 40.0f, 40) - 0.5f;
                    const float ptint = (hash2_f(pi % 5, 11) - 0.5f) * 0.10f;
                    const bool seam = (pv < 0.06f || pv > 0.95f);
                    const float shade = seam ? 0.46f : (0.94f + ptint + long_grain * 0.28f + grain * 0.08f);
                    r = 0.38f * shade;
                    g = 0.25f * shade;
                    b = 0.14f * shade;
                } else { // Cobble
                    const float rows = 6.0f;
                    const float rf = fy * rows;
                    const int ri = static_cast<int>(std::floor(rf));
                    const float rv = rf - static_cast<float>(ri);
                    const float cols = 6.0f;
                    const float cf = fx * cols + ((ri % 2 == 0) ? 0.0f : 0.5f);
                    const int ci = static_cast<int>(std::floor(cf));
                    const float cv = cf - static_cast<float>(ci);
                    const float dx = (cv - 0.5f) * 2.0f;
                    const float dy = (rv - 0.5f) * 2.0f;
                    const float d = dx * dx + dy * dy;
                    if (d > 0.88f) {
                        r = 0.29f + grain * 0.06f;
                        g = 0.27f + grain * 0.06f;
                        b = 0.23f + grain * 0.06f;
                    } else {
                        const float dome = clampf(1.0f - d * 0.42f, 0.65f, 1.04f);
                        const float ctint = (hash2_f(ci % 6, ri % 6) - 0.5f) * 0.14f;
                        const float base = (0.56f + ctint + grain * 0.12f) * dome;
                        r = base * 1.05f;
                        g = base * 0.99f;
                        b = base * 0.88f;
                    }
                }

                const irr::u32 ir = static_cast<irr::u32>(clampi(static_cast<int>(r * 255.0f), 0, 255));
                const irr::u32 ig = static_cast<irr::u32>(clampi(static_cast<int>(g * 255.0f), 0, 255));
                const irr::u32 ib = static_cast<irr::u32>(clampi(static_cast<int>(b * 255.0f), 0, 255));
                dst[py * tex_size + px] = (255u << 24) | (ir << 16) | (ig << 8) | ib;
            }
        }
        img->unlock();
    }
    const bool old_mip = driver->getTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS);
    driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, true);
    irr::video::ITexture* tex = driver->addTexture(name, img);
    driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, old_mip);
    img->drop();
    return tex;
}

struct SancFrame {
    irr::core::vector3df origin;
    float cs = 1.0f;
    float sn = 0.0f;

    irr::core::vector3df to_world(float lx, float ly, float lz) const {
        return irr::core::vector3df(origin.X + lx * cs - lz * sn, origin.Y + ly, origin.Z + lx * sn + lz * cs);
    }
    irr::core::vector3df rot_vec(float lx, float ly, float lz) const {
        return irr::core::vector3df(lx * cs - lz * sn, ly, lx * sn + lz * cs);
    }
    SancFrame child(float lx, float ly, float lz, float add_ang = 0.0f) const {
        const float ac = std::cos(add_ang);
        const float as = std::sin(add_ang);
        return {to_world(lx, ly, lz), cs * ac - sn * as, sn * ac + cs * as};
    }
};

struct SancBatch {
    std::vector<irr::scene::SMeshBuffer*> buffers;
    irr::video::ITexture* tex = nullptr;
    bool unlit = false;
    bool alpha = false;
    bool two_sided = false;
    float uv_scale = 0.25f;

    ~SancBatch() {
        for (auto* b : buffers) {
            if (b) b->drop();
        }
    }

    irr::scene::SMeshBuffer* ensure_buf(size_t add_verts) {
        if (buffers.empty() || buffers.back()->Vertices.size() + add_verts > 60000) {
            auto* b = new irr::scene::SMeshBuffer();
            b->Material.Lighting = !unlit;
            b->Material.FogEnable = true;
            b->Material.BackfaceCulling = !two_sided;
            b->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
            if (tex) {
                b->Material.setTexture(0, tex);
                b->Material.setFlag(irr::video::EMF_BILINEAR_FILTER, true);
                b->Material.setFlag(irr::video::EMF_TRILINEAR_FILTER, true);
            }
            if (alpha) b->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
            buffers.push_back(b);
        }
        return buffers.back();
    }

    void add_quad(const irr::core::vector3df& p0,
                  const irr::core::vector3df& p1,
                  const irr::core::vector3df& p2,
                  const irr::core::vector3df& p3,
                  const irr::core::vector3df& nrm,
                  irr::video::SColor c0,
                  irr::video::SColor c1,
                  irr::video::SColor c2,
                  irr::video::SColor c3,
                  float u0, float v0, float u1, float v1) {
        auto* b = ensure_buf(4);
        const irr::u16 base = static_cast<irr::u16>(b->Vertices.size());
        b->Vertices.push_back(irr::video::S3DVertex(p0, nrm, c0, irr::core::vector2df(u0, v0)));
        b->Vertices.push_back(irr::video::S3DVertex(p1, nrm, c1, irr::core::vector2df(u1, v0)));
        b->Vertices.push_back(irr::video::S3DVertex(p2, nrm, c2, irr::core::vector2df(u1, v1)));
        b->Vertices.push_back(irr::video::S3DVertex(p3, nrm, c3, irr::core::vector2df(u0, v1)));
        // Left-handed clockwise outward winding
        b->Indices.push_back(base); b->Indices.push_back(base + 1); b->Indices.push_back(base + 2);
        b->Indices.push_back(base); b->Indices.push_back(base + 2); b->Indices.push_back(base + 3);
    }

    void add_tri(const irr::core::vector3df& p0,
                 const irr::core::vector3df& p1,
                 const irr::core::vector3df& p2,
                 const irr::core::vector3df& nrm,
                 irr::video::SColor c0,
                 irr::video::SColor c1,
                 irr::video::SColor c2,
                 float u0, float v0, float u1, float v1, float u2, float v2) {
        auto* b = ensure_buf(3);
        const irr::u16 base = static_cast<irr::u16>(b->Vertices.size());
        b->Vertices.push_back(irr::video::S3DVertex(p0, nrm, c0, irr::core::vector2df(u0, v0)));
        b->Vertices.push_back(irr::video::S3DVertex(p1, nrm, c1, irr::core::vector2df(u1, v1)));
        b->Vertices.push_back(irr::video::S3DVertex(p2, nrm, c2, irr::core::vector2df(u2, v2)));
        b->Indices.push_back(base); b->Indices.push_back(base + 1); b->Indices.push_back(base + 2);
    }

    void add_box(const SancFrame& fr,
                 float cx, float cy, float cz,
                 float sx, float sy, float sz,
                 irr::video::SColor col,
                 bool tile_uv = true,
                 float ao_bot = 0.78f,
                 float ao_top = 1.0f) {
        const float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
        const auto shade_c = [&](float k) {
            return irr::video::SColor(col.getAlpha(),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getRed() * k), 0, 255)),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getGreen() * k), 0, 255)),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getBlue() * k), 0, 255)));
        };
        const irr::video::SColor cb = shade_c(ao_bot);
        const irr::video::SColor ct = shade_c(ao_top);

        const irr::core::vector3df p000 = fr.to_world(cx - hx, cy - hy, cz - hz);
        const irr::core::vector3df p100 = fr.to_world(cx + hx, cy - hy, cz - hz);
        const irr::core::vector3df p110 = fr.to_world(cx + hx, cy + hy, cz - hz);
        const irr::core::vector3df p010 = fr.to_world(cx - hx, cy + hy, cz - hz);
        const irr::core::vector3df p001 = fr.to_world(cx - hx, cy - hy, cz + hz);
        const irr::core::vector3df p101 = fr.to_world(cx + hx, cy - hy, cz + hz);
        const irr::core::vector3df p111 = fr.to_world(cx + hx, cy + hy, cz + hz);
        const irr::core::vector3df p011 = fr.to_world(cx - hx, cy + hy, cz + hz);

        const float ux = tile_uv ? sx * uv_scale : 1.0f;
        const float uy = tile_uv ? sy * uv_scale : 1.0f;
        const float uz = tile_uv ? sz * uv_scale : 1.0f;

        // +X face
        add_quad(p110, p111, p101, p100, fr.rot_vec(1, 0, 0), ct, ct, cb, cb, 0, 0, uz, uy);
        // -X face
        add_quad(p011, p010, p000, p001, fr.rot_vec(-1, 0, 0), ct, ct, cb, cb, 0, 0, uz, uy);
        // +Z face
        add_quad(p111, p011, p001, p101, fr.rot_vec(0, 0, 1), ct, ct, cb, cb, 0, 0, ux, uy);
        // -Z face
        add_quad(p010, p110, p100, p000, fr.rot_vec(0, 0, -1), ct, ct, cb, cb, 0, 0, ux, uy);
        // +Y top
        add_quad(p011, p111, p110, p010, irr::core::vector3df(0, 1, 0), ct, ct, ct, ct, 0, 0, ux, uz);
        // -Y bottom (skipped if thin/ground? kept for clean silhouettes on overhangs)
        add_quad(p000, p100, p101, p001, irr::core::vector3df(0, -1, 0), cb, cb, cb, cb, 0, 0, ux, uz);
    }

    // Gabled roof along local Z (ridge runs along Z, slopes down toward +X and -X)
    void add_gable_roof(const SancFrame& fr,
                        float cx, float base_y, float cz,
                        float width_x, float height_y, float length_z,
                        irr::video::SColor col,
                        SancBatch* gable_wall = nullptr,
                        irr::video::SColor gable_col = irr::video::SColor(255, 220, 210, 190)) {
        const float hx = width_x * 0.5f;
        const float hz = length_z * 0.5f;
        const float eave_over = 0.55f;
        const float ridge_over = 0.45f;
        const float slope_len = std::sqrt((hx + eave_over) * (hx + eave_over) + height_y * height_y);
        const float eave_drop = height_y * (eave_over / std::max(0.1f, hx));

        const irr::core::vector3df r0 = fr.to_world(cx, base_y + height_y, cz - hz - ridge_over);
        const irr::core::vector3df r1 = fr.to_world(cx, base_y + height_y, cz + hz + ridge_over);
        const irr::core::vector3df l0 = fr.to_world(cx - hx - eave_over, base_y - eave_drop, cz - hz - ridge_over);
        const irr::core::vector3df l1 = fr.to_world(cx - hx - eave_over, base_y - eave_drop, cz + hz + ridge_over);
        const irr::core::vector3df q0 = fr.to_world(cx + hx + eave_over, base_y - eave_drop, cz - hz - ridge_over);
        const irr::core::vector3df q1 = fr.to_world(cx + hx + eave_over, base_y - eave_drop, cz + hz + ridge_over);

        const float nl_x = -height_y / slope_len;
        const float nl_y = (hx + eave_over) / slope_len;
        const irr::core::vector3df n_left = fr.rot_vec(nl_x, nl_y, 0);
        const irr::core::vector3df n_right = fr.rot_vec(-nl_x, nl_y, 0);

        const auto shade_c = [&](float k) {
            return irr::video::SColor(col.getAlpha(),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getRed() * k), 0, 255)),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getGreen() * k), 0, 255)),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getBlue() * k), 0, 255)));
        };
        const irr::video::SColor c_top = shade_c(1.04f);
        const irr::video::SColor c_eave = shade_c(0.76f);
        const float u_len = (length_z + ridge_over * 2.0f) * uv_scale;
        const float v_slp = slope_len * uv_scale;

        add_quad(r1, r0, l0, l1, n_left, c_top, c_top, c_eave, c_eave, 0, 0, u_len, v_slp);
        add_quad(r0, r1, q1, q0, n_right, c_top, c_top, c_eave, c_eave, 0, 0, u_len, v_slp);
        // Underside eaves so looking up looks solid
        add_quad(l1, l0, r0, r1, fr.rot_vec(-nl_x, -nl_y, 0), c_eave, c_eave, c_eave, c_eave, 0, 0, u_len, v_slp);
        add_quad(q0, q1, r1, r0, fr.rot_vec(nl_x, -nl_y, 0), c_eave, c_eave, c_eave, c_eave, 0, 0, u_len, v_slp);

        if (gable_wall) {
            const irr::core::vector3df gw_l0 = fr.to_world(cx - hx, base_y, cz - hz);
            const irr::core::vector3df gw_q0 = fr.to_world(cx + hx, base_y, cz - hz);
            const irr::core::vector3df gw_r0 = fr.to_world(cx, base_y + height_y, cz - hz);
            const irr::core::vector3df gw_l1 = fr.to_world(cx - hx, base_y, cz + hz);
            const irr::core::vector3df gw_q1 = fr.to_world(cx + hx, base_y, cz + hz);
            const irr::core::vector3df gw_r1 = fr.to_world(cx, base_y + height_y, cz + hz);
            gable_wall->add_tri(gw_l0, gw_r0, gw_q0, fr.rot_vec(0, 0, -1), gable_col, gable_col, gable_col, 0, 1, 0.5f, 0, 1, 1);
            gable_wall->add_tri(gw_q1, gw_r1, gw_l1, fr.rot_vec(0, 0, 1), gable_col, gable_col, gable_col, 0, 1, 0.5f, 0, 1, 1);
        }
    }

    // Tapered cylinder / cone tower shaft or roof
    void add_cyl(const SancFrame& fr,
                 float cx, float cy_bot, float cz,
                 float r_bot, float r_top, float height,
                 int segs,
                 irr::video::SColor col,
                 bool cap_top = true,
                 bool cap_bot = false,
                 float ao_bot = 0.78f,
                 float ao_top = 1.02f,
                 float yaw_offset = 0.0f) {
        const auto shade_c = [&](float k) {
            return irr::video::SColor(col.getAlpha(),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getRed() * k), 0, 255)),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getGreen() * k), 0, 255)),
                static_cast<irr::u32>(clampi(static_cast<int>(col.getBlue() * k), 0, 255)));
        };
        const irr::video::SColor cb = shade_c(ao_bot);
        const irr::video::SColor ct = shade_c(ao_top);
        const float circum = PI_F * (r_bot + r_top);
        const float slope = (r_bot - r_top) / std::max(0.1f, height);
        const float ny_raw = slope;
        const float n_len = std::sqrt(1.0f + ny_raw * ny_raw);
        const float cap_top_uv = std::max(0.25f, r_top * uv_scale);
        const float cap_bot_uv = std::max(0.25f, r_bot * uv_scale);

        for (int i = 0; i < segs; ++i) {
            const float a0 = yaw_offset + (static_cast<float>(i) / static_cast<float>(segs)) * TAU_F;
            const float a1 = yaw_offset + (static_cast<float>(i + 1) / static_cast<float>(segs)) * TAU_F;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            const float u0 = (static_cast<float>(i) / static_cast<float>(segs)) * circum * uv_scale;
            const float u1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * circum * uv_scale;
            const float v1 = height * uv_scale;

            const irr::core::vector3df p_b0 = fr.to_world(cx + c0 * r_bot, cy_bot, cz + s0 * r_bot);
            const irr::core::vector3df p_b1 = fr.to_world(cx + c1 * r_bot, cy_bot, cz + s1 * r_bot);
            const irr::core::vector3df p_t0 = fr.to_world(cx + c0 * r_top, cy_bot + height, cz + s0 * r_top);
            const irr::core::vector3df p_t1 = fr.to_world(cx + c1 * r_top, cy_bot + height, cz + s1 * r_top);
            const float am = 0.5f * (a0 + a1);
            const irr::core::vector3df nrm = fr.rot_vec(std::cos(am) / n_len, ny_raw / n_len, std::sin(am) / n_len);

            // Outward left-handed clockwise winding
            add_quad(p_t0, p_t1, p_b1, p_b0, nrm, ct, ct, cb, cb, u0, 0, u1, v1);

            if (cap_top && r_top > 0.02f) {
                add_tri(fr.to_world(cx, cy_bot + height, cz), p_t1, p_t0, irr::core::vector3df(0, 1, 0),
                        ct, ct, ct, 0.5f, 0.5f, 0.5f + c1 * cap_top_uv, 0.5f + s1 * cap_top_uv,
                        0.5f + c0 * cap_top_uv, 0.5f + s0 * cap_top_uv);
            }
            if (cap_bot && r_bot > 0.02f) {
                add_tri(fr.to_world(cx, cy_bot, cz), p_b0, p_b1, irr::core::vector3df(0, -1, 0),
                        cb, cb, cb, 0.5f, 0.5f, 0.5f + c0 * cap_bot_uv, 0.5f + s0 * cap_bot_uv,
                        0.5f + c1 * cap_bot_uv, 0.5f + s1 * cap_bot_uv);
            }
        }
    }

    void add_annulus(const SancFrame& fr,
                     float r_in, float r_out, float y,
                     int segs,
                     irr::video::SColor col) {
        const irr::core::vector3df up(0, 1, 0);
        for (int i = 0; i < segs; ++i) {
            const float a0 = (static_cast<float>(i) / static_cast<float>(segs)) * TAU_F;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * TAU_F;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            const irr::core::vector3df p_i0 = fr.to_world(c0 * r_in, y, s0 * r_in);
            const irr::core::vector3df p_i1 = fr.to_world(c1 * r_in, y, s1 * r_in);
            const irr::core::vector3df p_o0 = fr.to_world(c0 * r_out, y, s0 * r_out);
            const irr::core::vector3df p_o1 = fr.to_world(c1 * r_out, y, s1 * r_out);
            // Seamless world-planar UVs and upward left-handed clockwise winding (+Y)
            auto* b = ensure_buf(4);
            const irr::u16 base = static_cast<irr::u16>(b->Vertices.size());
            b->Vertices.push_back(irr::video::S3DVertex(p_i0, up, col, irr::core::vector2df(p_i0.X * uv_scale, p_i0.Z * uv_scale)));
            b->Vertices.push_back(irr::video::S3DVertex(p_i1, up, col, irr::core::vector2df(p_i1.X * uv_scale, p_i1.Z * uv_scale)));
            b->Vertices.push_back(irr::video::S3DVertex(p_o1, up, col, irr::core::vector2df(p_o1.X * uv_scale, p_o1.Z * uv_scale)));
            b->Vertices.push_back(irr::video::S3DVertex(p_o0, up, col, irr::core::vector2df(p_o0.X * uv_scale, p_o0.Z * uv_scale)));
            b->Indices.push_back(base); b->Indices.push_back(base + 1); b->Indices.push_back(base + 2);
            b->Indices.push_back(base); b->Indices.push_back(base + 2); b->Indices.push_back(base + 3);
        }
    }

    void flush(irr::scene::ISceneManager* smgr) {
        if (!smgr) return;
        for (auto* b : buffers) {
            if (!b || b->Vertices.empty()) continue;
            b->recalculateBoundingBox();
            auto* m = new irr::scene::SMesh();
            m->addMeshBuffer(b);
            m->recalculateBoundingBox();
            m->setHardwareMappingHint(irr::scene::EHM_STATIC);
            if (auto* n = smgr->addMeshSceneNode(m)) {
                n->setAutomaticCulling(irr::scene::EAC_BOX);
            }
            m->drop();
        }
    }
};

} // namespace

void GameWorld::create_sanctuary() {
    if (!m_smgr || !m_driver) return;
    m_box_colliders.clear();

    const float sg = WorldData::get_terrain_height(0.0f, 0.0f);
    const SancFrame world_fr{{0.0f, sg, 0.0f}, 1.0f, 0.0f};

    auto push_col = [&](float cx, float cz, float cr) {
        const uint32_t cid = static_cast<uint32_t>(m_colliders.size());
        m_colliders.push_back({cx, cz, cr});
        m_collider_grid[cell_key(cx, cz, 16.0f)].push_back(cid);
    };
    auto push_obb = [&](float cx, float cz, float hx, float hz, float ang) {
        m_box_colliders.push_back({cx, cz, hx, hz, std::cos(ang), std::sin(ang)});
    };
    auto push_local_obb = [&](const SancFrame& fr, float lx, float lz, float hx, float hz, float local_ang = 0.0f) {
        const irr::core::vector3df wp = fr.to_world(lx, 0.0f, lz);
        const float ac = std::cos(local_ang);
        const float as = std::sin(local_ang);
        m_box_colliders.push_back({wp.X, wp.Z, hx, hz, fr.cs * ac - fr.sn * as, fr.sn * ac + fr.cs * as});
    };

    // Lightweight handcrafted WoW-style procedural textures (shared across all batched geometry)
    irr::video::ITexture* tex_stone = make_sanctuary_texture(m_driver, "sanc_stone", SancTexKind::Stone, 256);
    irr::video::ITexture* tex_plaster = make_sanctuary_texture(m_driver, "sanc_plaster", SancTexKind::Plaster, 256);
    irr::video::ITexture* tex_rblue = make_sanctuary_texture(m_driver, "sanc_roof_blue", SancTexKind::RoofBlue, 256);
    irr::video::ITexture* tex_rred = make_sanctuary_texture(m_driver, "sanc_roof_red", SancTexKind::RoofRed, 256);
    irr::video::ITexture* tex_wood = make_sanctuary_texture(m_driver, "sanc_wood", SancTexKind::Wood, 256);
    irr::video::ITexture* tex_cobble = make_sanctuary_texture(m_driver, "sanc_cobble", SancTexKind::Cobble, 256);

    SancBatch b_stone;   b_stone.tex = tex_stone;     b_stone.uv_scale = 0.24f;
    SancBatch b_plaster; b_plaster.tex = tex_plaster; b_plaster.uv_scale = 0.26f;
    SancBatch b_rblue;   b_rblue.tex = tex_rblue;     b_rblue.uv_scale = 0.24f;
    SancBatch b_rred;    b_rred.tex = tex_rred;       b_rred.uv_scale = 0.24f;
    SancBatch b_wood;    b_wood.tex = tex_wood;       b_wood.uv_scale = 0.32f;
    SancBatch b_cobble;  b_cobble.tex = tex_cobble;   b_cobble.uv_scale = 0.14f;
    SancBatch b_trim;    b_trim.uv_scale = 0.5f;
    SancBatch b_glow;    b_glow.unlit = true;         b_glow.alpha = true;
    SancBatch b_cloth;   b_cloth.two_sided = true;

    const irr::video::SColor c_white(255, 255, 255, 255);
    const irr::video::SColor c_stone_hi = color_f(0.95f, 0.92f, 0.86f);
    const irr::video::SColor c_stone_dk = color_f(0.76f, 0.75f, 0.74f);
    const irr::video::SColor c_trim = color_f(0.74f, 0.68f, 0.56f);
    const irr::video::SColor c_iron = color_f(0.24f, 0.26f, 0.30f);
    const irr::video::SColor c_gold = color_f(0.92f, 0.72f, 0.28f);
    const irr::video::SColor c_wood_dk = color_f(0.68f, 0.60f, 0.54f);
    const irr::video::SColor c_hay = color_f(0.84f, 0.70f, 0.32f);
    const irr::video::SColor c_warm = color_f(1.00f, 0.82f, 0.38f, 240.0f / 255.0f);
    const irr::video::SColor c_ember = color_f(1.00f, 0.44f, 0.12f, 245.0f / 255.0f);
    const irr::video::SColor c_cyan = color_f(0.20f, 0.86f, 0.80f, 220.0f / 255.0f);
    const irr::video::SColor c_water = color_f(0.22f, 0.64f, 0.82f, 225.0f / 255.0f);
    const irr::video::SColor c_banner_blue = color_f(0.16f, 0.32f, 0.62f);
    const irr::video::SColor c_banner_red = color_f(0.66f, 0.20f, 0.18f);
    const irr::video::SColor c_banner_teal = color_f(0.14f, 0.48f, 0.50f);
    const irr::video::SColor c_soil = color_f(0.26f, 0.20f, 0.13f);
    const irr::video::SColor c_parch = color_f(0.90f, 0.84f, 0.66f);

    // -------------------------------------------------------------------------
    // 1. Settlement Ground: Lush Green Outer Meadow + Warm Cobbled Square & Roads
    // -------------------------------------------------------------------------
    {
        // Base grassy courtyard floor inside SAFE_ZONE_RADIUS
        irr::scene::IMesh* lawn_m = create_cylinder_mesh(SAFE_ZONE_RADIUS, SAFE_ZONE_RADIUS + 0.8f, 0.14f, 64,
                                                         color_f(0.32f, 0.50f, 0.22f), false);
        if (m_detail_tex) lawn_m->getMeshBuffer(0)->getMaterial().setTexture(0, m_detail_tex);
        if (auto* ln = m_smgr->addMeshSceneNode(lawn_m)) {
            ln->setPosition(irr::core::vector3df(0.0f, sg - 0.04f, 0.0f)); // top at +0.03f
        }
        lawn_m->drop();

        // Central cobbled plaza circle (r = 16.5m) + ring road (r = 18.0..23.5m)
        b_cobble.add_cyl(world_fr, 0.0f, -0.02f, 0.0f, 16.5f, 16.5f, 0.065f, 36, color_f(0.96f, 0.92f, 0.84f), true, false, 1.0f, 1.0f);
        b_cobble.add_annulus(world_fr, 17.5f, 23.8f, 0.052f, 48, color_f(0.92f, 0.88f, 0.80f));
        b_stone.add_annulus(world_fr, 16.3f, 17.6f, 0.062f, 48, c_stone_hi);
        b_stone.add_annulus(world_fr, 23.6f, 24.4f, 0.060f, 48, c_stone_hi);

        // Central octagonal raised Necromancer dais + glowing ward ring
        b_stone.add_cyl(world_fr, 0.0f, 0.0f, 0.0f, 6.2f, 5.5f, 0.14f, 16, c_stone_hi, true, false, 0.88f, 1.02f);
        b_cobble.add_cyl(world_fr, 0.0f, 0.02f, 0.0f, 5.1f, 5.1f, 0.135f, 16, c_white, true, false, 1.0f, 1.0f);
        irr::scene::IMesh* drm = create_torus_mesh(5.15f, 5.42f, 40, 6, c_cyan, true);
        m_dais_ring = m_smgr->addMeshSceneNode(drm);
        drm->drop();
        if (m_dais_ring) {
            m_dais_ring->setPosition(irr::core::vector3df(0.0f, sg + 0.165f, 0.0f));
            m_dais_ring->setScale(irr::core::vector3df(1.0f, 0.22f, 1.0f));
        }

        // Subtle outer sanctuary cyan rune ring just outside the curtain wall
        irr::scene::IMesh* outer_rm = create_torus_mesh(SAFE_ZONE_RADIUS - 0.35f, SAFE_ZONE_RADIUS, 72, 6, c_cyan, true);
        if (auto* rn = m_smgr->addMeshSceneNode(outer_rm)) {
            rn->setPosition(irr::core::vector3df(0.0f, sg + 0.10f, 0.0f));
            rn->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
        }
        outer_rm->drop();

        // 4 Wide Cardinal Paved Roads (leading seamlessly through the 4 half-open gatehouses)
        for (int k = 0; k < 4; ++k) {
            const float ang = static_cast<float>(k) * PI_F * 0.5f;
            const SancFrame rfr = world_fr.child(std::cos(ang) * 51.0f, 0.0f, std::sin(ang) * 51.0f, ang);
            b_cobble.add_box(rfr, 0.0f, 0.026f, 0.0f, 70.0f, 0.055f, 8.8f, color_f(0.95f, 0.90f, 0.82f), true, 1.0f, 1.0f);
            b_stone.add_box(rfr, 0.0f, 0.036f, -4.65f, 70.0f, 0.08f, 0.55f, c_stone_hi, true, 0.90f, 1.02f);
            b_stone.add_box(rfr, 0.0f, 0.036f,  4.65f, 70.0f, 0.08f, 0.55f, c_stone_hi, true, 0.90f, 1.02f);
        }

        // Cobble aprons around Stable yard, Tavern porch, Forge yard & Angler nook (top at +0.044m, cleanly below NPC/mount rings)
        b_cobble.add_box(world_fr, 13.8f, 0.022f, 55.5f, 17.5f, 0.044f, 16.5f, color_f(0.92f, 0.86f, 0.74f), true, 1.0f, 1.0f);
        b_cobble.add_box(world_fr.child(-26.5f, 0.0f, 27.5f, 2.34f), 0.0f, 0.022f, 0.0f, 13.0f, 0.044f, 16.0f, color_f(0.94f, 0.88f, 0.78f), true, 1.0f, 1.0f);
        b_cobble.add_box(world_fr.child(-24.0f, 0.0f, -24.5f, -2.35f), 0.0f, 0.022f, 0.0f, 12.5f, 0.044f, 13.5f, color_f(0.86f, 0.82f, 0.76f), true, 1.0f, 1.0f);
        b_cobble.add_box(world_fr.child(24.5f, 0.0f, -23.5f, -0.78f), 0.0f, 0.022f, 0.0f, 11.5f, 0.044f, 12.0f, color_f(0.90f, 0.88f, 0.80f), true, 1.0f, 1.0f);
    }

    // Small helper lambdas for reusable props (lantern, brazier, crate, barrel, bench)
    auto add_lantern_post = [&](float x, float z, bool collide) {
        const SancFrame fr = world_fr.child(x, 0.0f, z, 0.0f);
        b_stone.add_cyl(fr, 0.0f, 0.0f, 0.0f, 0.34f, 0.24f, 0.52f, 6, c_stone_hi);
        b_wood.add_cyl(fr, 0.0f, 0.48f, 0.0f, 0.12f, 0.09f, 3.65f, 6, c_wood_dk);
        b_trim.add_box(fr, 0.32f, 3.92f, 0.0f, 0.76f, 0.09f, 0.09f, c_iron, false);
        b_trim.add_box(fr, 0.62f, 3.74f, 0.0f, 0.34f, 0.09f, 0.34f, c_iron, false);
        b_glow.add_box(fr, 0.62f, 3.48f, 0.0f, 0.24f, 0.42f, 0.24f, c_warm, false, 1.0f, 1.0f);
        b_trim.add_box(fr, 0.62f, 3.24f, 0.0f, 0.30f, 0.08f, 0.30f, c_iron, false);
        if (collide) push_col(x, z, 0.38f);
    };
    auto add_brazier = [&](const SancFrame& fr, float lx, float lz) {
        b_stone.add_cyl(fr, lx, 0.0f, lz, 0.62f, 0.44f, 1.15f, 8, c_stone_hi);
        b_trim.add_cyl(fr, lx, 1.12f, lz, 0.36f, 0.58f, 0.38f, 8, c_iron);
        b_glow.add_cyl(fr, lx, 1.46f, lz, 0.40f, 0.08f, 0.68f, 6, c_ember, false, false, 1.0f, 1.0f);
        const irr::core::vector3df wp = fr.to_world(lx, 0.0f, lz);
        push_col(wp.X, wp.Z, 0.64f);
    };
    auto add_barrel = [&](const SancFrame& fr, float lx, float lz, float scale = 1.0f) {
        b_wood.add_cyl(fr, lx, 0.0f, lz, 0.34f * scale, 0.34f * scale, 0.92f * scale, 8, c_white);
        b_trim.add_cyl(fr, lx, 0.16f * scale, lz, 0.36f * scale, 0.36f * scale, 0.08f * scale, 8, c_iron, false);
        b_trim.add_cyl(fr, lx, 0.68f * scale, lz, 0.36f * scale, 0.36f * scale, 0.08f * scale, 8, c_iron, false);
        const irr::core::vector3df wp = fr.to_world(lx, 0.0f, lz);
        push_col(wp.X, wp.Z, 0.38f * scale);
    };
    auto add_crate = [&](const SancFrame& fr, float lx, float lz, float sx, float sy, float sz, float rot = 0.0f) {
        const SancFrame cf = fr.child(lx, 0.0f, lz, rot);
        b_wood.add_box(cf, 0.0f, sy * 0.5f, 0.0f, sx, sy, sz, c_white);
        b_trim.add_box(cf, 0.0f, sy * 0.5f, 0.0f, sx + 0.05f, 0.09f, sz + 0.05f, c_wood_dk, false);
        push_local_obb(cf, 0.0f, 0.0f, sx * 0.5f, sz * 0.5f, 0.0f);
    };
    auto add_bench = [&](const SancFrame& fr, float lx, float lz, float rot = 0.0f) {
        const SancFrame bf = fr.child(lx, 0.0f, lz, rot);
        b_wood.add_box(bf, 0.0f, 0.48f, 0.0f, 0.58f, 0.10f, 2.35f, c_white);
        b_stone.add_box(bf, 0.0f, 0.24f, -0.92f, 0.46f, 0.48f, 0.24f, c_stone_hi);
        b_stone.add_box(bf, 0.0f, 0.24f,  0.92f, 0.46f, 0.48f, 0.24f, c_stone_hi);
        push_local_obb(bf, 0.0f, 0.0f, 0.32f, 1.22f, 0.0f);
    };
    auto add_fence_seg = [&](const SancFrame& fr, float x0, float z0, float x1, float z1) {
        const float dx = x1 - x0, dz = z1 - z0;
        const float len = std::sqrt(dx * dx + dz * dz);
        const float ang = std::atan2(dz, dx);
        const SancFrame ff = fr.child((x0 + x1) * 0.5f, 0.0f, (z0 + z1) * 0.5f, ang);
        b_wood.add_box(ff, 0.0f, 0.92f, 0.0f, len, 0.12f, 0.10f, c_wood_dk);
        b_wood.add_box(ff, 0.0f, 0.48f, 0.0f, len, 0.12f, 0.10f, c_wood_dk);
        b_wood.add_box(ff, -len * 0.5f, 0.58f, 0.0f, 0.18f, 1.16f, 0.18f, c_wood_dk);
        b_wood.add_box(ff,  len * 0.5f, 0.58f, 0.0f, 0.18f, 1.16f, 0.18f, c_wood_dk);
        push_local_obb(ff, 0.0f, 0.0f, len * 0.5f, 0.18f, 0.0f);
    };
    auto add_hanging_banner = [&](const SancFrame& fr, float lx, float ly, float lz, irr::video::SColor col) {
        b_trim.add_box(fr, lx, ly + 1.55f, lz, 0.16f, 0.12f, 1.55f, c_gold, false);
        b_cloth.add_box(fr, lx, ly + 0.35f, lz, 0.06f, 2.35f, 1.25f, col, false, 0.78f, 1.05f);
        b_trim.add_box(fr, lx + 0.02f, ly - 0.85f, lz, 0.08f, 0.16f, 1.32f, c_gold, false);
    };
    auto add_window_glow = [&](const SancFrame& fr, float lx, float ly, float lz, float w_z, float h_y, bool face_x) {
        if (face_x) {
            b_trim.add_box(fr, lx, ly, lz, 0.18f, h_y + 0.24f, w_z + 0.24f, c_wood_dk, false);
            b_glow.add_box(fr, lx + (lx >= 0.0f ? 0.06f : -0.06f), ly, lz, 0.12f, h_y, w_z, c_warm, false, 1.0f, 1.0f);
            b_trim.add_box(fr, lx + (lx >= 0.0f ? 0.10f : -0.10f), ly, lz, 0.08f, 0.09f, w_z, c_iron, false);
            b_trim.add_box(fr, lx + (lx >= 0.0f ? 0.10f : -0.10f), ly, lz, 0.08f, h_y, 0.09f, c_iron, false);
        } else {
            b_trim.add_box(fr, lx, ly, lz, w_z + 0.24f, h_y + 0.24f, 0.18f, c_wood_dk, false);
            b_glow.add_box(fr, lx, ly, lz + (lz >= 0.0f ? 0.06f : -0.06f), w_z, h_y, 0.12f, c_warm, false, 1.0f, 1.0f);
            b_trim.add_box(fr, lx, ly, lz + (lz >= 0.0f ? 0.10f : -0.10f), w_z, 0.09f, 0.08f, c_iron, false);
            b_trim.add_box(fr, lx, ly, lz + (lz >= 0.0f ? 0.10f : -0.10f), 0.09f, h_y, 0.08f, c_iron, false);
        }
    };

    // -------------------------------------------------------------------------
    // 2. Fortified WoW-Style Perimeter Curtain Walls, Bastion Towers & Half-Open Gates
    // -------------------------------------------------------------------------
    const float wall_r = SAFE_ZONE_RADIUS - 4.5f; // 81.5m
    const float gate_r = SAFE_ZONE_RADIUS - 4.8f; // 81.2m

    // 4 Grand Cardinal Gatehouses with wide 10m passages & half-open heavy double gates!
    for (int k = 0; k < 4; ++k) {
        const float ang = static_cast<float>(k) * PI_F * 0.5f;
        const SancFrame gf = world_fr.child(std::cos(ang) * gate_r, 0.0f, std::sin(ang) * gate_r, ang);

        for (int s = -1; s <= 1; s += 2) {
            const float oz = static_cast<float>(s) * 7.2f;
            // Flared stone batter plinth + main bastion tower shaft + upper timber hoarding
            b_stone.add_box(gf, 0.0f, 1.15f, oz, 6.2f, 2.5f, 5.8f, c_stone_dk, true, 0.72f, 0.96f);
            b_stone.add_box(gf, 0.0f, 5.4f, oz, 5.2f, 6.4f, 4.9f, c_stone_hi, true, 0.84f, 1.02f);
            b_stone.add_box(gf, 0.0f, 8.85f, oz, 5.8f, 0.75f, 5.5f, c_trim, true, 0.84f, 1.04f);
            b_plaster.add_box(gf, 0.0f, 10.65f, oz, 5.6f, 2.95f, 5.3f, c_white, false, 0.86f, 1.02f);
            b_wood.add_box(gf, 0.0f, 12.25f, oz, 6.2f, 0.45f, 5.9f, c_wood_dk);
            // Steep royal-blue pyramidal roof aligned to square tower walls + golden finial
            b_rblue.add_cyl(gf, 0.0f, 12.45f, oz, 4.45f, 0.10f, 4.8f, 4, c_white, false, false, 0.78f, 1.06f, PI_F * 0.25f);
            b_trim.add_cyl(gf, 0.0f, 17.0f, oz, 0.28f, 0.06f, 1.15f, 6, c_gold);
            // Glowing tower watch windows
            add_window_glow(gf, -2.85f, 10.7f, oz, 0.95f, 1.15f, true);
            add_window_glow(gf,  2.85f, 10.7f, oz, 0.95f, 1.15f, true);
            // Banners & braziers flanking the road (outside the 10m clear lane!)
            add_hanging_banner(gf, -2.82f, 6.2f, oz - static_cast<float>(s) * 0.2f, c_banner_blue);
            add_hanging_banner(gf,  2.82f, 6.2f, oz - static_cast<float>(s) * 0.2f, c_banner_blue);
            add_brazier(gf, -4.4f, static_cast<float>(s) * 5.2f);
            add_brazier(gf,  4.4f, static_cast<float>(s) * 5.2f);

            // Exact bastion tower collider (leaves 9.6m wide clear roadway between piers!)
            push_local_obb(gf, 0.0f, oz, 3.0f, 2.75f);

            // Half-open massive iron-bound timber gate leaf! Hinged at inner pier, swung 64° inward (~5.3m clear opening)
            const float hinge_x = -1.6f;
            const float hinge_z = static_cast<float>(s) * 4.65f;
            const float swing = (s > 0 ? -1.0f : 1.0f) * (64.0f * PI_F / 180.0f);
            // Leaf extends along local +Z (from s=-1) or -Z (from s=+1) into the doorway when swing=0
            const float dir_z = -static_cast<float>(s);
            const SancFrame hf = gf.child(hinge_x, 0.0f, hinge_z, swing);
            const float leaf_w = 4.6f;
            const float leaf_h = 5.9f;
            const float mid_z = dir_z * (leaf_w * 0.5f);
            b_wood.add_box(hf, 0.0f, leaf_h * 0.5f, mid_z, 0.40f, leaf_h, leaf_w, c_wood_dk, true, 0.78f, 1.02f);
            // Forged iron straps & hinge bars
            for (float sy_h : {1.15f, 3.0f, 4.85f}) {
                b_trim.add_box(hf, 0.0f, sy_h, mid_z, 0.48f, 0.22f, leaf_w - 0.15f, c_iron, false);
            }
            // Vertical outer edge brace
            b_trim.add_box(hf, 0.0f, leaf_h * 0.5f, dir_z * (leaf_w - 0.15f), 0.50f, leaf_h + 0.08f, 0.28f, c_iron, false);
            // Accurate thin collision box for each half-open gate leaf!
            push_local_obb(hf, 0.0f, mid_z, 0.30f, leaf_w * 0.5f);
        }

        // High arched overhead bridge & crenellations (plenty of clearance for horses & low flight!)
        b_stone.add_box(gf, 0.0f, 8.6f, 0.0f, 4.2f, 2.3f, 11.4f, c_stone_hi, true, 0.80f, 1.02f);
        b_stone.add_box(gf, 0.0f, 9.95f, 0.0f, 4.7f, 0.55f, 11.8f, c_trim, true, 0.86f, 1.04f);
        // Raised portcullis iron bar teeth tucked beneath the lintel
        for (int pt = -3; pt <= 3; ++pt) {
            b_trim.add_box(gf, 0.0f, 7.25f, static_cast<float>(pt) * 1.1f, 0.18f, 0.78f, 0.18f, c_iron, false);
        }
        // Overhead battlements
        for (int m = -3; m <= 3; ++m) {
            const float mz = static_cast<float>(m) * 1.48f;
            b_stone.add_box(gf, -1.95f, 10.65f, mz, 0.65f, 0.92f, 0.92f, c_stone_hi);
            b_stone.add_box(gf,  1.95f, 10.65f, mz, 0.65f, 0.92f, 0.92f, c_stone_hi);
        }
    }

    // Perimeter circular curtain wall segments (52 low-poly segments forming a crisp smooth ring)
    const int wall_segs = 52;
    const float seg_chord = TAU_F * wall_r / static_cast<float>(wall_segs) + 0.55f;
    for (int i = 0; i < wall_segs; ++i) {
        const float ang = (static_cast<float>(i) + 0.5f) / static_cast<float>(wall_segs) * TAU_F;
        if (WorldData::get_cardinal_road_factor(ang, 0.125f) > 0.10f) continue; // Keep all 4 gates cleanly open!
        const float wx = std::cos(ang) * wall_r;
        const float wz = std::sin(ang) * wall_r;
        const SancFrame wf = world_fr.child(wx, 0.0f, wz, ang);

        // Flared stone plinth base + main masonry wall + overhanging timber walkway + crenellations
        b_stone.add_box(wf, 0.0f, 0.75f, 0.0f, 3.35f, 1.75f, seg_chord, c_stone_dk, true, 0.72f, 0.95f);
        b_stone.add_box(wf, 0.0f, 3.85f, 0.0f, 2.55f, 4.7f, seg_chord, c_stone_hi, true, 0.84f, 1.02f);
        b_wood.add_box(wf, -0.35f, 6.28f, 0.0f, 3.55f, 0.42f, seg_chord + 0.12f, c_wood_dk);
        b_stone.add_box(wf, 1.05f, 6.72f, 0.0f, 0.68f, 0.68f, seg_chord, c_stone_hi);
        // Exterior & interior buttress pilaster + merlons
        if (i % 2 == 0) {
            b_stone.add_box(wf, -1.48f, 3.0f, 0.0f, 0.75f, 5.8f, 1.15f, c_stone_dk, true, 0.78f, 1.0f);
            b_stone.add_box(wf,  1.42f, 3.0f, 0.0f, 0.75f, 5.8f, 1.15f, c_stone_dk, true, 0.78f, 1.0f);
        }
        b_stone.add_box(wf, 1.05f, 7.50f, -seg_chord * 0.28f, 0.72f, 0.96f, 1.25f, c_stone_hi);
        b_stone.add_box(wf, 1.05f, 7.50f,  seg_chord * 0.28f, 0.72f, 0.96f, 1.25f, c_stone_hi);
        // Exact curved-wall OBB collider matching wall thickness & chord!
        push_obb(wx, wz, 1.55f, seg_chord * 0.50f, ang);
    }

    // 12 Grand Round Bastion Watchtowers around the circular curtain wall (clear of gates)
    for (int i = 0; i < 16; ++i) {
        const float ang = (static_cast<float>(i) + 0.5f) / 16.0f * TAU_F;
        if (WorldData::get_cardinal_road_factor(ang, 0.16f) > 0.12f) continue;
        const float px = std::cos(ang) * wall_r;
        const float pz = std::sin(ang) * wall_r;
        const SancFrame tf = world_fr.child(px, 0.0f, pz, ang);

        b_stone.add_cyl(tf, 0.0f, -0.1f, 0.0f, 4.15f, 3.45f, 2.3f, 10, c_stone_dk, false, false, 0.70f, 0.96f);
        b_stone.add_cyl(tf, 0.0f, 2.1f, 0.0f, 3.35f, 3.10f, 7.8f, 10, c_stone_hi, false, false, 0.85f, 1.02f);
        b_wood.add_cyl(tf, 0.0f, 9.75f, 0.0f, 3.45f, 3.78f, 0.65f, 10, c_wood_dk, true, true);
        b_plaster.add_cyl(tf, 0.0f, 10.35f, 0.0f, 3.55f, 3.55f, 2.55f, 10, c_white, false, false, 0.88f, 1.02f);
        b_rblue.add_cyl(tf, 0.0f, 12.8f, 0.0f, 4.55f, 0.12f, 4.9f, 10, c_white, false, false, 0.76f, 1.06f);
        b_trim.add_cyl(tf, 0.0f, 17.5f, 0.0f, 0.24f, 0.05f, 1.15f, 6, c_gold);
        // Warm watchtower glow beacon facing inward toward the village
        b_glow.add_box(tf, -3.60f, 11.45f, 0.0f, 0.24f, 0.95f, 0.78f, c_warm, false, 1.0f, 1.0f);
        push_col(px, pz, 3.85f);
    }

    // -------------------------------------------------------------------------
    // 3. Full Roofed Wooden Stable & Mount Showcase (NE side of North Avenue!)
    //    3 Spacious Timber Stalls hosting Black Draft, Skeleton Horse & Winged Lion
    // -------------------------------------------------------------------------
    {
        const SancFrame stf = world_fr.child(17.5f, 0.0f, 55.5f, 0.0f); // Front opens toward -X (North Road!)
        // Ground timber floor sills & straw stall beds
        b_wood.add_box(stf, 0.0f, 0.06f, 0.0f, 8.2f, 0.12f, 15.2f, color_f(0.84f, 0.76f, 0.64f));
        for (int s = -1; s <= 1; ++s) {
            b_trim.add_box(stf, 0.4f, 0.135f, static_cast<float>(s) * 4.8f, 6.2f, 0.04f, 4.1f, c_hay, false);
        }
        // Back stone-base + half-timbered rear wall
        b_stone.add_box(stf, 3.95f, 0.55f, 0.0f, 0.65f, 1.25f, 15.0f, c_stone_dk);
        b_plaster.add_box(stf, 3.95f, 2.75f, 0.0f, 0.55f, 3.25f, 15.0f, c_white, false);
        // Side end-walls (North +Z and South -Z)
        for (int s = -1; s <= 1; s += 2) {
            const float ez = static_cast<float>(s) * 7.35f;
            b_stone.add_box(stf, 0.0f, 0.55f, ez, 8.2f, 1.25f, 0.58f, c_stone_dk);
            b_plaster.add_box(stf, 0.0f, 2.65f, ez, 8.0f, 3.05f, 0.48f, c_white, false);
            push_local_obb(stf, 0.0f, ez, 4.1f, 0.40f);
        }
        push_local_obb(stf, 3.95f, 0.0f, 0.42f, 7.55f);

        // Low slatted wooden stall divider partitions (open front so all 3 mounts are fully visible!)
        for (int d = 0; d < 2; ++d) {
            const float dz = (d == 0) ? -2.4f : 2.4f;
            b_wood.add_box(stf, 1.0f, 0.78f, dz, 5.6f, 1.48f, 0.22f, c_wood_dk);
            b_wood.add_box(stf, -1.8f, 1.25f, dz, 0.34f, 2.50f, 0.34f, c_wood_dk);
            push_local_obb(stf, 1.0f, dz, 2.85f, 0.24f);
        }
        // Heavy front timber support posts with stone footings & diagonal knee braces
        const float front_zs[4] = {-7.25f, -2.4f, 2.4f, 7.25f};
        for (float fz : front_zs) {
            b_stone.add_box(stf, -3.85f, 0.32f, fz, 0.62f, 0.66f, 0.62f, c_stone_hi);
            b_wood.add_box(stf, -3.85f, 2.40f, fz, 0.38f, 3.90f, 0.38f, c_wood_dk);
            push_local_obb(stf, -3.85f, fz, 0.34f, 0.34f);
        }
        // Overhead front beam, hanging glowing lanterns & classic WoW shingled gable roof!
        b_wood.add_box(stf, -3.85f, 4.25f, 0.0f, 0.45f, 0.48f, 15.2f, c_wood_dk);
        b_wood.add_box(stf,  3.85f, 4.25f, 0.0f, 0.45f, 0.48f, 15.2f, c_wood_dk);
        b_rblue.add_gable_roof(stf, 0.0f, 4.35f, 0.0f, 8.8f, 3.35f, 15.4f, c_white, &b_plaster, c_white);
        // Hanging stable sign & warm front lanterns
        add_hanging_banner(stf, -4.15f, 3.55f, 0.0f, c_banner_blue);
        b_glow.add_box(stf, -4.12f, 3.55f, -4.8f, 0.28f, 0.42f, 0.28f, c_warm, false, 1.0f, 1.0f);
        b_glow.add_box(stf, -4.12f, 3.55f,  4.8f, 0.28f, 0.42f, 0.28f, c_warm, false, 1.0f, 1.0f);
        // Water trough, hay bales & barrels beside the stable yard
        b_wood.add_box(stf, -5.2f, 0.42f, 4.8f, 1.25f, 0.78f, 2.65f, c_white);
        b_glow.add_box(stf, -5.2f, 0.76f, 4.8f, 0.98f, 0.14f, 2.35f, c_water, false, 1.0f, 1.0f);
        push_local_obb(stf, -5.2f, 4.8f, 0.68f, 1.38f);
        b_trim.add_cyl(stf, -5.1f, 0.0f, -5.3f, 0.68f, 0.68f, 1.15f, 8, c_hay);
        b_trim.add_cyl(stf, -5.1f, 1.12f, -5.3f, 0.56f, 0.56f, 0.85f, 8, c_hay);
        push_local_obb(stf, -5.1f, -5.3f, 0.72f, 0.72f);
        add_barrel(stf, -4.9f, -6.7f, 1.0f);
        add_barrel(stf, -5.6f, -6.4f, 0.88f);
        // Hitching rail near south-front yard edge
        add_fence_seg(stf, -6.4f, -8.2f, -2.0f, -8.2f);
    }

    // Helper: Reusable authentic WoW two-story half-timbered cottage/house with cantilevered upper floor!
    auto add_wow_house = [&](float cx, float cz, float ang,
                             float w_x, float l_z, float roof_h,
                             bool blue_roof, bool has_porch, bool add_annex) {
        const SancFrame hf = world_fr.child(cx, 0.0f, cz, ang);
        SancBatch& roof_b = blue_roof ? b_rblue : b_rred;
        // Solid stone foundation base
        b_stone.add_box(hf, 0.0f, 0.95f, 0.0f, w_x + 0.55f, 2.0f, l_z + 0.55f, c_stone_dk, true, 0.72f, 0.98f);
        // Lower floor stone-framed walls
        b_plaster.add_box(hf, 0.0f, 2.75f, 0.0f, w_x, 2.4f, l_z, c_white, false, 0.84f, 1.0f);
        // Timber belt molding between floors
        b_wood.add_box(hf, 0.0f, 4.02f, 0.0f, w_x + 0.85f, 0.36f, l_z + 0.85f, c_wood_dk);
        // Cantilevered overhanging upper half-timbered story (classic Goldshire silhouette!)
        b_plaster.add_box(hf, 0.0f, 5.72f, 0.0f, w_x + 1.1f, 3.15f, l_z + 1.1f, c_white, false, 0.86f, 1.02f);
        b_wood.add_box(hf, 0.0f, 7.35f, 0.0f, w_x + 1.35f, 0.34f, l_z + 1.35f, c_wood_dk);
        // Steep gabled shingled roof
        roof_b.add_gable_roof(hf, 0.0f, 7.40f, 0.0f, w_x + 1.25f, roof_h, l_z + 1.25f, c_white, &b_plaster, c_white);
        // Tall flared stone chimney on back corner
        b_stone.add_box(hf, w_x * 0.36f, 5.8f, l_z * 0.36f, 1.75f, 11.6f, 1.75f, c_stone_hi, true, 0.78f, 1.02f);
        b_stone.add_box(hf, w_x * 0.36f, 11.75f, l_z * 0.36f, 2.15f, 0.45f, 2.15f, c_trim);

        // Front door & glowing paned windows facing -X local (toward village center!)
        const float front_x = -w_x * 0.5f - 0.16f;
        b_wood.add_box(hf, front_x, 1.35f, 0.0f, 0.44f, 2.7f, 1.75f, c_wood_dk);
        b_trim.add_box(hf, front_x - 0.08f, 2.82f, 0.0f, 0.58f, 0.32f, 2.15f, c_stone_hi);
        add_window_glow(hf, -w_x * 0.5f - 0.56f, 5.75f, -l_z * 0.25f, 1.15f, 1.25f, true);
        add_window_glow(hf, -w_x * 0.5f - 0.56f, 5.75f,  l_z * 0.25f, 1.15f, 1.25f, true);
        add_window_glow(hf, front_x - 0.05f, 2.65f, -l_z * 0.32f, 1.05f, 1.05f, true);
        add_window_glow(hf, front_x - 0.05f, 2.65f,  l_z * 0.32f, 1.05f, 1.05f, true);
        add_window_glow(hf, 0.0f, 5.75f, -l_z * 0.5f - 0.56f, 1.1f, 1.15f, false);
        add_window_glow(hf, 0.0f, 5.75f,  l_z * 0.5f + 0.56f, 1.1f, 1.15f, false);

        // Main building exact OBB collider
        push_local_obb(hf, 0.0f, 0.0f, w_x * 0.5f + 0.35f, l_z * 0.5f + 0.35f);

        if (has_porch) {
            const float px = -w_x * 0.5f - 2.1f;
            b_wood.add_box(hf, px + 0.3f, 0.14f, 0.0f, 3.8f, 0.28f, l_z * 0.68f, c_wood_dk);
            b_wood.add_box(hf, px - 1.2f, 1.95f, -l_z * 0.30f, 0.28f, 3.8f, 0.28f, c_wood_dk);
            b_wood.add_box(hf, px - 1.2f, 1.95f,  l_z * 0.30f, 0.28f, 3.8f, 0.28f, c_wood_dk);
            roof_b.add_box(hf, px + 0.35f, 3.85f, 0.0f, 4.0f, 0.32f, l_z * 0.72f, c_white);
            b_glow.add_box(hf, px - 1.2f, 3.1f, 0.0f, 0.26f, 0.42f, 0.26f, c_warm, false, 1.0f, 1.0f);
            push_local_obb(hf, px - 1.2f, -l_z * 0.30f, 0.25f, 0.25f);
            push_local_obb(hf, px - 1.2f,  l_z * 0.30f, 0.25f, 0.25f);
        }

        if (add_annex) {
            const float az = l_z * 0.5f + 3.4f;
            b_stone.add_box(hf, 0.5f, 0.85f, az, w_x * 0.68f, 1.8f, 6.8f, c_stone_dk);
            b_plaster.add_box(hf, 0.5f, 3.3f, az, w_x * 0.66f, 3.2f, 6.6f, c_white, false);
            roof_b.add_gable_roof(hf.child(0.5f, 0.0f, az, PI_F * 0.5f), 0.0f, 4.85f, 0.0f, 7.0f, 3.1f, w_x * 0.72f, c_white, &b_plaster, c_white);
            add_window_glow(hf, 0.5f - w_x * 0.33f - 0.06f, 3.2f, az, 1.15f, 1.15f, true);
            push_local_obb(hf, 0.5f, az, w_x * 0.36f, 3.55f);
        }

        // Cozy barrel & crate props beside doorway
        add_barrel(hf, -w_x * 0.5f - 0.95f, -l_z * 0.44f, 0.95f);
        add_crate(hf, -w_x * 0.5f - 1.05f, l_z * 0.44f, 1.05f, 0.92f, 1.05f, 0.25f);
    };

    // -------------------------------------------------------------------------
    // 4. Grand Inn / Tavern ("Львиный Приют" style) + Quest Board (NW Quadrant)
    // -------------------------------------------------------------------------
    {
        const float tx = -34.0f, tz = 35.0f;
        const float tang = std::atan2(-tz, -tx) + PI_F; // local -X faces center plaza (0,0)
        add_wow_house(tx, tz, tang, 10.2f, 14.2f, 4.8f, false, true, true);
        // Tavern hanging sign & glowing welcoming lanterns near Quest Giver
        const SancFrame qf = world_fr.child(m_quest_npc_pos.X, 0.0f, m_quest_npc_pos.Z, tang);
        add_hanging_banner(qf, -1.9f, 2.2f, 3.6f, c_banner_teal);
        // Wooden Quest / Bounty Notice Board with pinned parchment notes!
        const SancFrame bf = qf.child(0.6f, 0.0f, -3.4f, 0.22f);
        b_wood.add_box(bf, 0.0f, 1.35f, -1.15f, 0.24f, 2.75f, 0.24f, c_wood_dk);
        b_wood.add_box(bf, 0.0f, 1.35f,  1.15f, 0.24f, 2.75f, 0.24f, c_wood_dk);
        b_wood.add_box(bf, 0.0f, 1.78f, 0.0f, 0.16f, 1.48f, 2.28f, c_white);
        b_rred.add_box(bf, 0.0f, 2.76f, 0.0f, 0.95f, 0.24f, 2.85f, c_white);
        b_trim.add_box(bf, -0.11f, 1.98f, -0.52f, 0.05f, 0.48f, 0.42f, c_parch, false);
        b_trim.add_box(bf, -0.11f, 1.72f,  0.12f, 0.05f, 0.56f, 0.48f, c_parch, false);
        b_trim.add_box(bf, -0.11f, 1.92f,  0.66f, 0.05f, 0.42f, 0.36f, c_parch, false);
        push_local_obb(bf, 0.0f, 0.0f, 0.30f, 1.32f);
        add_bench(qf, 1.8f, 2.8f, 0.0f);
    }

    // -------------------------------------------------------------------------
    // 5. Blacksmith Forge & Quartermaster Trade Stall (SW Quadrant)
    // -------------------------------------------------------------------------
    {
        const float fx = -32.0f, fz = -32.5f;
        const float fang = std::atan2(-fz, -fx) + PI_F;
        add_wow_house(fx, fz, fang, 8.6f, 10.6f, 4.1f, false, false, false);
        const SancFrame ff = world_fr.child(fx, 0.0f, fz, fang);
        // Open forge hearth shelter + glowing ember furnace + anvil on stump + quenching trough
        const SancFrame sf = ff.child(-6.8f, 0.0f, -1.5f, 0.0f);
        b_stone.add_box(sf, 1.4f, 1.25f, 0.0f, 2.4f, 2.5f, 3.2f, c_stone_dk);
        b_stone.add_box(sf, 1.8f, 4.0f, 0.0f, 1.55f, 4.6f, 1.65f, c_stone_hi);
        b_glow.add_box(sf, 0.16f, 1.25f, 0.0f, 0.35f, 0.92f, 1.35f, c_ember, false, 1.0f, 1.0f);
        b_wood.add_box(sf, -1.6f, 1.9f, -2.4f, 0.28f, 3.8f, 0.28f, c_wood_dk);
        b_wood.add_box(sf, -1.6f, 1.9f,  2.4f, 0.28f, 3.8f, 0.28f, c_wood_dk);
        b_wood.add_box(sf, -0.1f, 3.82f, 0.0f, 3.9f, 0.26f, 5.6f, c_wood_dk);
        // Anvil on oak stump
        b_wood.add_cyl(sf, -1.0f, 0.0f, 0.2f, 0.42f, 0.38f, 0.72f, 8, c_wood_dk);
        b_trim.add_box(sf, -1.0f, 0.94f, 0.2f, 0.48f, 0.42f, 0.98f, c_iron, false);
        push_local_obb(sf, 1.4f, 0.0f, 1.3f, 1.7f);
        push_local_obb(sf, -1.0f, 0.2f, 0.48f, 0.52f);
        // Merchant crimson trade canopy & counter right behind Morgain
        const SancFrame mf = world_fr.child(m_merchant_pos.X, 0.0f, m_merchant_pos.Z, fang);
        b_wood.add_box(mf, -2.3f, 1.65f, -2.1f, 0.22f, 3.3f, 0.22f, c_wood_dk);
        b_wood.add_box(mf, -2.3f, 1.65f,  2.1f, 0.22f, 3.3f, 0.22f, c_wood_dk);
        b_wood.add_box(mf, -0.6f, 1.80f, -2.1f, 0.22f, 3.6f, 0.22f, c_wood_dk);
        b_wood.add_box(mf, -0.6f, 1.80f,  2.1f, 0.22f, 3.6f, 0.22f, c_wood_dk);
        b_cloth.add_box(mf, -1.45f, 3.45f, 0.0f, 2.85f, 0.22f, 4.9f, c_banner_red, false);
        b_trim.add_box(mf, -1.45f, 3.32f, 0.0f, 2.95f, 0.12f, 5.0f, c_gold, false);
        b_wood.add_box(mf, -1.45f, 0.52f, 0.0f, 0.95f, 1.04f, 3.6f, c_white);
        push_local_obb(mf, -1.45f, 0.0f, 0.58f, 1.95f);
    }

    // -------------------------------------------------------------------------
    // 6. Angler's Cottage, Blue Market Awning (SE) & Charming Additional Cottages
    // -------------------------------------------------------------------------
    {
        // Angler's Cottage (SE Quadrant)
        const float ax = 32.0f, az = -31.5f;
        const float aang = std::atan2(-az, -ax) + PI_F;
        add_wow_house(ax, az, aang, 8.6f, 10.6f, 4.2f, true, true, false);
        // Blue awning behind Angler NPC
        const SancFrame af = world_fr.child(m_angler_npc_pos.X, 0.0f, m_angler_npc_pos.Z, aang);
        b_wood.add_box(af, -2.1f, 1.65f, -1.9f, 0.20f, 3.3f, 0.20f, c_wood_dk);
        b_wood.add_box(af, -2.1f, 1.65f,  1.9f, 0.20f, 3.3f, 0.20f, c_wood_dk);
        b_cloth.add_box(af, -1.35f, 3.32f, 0.0f, 2.4f, 0.20f, 4.3f, c_banner_blue, false);
        b_trim.add_box(af, -1.35f, 3.20f, 0.0f, 2.5f, 0.12f, 4.4f, c_gold, false);
        add_barrel(af, -1.7f, 2.3f, 0.95f);

        // Town Cottage (NE Quadrant, nicely clear of the Stable!)
        const float cx = 41.0f, cz = 31.0f;
        add_wow_house(cx, cz, std::atan2(-cz, -cx) + PI_F, 9.0f, 11.4f, 4.4f, true, true, false);

        // Outer Ring Cottages (tucked gracefully inside the fortified walls!)
        add_wow_house(-53.0f, 15.5f, 0.18f + PI_F, 7.8f, 9.6f, 3.9f, true, false, false);
        add_wow_house( 53.0f, -15.5f, -0.18f, 7.8f, 9.6f, 3.9f, false, false, false);
        add_wow_house(-18.5f, -56.5f, PI_F * 0.42f + PI_F, 8.0f, 9.8f, 3.9f, true, false, false);

        // North-West Supply Shed & Wooden Wagon across the North Road from the Stable!
        const SancFrame shf = world_fr.child(-19.0f, 0.0f, 56.0f, 0.0f); // Faces +X toward North Avenue!
        b_stone.add_box(shf, 0.0f, 0.65f, 0.0f, 7.6f, 1.4f, 9.6f, c_stone_dk);
        b_plaster.add_box(shf, 0.0f, 2.8f, 0.0f, 7.2f, 3.1f, 9.2f, c_white, false);
        b_rred.add_gable_roof(shf, 0.0f, 4.35f, 0.0f, 7.8f, 3.4f, 9.8f, c_white, &b_plaster, c_white);
        b_wood.add_box(shf, 3.72f, 1.5f, 0.0f, 0.35f, 3.0f, 3.2f, c_wood_dk);
        push_local_obb(shf, 0.0f, 0.0f, 4.0f, 5.0f);
        // Wooden Supply Wagon parked neatly beside the shed (upright timber & iron wheels)
        const SancFrame wg = shf.child(5.4f, 0.0f, -2.5f, -0.35f);
        b_wood.add_box(wg, 0.0f, 1.02f, 0.0f, 2.1f, 0.86f, 3.9f, c_white);
        for (float wx : {-1.16f, 1.16f}) {
            for (float wz : {-1.2f, 1.2f}) {
                b_wood.add_box(wg, wx, 0.58f, wz, 0.22f, 1.06f, 0.72f, c_wood_dk);
                b_wood.add_box(wg, wx, 0.58f, wz, 0.22f, 0.72f, 1.06f, c_wood_dk);
                b_trim.add_box(wg, wx + (wx > 0 ? 0.08f : -0.08f), 0.58f, wz, 0.14f, 0.28f, 0.28f, c_iron, false);
            }
        }
        b_trim.add_box(wg, 0.0f, 1.65f, 0.6f, 1.5f, 0.65f, 1.4f, c_hay, false);
        push_local_obb(wg, 0.0f, 0.0f, 1.25f, 2.05f);
        add_crate(shf, 5.0f, 2.6f, 1.1f, 1.0f, 1.1f, 0.15f);
        add_barrel(shf, 4.5f, 3.8f, 1.0f);
    }

    // -------------------------------------------------------------------------
    // 7. Village Well (East Courtyard Green), Planters, Streetlamps & Fences
    // -------------------------------------------------------------------------
    {
        // Charming stone-and-timber village well on the NE plaza green
        const SancFrame wf = world_fr.child(26.5f, 0.0f, 15.0f, 0.35f);
        b_stone.add_cyl(wf, 0.0f, 0.0f, 0.0f, 1.85f, 1.72f, 1.05f, 12, c_stone_hi);
        b_glow.add_cyl(wf, 0.0f, 0.92f, 0.0f, 1.38f, 1.38f, 0.18f, 12, c_water, true, false, 1.0f, 1.0f);
        b_wood.add_box(wf, 0.0f, 2.15f, -1.55f, 0.24f, 2.55f, 0.24f, c_wood_dk);
        b_wood.add_box(wf, 0.0f, 2.15f,  1.55f, 0.24f, 2.55f, 0.24f, c_wood_dk);
        b_rblue.add_gable_roof(wf, 0.0f, 3.35f, 0.0f, 2.95f, 1.45f, 3.55f, c_white);
        push_col(26.5f, 15.0f, 1.98f);

        // 4 Stone Planter Beds framing the central Necromancer dais (synced with populate_nature!)
        for (int i = 0; i < 4; ++i) {
            const float ang = PI_F * 0.25f + static_cast<float>(i) * PI_F * 0.5f;
            const float bx = std::cos(ang) * 14.8f;
            const float bz = std::sin(ang) * 14.8f;
            const SancFrame pf = world_fr.child(bx, 0.0f, bz, ang);
            b_stone.add_cyl(pf, 0.0f, 0.0f, 0.0f, 2.35f, 2.25f, 0.42f, 12, c_stone_hi);
            b_trim.add_cyl(pf, 0.0f, 0.06f, 0.0f, 1.92f, 1.92f, 0.40f, 12, c_soil, true, false, 1.0f, 1.0f);
            push_col(bx, bz, 2.35f);
            // Courtyard bench facing the central dais
            add_bench(world_fr.child(std::cos(ang) * 10.6f, 0.0f, std::sin(ang) * 10.6f, ang), 0.0f, 0.0f, 0.0f);
        }

        // Warm wrought-iron-and-timber streetlamps along all 4 avenues (clear of roadway!)
        static const float kLampRs[4] = {26.0f, 41.0f, 56.0f, 70.0f};
        for (int k = 0; k < 4; ++k) {
            const float ang = static_cast<float>(k) * PI_F * 0.5f;
            const float cs = std::cos(ang), sn = std::sin(ang);
            const float tx = -sn, tz = cs;
            for (float lr : kLampRs) {
                for (int s = -1; s <= 1; s += 2) {
                    add_lantern_post(cs * lr + tx * (static_cast<float>(s) * 5.6f),
                                     sn * lr + tz * (static_cast<float>(s) * 5.6f),
                                     true);
                }
            }
        }
        // Subtle split-rail wooden meadow fences framing the cottages cleanly
        add_fence_seg(world_fr, 28.0f, 40.0f, 38.0f, 45.0f);
        add_fence_seg(world_fr, 38.0f, 45.0f, 48.0f, 42.0f);
        add_fence_seg(world_fr, -48.0f, 36.0f, -54.0f, 27.0f);
        add_fence_seg(world_fr, 44.0f, -34.0f, 52.0f, -28.0f);
    }

    // Flush all batched Sanctuary geometry into ~9 lightweight static draw calls!
    b_stone.flush(m_smgr);
    b_plaster.flush(m_smgr);
    b_rblue.flush(m_smgr);
    b_rred.flush(m_smgr);
    b_wood.flush(m_smgr);
    b_cobble.flush(m_smgr);
    b_trim.flush(m_smgr);
    b_glow.flush(m_smgr);
    b_cloth.flush(m_smgr);

    // Scenic rustic wooden fishing quays extending into the 2 Zone 1 lakes
    {
        const irr::video::SColor timber_col = color_f(0.32f, 0.21f, 0.13f);
        const irr::video::SColor warm_glow = color_f(0.99f, 0.80f, 0.34f, 0.96f);
        irr::scene::IMesh* deck_m = create_box_mesh(irr::core::vector3df(18.0f, 0.28f, 3.6f), timber_col, false);
        irr::scene::IMesh* post_m = create_cylinder_mesh(0.20f, 0.22f, 3.4f, 8, timber_col, false);
        irr::scene::IMesh* qlamp_m = create_sphere_mesh(0.24f, 8, warm_glow, true);
        for (const auto& lk : WorldData::get_lakes()) {
            if (lk.zone != 1) continue;
            const float ang = std::atan2(lk.cz, lk.cx);
            const float cs = std::cos(ang);
            const float sn = std::sin(ang);
            const float edge_r = (lk.rx + lk.rz) * 0.44f;
            const float qx = lk.cx - cs * edge_r;
            const float qz = lk.cz - sn * edge_r;
            auto* q = m_smgr->addEmptySceneNode();
            q->setPosition(irr::core::vector3df(qx, lk.water_y + 0.48f, qz));
            q->setRotation(irr::core::vector3df(0.0f, -ang * (180.0f / PI_F), 0.0f));
            m_smgr->addMeshSceneNode(deck_m, q);
            for (int px_i = -1; px_i <= 1; ++px_i) {
                for (int pz_i = -1; pz_i <= 1; pz_i += 2) {
                    if (auto* p = m_smgr->addMeshSceneNode(post_m, q)) {
                        p->setPosition(irr::core::vector3df(static_cast<float>(px_i) * 7.2f, -1.35f, static_cast<float>(pz_i) * 1.55f));
                    }
                }
            }
            if (auto* lm = m_smgr->addMeshSceneNode(qlamp_m, q)) lm->setPosition(irr::core::vector3df(8.2f, 1.35f, 1.55f));
            if (auto* pl = m_smgr->addMeshSceneNode(post_m, q)) {
                pl->setPosition(irr::core::vector3df(8.2f, -0.35f, 1.55f));
            }
        }
        deck_m->drop();
        post_m->drop();
        qlamp_m->drop();
    }

    // Quartermaster Morgain NPC
    m_minion_assets["mage"] = m_loader.load_skinned_gltf("assets/models/Skeleton_Mage.glb", ModelLoader::skeleton_clips());
    m_merchant_pos.Y = effective_ground_y(m_merchant_pos.X, m_merchant_pos.Z);
    if (m_minion_assets["mage"].valid) {
        m_merchant_node = m_smgr->addAnimatedMeshSceneNode(m_minion_assets["mage"].mesh);
        if (m_merchant_node) {
            const float yaw_deg = std::atan2(-m_merchant_pos.X, -m_merchant_pos.Z) * (180.0f / PI_F) + 180.0f;
            const ModelAdjustment madj = get_model_adjustment("skeleton_mage");
            const float sc = (SKELETON_UNIFORM_HEIGHT / std::max(0.1f, m_minion_assets["mage"].height)) * madj.scale;
            const float gy = model_ground_offset(m_minion_assets["mage"], sc, madj) + madj.ground_offset;
            m_merchant_node->setPosition(irr::core::vector3df(m_merchant_pos.X, m_merchant_pos.Y + gy, m_merchant_pos.Z));
            m_merchant_node->setRotation(compose_model_rotation(yaw_deg, m_minion_assets["mage"], madj));
            m_merchant_node->setScale(irr::core::vector3df(sc, sc, sc));
            auto it_clip = m_minion_assets["mage"].clips.find("idle");
            if (it_clip != m_minion_assets["mage"].clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_merchant_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_merchant_node->setAnimationSpeed(0.0f);
                m_merchant_node->setLoopMode(false);
                m_merchant_node->setCurrentFrame(f);
            }
        }
    }
    irr::scene::IMesh* mring = create_torus_mesh(0.72f, 0.84f, 16, 5, color_f(0.98f, 0.78f, 0.22f, 0.88f), true);
    if (auto* mrn = m_smgr->addMeshSceneNode(mring)) {
        mrn->setPosition(irr::core::vector3df(m_merchant_pos.X, m_merchant_pos.Y + 0.055f, m_merchant_pos.Z));
        mrn->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
    }
    mring->drop();

    // Quest Giver NPC ("quest_npc") next to Morgain inside Sanctuary
    m_quest_npc_asset = m_loader.load_skinned_gltf("assets/models/monsters/Monkroose.gltf", ModelLoader::monster_clips());
    m_quest_npc_pos.Y = effective_ground_y(m_quest_npc_pos.X, m_quest_npc_pos.Z);
    if (m_quest_npc_asset.valid) {
        m_quest_npc_node = m_smgr->addAnimatedMeshSceneNode(m_quest_npc_asset.mesh);
        if (m_quest_npc_node) {
            const float yaw_deg = std::atan2(-m_quest_npc_pos.X, -m_quest_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
            const ModelAdjustment qadj = get_model_adjustment("quest_npc");
            const float sc = (1.92f / std::max(0.1f, m_quest_npc_asset.height)) * qadj.scale;
            const float gy = model_ground_offset(m_quest_npc_asset, sc, qadj) + qadj.ground_offset;
            m_quest_npc_node->setPosition(irr::core::vector3df(m_quest_npc_pos.X, m_quest_npc_pos.Y + gy, m_quest_npc_pos.Z));
            m_quest_npc_node->setRotation(compose_model_rotation(yaw_deg, m_quest_npc_asset, qadj));
            m_quest_npc_node->setScale(irr::core::vector3df(sc, sc, sc));
            auto it_clip = m_quest_npc_asset.clips.find("idle");
            if (it_clip != m_quest_npc_asset.clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_quest_npc_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_quest_npc_node->setAnimationSpeed(0.0f);
                m_quest_npc_node->setLoopMode(false);
                m_quest_npc_node->setCurrentFrame(f);
            }
        }
    }
    irr::scene::IMesh* qring = create_torus_mesh(0.72f, 0.84f, 16, 5, color_f(0.24f, 0.92f, 0.86f, 0.88f), true);
    if (auto* qrn = m_smgr->addMeshSceneNode(qring)) {
        qrn->setPosition(irr::core::vector3df(m_quest_npc_pos.X, m_quest_npc_pos.Y + 0.055f, m_quest_npc_pos.Z));
        qrn->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
    }
    qring->drop();

    // Old Angler Trainer NPC ("angler_npc") inside Sanctuary: stands strictly upright on stone floor
    m_angler_npc_asset = m_loader.load_skinned_gltf("assets/models/monsters/Tribal.gltf", ModelLoader::monster_clips());
    m_angler_npc_pos.Y = effective_ground_y(m_angler_npc_pos.X, m_angler_npc_pos.Z);
    if (m_angler_npc_asset.valid) {
        m_angler_npc_node = m_smgr->addAnimatedMeshSceneNode(m_angler_npc_asset.mesh);
        if (m_angler_npc_node) {
            const float yaw_deg = std::atan2(-m_angler_npc_pos.X, -m_angler_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
            const ModelAdjustment aadj = get_model_adjustment("angler_npc");
            const float sc = (1.86f / std::max(0.1f, m_angler_npc_asset.height)) * aadj.scale;
            const float gy = model_ground_offset(m_angler_npc_asset, sc, aadj) + aadj.ground_offset;
            m_angler_npc_node->setPosition(irr::core::vector3df(m_angler_npc_pos.X, m_angler_npc_pos.Y + gy, m_angler_npc_pos.Z));
            m_angler_npc_node->setRotation(compose_model_rotation(yaw_deg, m_angler_npc_asset, aadj));
            m_angler_npc_node->setScale(irr::core::vector3df(sc, sc, sc));
            auto it_clip = m_angler_npc_asset.clips.find("idle");
            if (it_clip != m_angler_npc_asset.clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_angler_npc_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_angler_npc_node->setAnimationSpeed(0.0f);
                m_angler_npc_node->setLoopMode(false);
                m_angler_npc_node->setCurrentFrame(f);
            }
        }
    }
    irr::scene::IMesh* aring = create_torus_mesh(0.72f, 0.84f, 16, 5, color_f(0.20f, 0.68f, 0.96f, 0.88f), true);
    if (auto* arn = m_smgr->addMeshSceneNode(aring)) {
        arn->setPosition(irr::core::vector3df(m_angler_npc_pos.X, m_angler_npc_pos.Y + 0.055f, m_angler_npc_pos.Z));
        arn->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
    }
    aring->drop();

    // Stable Master NPC ("stable_npc", using Orc.gltf) near the North Sanctuary gate,
    // with all three purchasable mount models standing behind him so players see what they buy.
    m_stable_npc_asset = m_loader.load_skinned_gltf("assets/models/monsters/Orc.gltf", ModelLoader::monster_clips());
    m_horse_draft_asset = m_loader.load_skinned_gltf("assets/models/Black_Draft_Horse.glb", ModelLoader::horse_clips(), true);
    m_horse_skeleton_asset = m_loader.load_skinned_gltf("assets/models/Skeleton_Horse.glb", ModelLoader::horse_clips(), true);
    m_winged_lion_asset = m_loader.load_skinned_gltf("assets/models/Winged_Lion_animated.glb", ModelLoader::lion_clips(), true);
    m_stable_npc_pos.Y = effective_ground_y(m_stable_npc_pos.X, m_stable_npc_pos.Z);
    m_showcase_draft_pos.Y = effective_ground_y(m_showcase_draft_pos.X, m_showcase_draft_pos.Z);
    m_showcase_skel_pos.Y = effective_ground_y(m_showcase_skel_pos.X, m_showcase_skel_pos.Z);
    m_showcase_lion_pos.Y = effective_ground_y(m_showcase_lion_pos.X, m_showcase_lion_pos.Z);
    const float stable_npc_yaw_deg = std::atan2(0.0f - m_stable_npc_pos.X, 46.0f - m_stable_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
    const float stable_yaw_deg = 90.0f; // Showcase mounts face -X (West) directly out of stalls onto the North avenue
    if (m_stable_npc_asset.valid) {
        m_stable_npc_node = m_smgr->addAnimatedMeshSceneNode(m_stable_npc_asset.mesh);
        if (m_stable_npc_node) {
            const ModelAdjustment sadj = get_model_adjustment("stable_npc");
            const float sc = (2.00f / std::max(0.1f, m_stable_npc_asset.height)) * sadj.scale;
            const float gy = model_ground_offset(m_stable_npc_asset, sc, sadj) + sadj.ground_offset;
            m_stable_npc_node->setPosition(irr::core::vector3df(m_stable_npc_pos.X, m_stable_npc_pos.Y + gy, m_stable_npc_pos.Z));
            m_stable_npc_node->setRotation(compose_model_rotation(stable_npc_yaw_deg, m_stable_npc_asset, sadj));
            m_stable_npc_node->setScale(irr::core::vector3df(sc, sc, sc));
            auto it_clip = m_stable_npc_asset.clips.find("idle");
            if (it_clip != m_stable_npc_asset.clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_stable_npc_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(it_clip->second.end_frame));
                m_stable_npc_node->setAnimationSpeed(it_clip->second.fps * 0.85f);
                m_stable_npc_node->setLoopMode(true);
                m_stable_npc_node->setCurrentFrame(f);
            }
        }
    }
    irr::scene::IMesh* sring = create_torus_mesh(0.76f, 0.88f, 16, 5, color_f(0.95f, 0.68f, 0.24f, 0.90f), true);
    if (auto* srn = m_smgr->addMeshSceneNode(sring)) {
        srn->setPosition(irr::core::vector3df(m_stable_npc_pos.X, m_stable_npc_pos.Y + 0.055f, m_stable_npc_pos.Z));
        srn->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
    }
    sring->drop();

    auto setup_showcase_mount = [&](const SkinnedModelAsset& asset,
                                    const std::string& model_id,
                                    const irr::core::vector3df& hpos,
                                    float base_scale,
                                    const std::string& init_clip,
                                    irr::scene::IAnimatedMeshSceneNode*& out_node,
                                    std::string& out_clip,
                                    irr::video::SColor ring_col) {
        if (asset.valid) {
            out_node = m_smgr->addAnimatedMeshSceneNode(asset.mesh);
            if (out_node) {
                const ModelAdjustment hadj = get_model_adjustment(model_id);
                const float sc = base_scale * hadj.scale;
                out_node->setPosition(irr::core::vector3df(hpos.X, hpos.Y + hadj.ground_offset, hpos.Z));
                out_node->setRotation(compose_model_rotation(stable_yaw_deg, asset, hadj));
                out_node->setScale(irr::core::vector3df(sc, sc, sc));
                play_horse_clip(out_node, asset, model_id, out_clip, init_clip, 1.0f, true);
            }
        }
        irr::scene::IMesh* hring = create_torus_mesh(1.18f, 1.32f, 18, 5, ring_col, true);
        if (auto* hrn = m_smgr->addMeshSceneNode(hring)) {
            hrn->setPosition(irr::core::vector3df(hpos.X, hpos.Y + 0.05f, hpos.Z));
            hrn->setScale(irr::core::vector3df(1.0f, 0.16f, 1.0f));
        }
        hring->drop();
    };
    setup_showcase_mount(m_horse_draft_asset, "horse_draft", m_showcase_draft_pos,
                         2.50f / 2.46f, "idle",
                         m_showcase_draft_node, m_showcase_draft_clip, color_f(0.86f, 0.68f, 0.28f, 0.65f));
    setup_showcase_mount(m_horse_skeleton_asset, "horse_skeleton", m_showcase_skel_pos,
                         2.50f / 2.46f, "idle",
                         m_showcase_skel_node, m_showcase_skel_clip, color_f(0.28f, 0.84f, 0.98f, 0.72f));
    setup_showcase_mount(m_winged_lion_asset, "winged_lion", m_showcase_lion_pos,
                         WINGED_LION_SCALE, "idle_folded",
                         m_showcase_lion_node, m_showcase_lion_clip, color_f(0.98f, 0.80f, 0.28f, 0.78f));
}

void GameWorld::create_zone_boundary_rings() {
    if (!m_smgr) return;
    auto add_ring = [&](float base_radius, int zone_idx, irr::video::SColor col) {
        const int segs = 160;
        auto* buf = new irr::scene::SMeshBuffer();
        const float half_w = 0.28f;
        irr::video::SColor c = col;
        c.setAlpha(130);
        for (int i = 0; i <= segs; ++i) {
            const float a = (static_cast<float>(i % segs) / static_cast<float>(segs)) * TAU_F;
            const float r = (zone_idx > 0) ? WorldData::get_zone_border_radius(base_radius, a, zone_idx) : base_radius;
            const float cs = std::cos(a);
            const float sn = std::sin(a);
            const float x0 = cs * (r - half_w);
            const float z0 = sn * (r - half_w);
            const float x1 = cs * (r + half_w);
            const float z1 = sn * (r + half_w);
            const float y0 = WorldData::get_terrain_height(x0, z0) + 0.26f;
            const float y1 = WorldData::get_terrain_height(x1, z1) + 0.26f;
            buf->Vertices.push_back(irr::video::S3DVertex(x0, y0, z0, 0, 1, 0, c, 0, 0));
            buf->Vertices.push_back(irr::video::S3DVertex(x1, y1, z1, 0, 1, 0, c, 1, 0));
        }
        for (int i = 0; i < segs; ++i) {
            const irr::u16 i0 = static_cast<irr::u16>(i * 2);
            const irr::u16 i1 = static_cast<irr::u16>(i * 2 + 1);
            const irr::u16 i2 = static_cast<irr::u16>(i * 2 + 2);
            const irr::u16 i3 = static_cast<irr::u16>(i * 2 + 3);
            buf->Indices.push_back(i0); buf->Indices.push_back(i1); buf->Indices.push_back(i2);
            buf->Indices.push_back(i1); buf->Indices.push_back(i3); buf->Indices.push_back(i2);
        }
        buf->recalculateBoundingBox();
        buf->Material.Lighting = false;
        buf->Material.FogEnable = true;
        buf->Material.BackfaceCulling = false;
        buf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;

        auto* mesh = new irr::scene::SMesh();
        mesh->addMeshBuffer(buf);
        mesh->recalculateBoundingBox();
        mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
        buf->drop();
        auto* n = m_smgr->addMeshSceneNode(mesh);
        mesh->drop();
        if (n) n->setAutomaticCulling(irr::scene::EAC_OFF);
    };

    for (const auto& sp : WorldData::get_zone_specs()) {
        add_ring(sp.max_radius, sp.level, sp.accent);
    }
    add_ring(BOSS_ZONE_MIN_RADIUS, 6, color_f(0.96f, 0.62f, 0.04f));
}

void GameWorld::create_ancient_ruins() {
    if (!m_smgr) return;

    auto append_box = [](irr::scene::SMeshBuffer* buf, const irr::core::matrix4& xf, const irr::core::vector3df& half_sz, irr::video::SColor col) {
        static const irr::core::vector3df kNorms[6] = {
            {0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0}, {0,1,0}, {0,-1,0}
        };
        static const irr::core::vector3df kFaces[6][4] = {
            {{-1,-1,-1}, {-1, 1,-1}, { 1, 1,-1}, { 1,-1,-1}},
            {{ 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1}, {-1,-1, 1}},
            {{-1,-1, 1}, {-1, 1, 1}, {-1, 1,-1}, {-1,-1,-1}},
            {{ 1,-1,-1}, { 1, 1,-1}, { 1, 1, 1}, { 1,-1, 1}},
            {{-1, 1,-1}, {-1, 1, 1}, { 1, 1, 1}, { 1, 1,-1}},
            {{-1,-1, 1}, {-1,-1,-1}, { 1,-1,-1}, { 1,-1, 1}}
        };
        irr::core::matrix4 rot_only = xf;
        rot_only.setTranslation(irr::core::vector3df(0, 0, 0));

        for (int f = 0; f < 6; ++f) {
            const irr::u16 base_v = static_cast<irr::u16>(buf->Vertices.size());
            irr::core::vector3df wn = kNorms[f];
            rot_only.transformVect(wn);
            wn.normalize();
            for (int v = 0; v < 4; ++v) {
                irr::core::vector3df lp(kFaces[f][v].X * half_sz.X, kFaces[f][v].Y * half_sz.Y, kFaces[f][v].Z * half_sz.Z);
                xf.transformVect(lp);
                buf->Vertices.push_back(irr::video::S3DVertex(lp, wn, col, irr::core::vector2df(0, 0)));
            }
            buf->Indices.push_back(base_v + 0); buf->Indices.push_back(base_v + 1); buf->Indices.push_back(base_v + 2);
            buf->Indices.push_back(base_v + 0); buf->Indices.push_back(base_v + 2); buf->Indices.push_back(base_v + 3);
        }
    };

    auto* dark_buf = new irr::scene::SMeshBuffer();
    auto* stone_buf = new irr::scene::SMeshBuffer();
    auto* rune_buf = new irr::scene::SMeshBuffer();

    const irr::video::SColor dark_col = color_f(0.24f, 0.27f, 0.34f);
    const irr::video::SColor stone_col = color_f(0.36f, 0.38f, 0.44f);
    const irr::video::SColor rune_col = color_f(0.22f, 0.78f, 0.96f);

    const int count = 120;
    for (int i = 0; i < count; ++i) {
        const int zone_band = i % 3;
        const float r = (zone_band == 0)
            ? (590.0f + static_cast<float>((i * 73) % 850))
            : ((zone_band == 1) ? (2520.0f + static_cast<float>((i * 83) % 830)) : (3500.0f + static_cast<float>((i * 61) % 800)));
        const float a = (static_cast<float>(i) / static_cast<float>(count)) * TAU_F + static_cast<float>(i % 5) * 0.21f;
        if (WorldData::get_cardinal_road_factor(a, 0.08f) > 0.25f) continue;
        const float sx = std::cos(a) * r;
        const float sz = std::sin(a) * r;
        if (WorldData::get_water_level_at(sx, sz) > -500.0f) continue;
        const float sy = WorldData::get_terrain_height(sx, sz);
        const float sc = 0.85f + static_cast<float>(i % 4) * 0.24f;
        const float rot_deg = (a * 1.7f + static_cast<float>(i) * 0.45f) * (180.0f / PI_F);

        irr::core::matrix4 base_xf;
        base_xf.setRotationDegrees(irr::core::vector3df(0.0f, rot_deg, 0.0f));
        base_xf.setScale(irr::core::vector3df(sc, sc, sc));

        auto xf_at = [&](float y_off) {
            irr::core::matrix4 m = base_xf;
            m.setTranslation(irr::core::vector3df(sx, sy + y_off * sc, sz));
            return m;
        };

        append_box(dark_buf, xf_at(0.30f), irr::core::vector3df(1.3f, 0.375f, 1.3f), dark_col);
        append_box(dark_buf, xf_at(4.45f), irr::core::vector3df(0.75f, 0.225f, 0.75f), dark_col);

        irr::core::matrix4 pil_xf;
        pil_xf.setRotationDegrees(irr::core::vector3df((i % 3 == 0) ? 4.6f : 0.0f, rot_deg, 0.0f));
        pil_xf.setScale(irr::core::vector3df(sc, sc * ((i % 4 == 0) ? 0.78f : 1.0f), sc));
        pil_xf.setTranslation(irr::core::vector3df(sx, sy + 2.4f * sc, sz));
        append_box(stone_buf, pil_xf, irr::core::vector3df(0.55f, 2.2f, 0.55f), stone_col);

        append_box(rune_buf, xf_at(2.6f), irr::core::vector3df(0.61f, 0.14f, 0.61f), rune_col);

        const uint32_t cid = static_cast<uint32_t>(m_colliders.size());
        m_colliders.push_back({sx, sz, 1.1f * sc});
        m_collider_grid[cell_key(sx, sz, 16.0f)].push_back(cid);
    }

    auto finalize_ruin_buf = [&](irr::scene::SMeshBuffer* b, bool unlit) {
        b->recalculateBoundingBox();
        b->Material.Lighting = !unlit;
        b->Material.FogEnable = true;
        b->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
        b->Material.Shininess = 0.0f;
        b->Material.SpecularColor = irr::video::SColor(255, 8, 8, 8);
    };
    finalize_ruin_buf(dark_buf, false);
    finalize_ruin_buf(stone_buf, false);
    finalize_ruin_buf(rune_buf, true);

    auto* ruin_mesh = new irr::scene::SMesh();
    ruin_mesh->addMeshBuffer(dark_buf);
    ruin_mesh->addMeshBuffer(stone_buf);
    ruin_mesh->addMeshBuffer(rune_buf);
    ruin_mesh->recalculateBoundingBox();
    ruin_mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
    dark_buf->drop();
    stone_buf->drop();
    rune_buf->drop();

    auto* ruin_node = m_smgr->addMeshSceneNode(ruin_mesh);
    ruin_mesh->drop();
    if (ruin_node) ruin_node->setAutomaticCulling(irr::scene::EAC_OFF);
}

void GameWorld::populate_nature() {
    const auto& specs = WorldData::get_nature_specs();
    for (const auto& kv : specs) {
        m_nature_assets[kv.first] = m_loader.load_static_fbx_nature(kv.second.path, kv.second.trunk_col, kv.second.foliage_col);
    }

    const float golden = 2.39996323f;
    auto add_item = [&](const std::string& asset_id, int zone, float r, float a, float sc, float col_r) {
        const float x = std::cos(a) * r;
        const float z = std::sin(a) * r;
        if (WorldData::get_water_level_at(x, z) > -500.0f) return;
        if (zone >= 3 && WorldData::get_mountain_trail_factor(r, a) > 0.24f) return;

        auto it_sp = specs.find(asset_id);
        auto it_as = m_nature_assets.find(asset_id);
        if (it_sp == specs.end() || it_as == m_nature_assets.end() || !it_as->second.valid) return;

        const float y = WorldData::get_terrain_height(x, z);
        const float base_scale = it_sp->second.height / std::max(0.05f, it_as->second.height);
        const float min_y_world = it_as->second.min_y * base_scale;
        const float sink_y = it_sp->second.height * it_sp->second.sink;

        NaturePlacement np;
        np.asset_id = asset_id;
        np.zone = zone;
        np.x = x;
        np.y = y - min_y_world * sc - sink_y * sc;
        np.z = z;
        np.rot_y_deg = std::fmod(a * 3.7f + r * 0.13f, TAU_F) * (180.0f / PI_F);
        np.scale = base_scale * sc;
        const bool is_small = (asset_id.rfind("Grass_", 0) == 0 || asset_id.rfind("Flower_", 0) == 0 || asset_id.rfind("Mushroom_", 0) == 0 || asset_id.rfind("Fern_", 0) == 0);
        const bool is_bush = (asset_id.rfind("Bush_", 0) == 0);
        // Wide enough draw radii so airy groves and landmarks frame the horizon cleanly.
        np.cull_dist_sq = is_small ? (30.0f * 30.0f) : (is_bush ? (44.0f * 44.0f) : (56.0f * 56.0f));

        const uint32_t idx = static_cast<uint32_t>(m_nature.size());
        m_nature.push_back(np);
        m_nature_grid[cell_key(x, z, 32.0f)].push_back(idx);

        if (col_r > 0.0f) {
            const uint32_t cid = static_cast<uint32_t>(m_colliders.size());
            m_colliders.push_back({x, z, col_r});
            m_collider_grid[cell_key(x, z, 16.0f)].push_back(cid);
        }
    };

    auto add_item_xz = [&](const std::string& asset_id, int zone, float x, float z, float sc, float col_r, bool allow_in_safe) {
        if (!allow_in_safe && (x * x + z * z < (SAFE_ZONE_RADIUS + 4.0f) * (SAFE_ZONE_RADIUS + 4.0f))) return;
        const float r = std::hypot(x, z);
        const float a = std::atan2(z, x);
        if (!allow_in_safe && WorldData::get_water_level_at(x, z) > -500.0f) return;
        if (!allow_in_safe && zone >= 3 && WorldData::get_mountain_trail_factor(r, a) > 0.24f) return;

        auto it_sp = specs.find(asset_id);
        auto it_as = m_nature_assets.find(asset_id);
        if (it_sp == specs.end() || it_as == m_nature_assets.end() || !it_as->second.valid) return;

        const float y = WorldData::get_terrain_height(x, z);
        const float base_scale = it_sp->second.height / std::max(0.05f, it_as->second.height);
        const float min_y_world = it_as->second.min_y * base_scale;
        const float sink_y = it_sp->second.height * it_sp->second.sink;

        NaturePlacement np;
        np.asset_id = asset_id;
        np.zone = zone;
        np.x = x;
        np.y = allow_in_safe ? (y + 0.34f - min_y_world * sc - sink_y * sc) : (y - min_y_world * sc - sink_y * sc);
        np.z = z;
        np.rot_y_deg = std::fmod(a * 3.7f + r * 0.13f, TAU_F) * (180.0f / PI_F);
        np.scale = base_scale * sc;
        const bool is_small = (asset_id.rfind("Grass_", 0) == 0 || asset_id.rfind("Flower_", 0) == 0 || asset_id.rfind("Mushroom_", 0) == 0 || asset_id.rfind("Fern_", 0) == 0);
        const bool is_bush = (asset_id.rfind("Bush_", 0) == 0);
        np.cull_dist_sq = is_small ? (30.0f * 30.0f) : (is_bush ? (44.0f * 44.0f) : (56.0f * 56.0f));

        const uint32_t idx = static_cast<uint32_t>(m_nature.size());
        m_nature.push_back(np);
        m_nature_grid[cell_key(x, z, 32.0f)].push_back(idx);

        if (col_r > 0.0f) {
            const uint32_t cid = static_cast<uint32_t>(m_colliders.size());
            m_colliders.push_back({x, z, col_r});
            m_collider_grid[cell_key(x, z, 16.0f)].push_back(cid);
        }
    };

    // Organic WoW-style airy grove: 2-4 spaced trees + understory bushes/flowers + occasional boulder
    auto add_grove = [&](int zone, const char* tree_a, const char* tree_b, const char* bush_id, const char* floor_id, const char* rock_id,
                         float cx_r, float cx_a, int tree_count, int seed) {
        if (WorldData::get_cardinal_road_factor(cx_a, 0.085f) > 0.2f) cx_a += 0.18f;
        const float cx = std::cos(cx_a) * cx_r;
        const float cz = std::sin(cx_a) * cx_r;
        for (int t = 0; t < tree_count; ++t) {
            const float oa = static_cast<float>(seed + t) * golden;
            const float od = (t == 0) ? 0.0f : (6.5f + static_cast<float>((seed + t * 5) % 9));
            const float sc = 0.88f + static_cast<float>((seed + t) % 4) * 0.13f;
            add_item_xz((t % 2 == 0) ? tree_a : tree_b, zone, cx + std::cos(oa) * od, cz + std::sin(oa) * od, sc, 0.86f, false);
        }
        if (bush_id) {
            for (int b = 0; b < 2; ++b) {
                const float oa = static_cast<float>(seed + b * 3) * golden + 1.1f;
                const float od = 4.2f + static_cast<float>((seed + b * 4) % 10);
                add_item_xz(bush_id, zone, cx + std::cos(oa) * od, cz + std::sin(oa) * od, 0.86f + static_cast<float>(b) * 0.18f, 0.0f, false);
            }
        }
        if (floor_id) {
            for (int f = 0; f < 3; ++f) {
                const float oa = static_cast<float>(seed + f * 7) * golden + 2.3f;
                const float od = 3.0f + static_cast<float>((seed + f * 3) % 14);
                add_item_xz(floor_id, zone, cx + std::cos(oa) * od, cz + std::sin(oa) * od, 0.90f + static_cast<float>(f % 3) * 0.16f, 0.0f, false);
            }
        }
        if (rock_id && (seed % 3 == 0)) {
            const float oa = static_cast<float>(seed) * golden + 0.7f;
            const float sc = 0.84f + static_cast<float>(seed % 3) * 0.24f;
            add_item_xz(rock_id, zone, cx + std::cos(oa) * 9.5f, cz + std::sin(oa) * 9.5f, sc, 1.15f * sc, false);
        }
    };

    // Decorative Sanctuary City garden planters (4 diagonals framing central dais, clear of NPCs & avenues)
    for (int i = 0; i < 4; ++i) {
        const float ang = PI_F * 0.25f + static_cast<float>(i) * PI_F * 0.5f;
        const float bx = std::cos(ang) * 14.8f;
        const float bz = std::sin(ang) * 14.8f;
        add_item_xz("Flower_3_Group", 1, bx + 0.65f, bz + 0.45f, 0.95f, 0.0f, true);
        add_item_xz("Bush_Common_Flowers", 1, bx - 0.55f, bz - 0.40f, 0.85f, 0.0f, true);
        add_item_xz("Grass_Common_Short", 1, bx, bz + 0.7f, 0.90f, 0.0f, true);
    }

    // Zone 1 (100..536m) — Sunlit Elwynn-style airy oak groves, open meadows, flowers & boulders
    for (int g = 0; g < 30; ++g) {
        const float a = static_cast<float>(g) * golden + 0.18f;
        const float t = (static_cast<float>(g) + 0.5f) / 30.0f;
        const float r = std::sqrt(114.0f * 114.0f + t * (518.0f * 518.0f - 114.0f * 114.0f));
        const char* fl = (g % 3 == 0) ? "Flower_3_Group" : ((g % 3 == 1) ? "Grass_Common_Tall" : "Grass_Common_Short");
        const char* bs = (g % 2 == 0) ? "Bush_Common_Flowers" : "Bush_Common";
        add_grove(1, "CommonTree_1", "CommonTree_2", bs, fl, "Rock_Medium_1", r, a, 2 + (g % 3), g * 13);
    }
    for (int i = 0; i < 64; ++i) {
        float a = static_cast<float>(i) * golden * 1.17f + 0.6f;
        if (WorldData::get_cardinal_road_factor(a, 0.08f) > 0.2f) a += 0.16f;
        const float t = (static_cast<float>(i) + 0.5f) / 64.0f;
        const float r = std::sqrt(102.0f * 102.0f + t * (524.0f * 524.0f - 102.0f * 102.0f));
        const char* id = (i % 3 == 0) ? "Flower_3_Group" : ((i % 3 == 1) ? "Grass_Common_Short" : "Grass_Common_Tall");
        add_item(id, 1, r, a, 0.85f + static_cast<float>(i % 3) * 0.18f, 0.0f);
    }

    // Zone 2 (548..1496m) — Duskwood dead-tree clusters & dark stone outcrops
    for (int g = 0; g < 34; ++g) {
        const float a = static_cast<float>(g) * golden + 0.35f;
        const float t = (static_cast<float>(g) + 0.5f) / 34.0f;
        const float r = std::sqrt(572.0f * 572.0f + t * (1462.0f * 1462.0f - 572.0f * 572.0f));
        add_grove(2, "DeadTree_1", "DeadTree_2", nullptr, "Grass_Wispy_Tall", "Rock_Medium_2", r, a, 2 + (g % 2), g * 17);
    }
    for (int i = 0; i < 36; ++i) {
        const float a = static_cast<float>(i) * golden + 1.7f;
        const float r = 576.0f + static_cast<float>((i * 89) % 880);
        const float sc = 0.90f + static_cast<float>(i % 4) * 0.28f;
        add_item("Rock_Medium_2", 2, r, a, sc, 1.20f * sc);
    }

    // Zone 3 (1508..2456m) — Twisted swamp groves, ferns, mushrooms & mossy boulders
    for (int g = 0; g < 32; ++g) {
        const float a = static_cast<float>(g) * golden + 0.72f;
        const float t = (static_cast<float>(g) + 0.5f) / 32.0f;
        const float r = std::sqrt(1538.0f * 1538.0f + t * (2428.0f * 2428.0f - 1538.0f * 1538.0f));
        add_grove(3, "TwistedTree_1", "TwistedTree_2", "Bush_Common", (g % 2 == 0) ? "Fern_1" : "Mushroom_Common", "Rock_Medium_2", r, a, 2 + (g % 3), g * 19);
    }

    // Zone 4 (2468..3416m) — Grizzly Hills alpine conifer groves & granite boulders
    for (int g = 0; g < 34; ++g) {
        const float a = static_cast<float>(g) * golden + 0.94f;
        const float t = (static_cast<float>(g) + 0.5f) / 34.0f;
        const float r = std::sqrt(2498.0f * 2498.0f + t * (3382.0f * 3382.0f - 2498.0f * 2498.0f));
        add_grove(4, "Pine_1", "Pine_2", nullptr, "Grass_Wispy_Tall", "Rock_Medium_1", r, a, 2 + (g % 3), g * 23);
    }
    for (int i = 0; i < 42; ++i) {
        const float a = static_cast<float>(i) * golden + 2.5f;
        const float r = 2508.0f + static_cast<float>((i * 97) % 865);
        const float sc = 0.95f + static_cast<float>(i % 4) * 0.28f;
        add_item("Rock_Medium_1", 4, r, a, sc, 1.22f * sc);
    }

    // Zone 5 (3428..4376m) — Storm Peaks sparse windswept pines & craggy boulders
    for (int g = 0; g < 24; ++g) {
        float a = static_cast<float>(g) * golden + 0.44f;
        if (WorldData::get_cardinal_road_factor(a, 0.16f) > 0.12f) a += 0.24f;
        const float t = (static_cast<float>(g) + 0.5f) / 24.0f;
        const float r = std::sqrt(3464.0f * 3464.0f + t * (4338.0f * 4338.0f - 3464.0f * 3464.0f));
        add_grove(5, "Pine_3", "Pine_2", nullptr, nullptr, "Rock_Medium_1", r, a, 1 + (g % 2), g * 29);
    }
    for (int i = 0; i < 48; ++i) {
        float a = static_cast<float>(i) * golden + 1.9f;
        if (WorldData::get_cardinal_road_factor(a, 0.16f) > 0.12f) a += 0.24f;
        const float r = 3460.0f + static_cast<float>((i * 91) % 880);
        const float sc = 1.00f + static_cast<float>(i % 4) * 0.30f;
        add_item((i % 2 == 0) ? "Rock_Medium_1" : "Rock_Medium_2", 5, r, a, sc, 1.25f * sc);
    }

    // Zone 6 (4388..5336m) — Coastal headland groves, flowering bushes & seaside boulders
    for (int g = 0; g < 26; ++g) {
        const float a = static_cast<float>(g) * golden + 1.22f;
        const float t = (static_cast<float>(g) + 0.5f) / 26.0f;
        const float r = std::sqrt(4428.0f * 4428.0f + t * (5280.0f * 5280.0f - 4428.0f * 4428.0f));
        add_grove(6, "CommonTree_3", "Pine_1", "Bush_Common_Flowers", "Grass_Wispy_Tall", "Rock_Medium_1", r, a, 2 + (g % 2), g * 31);
    }

    // Scenic sparse riverbank trees, bushes & boulders lining all 4 winding rivers
    for (const auto& rv : WorldData::get_rivers()) {
        const int steps = 22;
        for (int s = 0; s < steps; ++s) {
            const float t = (static_cast<float>(s) + 0.35f) / static_cast<float>(steps);
            const float r = lerpf(rv.r_start + 35.0f, rv.r_end - 220.0f, t);
            const float ang = WorldData::get_river_angle(rv, r);
            const float hw = WorldData::get_river_half_width(rv, r);
            const float bank_side = (s % 2 == 0) ? 1.0f : -1.0f;
            const float off_d = hw + 10.0f + static_cast<float>(s % 4) * 5.5f;
            const float rx = std::cos(ang) * r - std::sin(ang) * (bank_side * off_d);
            const float rz = std::sin(ang) * r + std::cos(ang) * (bank_side * off_d);
            const int z = (r < 536.0f) ? 1 : ((r < 1496.0f) ? 2 : ((r < 2456.0f) ? 3 : ((r < 3416.0f) ? 4 : ((r < 4376.0f) ? 5 : 6))));
            const char* tree_id = (z == 1) ? "CommonTree_1"
                : ((z == 2) ? "DeadTree_1"
                : ((z == 3) ? "TwistedTree_1"
                : ((z == 4) ? "Pine_1"
                : ((z == 5) ? "Pine_3" : "CommonTree_3"))));
            if (s % 3 == 0) {
                add_item_xz(tree_id, z, rx, rz, 0.90f + static_cast<float>(s % 3) * 0.14f, 0.85f, false);
            } else if (s % 3 == 1) {
                add_item_xz((z == 3) ? "Fern_1" : "Bush_Common_Flowers", z, rx, rz, 0.92f + static_cast<float>(s % 2) * 0.22f, 0.0f, false);
            } else {
                add_item_xz((z == 2 || z == 3) ? "Rock_Medium_2" : "Rock_Medium_1", z, rx, rz, 0.85f + static_cast<float>(s % 3) * 0.22f, 1.1f, false);
            }
        }
    }

    // Scenic lakeside accents around all lakes
    for (const auto& lk : WorldData::get_lakes()) {
        const int count = (lk.zone == 1) ? 10 : 8;
        for (int i = 0; i < count; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(count)) * TAU_F + 0.22f;
            const float rad_x = lk.rx + 14.0f + static_cast<float>(i % 3) * 6.0f;
            const float rad_z = lk.rz + 14.0f + static_cast<float>((i + 1) % 3) * 6.0f;
            const float lx = lk.cx + std::cos(ang) * rad_x;
            const float lz = lk.cz + std::sin(ang) * rad_z;
            const char* tree_id = (lk.zone == 1) ? ((i % 2 == 0) ? "CommonTree_2" : "CommonTree_1")
                : (lk.swamp ? "TwistedTree_2" : "CommonTree_3");
            if (i % 2 == 0) {
                add_item_xz(tree_id, lk.zone, lx, lz, 0.92f + static_cast<float>(i % 3) * 0.14f, 0.85f, false);
            } else {
                add_item_xz(lk.swamp ? "Mushroom_Common" : "Bush_Common_Flowers", lk.zone, lx, lz, 0.95f, 0.0f, false);
            }
        }
    }
}

void GameWorld::save_game() const {
    const bool save_mounted = m_active_mount_node &&
        (m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Mounting);
    const std::string saved_mount_id = save_mounted ? m_active_mount_id : std::string();
    std::ofstream save("game_save.ini", std::ios::trunc);
    if (!save) return;
    save << "NECROMANT_SAVE 4\n"
         << std::setprecision(9)
         << m_player_pos.X << " " << m_player_pos.Z << " " << m_model_yaw << " " << m_cam_yaw << " " << m_cam_pitch << " " << m_target_zoom << "\n"
         << std::quoted(saved_mount_id) << " "
         << (save_mounted && m_active_mount_id == "lion" && m_lion_flying) << " "
         << m_lion_pitch_deg << " " << m_lion_bank_deg << " " << m_player_pos.Y << " "
         << (save_mounted && !m_on_floor) << "\n"
         << m_player_level << " " << m_player_xp << " " << m_player_xp_next << " " << m_player_gold << " " << m_kills_count << " " << m_talent_points << "\n"
         << m_hp << " " << m_max_hp << " " << m_mana << " " << m_max_mana << "\n"
         << m_known_minions << " " << m_known_tanks << " " << m_known_crossbows << " " << m_known_mages << " " << m_known_cavalry << "\n"
         << m_learned_draft_horse << " " << m_learned_skeleton_horse << " " << m_learned_winged_lion << " "
         << m_learned_fishing << " " << m_learned_raft << " " << m_auto_loot_enabled << "\n";
    save << m_talent_ranks.size() << "\n";
    for (const auto& entry : m_talent_ranks) save << std::quoted(entry.first) << " " << entry.second << "\n";
    save << m_active_quests.size() << "\n";
    for (const auto& quest : m_active_quests) {
        save << std::quoted(quest.quest_id) << " " << quest.ready_to_turn_in << " " << quest.progress.size();
        for (int value : quest.progress) save << " " << value;
        save << "\n";
    }
    save << m_completed_quests.size() << "\n";
    for (const auto& quest_id : m_completed_quests) save << std::quoted(quest_id) << "\n";
    auto write_item = [&](const Item& item) {
        save << std::quoted(item.uid) << " " << std::quoted(item.kind) << " " << std::quoted(item.icon_key) << " "
             << std::quoted(item.effect_id) << " " << std::quoted(item.name) << " " << std::quoted(item.base_name) << " "
             << std::quoted(item.slot) << " " << std::quoted(item.rarity) << " " << std::quoted(item.desc) << " "
             << item.item_level << " " << item.upgrade_level << " " << item.gold_value << " " << item.buy_price << " "
             << item.bag_capacity << " " << item.count << " " << item.stats.intellect << " " << item.stats.stamina << " "
             << item.stats.spell_power << " " << item.stats.armor << " " << item.stats.max_minions << " "
             << item.stats.max_tanks << " " << item.stats.max_crossbow << " " << item.stats.max_mages << " "
             << item.stats.max_cavalry << " " << item.stats.attack_damage << " " << item.valid << "\n";
    };
    save << m_equipped_gear.size() << "\n";
    for (const auto& entry : m_equipped_gear) { save << std::quoted(entry.first) << " "; write_item(entry.second); }
    for (const auto& item : m_bag_slots) write_item(item);
    save << m_inventory.size() << "\n";
    for (const auto& item : m_inventory) write_item(item);
    // Призванная армия — в конце файла, чтобы старые сохранения читались без изменений.
    save << "ARMY " << m_minions.size() << "\n";
    for (const auto& u : m_minions) save << std::quoted(u.unit_type) << " " << u.hp << "\n";
}

void GameWorld::load_game() {
    std::ifstream save("game_save.ini");
    std::string signature;
    int format = 0;
    if (!(save >> signature >> format) || signature != "NECROMANT_SAVE" || (format != 2 && format != 3 && format != 4)) return;
    float saved_x = 0.0f, saved_z = 0.0f, saved_yaw = 0.0f;
    float saved_cam_yaw = 0.0f, saved_cam_pitch = -0.32f, saved_zoom = 11.5f;
    std::string saved_mount_id;
    bool saved_lion_flying = false;
    float saved_lion_pitch = 0.0f, saved_lion_bank = 0.0f;
    float saved_player_y = 0.0f;
    bool saved_mount_airborne = false;
    if (!(save >> saved_x >> saved_z >> saved_yaw >> saved_cam_yaw >> saved_cam_pitch >> saved_zoom)) return;
    if (format >= 3 && !(save >> std::quoted(saved_mount_id) >> saved_lion_flying >> saved_lion_pitch >> saved_lion_bank >> saved_player_y)) return;
    if (format >= 4 && !(save >> saved_mount_airborne)) return;
    if (!(save >> m_player_level >> m_player_xp >> m_player_xp_next >> m_player_gold >> m_kills_count >> m_talent_points)) return;
    if (!(save >> m_hp >> m_max_hp >> m_mana >> m_max_mana)) return;
    if (!(save >> m_known_minions >> m_known_tanks >> m_known_crossbows >> m_known_mages >> m_known_cavalry)) return;
    if (!(save >> m_learned_draft_horse >> m_learned_skeleton_horse >> m_learned_winged_lion
              >> m_learned_fishing >> m_learned_raft >> m_auto_loot_enabled)) return;
    if (m_learned_draft_horse) m_pending_auto_slots.push_back("mount_draft_horse");
    if (m_learned_skeleton_horse) m_pending_auto_slots.push_back("mount_skeleton_horse");
    if (m_learned_winged_lion) m_pending_auto_slots.push_back("mount_winged_lion");
    size_t count = 0;
    if (!(save >> count) || count > 256) return;
    m_talent_ranks.clear();
    for (size_t i = 0; i < count; ++i) {
        std::string id; int rank = 0;
        if (!(save >> std::quoted(id) >> rank)) return;
        m_talent_ranks[id] = clampi(rank, 0, 100);
    }
    if (!(save >> count) || count > 256) return;
    m_active_quests.clear();
    for (size_t i = 0; i < count; ++i) {
        ActiveQuestState quest;
        size_t progress_count = 0;
        if (!(save >> std::quoted(quest.quest_id) >> quest.ready_to_turn_in >> progress_count) || progress_count > 64) return;
        quest.progress.resize(progress_count);
        for (int& value : quest.progress) if (!(save >> value)) return;
        m_active_quests.push_back(std::move(quest));
    }
    if (!(save >> count) || count > 4096) return;
    m_completed_quests.clear();
    for (size_t i = 0; i < count; ++i) {
        std::string quest_id;
        if (!(save >> std::quoted(quest_id))) return;
        m_completed_quests.push_back(std::move(quest_id));
    }
    auto read_item = [&](Item& item) -> bool {
        return static_cast<bool>(save >> std::quoted(item.uid) >> std::quoted(item.kind) >> std::quoted(item.icon_key)
            >> std::quoted(item.effect_id) >> std::quoted(item.name) >> std::quoted(item.base_name)
            >> std::quoted(item.slot) >> std::quoted(item.rarity) >> std::quoted(item.desc)
            >> item.item_level >> item.upgrade_level >> item.gold_value >> item.buy_price >> item.bag_capacity >> item.count
            >> item.stats.intellect >> item.stats.stamina >> item.stats.spell_power >> item.stats.armor
            >> item.stats.max_minions >> item.stats.max_tanks >> item.stats.max_crossbow >> item.stats.max_mages
            >> item.stats.max_cavalry >> item.stats.attack_damage >> item.valid);
    };
    if (!(save >> count) || count > 128) return;
    m_equipped_gear.clear();
    for (size_t i = 0; i < count; ++i) {
        std::string slot;
        Item item;
        if (!(save >> std::quoted(slot)) || !read_item(item)) return;
        m_equipped_gear[slot] = std::move(item);
    }
    for (auto& item : m_bag_slots) if (!read_item(item)) return;
    if (!(save >> count) || count > 10000) return;
    m_inventory.clear();
    m_inventory.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        Item item;
        if (!read_item(item)) return;
        m_inventory.push_back(std::move(item));
    }
    m_saved_army.clear();
    std::string army_tag;
    size_t army_count = 0;
    if (save >> army_tag >> army_count && army_tag == "ARMY" && army_count <= 256) {
        for (size_t i = 0; i < army_count; ++i) {
            std::string type;
            float hp = 0.0f;
            if (!(save >> std::quoted(type) >> hp)) break;
            if (type == "minion" || type == "tank" || type == "mage" || type == "crossbow" || type == "cavalry") {
                m_saved_army.emplace_back(std::move(type), hp);
            }
        }
    }
    saved_x = clampf(saved_x, -6000.0f, 6000.0f);
    saved_z = clampf(saved_z, -6000.0f, 6000.0f);
    const bool restore_mount = (saved_mount_id == "draft" || saved_mount_id == "skeleton" || saved_mount_id == "lion");
    const bool restore_lion_flight = restore_mount && saved_mount_id == "lion" && saved_lion_flying;
    const bool restore_mount_airborne = restore_mount && (saved_mount_airborne || restore_lion_flight);
    m_player_pos.set(saved_x, restore_mount_airborne ? saved_player_y : effective_ground_y(saved_x, saved_z), saved_z);
    m_on_floor = !restore_mount_airborne;
    m_model_yaw = saved_yaw;
    m_cam_yaw = saved_cam_yaw;
    m_cam_pitch = clampf(saved_cam_pitch, -1.25f, 0.35f);
    m_target_zoom = clampf(saved_zoom, 4.0f, 32.0f);
    m_current_zoom = m_target_zoom;
    m_player_level = clampi(m_player_level, 1, 1000);
    m_player_xp = std::max(0, m_player_xp);
    m_player_xp_next = std::max(1, m_player_xp_next);
    m_player_gold = std::max(0, m_player_gold);
    m_kills_count = std::max(0, m_kills_count);
    m_talent_points = std::max(0, m_talent_points);
    m_hp = clampf(m_hp, 1.0f, std::max(1.0f, m_max_hp));
    m_mana = clampf(m_mana, 0.0f, std::max(1.0f, m_max_mana));
    if (m_player_root) m_player_root->setPosition(m_player_pos);
    if (m_player_visual) m_player_visual->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));
    apply_player_stats(false);
    if (restore_mount) {
        toggle_mount(saved_mount_id);
        if (m_active_mount_node) {
            const bool is_saved_lion = saved_mount_id == "lion";
            const bool is_saved_draft = saved_mount_id == "draft";
            const std::string saved_model_id = is_saved_lion ? "winged_lion" : (is_saved_draft ? "horse_draft" : "horse_skeleton");
            const SkinnedModelAsset& saved_asset = is_saved_lion ? m_winged_lion_asset : (is_saved_draft ? m_horse_draft_asset : m_horse_skeleton_asset);
            const ModelAdjustment saved_adjustment = get_model_adjustment(saved_model_id);
            m_active_mount_node->setPosition(irr::core::vector3df(0.0f, saved_adjustment.ground_offset, 0.0f));
            m_active_mount_node->setRotation(compose_model_rotation(
                0.0f, saved_asset, saved_adjustment,
                restore_lion_flight ? clampf(saved_lion_pitch, -34.0f, 34.0f) : 0.0f,
                restore_lion_flight ? clampf(saved_lion_bank, -22.0f, 22.0f) : 0.0f));
            m_mount_phase = MountPhase::Mounted;
            m_mount_phase_timer = 0.0f;
            m_mount_rider_anim_started = true;
            m_dismount_horse_anim_started = false;
            m_lion_flying = restore_lion_flight;
            m_on_floor = !restore_mount_airborne;
            m_lion_pitch_deg = restore_lion_flight ? clampf(saved_lion_pitch, -34.0f, 34.0f) : 0.0f;
            m_lion_bank_deg = restore_lion_flight ? clampf(saved_lion_bank, -22.0f, 22.0f) : 0.0f;
            m_prev_cam_yaw_lion = m_cam_yaw;
            m_player_vel.set(0.0f, 0.0f, 0.0f);
            if (m_player_root) m_player_root->setPosition(m_player_pos);
            play_player_clip("mounted_idle", 1.0f, true);
            sync_mount_minion_visibility();
        }
    }
}

void GameWorld::create_player() {
    if (!m_smgr) return;

    m_necro_asset = m_loader.load_skinned_gltf("assets/models/Necromancer.gltf", ModelLoader::necromancer_clips());
    m_minion_assets["minion"] = m_loader.load_skinned_gltf("assets/models/Skeleton_Minion_v2.glb", ModelLoader::skeleton_clips());
    m_minion_assets["tank"] = m_loader.load_skinned_gltf("assets/models/Skeleton_Tank.glb", ModelLoader::skeleton_clips());
    if (!m_minion_assets.count("mage") || !m_minion_assets["mage"].valid) {
        m_minion_assets["mage"] = m_loader.load_skinned_gltf("assets/models/Skeleton_Mage.glb", ModelLoader::skeleton_clips());
    }
    m_minion_assets["crossbow"] = m_loader.load_skinned_gltf("assets/models/Skeleton_Crossbowman.glb", ModelLoader::skeleton_clips());
    m_minion_assets["cavalry"] = m_loader.load_skinned_gltf("assets/models/Skeleton_Cavalry_Rapier.glb", ModelLoader::cavalry_clips(), true);

    m_player_pos.set(0.0f, effective_ground_y(0.0f, 0.0f), 0.0f);
    m_cam_yaw = 0.0f;
    m_model_yaw = 0.0f;

    m_player_root = m_smgr->addEmptySceneNode();
    m_player_root->setPosition(m_player_pos);

    m_player_visual = m_smgr->addEmptySceneNode(m_player_root);
    m_player_visual->setRotation(irr::core::vector3df(0.0f, 180.0f, 0.0f));

    if (m_necro_asset.valid) {
        m_player_anim = m_smgr->addAnimatedMeshSceneNode(m_necro_asset.mesh, m_player_visual);
        if (m_player_anim) {
            const ModelAdjustment adj = get_model_adjustment("necromancer");
            m_player_base_scale = (1.70f / std::max(0.1f, m_necro_asset.height)) * adj.scale;
            m_player_base_y = model_ground_offset(m_necro_asset, m_player_base_scale, adj) + adj.ground_offset;
            m_player_anim->setScale(irr::core::vector3df(m_player_base_scale));
            m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y, 0.0f));
            m_player_anim->setRotation(compose_model_rotation(0.0f, m_necro_asset, adj));
            play_player_clip("idle", 1.0f, true);
        }
    }

    // Golden ground ring under player (elevated cleanly to avoid Z-fighting)
    irr::scene::IMesh* pring = create_torus_mesh(0.62f, 0.72f, 16, 5, color_f(0.96f, 0.62f, 0.04f, 0.85f), true);
    if (auto* rn = m_smgr->addMeshSceneNode(pring, m_player_root)) {
        rn->setPosition(irr::core::vector3df(0.0f, 0.06f, 0.0f));
        rn->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
    }
    pring->drop();

    // Bone Shield orbiting cage
    m_bone_shield_root = m_smgr->addEmptySceneNode(m_player_visual);
    m_bone_shield_root->setPosition(irr::core::vector3df(0.0f, 1.05f, 0.34f));
    m_bone_shield_root->setVisible(false);

    irr::scene::IMesh* seg_m = create_cylinder_mesh(0.055f, 0.065f, 0.14f, 8, color_f(0.92f, 0.95f, 0.98f), false);
    for (int i = 0; i < 6; ++i) {
        if (auto* s = m_smgr->addMeshSceneNode(seg_m, m_bone_shield_root)) {
            s->setPosition(irr::core::vector3df(0.0f, -0.35f + static_cast<float>(i) * 0.15f, 0.02f - std::sin(static_cast<float>(i) * 0.45f) * 0.03f));
        }
    }
    seg_m->drop();

    irr::scene::IMesh* rib_m = create_torus_mesh(0.22f, 0.29f, 14, 6, color_f(0.92f, 0.95f, 0.98f), false);
    for (int i = 0; i < 4; ++i) {
        if (auto* rb = m_smgr->addMeshSceneNode(rib_m, m_bone_shield_root)) {
            rb->setPosition(irr::core::vector3df(0.0f, -0.22f + static_cast<float>(i) * 0.17f, -0.14f));
            rb->setScale(irr::core::vector3df(1.15f, 0.35f, 0.85f));
        }
    }
    rib_m->drop();

    irr::scene::IMesh* core_m = create_sphere_mesh(0.09f, 8, color_f(0.22f, 0.74f, 0.97f), true);
    if (auto* cm = m_smgr->addMeshSceneNode(core_m, m_bone_shield_root)) {
        cm->setPosition(irr::core::vector3df(0.0f, 0.1f, 0.09f));
    }
    core_m->drop();

    // Camera
    m_camera = m_smgr->addCameraSceneNode(nullptr, irr::core::vector3df(0, 5, -10), irr::core::vector3df(0, 1.65f, 0));
    if (m_camera) {
        m_camera->setFOV(60.0f * (PI_F / 180.0f));
        m_camera->setNearValue(0.35f);
        m_camera->setFarValue(m_render_distance);
    }
    create_fishing_nodes();
    update_camera(0.016f);
}

void GameWorld::setup_paperdoll_preview() {
    if (!m_driver || !m_smgr || !m_necro_asset.valid) return;
    m_rtt_tex = m_driver->addRenderTargetTexture(irr::core::dimension2du(256, 360), "char_paperdoll_rtt", irr::video::ECF_A8R8G8B8);
    m_rtt_smgr = m_smgr->createNewSceneManager(false);
    if (!m_rtt_smgr) return;

    m_rtt_smgr->setAmbientLight(irr::video::SColorf(0.75f, 0.78f, 0.86f, 1.0f));
    auto* l = m_rtt_smgr->addLightSceneNode(nullptr, irr::core::vector3df(2.0f, 3.0f, 3.0f), irr::video::SColorf(1.0f, 0.96f, 0.90f), 25.0f);
    if (l) {
        l->getLightData().DiffuseColor = irr::video::SColorf(1.0f, 0.96f, 0.90f);
    }
    irr::scene::IMesh* ped = create_cylinder_mesh(0.75f, 0.85f, 0.14f, 24, color_f(0.24f, 0.28f, 0.36f), false);
    if (auto* pn = m_rtt_smgr->addMeshSceneNode(ped)) {
        pn->setPosition(irr::core::vector3df(0, -0.07f, 0));
        pn->setMaterialFlag(irr::video::EMF_FOG_ENABLE, false);
        m_rtt_pedestal = pn;
    }
    ped->drop();

    m_rtt_necro = m_rtt_smgr->addAnimatedMeshSceneNode(m_necro_asset.mesh);
    if (m_rtt_necro) {
        const ModelAdjustment adj = get_model_adjustment("necromancer");
        const float sc = m_player_base_scale * (2.0f / 2.05f);
        m_rtt_necro->setScale(irr::core::vector3df(sc));
        m_rtt_necro->setPosition(irr::core::vector3df(0.0f, model_ground_offset(m_necro_asset, sc, adj) + adj.ground_offset, 0.0f));
        m_rtt_necro->setRotation(compose_model_rotation(180.0f, m_necro_asset, adj));
        m_rtt_necro->setAutomaticCulling(irr::scene::EAC_OFF);
        m_rtt_necro->setMaterialFlag(irr::video::EMF_FOG_ENABLE, false);
        m_rtt_necro->setMaterialFlag(irr::video::EMF_LIGHTING, false);
        m_rtt_necro->setVisible(true);
        auto it = m_necro_asset.clips.find("idle");
        if (it != m_necro_asset.clips.end()) {
            const irr::f32 f = it->second.start_frame;
            m_rtt_necro->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
            m_rtt_necro->setAnimationSpeed(0.0f);
            m_rtt_necro->setLoopMode(false);
            m_rtt_necro->setCurrentFrame(f);
        }
    }
    m_rtt_cam = m_rtt_smgr->addCameraSceneNode(nullptr, irr::core::vector3df(0.0f, 1.15f, 3.15f), irr::core::vector3df(0.0f, 1.02f, 0.0f));
    if (m_rtt_cam) {
        m_rtt_cam->setAspectRatio(256.0f / 360.0f);
        m_rtt_cam->setFOV(45.0f * (PI_F / 180.0f));
        m_rtt_cam->setNearValue(0.05f);
        m_rtt_cam->setFarValue(40.0f);
        m_rtt_smgr->setActiveCamera(m_rtt_cam);
    }
    m_rtt_portrait_cam = m_rtt_smgr->addCameraSceneNode(nullptr, irr::core::vector3df(0.0f, 1.32f, 1.35f), irr::core::vector3df(0.0f, 1.28f, 0.0f));
    if (m_rtt_portrait_cam) {
        m_rtt_portrait_cam->setAspectRatio(1.0f);
        m_rtt_portrait_cam->setFOV(38.0f * (PI_F / 180.0f));
        m_rtt_portrait_cam->setNearValue(0.05f);
        m_rtt_portrait_cam->setFarValue(40.0f);
    }
    if (!m_player_portrait_tex) {
        m_player_portrait_tex = m_driver->addRenderTargetTexture(irr::core::dimension2du(128, 128), "portrait_photo_player", irr::video::ECF_A8R8G8B8);
    }
    m_player_portrait_dirty = true;
    m_player_portrait_warmup_frames = 6;
    m_player_portrait_last_ms = 0;
}

irr::video::ITexture* GameWorld::render_character_preview(float spin_yaw_deg, float delta) {
    (void)delta;
    if (!m_driver || !m_rtt_tex || !m_rtt_smgr || !m_rtt_necro) return nullptr;
    (void)pop_char_equip_anim_trigger();
    const ModelAdjustment adj = get_model_adjustment("necromancer");
    m_rtt_necro->setRotation(compose_model_rotation(180.0f + spin_yaw_deg, m_necro_asset, adj));
    if (m_necro_asset.mesh) {
        float idle_f = 0.0f;
        const auto it = m_necro_asset.clips.find("idle");
        if (it != m_necro_asset.clips.end() && it->second.valid) idle_f = it->second.start_frame;
        m_necro_asset.mesh->animateMesh(idle_f, 1.0f);
        m_necro_asset.mesh->skinMesh();
    }
    m_driver->setRenderTarget(m_rtt_tex, true, true, irr::video::SColor(255, 8, 11, 20));
    m_rtt_smgr->drawAll();
    // Restore the main framebuffer without clearing it: HUD rendering happens
    // after the 3D scene, so clearing here turns the entire inventory screen black.
    m_driver->setRenderTarget(nullptr, false, false);
    if (m_driver) {
        const irr::core::dimension2du ssz = m_driver->getScreenSize();
        m_driver->setViewPort(irr::core::recti(0, 0, static_cast<irr::s32>(ssz.Width), static_cast<irr::s32>(ssz.Height)));
    }
    return m_rtt_tex;
}

irr::video::ITexture* GameWorld::capture_static_portrait(const SkinnedModelAsset& asset,
                                                         const ModelAdjustment& adj,
                                                         const std::string& tex_name,
                                                         irr::video::SColor bg_col,
                                                         irr::video::ITexture* existing_tex,
                                                         bool face_crop) {
    if (!m_driver || !m_smgr || !asset.valid || !asset.mesh) return existing_tex;
    if (!m_portrait_smgr) {
        m_portrait_smgr = m_smgr->createNewSceneManager(false);
        if (!m_portrait_smgr) return existing_tex;
        m_portrait_smgr->setAmbientLight(irr::video::SColorf(0.86f, 0.88f, 0.94f, 1.0f));
        auto* l = m_portrait_smgr->addLightSceneNode(nullptr, irr::core::vector3df(1.2f, 2.4f, 3.6f), irr::video::SColorf(1.05f, 1.0f, 0.94f), 30.0f);
        if (l) {
            l->getLightData().DiffuseColor = irr::video::SColorf(1.05f, 1.0f, 0.94f);
        }
        m_portrait_cam = m_portrait_smgr->addCameraSceneNode(nullptr, irr::core::vector3df(0.0f, 1.2f, 2.0f), irr::core::vector3df(0.0f, 1.2f, 0.0f));
        if (m_portrait_cam) {
            m_portrait_cam->setAspectRatio(1.0f);
            m_portrait_cam->setFOV(36.0f * (PI_F / 180.0f));
            m_portrait_cam->setNearValue(0.10f);
            m_portrait_cam->setFarValue(30.0f);
        }
    }
    if (m_portrait_cam) m_portrait_smgr->setActiveCamera(m_portrait_cam);

    irr::video::ITexture* tex = existing_tex;
    if (!tex) {
        tex = m_driver->addRenderTargetTexture(irr::core::dimension2du(128, 128), tex_name.c_str(), irr::video::ECF_A8R8G8B8);
    }
    if (!tex) return nullptr;

    // Ensure shared skinned mesh sits in its static idle pose before framing and rendering.
    float idle_f = 0.0f;
    const auto clip_it = asset.clips.find("idle");
    if (clip_it != asset.clips.end() && clip_it->second.valid) {
        idle_f = clip_it->second.start_frame;
    }
    asset.mesh->animateMesh(idle_f, 1.0f);
    asset.mesh->skinMesh();

    irr::scene::IAnimatedMeshSceneNode* node = m_portrait_smgr->addAnimatedMeshSceneNode(asset.mesh);
    if (!node) return tex;

    const float sc = (1.80f / std::max(0.1f, asset.height)) * adj.scale;
    const irr::core::vector3df rot_deg = compose_model_rotation(180.0f, asset, adj);
    const float ground_y = model_ground_offset(asset, sc, adj) + adj.ground_offset;

    node->setScale(irr::core::vector3df(sc));
    node->setRotation(rot_deg);
    node->setPosition(irr::core::vector3df(0.0f, ground_y, 0.0f));
    node->setVisible(true);
    node->setAutomaticCulling(irr::scene::EAC_OFF);
    node->setJointMode(irr::scene::EJUOR_NONE);
    node->setMaterialFlag(irr::video::EMF_LIGHTING, false);
    node->setMaterialFlag(irr::video::EMF_FOG_ENABLE, false);
    node->setMaterialFlag(irr::video::EMF_BACK_FACE_CULLING, false);
    node->setMaterialFlag(irr::video::EMF_ZBUFFER, true);
    node->setMaterialFlag(irr::video::EMF_ZWRITE_ENABLE, true);

    node->setFrameLoop(static_cast<irr::s32>(idle_f), static_cast<irr::s32>(idle_f));
    node->setAnimationSpeed(0.0f);
    node->setLoopMode(false);
    node->setCurrentFrame(idle_f);
    node->updateAbsolutePosition();

    // Frame reliably from transformed bounding box (no duplicate glTF "Head" joint lookup):
    // face_crop frames waist/chest, shoulders, neck, face, and hood clearly inside 128x128.
    irr::core::matrix4 rm;
    rm.setRotationDegrees(rot_deg);
    irr::core::aabbox3df rb = asset.bounds;
    rm.transformBoxEx(rb);
    const float min_y = rb.MinEdge.Y * sc + ground_y;
    const float max_y = rb.MaxEdge.Y * sc + ground_y;
    const float h = std::max(0.3f, max_y - min_y);
    const float cx = (rb.MinEdge.X + rb.MaxEdge.X) * 0.5f * sc;
    const float cz = (rb.MinEdge.Z + rb.MaxEdge.Z) * 0.5f * sc;
    const float w = std::max(0.3f, (rb.MaxEdge.X - rb.MinEdge.X) * sc);

    const float focus_y = min_y + h * (face_crop ? 0.72f : 0.60f);
    const float dist = face_crop
        ? clampf(std::max(h * 0.88f, 1.38f), 1.38f, 2.25f)
        : std::max(1.15f, std::max(h * 0.85f, w * 0.90f));
    if (m_portrait_cam) {
        m_portrait_cam->setNearValue(0.05f);
        m_portrait_cam->setFarValue(30.0f);
        m_portrait_cam->setAspectRatio(1.0f);
        m_portrait_cam->setFOV(40.0f * (PI_F / 180.0f));
        const float cam_z = std::max(cz + dist, rb.MaxEdge.Z * sc + dist * 0.55f);
        m_portrait_cam->setPosition(irr::core::vector3df(cx, focus_y + h * (face_crop ? 0.03f : 0.02f), cam_z));
        m_portrait_cam->setTarget(irr::core::vector3df(cx, focus_y, cz));
        m_portrait_cam->updateAbsolutePosition();
    }

    // Match render_character_preview's proven D3D9 RTT call sequence without overriding
    // viewport/material/world transform before drawAll().
    m_driver->setRenderTarget(tex, true, true, bg_col);
    m_portrait_smgr->drawAll();
    m_driver->setRenderTarget(nullptr, false, false);
    const irr::core::dimension2du ssz = m_driver->getScreenSize();
    m_driver->setViewPort(irr::core::recti(0, 0, static_cast<irr::s32>(ssz.Width), static_cast<irr::s32>(ssz.Height)));

    node->remove();
    return tex;
}

irr::video::ITexture* GameWorld::get_player_portrait_tex() {
    if (!m_driver || !m_necro_asset.valid || !m_necro_asset.mesh ||
        m_necro_asset.mesh->getMeshBufferCount() == 0) {
        return m_player_portrait_tex;
    }

    const irr::u32 now_ms = m_device ? m_device->getTimer()->getRealTime() : 0u;
    const bool interval_due = (m_player_portrait_last_ms == 0u) || (now_ms >= m_player_portrait_last_ms + 1500u);
    const bool need_render = m_player_portrait_dirty || (m_player_portrait_warmup_frames > 0) || interval_due || !m_player_portrait_tex;
    if (!need_render) return m_player_portrait_tex;

    // Preferred path: reuse the persistent m_rtt_smgr + m_rtt_necro node (proven working in
    // Inventory paperdoll on D3D9) with a dedicated waist-to-hood bust camera and hidden pedestal.
    if (m_rtt_smgr && m_rtt_necro && m_rtt_portrait_cam) {
        if (!m_player_portrait_tex) {
            m_player_portrait_tex = m_driver->addRenderTargetTexture(irr::core::dimension2du(128, 128), "portrait_photo_player", irr::video::ECF_A8R8G8B8);
        }
        if (m_player_portrait_tex) {
            const ModelAdjustment adj = get_model_adjustment("necromancer");
            const irr::core::vector3df prev_rot = m_rtt_necro->getRotation();
            const bool prev_ped_vis = m_rtt_pedestal ? m_rtt_pedestal->isVisible() : false;
            const bool prev_necro_vis = m_rtt_necro->isVisible();
            const irr::core::vector3df front_rot = compose_model_rotation(180.0f, m_necro_asset, adj);

            if (m_rtt_pedestal) m_rtt_pedestal->setVisible(false);
            m_rtt_necro->setVisible(true);
            m_rtt_necro->setRotation(front_rot);

            float idle_f = 0.0f;
            const auto clip_it = m_necro_asset.clips.find("idle");
            if (clip_it != m_necro_asset.clips.end() && clip_it->second.valid) {
                idle_f = clip_it->second.start_frame;
            }
            m_necro_asset.mesh->animateMesh(idle_f, 1.0f);
            m_necro_asset.mesh->skinMesh();

            const float sc = std::max(0.05f, m_rtt_necro->getScale().Y);
            const float ground_y = m_rtt_necro->getPosition().Y;
            irr::core::matrix4 rm;
            rm.setRotationDegrees(front_rot);
            irr::core::aabbox3df rb = m_necro_asset.bounds;
            rm.transformBoxEx(rb);
            const float min_y = rb.MinEdge.Y * sc + ground_y;
            const float max_y = rb.MaxEdge.Y * sc + ground_y;
            const float h = std::max(0.4f, max_y - min_y);
            const float w = std::max(0.3f, (rb.MaxEdge.X - rb.MinEdge.X) * sc);
            const float cx = (rb.MinEdge.X + rb.MaxEdge.X) * 0.5f * sc;
            const float cz = (rb.MinEdge.Z + rb.MaxEdge.Z) * 0.5f * sc;

            // Frame waist/chest, shoulders, neck, face, and hood clearly inside the 128x128 square.
            const float focus_y = min_y + h * 0.76f;
            const float dist = clampf(std::max(h * 0.80f, w * 0.72f), 1.05f, 2.30f);
            const float cam_z = std::max(cz + dist, rb.MaxEdge.Z * sc + dist * 0.55f);

            m_rtt_portrait_cam->setAspectRatio(1.0f);
            m_rtt_portrait_cam->setFOV(38.0f * (PI_F / 180.0f));
            m_rtt_portrait_cam->setNearValue(0.05f);
            m_rtt_portrait_cam->setFarValue(40.0f);
            m_rtt_portrait_cam->setPosition(irr::core::vector3df(cx, focus_y + h * 0.02f, cam_z));
            m_rtt_portrait_cam->setTarget(irr::core::vector3df(cx, focus_y, cz));
            m_rtt_portrait_cam->updateAbsolutePosition();

            m_rtt_smgr->setActiveCamera(m_rtt_portrait_cam);
            m_driver->setRenderTarget(m_player_portrait_tex, true, true, irr::video::SColor(255, 16, 18, 28));
            m_rtt_smgr->drawAll();
            m_driver->setRenderTarget(nullptr, false, false);
            const irr::core::dimension2du ssz = m_driver->getScreenSize();
            m_driver->setViewPort(irr::core::recti(0, 0, static_cast<irr::s32>(ssz.Width), static_cast<irr::s32>(ssz.Height)));

            if (m_rtt_cam) m_rtt_smgr->setActiveCamera(m_rtt_cam);
            m_rtt_necro->setRotation(prev_rot);
            m_rtt_necro->setVisible(prev_necro_vis);
            if (m_rtt_pedestal) m_rtt_pedestal->setVisible(prev_ped_vis);

            m_player_portrait_dirty = false;
            if (m_player_portrait_warmup_frames > 0) --m_player_portrait_warmup_frames;
            m_player_portrait_last_ms = now_ms;
            return m_player_portrait_tex;
        }
    }

    // Fallback if persistent paperdoll scene manager is unavailable.
    m_player_portrait_tex = capture_static_portrait(
        m_necro_asset,
        get_model_adjustment("necromancer"),
        "portrait_photo_player",
        irr::video::SColor(255, 16, 18, 28),
        m_player_portrait_tex,
        true
    );
    m_player_portrait_dirty = (m_player_portrait_tex == nullptr);
    if (m_player_portrait_tex) {
        if (m_player_portrait_warmup_frames > 0) --m_player_portrait_warmup_frames;
        m_player_portrait_last_ms = now_ms;
    }
    return m_player_portrait_tex;
}

irr::video::ITexture* GameWorld::get_monster_portrait_tex(const std::string& variant_id, bool is_boss) {
    const std::string key = (is_boss ? "boss_" : "mob_") + variant_id;
    auto asset_it = m_monster_assets.find(variant_id);
    if (asset_it == m_monster_assets.end() || !asset_it->second.valid) return nullptr;
    const bool need = !m_monster_portrait_cache.count(key) || m_monster_portrait_dirty[key];
    if (need) {
        const std::string adj_id = is_boss ? ("boss_" + variant_id) : variant_id;
        const irr::video::SColor bg = is_boss ? irr::video::SColor(255, 34, 20, 14) : irr::video::SColor(255, 28, 16, 20);
        irr::video::ITexture* existing = m_monster_portrait_cache.count(key) ? m_monster_portrait_cache[key] : nullptr;
        m_monster_portrait_cache[key] = capture_static_portrait(
            asset_it->second,
            get_model_adjustment(adj_id),
            "portrait_photo_" + key,
            bg,
            existing
        );
        m_monster_portrait_dirty[key] = false;
    }
    return m_monster_portrait_cache[key];
}

irr::video::ITexture* GameWorld::get_minion_portrait_tex(const std::string& unit_type) {
    auto cache_it = m_minion_portrait_cache.find(unit_type);
    if (cache_it != m_minion_portrait_cache.end() && cache_it->second) return cache_it->second;
    auto asset_it = m_minion_assets.find(unit_type);
    if (asset_it == m_minion_assets.end() || !asset_it->second.valid) return nullptr;
    const std::string adj_id = "skeleton_" + unit_type;
    const irr::video::SColor bg(255, 16, 30, 38);
    irr::video::ITexture* tex = capture_static_portrait(
        asset_it->second,
        get_model_adjustment(adj_id),
        "portrait_photo_minion_" + unit_type,
        bg,
        nullptr,
        unit_type != "cavalry"
    );
    if (tex) m_minion_portrait_cache[unit_type] = tex;
    return tex;
}

irr::video::ITexture* GameWorld::get_npc_portrait_tex(const std::string& npc_id) {
    auto cache_it = m_npc_portrait_cache.find(npc_id);
    if (cache_it != m_npc_portrait_cache.end() && cache_it->second) return cache_it->second;
    const SkinnedModelAsset* asset = nullptr;
    std::string adj_id = npc_id;
    if (npc_id == "merchant") {
        auto it = m_minion_assets.find("mage");
        if (it != m_minion_assets.end() && it->second.valid) asset = &it->second;
        adj_id = "skeleton_mage";
    } else if (npc_id == "quest_npc" && m_quest_npc_asset.valid) {
        asset = &m_quest_npc_asset;
    } else if (npc_id == "angler_npc" && m_angler_npc_asset.valid) {
        asset = &m_angler_npc_asset;
    } else if (npc_id == "stable_npc" && m_stable_npc_asset.valid) {
        asset = &m_stable_npc_asset;
    }
    if (!asset) return nullptr;
    const irr::video::SColor bg(255, 24, 28, 42);
    irr::video::ITexture* tex = capture_static_portrait(
        *asset,
        get_model_adjustment(adj_id),
        "portrait_photo_npc_" + npc_id,
        bg,
        nullptr,
        true
    );
    if (tex) m_npc_portrait_cache[npc_id] = tex;
    return tex;
}

void GameWorld::spawn_all_zone_encounters() {
    const auto& mdefs = WorldData::get_monster_defs();
    for (const auto& kv : mdefs) {
        std::string ext;
        const size_t dot = kv.second.path.find_last_of('.');
        if (dot != std::string::npos) {
            ext = kv.second.path.substr(dot);
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        }
        m_monster_assets[kv.first] = (ext == ".fbx")
            ? m_loader.load_skinned_fbx(kv.second.path, kv.second.color, ModelLoader::monster_clips())
            : m_loader.load_skinned_gltf(kv.second.path, ModelLoader::monster_clips());
    }

    const auto& zone_specs = WorldData::get_zone_specs();
    const auto& tier_specs = WorldData::get_tier_specs();
    const float golden = 2.39996323f;
    static const char* kTiers[4] = {"light", "medium", "heavy", "elite"};

    auto spawn_enemy = [&](const ZoneSpec& spec, const std::string& variant_id, const std::string& tier_id,
                           int z_level, int mob_lvl, float mx, float mz, bool is_patrol, float patrol_phase) {
        auto it_m = mdefs.find(variant_id);
        if (it_m == mdefs.end()) it_m = mdefs.find("bunny");
        auto it_t = tier_specs.find(tier_id);
        if (it_t == tier_specs.end()) it_t = tier_specs.find("medium");
        const MonsterDef& md = it_m->second;
        const TierSpec& td = it_t->second;

        EnemyUnit e;
        e.id = static_cast<int>(m_enemies.size());
        e.variant_id = md.id;
        e.zone_level = z_level;
        e.mob_level = mob_lvl;
        e.tier = tier_id;
        e.is_boss = (tier_id == "boss");
        e.is_miniboss = (tier_id == "miniboss");
        e.is_patrol = is_patrol;
        e.patrol_phase = patrol_phase;

        if (e.is_boss) e.enemy_name = "Босс: " + md.label;
        else if (e.is_miniboss) e.enemy_name = "Мини-босс: " + md.label;
        else e.enemy_name = td.label + " " + md.label;

        const int lvl_offset = std::max(0, mob_lvl - spec.min_mob_level);
        const float lvl_stat_mult = 1.0f + static_cast<float>(lvl_offset) * 0.08f;
        e.xp_reward = std::max(1, static_cast<int>(std::lround(static_cast<float>(td.xp) * (1.0f + static_cast<float>(mob_lvl - 1) * 0.10f) * 0.70f * 0.60f)));
        e.base_max_hp = std::round(spec.base_hp * td.hp_mult * lvl_stat_mult);
        e.max_hp = std::max(1.0f, std::round(e.base_max_hp * m_admin_enemy_hp));
        e.hp = e.max_hp;
        e.base_damage = std::max(1.0f, std::round(spec.damage * td.dmg_mult * (1.0f + static_cast<float>(lvl_offset) * 0.06f) * 0.5f));
        e.damage = std::max(1.0f, std::round(e.base_damage * m_admin_enemy_damage));
        e.move_speed = spec.speed * ((e.is_boss || e.is_miniboss) ? 0.80f : 0.85f);
        e.patrol_wait_timer = randf_range(0.0f, 3.2f);
        e.attack_range = spec.attack_range * ((e.is_boss || e.is_miniboss) ? 1.25f : 1.0f);
        e.attack_interval = spec.attack_cooldown;
        e.is_ranged = spec.is_ranged;
        e.target_height = md.height;
        e.hover_offset = md.hover;
        e.fallback_color = md.color;
        e.tier_color = td.color;
        e.tier_scale = td.scale_mult;
        e.ai_timer = randf_range(0.0f, 0.22f);

        const float my = effective_ground_y(mx, mz);
        e.pos.set(mx, my, mz);
        e.home_pos = e.pos;
        e.patrol_anchor = e.pos;

        const int idx = static_cast<int>(m_enemies.size());
        m_enemies.push_back(e);
        m_enemy_grid[cell_key(mx, mz, 32.0f)].push_back(idx);
        if (e.is_boss || e.is_miniboss) {
            m_boss_miniboss_indices.push_back(idx);
        }
    };

    for (const auto& spec : zone_specs) {
        const float span = spec.max_radius - spec.min_radius;
        const float zone_area = PI_F * (spec.max_radius * spec.max_radius - spec.min_radius * spec.min_radius);
        // One roaming group per roughly 96 x 96 game-meter cell so total enemy count matches the doubled island cleanly.
        const int pack_count = std::max(8, static_cast<int>(std::lround(zone_area / (96.0f * 96.0f))));
        const int target_mob_count = pack_count * 5;
        int pack_total = 0;

        for (int p_idx = 0; p_idx < pack_count; ++p_idx) {
            const int band_idx = p_idx % 4;
            const int pack_size = std::min(5, target_mob_count - pack_total);
            float r_center = 0.0f;
            float a_center = 0.0f;
            const float area_t = (static_cast<float>(p_idx) + 0.5f) / static_cast<float>(pack_count);
            r_center = std::sqrt(spec.min_radius * spec.min_radius + area_t * (spec.max_radius * spec.max_radius - spec.min_radius * spec.min_radius));
            a_center = static_cast<float>(p_idx) * golden + static_cast<float>(spec.level) * 0.37f;
            const float pack_cx = std::cos(a_center) * r_center;
            const float pack_cz = std::sin(a_center) * r_center;
            const std::string& pack_variant = spec.normal_variants[static_cast<size_t>(p_idx) % spec.normal_variants.size()];

            for (int m_idx = 0; m_idx < pack_size; ++m_idx) {
                const float local_a = static_cast<float>(m_idx) * golden + static_cast<float>(p_idx) * 0.7f;
                const float local_r = 1.6f + std::sqrt(static_cast<float>(m_idx + 1)) * 1.7f;
                float mx = pack_cx + std::cos(local_a) * local_r;
                float mz = pack_cz + std::sin(local_a) * local_r;
                const float cur_r = std::sqrt(mx * mx + mz * mz);
                if (cur_r > 0.01f) {
                    const float target_r = clampf(cur_r, spec.min_radius + 2.0f, spec.max_radius - 2.0f);
                    mx = (mx / cur_r) * target_r;
                    mz = (mz / cur_r) * target_r;
                }
                const auto dry = find_dry_spawn_xz(mx, mz, spec.min_radius, spec.max_radius);
                mx = dry.X;
                mz = dry.Y;
                const float radial_t = (std::sqrt(mx * mx + mz * mz) - spec.min_radius) / std::max(1.0f, span);
                const std::string tier_id = (m_idx == 0 && band_idx >= 2) ? std::string("elite") : std::string(kTiers[std::min(3, band_idx + ((m_idx % 5 == 0) ? 1 : 0))]);
                const int mob_lvl = compute_mob_level_for_zone(spec, tier_id, radial_t);
                const std::string& v_id = (m_idx % 3 != 0) ? pack_variant : spec.normal_variants[static_cast<size_t>(p_idx + m_idx) % spec.normal_variants.size()];
                spawn_enemy(spec, v_id, tier_id, spec.level, mob_lvl, mx, mz, true, static_cast<float>(m_idx) * 1.1f);
            }
            pack_total += pack_size;
        }

        const int patrol_count = std::max(4, std::min(5, spec.mob_count / 200));
        for (int pt_idx = 0; pt_idx < patrol_count; ++pt_idx) {
            const int band_idx = pt_idx % 4;
            const float r0 = spec.min_radius + span * (static_cast<float>(band_idx) * 0.22f + 0.05f);
            const float r1 = spec.min_radius + span * (static_cast<float>(band_idx + 1) * 0.22f);
            const float pr = (pt_idx == 0) ? (spec.min_radius + 10.0f) : lerpf(r0, r1, std::fmod(static_cast<float>(pt_idx) * 0.41f, 1.0f));
            const float pa = (pt_idx == 0) ? (PI_F * 0.5f) : ((static_cast<float>(pt_idx) / static_cast<float>(patrol_count)) * TAU_F + std::fmod(static_cast<float>(pt_idx) * golden, 0.45f));
            const auto dry = find_dry_spawn_xz(std::cos(pa) * pr, std::sin(pa) * pr, spec.min_radius, spec.max_radius);
            const float radial_t = (dry.getLength() - spec.min_radius) / std::max(1.0f, span);
            const std::string& v_id = spec.normal_variants[static_cast<size_t>(pt_idx) % spec.normal_variants.size()];
            const std::string tier_id = kTiers[band_idx];
            const int mob_lvl = compute_mob_level_for_zone(spec, tier_id, radial_t);
            spawn_enemy(spec, v_id, tier_id, spec.level, mob_lvl, dry.X, dry.Y, true, static_cast<float>(pt_idx) * 0.85f);
        }

        const float mb_r = spec.min_radius + span * 0.90f;
        for (int j = 0; j < spec.miniboss_count; ++j) {
            const float ma = (static_cast<float>(j) / static_cast<float>(spec.miniboss_count)) * TAU_F + 0.25f;
            const auto dry = find_dry_spawn_xz(std::cos(ma) * mb_r, std::sin(ma) * mb_r, spec.min_radius, spec.max_radius);
            const int mob_lvl = compute_mob_level_for_zone(spec, "miniboss", 1.0f);
            spawn_enemy(spec, spec.boss_variant, "miniboss", spec.level, mob_lvl, dry.X, dry.Y, false, 0.0f);
        }
    }

    // Zone 7 Boss Beach
    const float boss_mid_r = (BOSS_ZONE_MIN_RADIUS + BOSS_ZONE_MAX_RADIUS) * 0.5f;
    static const char* kBossVariants[6] = {"mushroom_king", "orc_skull", "demon", "yeti", "blue_demon", "orc"};
    const ZoneSpec& z6_spec = zone_specs.back();

    for (int i = 0; i < 6; ++i) {
        const std::string v_id = kBossVariants[i];
        const float a = (static_cast<float>(i) / 6.0f) * TAU_F;
        const float r = boss_mid_r + ((i % 2 == 0) ? 68.0f : -68.0f);
        const auto dry = find_dry_spawn_xz(std::cos(a) * r, std::sin(a) * r, BOSS_ZONE_MIN_RADIUS + 20.0f, BOSS_ZONE_MAX_RADIUS - 20.0f);
        const int b_lvl = (i % 2 == 0) ? 31 : 32;
        spawn_enemy(z6_spec, v_id, "boss", 7, b_lvl, dry.X, dry.Y, false, 0.0f);
    }
    for (int p = 0; p < 6; ++p) {
        const std::string v_id = kBossVariants[(p + 2) % 6];
        const float a = (static_cast<float>(p) / 6.0f) * TAU_F + 0.09f;
        const float r = boss_mid_r + ((p % 3 == 0) ? -96.0f : ((p % 3 == 1) ? 0.0f : 96.0f));
        const auto dry = find_dry_spawn_xz(std::cos(a) * r, std::sin(a) * r, BOSS_ZONE_MIN_RADIUS + 20.0f, BOSS_ZONE_MAX_RADIUS - 20.0f);
        const int e_lvl = (p % 2 == 0) ? 30 : 31;
        spawn_enemy(z6_spec, v_id, "elite", 7, e_lvl, dry.X, dry.Y, true, static_cast<float>(p) * 0.7f);
    }
}

void GameWorld::update(float delta, const KeyBindings& keys, const bool* key_down, bool ui_blocks_world) {
    m_elapsed_sec += static_cast<double>(delta);

    // Keep the sanctuary's boundary and dais markings stationary.
    // Water surface texture animation remains enabled below for lakes/ocean.
    for (auto* wn : m_water_nodes) {
        if (!wn || wn->getMaterialCount() == 0) continue;
        irr::core::matrix4& tm = wn->getMaterial(0).getTextureMatrix(0);
        irr::core::vector3df tr = tm.getTranslation();
        tr.X = std::fmod(tr.X + delta * 0.042f, 1.0f);
        tr.Y = std::fmod(tr.Y + delta * 0.026f, 1.0f);
        tm.setTextureTranslate(tr.X, tr.Y);
    }
    update_player(delta, keys, key_down, ui_blocks_world);
    update_portals(delta);
    update_camera(delta);
    update_fishing(delta);
    update_fishing_visuals();
    update_minions(delta);

    m_cull_timer += delta;
    if (m_cull_timer >= 0.10f) {
        m_cull_timer = 0.0f;
        update_enemies_and_culling(0.10f);
    }
    // Tick active enemies every frame
    {
        for (int idx : m_active_enemy_indices) {
            if (idx < 0 || idx >= static_cast<int>(m_enemies.size())) continue;
            EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
            const auto asset_it = m_monster_assets.find(e.variant_id);
            const SkinnedModelAsset dummy_asset;
            const SkinnedModelAsset& m_asset = (asset_it != m_monster_assets.end()) ? asset_it->second : dummy_asset;
            const ModelAdjustment madj = get_model_adjustment(e.is_boss ? ("boss_" + e.variant_id) : e.variant_id);
            if (e.dead) {
                e.death_elapsed += delta;
                const bool has_death_clip = m_asset.valid && m_asset.clips.count("death") > 0;
                if (e.anim_node) {
                    const float yaw = e.model_yaw * (180.0f / PI_F) + 180.0f;
                    if (has_death_clip) {
                        const float fall = smoothstep_val(0.0f, 0.55f, e.death_elapsed);
                        const float desired_h = e.target_height * e.tier_scale;
                        const float sc = (desired_h / std::max(0.05f, m_asset.height)) * madj.scale;
                        const float death_y = -m_asset.death_min_y * sc + e.hover_offset + madj.ground_offset + 0.02f;
                        e.anim_node->setRotation(compose_model_rotation(yaw, m_asset, madj, 0.0f, 0.0f));
                        e.anim_node->setPosition(irr::core::vector3df(0.0f, lerpf(e.model_base_y, death_y, fall), 0.0f));
                    } else {
                        const float fall = smoothstep_val(0.0f, 0.62f, e.death_elapsed);
                        const float side = (e.id % 2 == 0) ? 1.0f : -1.0f;
                        e.anim_node->setRotation(compose_model_rotation(yaw, m_asset, madj, 0.0f, side * 88.0f * fall));
                        e.anim_node->setPosition(irr::core::vector3df(0.0f, lerpf(e.model_base_y, 0.22f, fall), 0.0f));
                    }
                }
                if (e.death_elapsed >= 3.0f && e.root) e.root->setVisible(false);
                continue;
            }
            if (e.is_culled) continue;

            e.attack_cooldown = std::max(0.0f, e.attack_cooldown - delta);
            e.slow_timer = std::max(0.0f, e.slow_timer - delta);
            e.curse_timer = std::max(0.0f, e.curse_timer - delta);
            if (e.curse_timer <= 0.0f) {
                e.curse_vuln = 0.0f;
                e.curse_weaken = 0.0f;
            }
            e.root_timer = std::max(0.0f, e.root_timer - delta);
            e.hit_flash_timer = std::max(0.0f, e.hit_flash_timer - delta);
            e.attack_anim_timer = std::max(0.0f, e.attack_anim_timer - delta);
            e.player_aggro_timer = std::max(0.0f, e.player_aggro_timer - delta);
            e.player_threat_memory_timer = std::max(0.0f, e.player_threat_memory_timer - delta);
            e.ai_timer -= delta;

            const float base_aggro_r = e.is_boss ? 18.0f : (e.is_miniboss ? 15.0f : 12.5f);
            if (e.ai_timer <= 0.0f) {
                e.ai_timer = 0.22f;
                if (e.cached_target_kind == 1) {
                    e.player_threat_memory_timer = std::max(e.player_threat_memory_timer, 8.0f);
                }
                if (e.cached_target_kind == 2) {
                    // Keep mobs engaged against the Necromancer even if their skeleton target falls.
                    e.player_aggro_timer = std::max(e.player_aggro_timer, 10.0f);
                }

                int best_kind = 0;
                int best_minion = -1;
                const float pr_sq = m_player_pos.X * m_player_pos.X + m_player_pos.Z * m_player_pos.Z;
                const bool player_outside_safe = (!m_dead && pr_sq > SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS);
                if (!player_outside_safe) {
                    e.player_aggro_timer = 0.0f;
                }
                const float home_d_sq = e.pos.getDistanceFromSQ(e.home_pos);
                const float eff_player_aggro_r = (e.player_aggro_timer > 0.0f && home_d_sq <= 65.0f * 65.0f) ? 58.0f : base_aggro_r;
                float best_d_sq = base_aggro_r * base_aggro_r;

                const float body_h_aggro = std::max(0.8f, e.target_height * e.tier_scale);
                if (player_outside_safe) {
                    const float p_dy = m_player_pos.Y - (e.pos.Y + e.hover_offset);
                    const bool flying_above_melee = (!e.is_ranged) && (p_dy > body_h_aggro + 0.8f || p_dy < -body_h_aggro - 1.25f);
                    const float d_sq = m_player_pos.getDistanceFromSQ(e.pos);
                    if (!flying_above_melee && d_sq < eff_player_aggro_r * eff_player_aggro_r) {
                        best_d_sq = d_sq;
                        best_kind = 1;
                    }
                }
                if (!m_on_raft) {
                    for (int m_i = 0; m_i < static_cast<int>(m_minions.size()); ++m_i) {
                        const MinionUnit& u = m_minions[static_cast<size_t>(m_i)];
                        if (!is_minion_active(u) || u.airborne) continue;
                        if (u.pos.X * u.pos.X + u.pos.Z * u.pos.Z <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS) continue;
                        float d_sq = u.pos.getDistanceFromSQ(e.pos);
                        // Tanks generate stronger threat and pull aggro from nearby enemies.
                        if (u.unit_type == "tank") d_sq *= 0.55f;
                        if (d_sq < best_d_sq) {
                            best_d_sq = d_sq;
                            best_kind = 2;
                            best_minion = m_i;
                        }
                    }
                }
                e.cached_target_kind = best_kind;
                e.cached_target_minion = best_minion;

                if (e.is_patrol && e.cached_target_kind == 0) {
                    const float adx = e.patrol_anchor.X - e.pos.X;
                    const float adz = e.patrol_anchor.Z - e.pos.Z;
                    if (adx * adx + adz * adz <= 0.64f) {
                        e.patrol_wait_timer -= 0.22f;
                        if (e.patrol_wait_timer <= 0.0f) {
                            e.patrol_phase += randf_range(1.1f, 2.4f);
                            const float roam_r = randf_range(2.2f, 4.8f);
                            const float px = e.home_pos.X + std::cos(e.patrol_phase) * roam_r;
                            const float pz = e.home_pos.Z + std::sin(e.patrol_phase) * roam_r;
                            if (px * px + pz * pz > (SAFE_ZONE_RADIUS + 2.0f) * (SAFE_ZONE_RADIUS + 2.0f) &&
                                WorldData::get_water_level_at(px, pz) < -500.0f) {
                                e.patrol_anchor.set(px, e.home_pos.Y, pz);
                            }
                            e.patrol_wait_timer = randf_range(2.2f, 4.8f);
                        }
                    }
                }
            }

            irr::core::vector3df target_pos;
            bool has_target = false;
            if (e.cached_target_kind == 1 && !m_dead &&
                (m_player_pos.X * m_player_pos.X + m_player_pos.Z * m_player_pos.Z > SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS)) {
                target_pos = m_player_pos;
                has_target = true;
            } else if (e.cached_target_kind == 2 && e.cached_target_minion >= 0 &&
                       e.cached_target_minion < static_cast<int>(m_minions.size()) &&
                       is_minion_active(m_minions[static_cast<size_t>(e.cached_target_minion)])) {
                target_pos = m_minions[static_cast<size_t>(e.cached_target_minion)].pos;
                has_target = true;
            } else {
                e.cached_target_kind = 0;
            }

            const float eff_speed = e.move_speed * ((e.slow_timer > 0.0f) ? 0.55f : 1.0f);
            bool is_moving = false;

            if (has_target) {
                const float dx = target_pos.X - e.pos.X;
                const float dz = target_pos.Z - e.pos.Z;
                const float dy = target_pos.Y - (e.pos.Y + e.hover_offset);
                const float dist = std::sqrt(dx * dx + dz * dz);
                const float dist_3d = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float body_h = std::max(0.8f, e.target_height * e.tier_scale);
                const float body_r = ((e.is_boss || e.is_miniboss) ? 1.05f : 0.55f) * e.tier_scale;
                const float target_r = (e.cached_target_kind == 1 && m_mount_phase == MountPhase::Mounted) ? 0.55f : 0.35f;
                const float eff_attack_range = e.is_ranged
                    ? e.attack_range
                    : std::min(e.attack_range, body_r + target_r + 0.25f);
                const bool vertical_in_reach = e.is_ranged
                    ? true
                    : (dy <= body_h * 0.95f && dy >= -1.25f);
                const bool target_in_range = e.is_ranged
                    ? (dist_3d <= eff_attack_range)
                    : (dist <= eff_attack_range && vertical_in_reach);
                e.model_yaw = lerp_angle(e.model_yaw, std::atan2(dx, dz), std::min(1.0f, delta * 9.0f));
                if (e.root_timer > 0.0f && !target_in_range) {
                    e.vel.X = 0.0f;
                    e.vel.Z = 0.0f;
                } else if (!e.is_ranged && !vertical_in_reach && dist <= eff_attack_range) {
                    // Target is flying above or far below this melee enemy's body height: hold position, do not hit.
                    e.vel.X = move_toward_f(e.vel.X, 0.0f, 22.0f * delta);
                    e.vel.Z = move_toward_f(e.vel.Z, 0.0f, 22.0f * delta);
                } else if (e.is_ranged ? (dist_3d > eff_attack_range) : (dist > eff_attack_range)) {
                    const float inv = 1.0f / std::max(0.001f, dist);
                    const float nx = e.pos.X + dx * inv * eff_speed * delta;
                    const float nz = e.pos.Z + dz * inv * eff_speed * delta;
                    if (nx * nx + nz * nz > (SAFE_ZONE_RADIUS + 0.6f) * (SAFE_ZONE_RADIUS + 0.6f)) {
                        e.vel.X = dx * inv * eff_speed;
                        e.vel.Z = dz * inv * eff_speed;
                        is_moving = true;
                    } else {
                        e.vel.X = move_toward_f(e.vel.X, 0.0f, 22.0f * delta);
                        e.vel.Z = move_toward_f(e.vel.Z, 0.0f, 22.0f * delta);
                    }
                } else if (target_in_range) {
                    e.vel.X = move_toward_f(e.vel.X, 0.0f, 22.0f * delta);
                    e.vel.Z = move_toward_f(e.vel.Z, 0.0f, 22.0f * delta);
                    if (e.attack_cooldown <= 0.0f) {
                        e.attack_cooldown = e.attack_interval;
                        e.attack_anim_timer = 0.45f;
                        play_enemy_clip(e, e.is_ranged ? "attack_ranged" : "attack", 1.15f, true);
                        if (m_audio) {
                            const std::string action = e.is_ranged ? ".ranged" : ".melee";
                            const std::string base_key = "mob." + e.variant_id + action;
                            const std::string boss_key = "mob.boss_" + e.variant_id + action;
                            if (!(e.is_boss && m_audio->play_custom_sound(boss_key)) &&
                                !m_audio->play_custom_sound(base_key) &&
                                !m_audio->play_custom_sound(e.is_ranged ? "mob.all.ranged" : "mob.all.melee")) {
                                m_audio->play_enemy_attack(enemy_voice_of(e.variant_id), e.is_boss || e.is_miniboss);
                            }
                        }
                        const float eff_dmg = e.damage * std::max(0.30f, 1.0f - e.curse_weaken);
                        if (e.is_ranged) {
                            spawn_enemy_orb(e.pos + irr::core::vector3df(0, 1.3f, 0),
                                            target_pos + irr::core::vector3df(0, 1.0f, 0),
                                            e.cached_target_kind, e.cached_target_minion, eff_dmg);
                        } else if (e.cached_target_kind == 1) {
                            damage_player(eff_dmg, idx);
                        } else if (e.cached_target_kind == 2 && e.cached_target_minion >= 0 &&
                                   e.cached_target_minion < static_cast<int>(m_minions.size()) &&
                                   is_minion_active(m_minions[static_cast<size_t>(e.cached_target_minion)])) {
                            damage_minion(e.cached_target_minion, eff_dmg, idx);
                        }
                    }
                }
            } else {
                const irr::core::vector3df anchor = e.is_patrol ? e.patrol_anchor : e.home_pos;
                const float dx = anchor.X - e.pos.X;
                const float dz = anchor.Z - e.pos.Z;
                const float d_home = std::sqrt(dx * dx + dz * dz);
                if (d_home > 0.75f) {
                    const float pspd = eff_speed * (e.is_patrol ? 0.34f : 0.48f);
                    e.vel.X = (dx / d_home) * pspd;
                    e.vel.Z = (dz / d_home) * pspd;
                    e.model_yaw = lerp_angle(e.model_yaw, std::atan2(dx, dz), std::min(1.0f, delta * 4.5f));
                    is_moving = true;
                } else {
                    e.vel.X = move_toward_f(e.vel.X, 0.0f, 18.0f * delta);
                    e.vel.Z = move_toward_f(e.vel.Z, 0.0f, 18.0f * delta);
                }
            }

            e.pos.X += e.vel.X * delta;
            e.pos.Z += e.vel.Z * delta;
            // Separate nearby enemies so their paths do not overlap.
            for (int other_idx : m_active_enemy_indices) {
                if (other_idx == idx || other_idx < 0 || other_idx >= static_cast<int>(m_enemies.size())) continue;
                const EnemyUnit& other = m_enemies[static_cast<size_t>(other_idx)];
                if (other.dead) continue;
                float sx = e.pos.X - other.pos.X;
                float sz = e.pos.Z - other.pos.Z;
                float d2 = sx * sx + sz * sz;
                const float min_sep = 2.65f;
                if (d2 < min_sep * min_sep) {
                    if (d2 < 0.0001f) { sx = ((e.id + other.id) % 2 == 0) ? 1.0f : -1.0f; sz = 0.25f; d2 = sx * sx + sz * sz; }
                    const float d = std::sqrt(d2);
                    const float push = (min_sep - d) * 0.52f;
                    e.pos.X += (sx / d) * push;
                    e.pos.Z += (sz / d) * push;
                }
            }
            e.pos.Y = effective_ground_y(e.pos.X, e.pos.Z);
            if (e.root) e.root->setPosition(e.pos);
            if (e.anim_node) {
                const float e_cam_dist_sq = e.pos.getDistanceFromSQ(m_player_pos);
                const std::string locomotion_clip = is_moving ? (has_target ? "move" : "walk") : "idle";
                if (e.attack_anim_timer <= 0.0f && e.hit_flash_timer <= 0.0f) {
                    if (!has_target && e_cam_dist_sq > 30.0f * 30.0f) {
                        e.anim_node->setAnimationSpeed(0.0f);
                    } else {
                        play_enemy_clip(e, locomotion_clip, is_moving && !has_target ? 0.90f : 1.0f);
                    }
                }
                const bool has_locomotion_clip = m_asset.valid && m_asset.clips.find(locomotion_clip) != m_asset.clips.end();
                const std::string attack_clip = e.is_ranged ? "attack_ranged" : "attack";
                const bool has_attack_clip = m_asset.valid && m_asset.clips.find(attack_clip) != m_asset.clips.end();
                const float yaw_deg = e.model_yaw * (180.0f / PI_F) + 180.0f;
                if (!has_locomotion_clip) {
                    e.anim_phase = std::fmod(e.anim_phase + delta * (is_moving ? 6.0f : 1.8f), TAU_F);
                    const float bob = is_moving
                        ? std::fabs(std::sin(e.anim_phase)) * 0.055f
                        : std::sin(e.anim_phase) * 0.012f;
                    const float attack_phase = clampf(1.0f - e.attack_anim_timer / 0.45f, 0.0f, 1.0f);
                    const float attack_lean = (e.attack_anim_timer > 0.0f)
                        ? std::sin(attack_phase * PI_F) * 8.0f : 0.0f;
                    const float roll = std::sin(e.anim_phase) * (is_moving ? 2.0f : 0.45f);
                    e.anim_node->setPosition(irr::core::vector3df(0.0f, e.model_base_y + bob, 0.0f));
                    e.anim_node->setRotation(compose_model_rotation(yaw_deg, m_asset, madj, -attack_lean, roll));
                } else {
                    e.anim_node->setPosition(irr::core::vector3df(0.0f, e.model_base_y, 0.0f));
                    const float attack_phase = clampf(1.0f - e.attack_anim_timer / 0.45f, 0.0f, 1.0f);
                    const float attack_lean = (!has_attack_clip && e.attack_anim_timer > 0.0f)
                        ? std::sin(attack_phase * PI_F) * 11.0f : 0.0f;
                    e.anim_node->setRotation(compose_model_rotation(yaw_deg, m_asset, madj, -attack_lean, 0.0f));
                }
            }
        }
    }

    update_projectiles_and_vfx(delta);
    update_pickups(delta);
    for (int fi = static_cast<int>(m_floating_texts.size()) - 1; fi >= 0; --fi) {
        m_floating_texts[static_cast<size_t>(fi)].age += delta;
        if (m_floating_texts[static_cast<size_t>(fi)].age >= m_floating_texts[static_cast<size_t>(fi)].duration) {
            m_floating_texts.erase(m_floating_texts.begin() + fi);
        }
    }

    m_minimap_timer += delta;
    if (m_minimap_timer >= 0.18f) {
        m_minimap_timer = 0.0f;
        refresh_minimap_blips();
    }
}

void GameWorld::update_player(float delta, const KeyBindings& keys, const bool* key_down, bool ui_blocks_world) {
    m_skull_cd = std::max(0.0f, m_skull_cd - delta);
    m_nova_cd = std::max(0.0f, m_nova_cd - delta);
    m_shield_cd = std::max(0.0f, m_shield_cd - delta);
    m_heal_cd = std::max(0.0f, m_heal_cd - delta);
    m_recall_cd = std::max(0.0f, m_recall_cd - delta);
    m_curse_cd = std::max(0.0f, m_curse_cd - delta);
    m_corpse_cd = std::max(0.0f, m_corpse_cd - delta);
    m_grip_cd = std::max(0.0f, m_grip_cd - delta);
    m_frenzy_cd = std::max(0.0f, m_frenzy_cd - delta);
    m_staff_swing_cd = std::max(0.0f, m_staff_swing_cd - delta);
    bool buff_expired = false;
    if (m_bone_shield_timer > 0.0f) {
        m_bone_shield_timer = std::max(0.0f, m_bone_shield_timer - delta);
        if (m_bone_shield_timer <= 0.0f && m_syn_magic_blood) buff_expired = true;
    }
    m_blood_frenzy_timer = std::max(0.0f, m_blood_frenzy_timer - delta);
    m_action_lock_timer = std::max(0.0f, m_action_lock_timer - delta);

    if (m_scroll_power_timer > 0.0f) {
        m_scroll_power_timer = std::max(0.0f, m_scroll_power_timer - delta);
        if (m_scroll_power_timer <= 0.0f) buff_expired = true;
    }
    if (m_scroll_armor_timer > 0.0f) {
        m_scroll_armor_timer = std::max(0.0f, m_scroll_armor_timer - delta);
        if (m_scroll_armor_timer <= 0.0f) buff_expired = true;
    }
    m_active_buff_order.erase(
        std::remove_if(m_active_buff_order.begin(), m_active_buff_order.end(), [&](const std::string& id) {
            if (id == "scroll_power") return m_scroll_power_timer <= 0.0f;
            if (id == "scroll_armor") return m_scroll_armor_timer <= 0.0f;
            if (id == "bone_shield") return m_bone_shield_timer <= 0.0f;
            if (id == "blood_frenzy") return m_blood_frenzy_timer <= 0.0f;
            return true;
        }),
        m_active_buff_order.end()
    );
    if (buff_expired) {
        apply_player_stats(false);
        reconcile_squad_caps();
    }

    if (m_bone_shield_root) {
        m_bone_shield_root->setVisible(m_bone_shield_timer > 0.0f && !m_dead);
        if (m_bone_shield_root->isVisible()) {
            m_bone_shield_root->setPosition(irr::core::vector3df(0.0f, 1.05f + std::sin(static_cast<float>(m_elapsed_sec) * 5.0f) * 0.04f, 0.34f));
        }
    }

    if (m_dead) {
        m_is_swimming = false;
        m_player_swim_blend = 0.0f;
        m_player_swim_pitch_deg = 0.0f;
        clear_swim_bone_pose(m_player_anim, m_player_swim_joint_active);
        clear_swim_bone_pose(m_player_anim, m_mounted_cast_joint_active);
        m_horse_rear_timer = 0.0f;
        m_mounted_cast_timer = 0.0f;
        m_respawn_timer -= delta;
        if (m_player_anim && m_necro_asset.clips.count("death") > 0) {
            const ModelAdjustment p_adj = get_model_adjustment("necromancer");
            const float death_y = -m_necro_asset.death_min_y * m_player_base_scale + p_adj.ground_offset + 0.02f;
            const float fall = smoothstep_val(2.5f, 1.9f, m_respawn_timer);
            m_player_anim->setPosition(irr::core::vector3df(0.0f, lerpf(m_player_base_y, death_y, fall), 0.0f));
        }
        if (m_respawn_timer <= 0.0f) {
            m_dead = false;
            m_hp = m_max_hp;
            m_mana = m_max_mana;
            m_player_pos.set(0.0f, effective_ground_y(0.0f, 0.0f), 0.0f);
            m_player_vel.set(0, 0, 0);
            if (m_player_root) m_player_root->setPosition(m_player_pos);
            if (m_player_anim) m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y, 0.0f));
            play_player_clip("idle", 1.0f, true);
            push_toast("Некромант возрождён в Святилище");
        }
        return;
    }

    const float radial_dist = std::sqrt(m_player_pos.X * m_player_pos.X + m_player_pos.Z * m_player_pos.Z);
    const bool in_safe = (radial_dist <= SAFE_ZONE_RADIUS);
    m_mana = std::min(m_max_mana, m_mana + m_mana_regen * (in_safe ? 2.2f : 1.0f) * delta);
    if (in_safe && m_hp < m_max_hp) {
        m_hp = std::min(m_max_hp, m_hp + 22.0f * delta);
    }

    const float terrain_y = WorldData::get_terrain_height(m_player_pos.X, m_player_pos.Z);
    const float water_y = WorldData::get_water_level_at(m_player_pos.X, m_player_pos.Z);
    const float water_depth = (water_y > -500.0f) ? (water_y - terrain_y) : 0.0f;
    const bool in_shallow = (!m_on_raft && water_y > -500.0f && water_depth > 0.10f && m_player_pos.Y <= water_y + 0.25f);
    const float swim_depth_thresh = m_is_swimming ? 0.72f : 0.92f;
    const bool was_swimming = m_is_swimming;
    m_is_swimming = (!m_lion_flying && !m_on_raft && water_y > -500.0f && water_depth > swim_depth_thresh && m_player_pos.Y <= water_y + 0.25f);
    if (m_is_swimming && (m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Mounting)) {
        force_dismount_instant();
        push_toast("В глубокой воде скакун отозван");
    }

    const bool is_mounted_now = (m_mount_phase == MountPhase::Mounted);
    const bool is_on_lion = is_mounted_now && (m_active_mount_id == "lion");
    if (!is_on_lion) {
        m_lion_flying = false;
        m_lion_takeoff_timer = 0.0f;
        m_lion_land_timer = 0.0f;
        m_lion_pitch_deg = 0.0f;
        m_lion_bank_deg = 0.0f;
        m_prev_cam_yaw_lion = m_cam_yaw;
    }
    const float pre_horiz_spd = std::hypot(m_player_vel.X, m_player_vel.Z);
    bool mount_launched_forward_jump = false;
    float mount_launch_speed = 0.0f;
    if (m_horse_rear_timer > 0.0f) {
        m_horse_rear_timer = std::max(0.0f, m_horse_rear_timer - delta);
    }
    if (m_lion_takeoff_timer > 0.0f) {
        m_lion_takeoff_timer = std::max(0.0f, m_lion_takeoff_timer - delta);
    }
    if (m_lion_land_timer > 0.0f) {
        m_lion_land_timer = std::max(0.0f, m_lion_land_timer - delta);
    }
    if (m_mounted_cast_timer > 0.0f) {
        m_mounted_cast_timer = std::max(0.0f, m_mounted_cast_timer - delta);
    }
    const bool mount_locked = (m_mount_phase == MountPhase::Mounting) ||
                              (m_mount_phase == MountPhase::Dismounting && !m_dismount_horse_anim_started);
    const bool jump_held = !ui_blocks_world && !mount_locked && key_down[keys.jump] && m_portal_cast_remaining <= 0.0f;
    const bool lion_descend_held = !ui_blocks_world && !mount_locked &&
        (key_down[irr::KEY_LCONTROL] || key_down[irr::KEY_RCONTROL]);
    float god_vertical_input = 0.0f;
    if (m_god_mode) {
        god_vertical_input = !ui_blocks_world ? ((key_down[keys.jump] ? 1.0f : 0.0f) -
            ((key_down[irr::KEY_LCONTROL] || key_down[irr::KEY_RCONTROL]) ? 1.0f : 0.0f)) : 0.0f;
        m_is_swimming = false;
        m_on_floor = false;
    } else if (m_on_raft) {
        if (jump_held) {
            m_on_raft = false;
            if (m_raft_node) m_raft_node->setVisible(false);
            set_minions_raft_state(false);
            m_player_vel.Y = JUMP_VELOCITY * 0.9f;
            m_on_floor = false;
            cancel_fishing(false);
        } else {
            m_player_vel.Y = 0.0f;
            m_on_floor = true;
        }
    } else if (m_is_swimming) {
        if (jump_held) {
            m_player_vel.Y = JUMP_VELOCITY * 0.85f;
            m_is_swimming = false;
            m_on_floor = false;
        } else {
            const float target_swim_y = compute_swim_root_y(
                m_player_pos.X, m_player_pos.Z, m_necro_asset,
                m_player_base_scale, m_player_base_y, m_player_swim_pitch_deg, 0.72f, 0.0f
            );
            m_player_vel.Y = clampf((target_swim_y - m_player_pos.Y) * 10.5f, -6.0f, 6.0f);
        }
    } else if (is_on_lion && m_lion_flying) {
        // Свободный 3D-полёт на Крылатом льве (скорость и угол по камере рассчитываются ниже).
        m_on_floor = false;
    } else if (m_on_floor) {
        if (is_on_lion && jump_held) {
            // Взлёт на Крылатом льве (без рывка лошадиного прыжка).
            m_lion_flying = true;
            m_lion_takeoff_timer = 0.65f;
            m_lion_land_timer = 0.0f;
            m_prev_cam_yaw_lion = m_cam_yaw;
            m_player_vel.Y = 7.8f;
            m_on_floor = false;
            push_toast("Полёт: ПКМ + мышь + W/Shift — 3D-полёт, Пробел — вверх, Ctrl — вниз");
        } else if (is_mounted_now && jump_held) {
            if (pre_horiz_spd <= 0.65f && !key_down[keys.move_forward] && !key_down[keys.move_back]) {
                // Stationary Space on horse -> Rear up on hind legs ("на дыбы") without jumping vertically.
                if (m_horse_rear_timer <= 0.0f) {
                    m_horse_rear_timer = m_horse_rear_duration;
                    const bool is_draft = (m_active_mount_id == "draft");
                    const std::string model_id = is_draft ? "horse_draft" : "horse_skeleton";
                    const SkinnedModelAsset& ha = is_draft ? m_horse_draft_asset : m_horse_skeleton_asset;
                    play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "rear", 1.0f, true);
                    play_player_clip("mounted_idle", 0.90f, true);
                }
                m_player_vel.Y = 0.0f;
                m_on_floor = true;
            } else {
                // Moving Space on horse -> real sweeping forward running leap!
                m_horse_rear_timer = 0.0f;
                const bool fast_leap = (pre_horiz_spd > 7.5f || key_down[keys.sprint] || key_down[irr::KEY_LSHIFT] || key_down[irr::KEY_RSHIFT]);
                const float jump_v = fast_leap ? (JUMP_VELOCITY * 1.06f) : (JUMP_VELOCITY * 0.94f);
                const float eff_grav = GRAVITY * 0.78f;
                m_mounted_jump_flight_time = (2.0f * jump_v) / eff_grav;
                m_player_vel.Y = jump_v;
                m_on_floor = false;
                mount_launched_forward_jump = true;
                mount_launch_speed = std::max(pre_horiz_spd * 1.24f, fast_leap ? 14.2f : 9.2f);
            }
        } else {
            const float jump_v = JUMP_VELOCITY;
            m_player_vel.Y = jump_held ? jump_v : 0.0f;
            if (jump_held) m_on_floor = false;
        }
    } else {
        const float eff_grav = is_mounted_now ? (GRAVITY * 0.78f) : GRAVITY;
        m_player_vel.Y -= eff_grav * delta;
    }

    float fb_input = 0.0f;
    float lr_input = 0.0f;
    if (!ui_blocks_world && !mount_locked && m_portal_cast_remaining <= 0.0f) {
        if (key_down[keys.move_forward]) fb_input += 1.0f;
        if (key_down[keys.move_back]) fb_input -= 1.0f;
        if (key_down[keys.move_right]) lr_input += 1.0f;
        if (key_down[keys.move_left]) lr_input -= 1.0f;
    }

    const float fly_pitch = (m_god_mode || (is_on_lion && m_lion_flying)) ? m_cam_pitch : 0.0f;
    const irr::core::vector3df cam_fwd(std::sin(m_cam_yaw) * std::cos(fly_pitch),
                                       std::sin(fly_pitch),
                                       std::cos(m_cam_yaw) * std::cos(fly_pitch));
    const irr::core::vector3df cam_right(std::cos(m_cam_yaw), 0.0f, -std::sin(m_cam_yaw));

    irr::core::vector3df direction(0, 0, 0);
    bool is_turning = false;
    if (m_mouse_look) {
        direction = cam_fwd * fb_input + cam_right * lr_input;
    } else {
        if (std::fabs(lr_input) > 0.01f) {
            m_cam_yaw += lr_input * TURN_SPEED * delta;
            is_turning = true;
        }
        const irr::core::vector3df fwd_new(std::sin(m_cam_yaw) * std::cos(fly_pitch),
                                             std::sin(fly_pitch),
                                             std::cos(m_cam_yaw) * std::cos(fly_pitch));
        direction = fwd_new * fb_input;
    }

    if (direction.getLengthSQ() > 0.0001f) direction.normalize();
    else direction.set(0, 0, 0);

    const bool is_sprinting = !ui_blocks_world && (key_down[keys.sprint] || key_down[irr::KEY_LSHIFT] || key_down[irr::KEY_RSHIFT]);
    const float shield_boost = (m_bone_shield_timer > 0.0f)
        ? ((m_bone_shield_rank >= 3) ? 1.26f : ((m_bone_shield_rank >= 2) ? 1.22f : 1.18f))
        : 1.0f;
    const float water_mult = m_is_swimming ? 0.70f : (in_shallow ? 0.84f : 1.0f);
    float base_speed = is_sprinting ? SPRINT_SPEED : (m_walk_mode ? (WALK_SPEED * 0.5f) : RUN_SPEED);
    if (m_mount_phase == MountPhase::Mounted) {
        if (m_lion_flying) {
            base_speed = is_sprinting ? (SPRINT_SPEED * 2.05f) : (RUN_SPEED * 1.75f);
        } else if (m_active_mount_id == "lion") {
            // У льва на земле только шаг и обычный бег, ускорения по Shift нет.
            base_speed = m_walk_mode ? (WALK_SPEED * 0.5f) : (RUN_SPEED * 1.45f);
        } else {
            base_speed = is_sprinting ? (SPRINT_SPEED * 1.80f) : (m_walk_mode ? (WALK_SPEED * 0.5f) : (RUN_SPEED * 1.45f));
        }
    }
    const float target_speed = m_on_raft
        ? (is_sprinting ? 13.4f : 10.2f)
        : (base_speed * shield_boost * water_mult * (m_god_mode ? m_fly_speed : 1.0f));
    const bool grounded_or_swim = m_on_floor || m_is_swimming || m_on_raft || m_lion_flying;

    if (m_god_mode) {
        m_player_vel.X = direction.X * target_speed;
        m_player_vel.Z = direction.Z * target_speed;
        m_player_vel.Y = direction.Y * target_speed + god_vertical_input * 9.0f * m_fly_speed;
        if (direction.getLengthSQ() > 0.0f) {
            const float desired_yaw = std::atan2(direction.X, direction.Z);
            m_model_yaw = lerp_angle(m_model_yaw, desired_yaw, std::min(1.0f, delta * 14.0f));
        } else if (m_mouse_look || is_turning) {
            m_model_yaw = lerp_angle(m_model_yaw, m_cam_yaw, std::min(1.0f, delta * 14.0f));
        }
    } else if (is_on_lion && m_lion_flying) {
        const float vert_in = (jump_held ? 9.5f : 0.0f) - (lion_descend_held ? 9.5f : 0.0f);
        if (direction.getLengthSQ() > 0.0f) {
            const float steer_k = std::min(1.0f, delta * 7.5f);
            m_player_vel.X = lerpf(m_player_vel.X, direction.X * target_speed, steer_k);
            m_player_vel.Z = lerpf(m_player_vel.Z, direction.Z * target_speed, steer_k);
            m_player_vel.Y = lerpf(m_player_vel.Y, direction.Y * target_speed + vert_in, steer_k);
            const float desired_yaw = std::atan2(direction.X, direction.Z);
            m_model_yaw = lerp_angle(m_model_yaw, desired_yaw, std::min(1.0f, delta * 14.0f));
        } else {
            m_player_vel.X = move_toward_f(m_player_vel.X, 0.0f, target_speed * 5.0f * delta);
            m_player_vel.Z = move_toward_f(m_player_vel.Z, 0.0f, target_speed * 5.0f * delta);
            m_player_vel.Y = lerpf(m_player_vel.Y, vert_in, std::min(1.0f, delta * 6.5f));
            if (m_mouse_look || is_turning) {
                m_model_yaw = lerp_angle(m_model_yaw, m_cam_yaw, std::min(1.0f, delta * 14.0f));
            }
        }
    } else if (mount_launched_forward_jump) {
        // Carry strong forward leap direction & burst momentum off the ground.
        irr::core::vector3df launch_dir = (direction.getLengthSQ() > 0.001f)
            ? direction
            : irr::core::vector3df(std::sin(m_model_yaw), 0.0f, std::cos(m_model_yaw));
        m_player_vel.X = launch_dir.X * mount_launch_speed;
        m_player_vel.Z = launch_dir.Z * mount_launch_speed;
        const float desired_yaw = std::atan2(launch_dir.X, launch_dir.Z);
        m_model_yaw = lerp_angle(m_model_yaw, desired_yaw, std::min(1.0f, delta * 14.0f));
    } else if (is_mounted_now && m_horse_rear_timer > 0.0f) {
        // Keep horse planted on hind hooves during rear animation; cancel rear if player starts riding forward.
        if (std::fabs(fb_input) > 0.1f) {
            m_horse_rear_timer = 0.0f;
            m_player_vel.X = direction.X * target_speed;
            m_player_vel.Z = direction.Z * target_speed;
            const float desired_yaw = std::atan2(direction.X, direction.Z);
            m_model_yaw = lerp_angle(m_model_yaw, desired_yaw, std::min(1.0f, delta * 14.0f));
        } else {
            m_player_vel.X = move_toward_f(m_player_vel.X, 0.0f, 32.0f * delta);
            m_player_vel.Z = move_toward_f(m_player_vel.Z, 0.0f, 32.0f * delta);
        }
    } else if (direction.getLengthSQ() > 0.0f) {
        if (grounded_or_swim) {
            m_player_vel.X = direction.X * target_speed;
            m_player_vel.Z = direction.Z * target_speed;
        } else if (is_mounted_now) {
            // Preserve forward leap momentum while airborne on a horse (gentle steering only).
            const float cur_air_spd = std::max(std::hypot(m_player_vel.X, m_player_vel.Z), target_speed);
            m_player_vel.X = lerpf(m_player_vel.X, direction.X * cur_air_spd, std::min(1.0f, delta * 2.4f));
            m_player_vel.Z = lerpf(m_player_vel.Z, direction.Z * cur_air_spd, std::min(1.0f, delta * 2.4f));
        } else {
            m_player_vel.X = lerpf(m_player_vel.X, direction.X * target_speed, std::min(1.0f, delta * 5.2f));
            m_player_vel.Z = lerpf(m_player_vel.Z, direction.Z * target_speed, std::min(1.0f, delta * 5.2f));
        }
        const float desired_yaw = std::atan2(direction.X, direction.Z);
        m_model_yaw = lerp_angle(m_model_yaw, desired_yaw, std::min(1.0f, delta * 14.0f));
    } else {
        if (grounded_or_swim) {
            m_player_vel.X = move_toward_f(m_player_vel.X, 0.0f, target_speed * 8.0f * delta);
            m_player_vel.Z = move_toward_f(m_player_vel.Z, 0.0f, target_speed * 8.0f * delta);
        } else if (is_mounted_now) {
            // Very low drag in air so horse leap keeps sailing smoothly forward.
            m_player_vel.X = move_toward_f(m_player_vel.X, 0.0f, 0.6f * delta);
            m_player_vel.Z = move_toward_f(m_player_vel.Z, 0.0f, 0.6f * delta);
        } else {
            m_player_vel.X = move_toward_f(m_player_vel.X, 0.0f, 2.2f * delta);
            m_player_vel.Z = move_toward_f(m_player_vel.Z, 0.0f, 2.2f * delta);
        }
        if (m_mouse_look || is_turning) {
            m_model_yaw = lerp_angle(m_model_yaw, m_cam_yaw, std::min(1.0f, delta * 14.0f));
        }
    }

    // Integrate motion + slope slide + island bounds + cylinder collisions
    float nx = m_player_pos.X + m_player_vel.X * delta;
    float nz = m_player_pos.Z + m_player_vel.Z * delta;
    if (!m_god_mode) resolve_cylinder_collisions(nx, nz, 0.45f);

    const float nr = std::sqrt(nx * nx + nz * nz);
    if (nr > ARENA_RADIUS - 2.0f) {
        const float sc = (ARENA_RADIUS - 2.0f) / nr;
        nx *= sc;
        nz *= sc;
    }

    const float next_ground_y = effective_ground_y(nx, nz);
    const float next_water_y = WorldData::get_water_level_at(nx, nz);
    const float next_water_depth = (next_water_y > -500.0f) ? (next_water_y - next_ground_y) : 0.0f;
    m_player_pos.X = nx;
    m_player_pos.Z = nz;
    if (m_god_mode) {
        m_player_pos.Y += m_player_vel.Y * delta;
    } else if (m_lion_flying) {
        m_player_pos.Y += m_player_vel.Y * delta;
        const float max_y = next_ground_y + WINGED_LION_MAX_ALT;
        if (m_player_pos.Y > max_y) {
            m_player_pos.Y = max_y;
            if (m_player_vel.Y > 0.0f) m_player_vel.Y = 0.0f;
        }
        const float water_floor = (next_water_y > -500.0f) ? (next_water_y + 0.65f) : next_ground_y;
        if (m_player_pos.Y <= next_ground_y + 0.04f && m_player_vel.Y <= 0.0f && m_lion_takeoff_timer <= 0.05f) {
            m_player_pos.Y = next_ground_y;
            m_player_vel.Y = 0.0f;
            m_on_floor = true;
            m_lion_flying = false;
            m_lion_land_timer = 0.55f;
            m_lion_pitch_deg = 0.0f;
            m_lion_bank_deg = 0.0f;
        } else if (next_water_y > -500.0f && m_player_pos.Y < water_floor && m_player_vel.Y < 0.0f) {
            m_player_pos.Y = water_floor;
            m_player_vel.Y = 0.0f;
        }
    } else if (m_on_raft) {
        if (next_water_y < -500.0f || next_water_depth < 0.06f) {
            m_on_raft = false;
            if (m_raft_node) m_raft_node->setVisible(false);
            set_minions_raft_state(false);
            m_player_pos.Y = next_ground_y;
            m_player_vel.Y = 0.0f;
            m_on_floor = true;
            cancel_fishing(false);
            push_toast("Вы сошли с плота на берег");
        } else {
            const float bob = std::sin(static_cast<float>(m_elapsed_sec) * 2.8f) * 0.045f;
            const float pitch_w = std::sin(static_cast<float>(m_elapsed_sec) * 2.2f) * 2.1f;
            const float roll_w = std::cos(static_cast<float>(m_elapsed_sec) * 1.9f) * 1.8f;
            m_raft_pos.set(nx, next_water_y + 0.06f + bob, nz);
            m_raft_yaw = lerp_angle(m_raft_yaw, m_model_yaw, std::min(1.0f, delta * 9.0f));
            m_player_pos.Y = next_water_y + 0.21f + bob;
            m_player_vel.Y = 0.0f;
            m_on_floor = true;
            m_is_swimming = false;
            if (m_raft_node) {
                m_raft_node->setVisible(true);
                m_raft_node->setPosition(m_raft_pos);
                m_raft_node->setRotation(irr::core::vector3df(pitch_w, m_raft_yaw * (180.0f / PI_F), roll_w));
            }
        }
    } else if (m_is_swimming) {
        const float target_swim_y = compute_swim_root_y(
            nx, nz, m_necro_asset, m_player_base_scale, m_player_base_y, m_player_swim_pitch_deg, 0.72f, 0.0f
        );
        m_player_pos.Y = lerpf(m_player_pos.Y, target_swim_y, std::min(1.0f, delta * 12.0f));
        if (m_player_pos.Y < next_ground_y) m_player_pos.Y = next_ground_y;
        m_player_vel.Y = 0.0f;
        m_on_floor = false;
    } else if (was_swimming && !jump_held && m_player_pos.Y <= next_ground_y + 0.35f) {
        m_player_pos.Y = next_ground_y;
        m_player_vel.Y = 0.0f;
        m_on_floor = true;
    } else if (m_on_floor) {
        m_player_pos.Y = next_ground_y;
        m_player_vel.Y = 0.0f;
    } else {
        m_player_pos.Y += m_player_vel.Y * delta;
        if (m_player_pos.Y <= next_ground_y + 0.03f && m_player_vel.Y <= 0.0f) {
            m_player_pos.Y = next_ground_y;
            m_player_vel.Y = 0.0f;
            m_on_floor = true;
        }
    }
    if (!m_on_raft && m_raft_node && m_raft_node->isVisible()) {
        m_raft_node->setVisible(false);
    }

    if (m_player_root) m_player_root->setPosition(m_player_pos);
    if (m_player_visual) m_player_visual->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));

    const float horiz_spd = std::sqrt(m_player_vel.X * m_player_vel.X + m_player_vel.Z * m_player_vel.Z);
    const bool airborne_now = (!m_on_floor && !m_is_swimming && !m_on_raft);
    if (m_was_airborne && !airborne_now) m_landing_squash = 0.16f;
    m_was_airborne = airborne_now;
    m_landing_squash = std::max(0.0f, m_landing_squash - delta);

    if (m_fishing_phase != FishingPhase::Idle && (horiz_spd > 0.35f || airborne_now || m_is_swimming || m_portal_cast_remaining > 0.0f)) {
        if (m_auto_fishing_enabled) {
            m_auto_fishing_enabled = false;
            m_auto_fishing_restart_timer = 0.0f;
        }
        cancel_fishing(true);
    }

    update_movement_audio(delta, horiz_spd);
    update_ambient_audio(delta);
    if (m_audio) m_audio->set_raft_moving(m_on_raft && horiz_spd > 0.7f);
    if (m_on_raft && horiz_spd > 0.7f) {
        m_raft_wake_timer -= delta;
        if (m_raft_wake_timer <= 0.0f) {
            m_raft_wake_timer = 0.28f;
            m_raft_audio_timer -= 0.28f;
            if (m_raft_audio_timer <= 0.0f) {
                m_raft_audio_timer = 1.8f;
                if (m_audio) m_audio->play_raft_move();
            }
            const float wake_x = m_player_pos.X - std::sin(m_raft_yaw) * 1.15f;
            const float wake_z = m_player_pos.Z - std::cos(m_raft_yaw) * 1.15f;
            spawn_pulse_ring(irr::core::vector3df(wake_x, next_water_y + 0.04f, wake_z), color_f(0.68f, 0.94f, 1.0f, 0.62f), 2.5f);
        }
    } else {
        m_raft_audio_timer = 0.0f;
    }

    if ((m_is_swimming || in_shallow) && horiz_spd > 0.6f) {
        m_water_ripple_timer -= delta;
        if (m_water_ripple_timer <= 0.0f) {
            m_water_ripple_timer = m_is_swimming ? 0.34f : 0.42f;
            spawn_pulse_ring(irr::core::vector3df(m_player_pos.X, water_y + 0.04f, m_player_pos.Z), color_f(0.55f, 0.90f, 0.98f, 0.55f), 2.2f);
        }
    }

    if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
        const EnemyUnit& sel = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
        if (sel.dead || sel.is_culled || sel.pos.getDistanceFromSQ(m_player_pos) > 3025.0f) {
            m_selected_enemy_idx = -1;
            if (m_selected_target_kind == TargetKind::Enemy) {
                m_selected_target_kind = TargetKind::None;
            }
        }
    } else if (m_selected_target_kind == TargetKind::Enemy) {
        m_selected_target_kind = TargetKind::None;
    }

    // Automatic staff melee / necrotic bolt combat when auto-attack is enabled (or low mana)
    if (m_auto_attack_enabled && !in_safe && m_fishing_phase == FishingPhase::Idle &&
        m_mount_phase == MountPhase::None &&
        m_staff_swing_cd <= 0.0f && m_action_lock_timer <= 0.0f && m_portal_cast_remaining <= 0.0f) {
        float frenzy_mult = 1.0f;
        if (m_blood_frenzy_timer > 0.0f) {
            frenzy_mult += (m_blood_frenzy_rank >= 3) ? 0.45f : ((m_blood_frenzy_rank == 2) ? 0.35f : 0.25f);
        }
        int melee_idx = -1;
        if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
            const EnemyUnit& sel = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
            const float reach = 3.35f + sel.tier_scale * 0.45f;
            if (!sel.dead && !sel.is_culled && sel.pos.getDistanceFromSQ(m_player_pos) <= reach * reach) {
                melee_idx = m_selected_enemy_idx;
            }
        }
        if (melee_idx < 0) {
            melee_idx = nearest_enemy_within(m_player_pos, 3.35f);
        }
        if (melee_idx >= 0) {
            const EnemyUnit& tgt = m_enemies[static_cast<size_t>(melee_idx)];
            if (!(m_lion_flying && m_mouse_look)) {
                m_model_yaw = std::atan2(tgt.pos.X - m_player_pos.X, tgt.pos.Z - m_player_pos.Z);
                if (m_player_visual) m_player_visual->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));
            }
            m_staff_swing_cd = 1.05f / frenzy_mult;
            m_action_lock_timer = 0.36f;
            play_player_clip("attack", 1.35f, true);
            const bool is_crit = (m_spell_crit_chance > 0.0f && randf01() < m_spell_crit_chance);
            if (m_audio && !m_audio->play_custom_sound("necromancer.auto_attack")) m_audio->play_staff_hit(is_crit);
            const float staff_dmg = static_cast<float>(m_staff_attack_damage) * (is_crit ? m_crit_damage_mult : 1.0f);
            spawn_pulse_ring(tgt.pos, color_f(0.92f, 0.88f, 0.72f), 1.35f);
            damage_enemy(melee_idx, staff_dmg, 0, is_crit);
        } else if (horiz_spd < 1.5f) {
            int ranged_idx = -1;
            if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
                const EnemyUnit& sel = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
                if (!sel.dead && !sel.is_culled && sel.pos.getDistanceFromSQ(m_player_pos) <= 22.0f * 22.0f) {
                    ranged_idx = m_selected_enemy_idx;
                }
            }
            if (ranged_idx >= 0) {
                const EnemyUnit& tgt = m_enemies[static_cast<size_t>(ranged_idx)];
                if (!(m_lion_flying && m_mouse_look)) {
                    m_model_yaw = std::atan2(tgt.pos.X - m_player_pos.X, tgt.pos.Z - m_player_pos.Z);
                    if (m_player_visual) m_player_visual->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));
                }
                m_staff_swing_cd = 1.25f / frenzy_mult;
                m_action_lock_timer = 0.32f;
                play_player_clip("attack", 1.25f, true);
                if (m_audio && !m_audio->play_custom_sound("necromancer.auto_attack")) m_audio->play_bolt_shot();
                const bool is_crit = (m_spell_crit_chance > 0.0f && randf01() < m_spell_crit_chance);
                const float bolt_dmg = static_cast<float>(m_staff_attack_damage) * 0.75f * (is_crit ? m_crit_damage_mult : 1.0f);
                const irr::core::vector3df sp = m_player_pos + irr::core::vector3df(0.0f, 1.35f, 0.0f);
                const irr::core::vector3df ep = tgt.pos + irr::core::vector3df(0.0f, tgt.target_height * tgt.tier_scale * 0.5f, 0.0f);
                irr::scene::ISceneNode* bn = m_smgr ? m_smgr->addMeshSceneNode(create_sphere_mesh(0.14f, 8, color_f(0.42f, 0.92f, 0.74f), true)) : nullptr;
                if (bn) {
                    bn->getMaterial(0).EmissiveColor = color_f(0.28f, 0.85f, 0.65f);
                    bn->setPosition(sp);
                }
                const float dist = sp.getDistanceFrom(ep);
                m_projectiles.push_back({bn, sp, ep, 0.0f, clampf(dist / 36.0f, 0.14f, 0.65f), 3, ranged_idx, -1, false, bolt_dmg, is_crit});
            }
        }
    }

    if (m_player_anim) {
        const ModelAdjustment p_adj = get_model_adjustment("necromancer");
        const bool swimming_active = m_is_swimming && !m_on_raft && !m_god_mode && !m_dead;
        const bool swimming_pose_active = swimming_active && m_action_lock_timer <= 0.0f && m_fishing_phase == FishingPhase::Idle;
        m_player_swim_blend = lerpf(m_player_swim_blend, swimming_active ? 1.0f : 0.0f, std::min(1.0f, delta * 7.5f));
        const float desired_swim_pitch = swimming_active
            ? ((m_action_lock_timer > 0.0f) ? 18.0f : ((horiz_spd > 0.35f) ? (is_sprinting ? 72.0f : 66.0f) : 12.0f))
            : 0.0f;
        m_player_swim_pitch_deg = lerpf(m_player_swim_pitch_deg, desired_swim_pitch, std::min(1.0f, delta * 6.5f));
        if (swimming_active) {
            const float swim_cadence = (horiz_spd > 0.35f) ? (is_sprinting ? 6.2f : 4.8f) : 2.3f;
            m_player_swim_phase = std::fmod(m_player_swim_phase + delta * swim_cadence, TAU_F);
        }

        float target_pitch = 0.0f;
        float target_roll = 0.0f;
        float target_y_off = 0.0f;
        irr::core::vector3df target_sm(1, 1, 1);
        if (m_on_raft) {
            target_pitch = 0.0f;
            target_roll = 0.0f;
            target_y_off = 0.0f;
            target_sm.set(1, 1, 1);
        } else if (swimming_active || m_player_swim_blend > 0.02f) {
            // Negative extra_pitch pitches the local -Z-facing model forward into horizontal swim posture.
            const float swim_move_k = clampf(horiz_spd / 2.2f, 0.0f, 1.0f);
            target_pitch = -m_player_swim_pitch_deg;
            target_roll = std::sin(m_player_swim_phase) * 3.5f * swim_move_k * m_player_swim_blend;
            const float wave_bob = (horiz_spd > 0.35f)
                ? (std::cos(m_player_swim_phase) * 0.045f)
                : (std::sin(static_cast<float>(m_elapsed_sec) * 2.5f) * 0.05f);
            target_y_off = wave_bob * m_player_swim_blend;
        } else if (airborne_now) {
            target_pitch = clampf(-m_player_vel.Y * 1.15f, -10.0f, 8.0f);
            const float st = clampf(std::fabs(m_player_vel.Y) / JUMP_VELOCITY, 0.0f, 1.0f) * 0.05f;
            target_sm.set(1.0f - st * 0.4f, 1.0f + st, 1.0f - st * 0.4f);
        } else if (m_landing_squash > 0.0f) {
            const float sq = m_landing_squash / 0.16f;
            target_sm.set(1.0f + sq * 0.06f, 1.0f - sq * 0.10f, 1.0f + sq * 0.06f);
        }
        float mount_seat_side = 0.0f;
        float mount_seat_lift = 0.0f;
        float mount_seat_back = 0.0f;
        float rear_pitch_lean = 0.0f;
        if (!m_active_mount_id.empty()) {
            const bool is_lion_m = (m_active_mount_id == "lion");
            const bool is_draft_m = (m_active_mount_id == "draft");
            const std::string adj_id = is_lion_m ? "winged_lion" : (is_draft_m ? "horse_draft" : "horse_skeleton");
            const ModelAdjustment hadj = get_model_adjustment(adj_id);
            const float horse_sc = (2.50f / 2.46f) * hadj.scale;
            const float full_lift = is_lion_m
                ? (WINGED_LION_SEAT_LIFT + hadj.ground_offset)
                : ((horse_sc - (2.00f / 2.46f)) * 1.8408f + hadj.ground_offset);
            float lift_k = 0.0f;
            if (m_mount_phase == MountPhase::Mounted) {
                lift_k = 1.0f;
            } else if (m_mount_phase == MountPhase::Mounting && m_mount_rider_anim_started) {
                const float frac = clampf((m_mount_phase_timer - 1.20f) / 1.40f, 0.0f, 1.0f);
                const float u = clampf(frac / 0.50f, 0.0f, 1.0f);
                lift_k = u * u * (3.0f - 2.0f * u);
                // Корень клипа Mount ставим в седло справа (-MOUNT_SIDE_OFFSET): старт (+0.798) совпадает с позицией стояния (0).
                mount_seat_side = -MOUNT_SIDE_OFFSET;
            } else if (m_mount_phase == MountPhase::Dismounting && !m_dismount_horse_anim_started) {
                const float frac = clampf(m_mount_phase_timer / 1.40f, 0.0f, 1.0f);
                const float u = clampf((frac - 0.15f) / 0.50f, 0.0f, 1.0f);
                lift_k = 1.0f - u * u * (3.0f - 2.0f * u);
            }
            mount_seat_lift = full_lift * lift_k;
            if (is_lion_m && m_mount_phase == MountPhase::Mounted && m_lion_flying) {
                rear_pitch_lean = m_lion_pitch_deg * 0.55f;
                if (m_lion_takeoff_timer > 0.0f) {
                    const float u = clampf(m_lion_takeoff_timer / 0.65f, 0.0f, 1.0f);
                    rear_pitch_lean += 6.0f * std::sin(u * PI_F);
                }
            } else if (is_lion_m && m_mount_phase == MountPhase::Mounted && m_lion_takeoff_timer > 0.0f) {
                // Плавный наклон вперёд на взлёте вместо подпрыгивания над седлом.
                const float u = clampf(m_lion_takeoff_timer / 0.65f, 0.0f, 1.0f);
                rear_pitch_lean = 6.0f * std::sin(u * PI_F);
            } else if (!is_lion_m && m_mount_phase == MountPhase::Mounted && m_horse_rear_timer > 0.0f && m_horse_rear_duration > 0.01f) {
                const float u = clampf(1.0f - (m_horse_rear_timer / m_horse_rear_duration), 0.0f, 1.0f);
                float renv = 0.0f;
                if (u < 0.28f) {
                    const float s = u / 0.28f;
                    renv = s * s * (3.0f - 2.0f * s);
                } else if (u < 0.74f) {
                    const float k = (u - 0.28f) / 0.46f;
                    renv = 1.0f + 0.04f * std::sin(k * TAU_F);
                } else {
                    const float s = (u - 0.74f) / 0.26f;
                    renv = 1.0f - s * s * (3.0f - 2.0f * s);
                }
                // Match exact FK SeatPoint offset from Rear clip (+0.225m Y, -0.322m glTF Z -> +0.322m LH Z).
                mount_seat_lift += 0.225f * horse_sc * renv;
                mount_seat_back = 0.322f * horse_sc * renv;
                rear_pitch_lean = -16.0f * renv;
            }
        }
        const float rider_bank = (m_active_mount_id == "lion" && m_mount_phase == MountPhase::Mounted && m_lion_flying)
            ? (m_lion_bank_deg * 0.80f) : 0.0f;
        m_player_anim->setRotation(compose_model_rotation(0.0f, m_necro_asset, p_adj, target_pitch + rear_pitch_lean, target_roll + rider_bank));
        m_player_anim->setPosition(irr::core::vector3df(mount_seat_side, m_player_base_y + target_y_off + mount_seat_lift, mount_seat_back));
        if (m_mount_phase == MountPhase::Mounted && m_active_mount_id == "lion") target_sm.set(1, 1, 1);
        m_player_anim->setScale(target_sm * m_player_base_scale);

        const bool rider_owns_pose = (m_mount_phase == MountPhase::Mounted) ||
                                     (m_mount_phase == MountPhase::Mounting) ||
                                     (m_mount_phase == MountPhase::Dismounting && !m_dismount_horse_anim_started);
        if (rider_owns_pose) {
            update_mount_state(delta, horiz_spd, airborne_now, is_sprinting, is_turning);
            if (m_mount_phase == MountPhase::Mounted && m_active_mount_id == "lion") {
                attach_rider_to_lion_saddle(mount_seat_lift);
            }
            if (m_mount_phase == MountPhase::Mounted && m_mounted_cast_timer > 0.0f) {
                const float norm_t = clampf(1.0f - (m_mounted_cast_timer / std::max(0.01f, m_mounted_cast_duration)), 0.0f, 1.0f);
                apply_mounted_cast_pose(norm_t, m_mounted_cast_kind);
                m_mounted_cast_joint_active = true;
            } else if (m_mounted_cast_joint_active) {
                clear_swim_bone_pose(m_player_anim, m_mounted_cast_joint_active);
            }
        } else {
            if (m_mounted_cast_joint_active) {
                clear_swim_bone_pose(m_player_anim, m_mounted_cast_joint_active);
            }
            if (m_mount_phase == MountPhase::Dismounting || m_dismiss_horse_timer > 0.0f) {
                update_mount_state(delta, horiz_spd, airborne_now, is_sprinting, is_turning);
            }
            if (m_fishing_phase != FishingPhase::Idle) {
                play_player_clip("idle", 0.85f);
            } else if (m_action_lock_timer <= 0.0f) {
                if (m_on_raft) {
                    play_player_clip("idle", 0.90f);
                } else if (airborne_now && !m_god_mode) {
                    play_player_clip((horiz_spd > 1.4f) ? "run" : "idle", (horiz_spd > 1.4f) ? 0.50f : 0.65f);
                } else if (swimming_active) {
                    play_player_clip("idle", 0.85f);
                } else if (horiz_spd <= 0.35f) {
                    play_player_clip(is_turning ? "walk" : "idle", is_turning ? 0.9f : 1.0f);
                } else if (is_sprinting || (!m_walk_mode && horiz_spd > 4.5f)) {
                    play_player_clip("run", clampf(horiz_spd / 7.2f, 0.85f, 1.55f));
                } else {
                    play_player_clip("walk", clampf(horiz_spd / 3.4f, 0.45f, 1.65f));
                }
            }
            if (swimming_pose_active) {
                apply_swim_bone_pose(m_player_root, m_player_visual, m_player_anim, m_model_yaw, m_player_swim_phase, horiz_spd, true);
                m_player_swim_joint_active = true;
            } else if (m_player_swim_joint_active) {
                clear_swim_bone_pose(m_player_anim, m_player_swim_joint_active);
            }
            const bool missing_idle = m_necro_asset.clips.count("idle") == 0;
            const bool missing_walk = m_necro_asset.clips.count("walk") == 0 && m_necro_asset.clips.count("run") == 0;
            if (!m_on_raft && !swimming_active && (missing_idle || (horiz_spd > 0.35f && missing_walk))) {
                m_player_anim_phase = std::fmod(m_player_anim_phase + delta * (horiz_spd > 0.35f ? 7.0f : 1.8f), TAU_F);
                const float bob = horiz_spd > 0.35f ? std::fabs(std::sin(m_player_anim_phase)) * 0.025f : std::sin(m_player_anim_phase) * 0.012f;
                m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y + target_y_off + bob, 0.0f));
                m_player_anim->setRotation(compose_model_rotation(0.0f, m_necro_asset, p_adj, target_pitch, std::sin(m_player_anim_phase) * 1.8f));
            }
        }
    }
}

void GameWorld::update_camera(float delta) {
    if (!m_camera) return;
    const float target_y = m_player_pos.Y + 1.65f;
    if (!m_cam_y_init || std::fabs(target_y - m_cam_smooth_y) > 4.0f) {
        m_cam_smooth_y = target_y;
        m_cam_y_init = true;
    } else {
        m_cam_smooth_y = lerpf(m_cam_smooth_y, target_y, std::min(1.0f, delta * 16.0f));
    }
    m_current_zoom = lerpf(m_current_zoom, m_target_zoom, std::min(1.0f, delta * 14.0f));

    if (!m_orbit_look && !m_mouse_look && std::hypot(m_player_vel.X, m_player_vel.Z) > 0.4f) {
        m_orbit_offset_yaw = lerp_angle(m_orbit_offset_yaw, 0.0f, std::min(1.0f, delta * 7.5f));
    }

    const float view_yaw = m_cam_yaw + m_orbit_offset_yaw;
    const irr::core::vector3df pivot(m_player_pos.X, m_cam_smooth_y, m_player_pos.Z);
    const irr::core::vector3df cam_fwd(std::sin(view_yaw), 0.0f, std::cos(view_yaw));
    const float horiz_d = std::cos(m_cam_pitch) * m_current_zoom;
    const float vert_d = -std::sin(m_cam_pitch) * m_current_zoom;
    irr::core::vector3df cam_pos = pivot - cam_fwd * horiz_d + irr::core::vector3df(0.0f, vert_d, 0.0f);

    // Prevent camera from clipping below terrain surface
    const float cam_ground = WorldData::get_terrain_height(cam_pos.X, cam_pos.Z) + 0.55f;
    if (cam_pos.Y < cam_ground) cam_pos.Y = cam_ground;

    m_camera->setPosition(cam_pos);
    m_camera->setTarget(pivot);
}

void GameWorld::set_mouse_look(bool active) {
    if (active && !m_mouse_look && std::fabs(m_orbit_offset_yaw) > 0.0001f) {
        m_cam_yaw += m_orbit_offset_yaw;
        m_orbit_offset_yaw = 0.0f;
    }
    m_mouse_look = active;
}

void GameWorld::set_orbit_look(bool active) {
    m_orbit_look = active;
}

void GameWorld::on_mouse_delta(float dx, float dy) {
    if (!m_mouse_look && !m_orbit_look) return;
    if (m_mouse_look) {
        m_cam_yaw += dx * 0.0045f;
    } else if (m_orbit_look) {
        m_orbit_offset_yaw += dx * 0.0045f;
    }
    const float max_pitch = m_lion_flying ? 0.82f : 0.28f;
    m_cam_pitch = clampf(m_cam_pitch - dy * 0.0035f, -1.05f, max_pitch);
}

void GameWorld::on_mouse_wheel(float wheel_delta) {
    if (wheel_delta > 0.0f) m_target_zoom = std::max(3.2f, m_target_zoom - 0.95f);
    else if (wheel_delta < 0.0f) m_target_zoom = std::min(22.0f, m_target_zoom + 0.95f);
}

void GameWorld::handle_world_left_click(int screen_x, int screen_y) {
    if (!m_smgr || !m_camera) return;
    const irr::core::line3df ray = m_smgr->getSceneCollisionManager()->getRayFromScreenCoordinates(
        irr::core::position2di(screen_x, screen_y), m_camera
    );

    float best_t = 65.0f;
    int hit_kind = 0; // 1=merchant, 2=pickup, 3=enemy, 4=minion, 5=quest_npc, 6=angler_npc
    int hit_idx = -1;

    // 1. Quartermaster Morgain NPC
    {
        const float t = ray_sphere_t(ray, m_merchant_pos + irr::core::vector3df(0.0f, 1.15f, 0.0f), 1.35f);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 1;
        }
    }

    // 1b. Quest Giver NPC
    {
        const float t = ray_sphere_t(ray, m_quest_npc_pos + irr::core::vector3df(0.0f, 1.15f, 0.0f), 1.40f);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 5;
        }
    }

    // 1c. Old Angler Trainer NPC
    {
        const float t = ray_sphere_t(ray, m_angler_npc_pos + irr::core::vector3df(0.0f, 1.15f, 0.0f), 1.45f);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 6;
        }
    }

    // 1d. Stable Master NPC (horse vendor)
    {
        const float t = ray_sphere_t(ray, m_stable_npc_pos + irr::core::vector3df(0.0f, 1.15f, 0.0f), 1.50f);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 7;
        }
    }

    // 2. Loot pickups
    for (int i = 0; i < static_cast<int>(m_pickups.size()); ++i) {
        const auto& pk = m_pickups[static_cast<size_t>(i)];
        if (pk.collected) continue;
        const float t = ray_sphere_t(ray, pk.pos + irr::core::vector3df(0.0f, 0.5f, 0.0f), 1.0f);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 2;
            hit_idx = i;
        }
    }

    // 3. Active enemies
    for (int idx : m_active_enemy_indices) {
        if (idx < 0 || idx >= static_cast<int>(m_enemies.size())) continue;
        const EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        if (e.dead || e.is_culled) continue;
        const float h = e.target_height * e.tier_scale;
        const float r = clampf(0.65f * e.tier_scale, 0.5f, 1.6f);
        const float t = ray_sphere_t(ray, e.pos + irr::core::vector3df(0.0f, h * 0.5f, 0.0f), r);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 3;
            hit_idx = idx;
        }
    }

    // 4. Living minions (lower click priority than enemies)
    if (hit_kind == 0) {
        for (int i = 0; i < static_cast<int>(m_minions.size()); ++i) {
            const MinionUnit& u = m_minions[static_cast<size_t>(i)];
            if (!is_minion_active(u)) continue;
            const float t = ray_sphere_t(ray, u.pos + irr::core::vector3df(0.0f, 0.72f, 0.0f), 0.75f);
            if (t >= 0.0f && t < best_t) {
                best_t = t;
                hit_kind = 4;
                hit_idx = u.id;
            }
        }
    }

    // 5. Self (Necromancer, lowest click priority)
    if (hit_kind == 0 && !m_dead) {
        const float self_center_y = (m_mount_phase == MountPhase::Mounted) ? 1.55f : 1.05f;
        const float t = ray_sphere_t(ray, m_player_pos + irr::core::vector3df(0.0f, self_center_y, 0.0f), 0.78f);
        if (t >= 0.0f && t < best_t) {
            best_t = t;
            hit_kind = 8;
        }
    }

    if (hit_kind == 1) {
        select_npc("merchant");
        const float mdx = m_player_pos.X - m_merchant_pos.X;
        const float mdz = m_player_pos.Z - m_merchant_pos.Z;
        if (mdx * mdx + mdz * mdz > (2.0f * 2.0f)) {
            push_toast("Подойдите ближе к Интенданту Моргрейну!");
        } else {
            m_shop_open_req = true;
        }
    } else if (hit_kind == 5) {
        select_npc("quest_npc");
        if (!is_near_quest_npc()) {
            push_toast("Подойдите ближе к Хранителю Заветов!");
        } else {
            m_quest_open_req = true;
        }
    } else if (hit_kind == 6) {
        select_npc("angler_npc");
        if (!is_near_angler_npc()) {
            push_toast("Подойдите ближе к Старому Рыболову!");
        } else {
            m_angler_open_req = true;
        }
    } else if (hit_kind == 7) {
        select_npc("stable_npc");
        if (!is_near_stable_npc()) {
            push_toast("Подойдите ближе к Конюху!");
        } else {
            m_stable_open_req = true;
        }
    } else if (hit_kind == 2 && hit_idx >= 0) {
        if (m_pickups[static_cast<size_t>(hit_idx)].pos.getDistanceFromSQ(m_player_pos) > 256.0f) {
            push_toast("Подойдите ближе, чтобы забрать трофей!");
        } else {
            collect_pickup(static_cast<size_t>(hit_idx));
        }
    } else if (hit_kind == 3 && hit_idx >= 0) {
        m_selected_enemy_idx = hit_idx;
        m_selected_minion_id = -1;
        m_selected_npc_id.clear();
        m_selected_target_kind = TargetKind::Enemy;
    } else if (hit_kind == 4 && hit_idx > 0) {
        select_minion(hit_idx);
    } else if (hit_kind == 8) {
        select_self();
    }
}

void GameWorld::cycle_visible_target() {
    const float vis_yaw = m_cam_yaw + m_orbit_offset_yaw;
    const float cam_fx = std::sin(vis_yaw);
    const float cam_fz = std::cos(vis_yaw);
    struct TargetCand {
        int idx;
        float dist_sq;
        float screen_ang;
    };
    std::vector<TargetCand> forward_cands;
    std::vector<TargetCand> fallback_cands;
    for (int idx : m_active_enemy_indices) {
        if (idx < 0 || idx >= static_cast<int>(m_enemies.size())) continue;
        const EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        if (e.dead || e.is_culled) continue;
        const float dx = e.pos.X - m_player_pos.X;
        const float dz = e.pos.Z - m_player_pos.Z;
        const float d_sq = dx * dx + dz * dz;
        if (d_sq > 42.0f * 42.0f) continue;
        const float dist = std::sqrt(std::max(0.001f, d_sq));
        const float fwd = (dx * cam_fx + dz * cam_fz) / dist;
        const float right = (dx * cam_fz - dz * cam_fx) / dist;
        const float ang = std::atan2(right, fwd);
        fallback_cands.push_back({idx, d_sq, ang});
        if (fwd >= 0.20f) {
            forward_cands.push_back({idx, d_sq, ang});
        }
    }
    auto& pool = forward_cands.empty() ? fallback_cands : forward_cands;
    if (pool.empty()) {
        push_toast("Нет видимых врагов для переключения [Tab]");
        return;
    }
    std::sort(pool.begin(), pool.end(), [](const TargetCand& a, const TargetCand& b) {
        if (std::fabs(a.dist_sq - b.dist_sq) > 12.0f) return a.dist_sq < b.dist_sq;
        return a.screen_ang < b.screen_ang;
    });
    int next_pos = 0;
    for (size_t i = 0; i < pool.size(); ++i) {
        if (pool[i].idx == m_selected_enemy_idx) {
            next_pos = static_cast<int>((i + 1) % pool.size());
            break;
        }
    }
    m_selected_enemy_idx = pool[static_cast<size_t>(next_pos)].idx;
    m_selected_minion_id = -1;
    m_selected_npc_id.clear();
    m_selected_target_kind = TargetKind::Enemy;
    if (m_audio) m_audio->play_ui_click();
}

void GameWorld::clear_target() {
    m_selected_enemy_idx = -1;
    m_selected_minion_id = -1;
    m_selected_npc_id.clear();
    m_selected_target_kind = TargetKind::None;
}

bool GameWorld::has_any_selected_target() const {
    if (m_selected_target_kind == TargetKind::Enemy) return get_selected_target() != nullptr;
    if (m_selected_target_kind == TargetKind::Minion) return get_selected_minion() != nullptr;
    if (m_selected_target_kind == TargetKind::Npc) return !m_selected_npc_id.empty();
    if (m_selected_target_kind == TargetKind::Self) return true;
    return false;
}

void GameWorld::select_minion(int minion_id) {
    if (minion_id <= 0 || m_selected_minion_id == minion_id) {
        m_selected_minion_id = -1;
        if (m_selected_target_kind == TargetKind::Minion) {
            m_selected_target_kind = TargetKind::None;
        }
        return;
    }
    m_selected_enemy_idx = -1;
    m_selected_npc_id.clear();
    m_selected_minion_id = minion_id;
    m_selected_target_kind = TargetKind::Minion;
}

void GameWorld::select_npc(const std::string& npc_id) {
    if (npc_id.empty()) {
        m_selected_npc_id.clear();
        if (m_selected_target_kind == TargetKind::Npc) {
            m_selected_target_kind = TargetKind::None;
        }
        return;
    }
    m_selected_enemy_idx = -1;
    m_selected_minion_id = -1;
    m_selected_npc_id = npc_id;
    m_selected_target_kind = TargetKind::Npc;
}

void GameWorld::select_self() {
    m_selected_enemy_idx = -1;
    m_selected_minion_id = -1;
    m_selected_npc_id.clear();
    m_selected_target_kind = TargetKind::Self;
}

int GameWorld::patrol_group_for_type(const std::string& unit_type) {
    if (unit_type == "cavalry") return 0;
    if (unit_type == "tank" || unit_type == "minion") return 1;
    return 2; // crossbow + mage
}

void GameWorld::command_minions_attack() {
    if (m_dead) return;
    if (m_minions.empty()) {
        push_toast("Нет призванных миньонов!");
        return;
    }
    if (m_selected_enemy_idx < 0 || m_selected_enemy_idx >= static_cast<int>(m_enemies.size())) {
        push_toast("Сначала выберите цель (ЛКМ по врагу)!");
        return;
    }
    const EnemyUnit& tgt = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
    if (tgt.dead || tgt.is_culled) {
        push_toast("Выбранная цель мертва или вне зоны видимости!");
        return;
    }
    if (tgt.pos.getDistanceFromSQ(m_player_pos) > 52.0f * 52.0f) {
        push_toast("Цель слишком далеко для атаки!");
        return;
    }
    m_forced_target_enemy_idx = m_selected_enemy_idx;
    m_minion_command_mode = MinionCommandMode::FocusTarget;
    for (auto& u : m_minions) {
        if (!is_minion_active(u)) continue;
        u.cached_target_idx = m_forced_target_enemy_idx;
        u.ai_timer = 0.0f;
        u.patrol_has_target = false;
        u.patrol_wait_timer = 0.0f;
    }
    spawn_pulse_ring(tgt.pos, color_f(0.98f, 0.28f, 0.22f), 1.45f);
    push_toast((m_mount_phase == MountPhase::Mounted ? "Всадники атакуют: " : "Миньоны атакуют: ") + tgt.enemy_name);
}

void GameWorld::set_minion_command_mode(MinionCommandMode mode) {
    if (mode == MinionCommandMode::FocusTarget) {
        command_minions_attack();
        return;
    }
    if (m_dead) return;

    m_minion_command_mode = mode;
    m_forced_target_enemy_idx = -1;
    for (int g = 0; g < 3; ++g) {
        m_patrol_groups[g].has_target = false;
        m_patrol_groups[g].wait_timer = 0.0f;
        m_patrol_groups[g].phase = m_model_yaw + static_cast<float>(g) * (TAU_F / 3.0f);
    }
    for (auto& u : m_minions) {
        u.cached_target_idx = -1;
        u.ai_timer = 0.0f;
        u.pending_target_idx = -1;
        u.windup_timer = 0.0f;
        u.patrol_has_target = false;
        u.patrol_wait_timer = 0.0f;
    }
    if (m_audio) m_audio->play_ui_click();

    if (mode == MinionCommandMode::Patrol) {
        push_toast(m_minions.empty()
            ? "Режим миньонов: Патрулирование (призовите отряд)"
            : "Патруль: 3 группы — всадники / танки и миньоны / маги и арбалетчики");
    } else if (mode == MinionCommandMode::AutoAggro) {
        push_toast(m_minions.empty()
            ? "Режим миньонов: Автоагрессия (призовите отряд)"
            : "Режим миньонов: Автоагрессия — каждый атакует ближайшего врага");
    } else if (mode == MinionCommandMode::DefendNecromancer) {
        push_toast(m_minions.empty()
            ? "Режим миньонов: Защита некроманта (призовите отряд)"
            : "Режим миньонов: Защита — атакуют только врагов, нацеленных на вас");
    } else {
        push_toast(m_minions.empty()
            ? "Режим миньонов: Бездействие (призовите отряд)"
            : "Режим миньонов: Бездействие — следуют за некромантом и не атакуют");
    }
}

void GameWorld::update_minions(float delta) {
    if (m_on_raft) return;
    auto is_dry_position = [](float x, float z) {
        return WorldData::get_water_level_at(x, z) <= -500.0f;
    };
    auto is_dry_path = [&](float from_x, float from_z, float to_x, float to_z) {
        const float dx = to_x - from_x;
        const float dz = to_z - from_z;
        const float distance = std::hypot(dx, dz);
        const int steps = std::max(1, static_cast<int>(std::ceil(distance / 0.65f)));
        for (int step = 1; step <= steps; ++step) {
            const float t = static_cast<float>(step) / static_cast<float>(steps);
            if (!is_dry_position(from_x + dx * t, from_z + dz * t)) return false;
        }
        return true;
    };
    const float p_yaw = m_model_yaw;
    const float player_horizontal_speed = std::hypot(m_player_vel.X, m_player_vel.Z);
    const float pr_sq = m_player_pos.X * m_player_pos.X + m_player_pos.Z * m_player_pos.Z;
    const bool in_safe = (pr_sq <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS);

    if (m_forced_target_enemy_idx >= 0) {
        if (m_forced_target_enemy_idx >= static_cast<int>(m_enemies.size()) ||
            m_enemies[static_cast<size_t>(m_forced_target_enemy_idx)].dead ||
            m_enemies[static_cast<size_t>(m_forced_target_enemy_idx)].is_culled ||
            m_enemies[static_cast<size_t>(m_forced_target_enemy_idx)].pos.getDistanceFromSQ(m_player_pos) > 52.0f * 52.0f) {
            m_forced_target_enemy_idx = -1;
            m_minion_command_mode = MinionCommandMode::AutoAggro;
        }
    }

    const int legion_rank = get_talent_rank("legion");
    const float move_speed_mult = 1.0f + static_cast<float>(m_skeletal_swiftness_rank) * 0.12f;
    float atk_speed_mult = 1.0f + static_cast<float>(m_skeletal_swiftness_rank) * 0.10f + ((legion_rank > 0) ? 0.15f : 0.0f);
    float frenzy_lifesteal = 0.0f;
    if (m_blood_frenzy_timer > 0.0f) {
        atk_speed_mult += (m_blood_frenzy_rank >= 3) ? 0.45f : ((m_blood_frenzy_rank == 2) ? 0.35f : 0.25f);
        frenzy_lifesteal = 0.15f;
    }

    std::vector<int> melee_slot_total(m_enemies.size(), 0);
    std::vector<int> ranged_slot_total(m_enemies.size(), 0);
    std::vector<int> minion_slot_idx(m_minions.size(), 0);

    // Precompute independent patrol group waypoints (0=cavalry, 1=tanks+minions, 2=crossbows+mages)
    int patrol_group_count[3] = {0, 0, 0};
    irr::core::vector3df patrol_group_centroid[3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    std::vector<int> minion_patrol_slot(m_minions.size(), 0);
    if (m_minion_command_mode == MinionCommandMode::Patrol) {
        for (size_t i = 0; i < m_minions.size(); ++i) {
            const MinionUnit& u = m_minions[i];
            if (!is_minion_active(u)) continue;
            const int g = patrol_group_for_type(u.unit_type);
            minion_patrol_slot[i] = patrol_group_count[g]++;
            patrol_group_centroid[g] += u.pos;
        }
        for (int g = 0; g < 3; ++g) {
            PatrolGroupState& pg = m_patrol_groups[g];
            if (patrol_group_count[g] <= 0) {
                pg.has_target = false;
                pg.wait_timer = 0.0f;
                continue;
            }
            patrol_group_centroid[g] /= static_cast<float>(patrol_group_count[g]);
            pg.wait_timer = std::max(0.0f, pg.wait_timer - delta);
            if (pg.has_target &&
                std::hypot(pg.target.X - m_player_pos.X, pg.target.Z - m_player_pos.Z) > 38.0f) {
                pg.has_target = false;
                pg.wait_timer = 0.0f;
            }
            if (pg.has_target &&
                std::hypot(pg.target.X - patrol_group_centroid[g].X, pg.target.Z - patrol_group_centroid[g].Z) <= 1.85f) {
                pg.has_target = false;
                pg.wait_timer = randf_range(0.6f, 1.45f);
            }
            if (!pg.has_target && pg.wait_timer <= 0.0f) {
                bool found = false;
                // Prefer well-separated waypoints across the 3 independent groups.
                for (int pass = 0; pass < 2 && !found; ++pass) {
                    const float min_r = (pass == 0) ? 14.0f : 7.0f;
                    const float max_r = (pass == 0) ? 26.0f : 14.0f;
                    const float min_sep_sq = (pass == 0) ? (9.5f * 9.5f) : (4.0f * 4.0f);
                    for (int attempt = 0; attempt < 18; ++attempt) {
                        const float angle = pg.phase + static_cast<float>(attempt) * 0.42f;
                        const float radius = randf_range(min_r, max_r);
                        const float px = m_player_pos.X + std::cos(angle) * radius;
                        const float pz = m_player_pos.Z + std::sin(angle) * radius;
                        if (!is_dry_position(px, pz)) continue;
                        if (pass == 0 && !is_dry_path(patrol_group_centroid[g].X, patrol_group_centroid[g].Z, px, pz)) {
                            continue;
                        }
                        bool too_close = false;
                        for (int og = 0; og < 3; ++og) {
                            if (og == g || !m_patrol_groups[og].has_target) continue;
                            const float ddx = m_patrol_groups[og].target.X - px;
                            const float ddz = m_patrol_groups[og].target.Z - pz;
                            if (ddx * ddx + ddz * ddz < min_sep_sq) {
                                too_close = true;
                                break;
                            }
                        }
                        if (too_close) continue;
                        pg.target.set(px, effective_ground_y(px, pz), pz);
                        pg.has_target = true;
                        pg.phase += randf_range(1.15f, 1.95f);
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    pg.wait_timer = 0.40f;
                }
            }
        }
    }

    for (size_t i = 0; i < m_minions.size(); ++i) {
        MinionUnit& u = m_minions[i];
        if (!is_minion_active(u)) {
            if (u.root && u.root->isVisible()) u.root->setVisible(false);
            u.cached_target_idx = -1;
            u.pending_target_idx = -1;
            u.windup_timer = 0.0f;
            u.vel.set(0.0f, 0.0f, 0.0f);
            continue;
        }
        if (u.root && !u.root->isVisible()) u.root->setVisible(true);
        const bool is_ranged = (u.unit_type == "mage" || u.unit_type == "crossbow");
        const float search_lim = is_ranged ? 17.5f : 14.5f;
        const float combat_leash_sq = 28.0f * 28.0f;

        u.attack_cooldown = std::max(0.0f, u.attack_cooldown - delta);
        u.action_lock_timer = std::max(0.0f, u.action_lock_timer - delta);
        u.attack_anim_timer = std::max(0.0f, u.attack_anim_timer - delta);
        u.clip_hold_timer = std::max(0.0f, u.clip_hold_timer - delta);
        u.ai_timer -= delta;

        if (m_minion_command_mode == MinionCommandMode::FollowOnly) {
            u.cached_target_idx = -1;
            u.pending_target_idx = -1;
            u.windup_timer = 0.0f;
        } else if (m_minion_command_mode == MinionCommandMode::Patrol) {
            if (u.cached_target_idx >= 0 &&
                (u.cached_target_idx >= static_cast<int>(m_enemies.size()) ||
                 m_enemies[static_cast<size_t>(u.cached_target_idx)].dead ||
                 m_enemies[static_cast<size_t>(u.cached_target_idx)].is_culled)) u.cached_target_idx = -1;
            if (u.cached_target_idx < 0 && u.ai_timer <= 0.0f) {
                u.ai_timer = 0.18f;
                int best_enemy = -1;
                int best_prio = 0; // 3=protect player, 2=self-defense, 1=assist nearby minion
                float best_dist_sq = 1e9f;
                const int my_idx = static_cast<int>(i);
                for (int enemy_idx : m_active_enemy_indices) {
                    if (enemy_idx < 0 || enemy_idx >= static_cast<int>(m_enemies.size())) continue;
                    const EnemyUnit& enemy = m_enemies[static_cast<size_t>(enemy_idx)];
                    if (enemy.dead || enemy.is_culled) continue;
                    const bool attacks_player = (enemy.cached_target_kind == 1 || enemy.player_threat_memory_timer > 0.0f);
                    const bool hits_self = (enemy.cached_target_kind == 2 && enemy.cached_target_minion == my_idx);
                    const bool hits_other_minion = (enemy.cached_target_kind == 2 &&
                        enemy.cached_target_minion >= 0 &&
                        enemy.cached_target_minion < static_cast<int>(m_minions.size()) &&
                        enemy.cached_target_minion != my_idx);
                    const float dist_u_sq = enemy.pos.getDistanceFromSQ(u.pos);
                    const float dist_p_sq = enemy.pos.getDistanceFromSQ(m_player_pos);
                    int prio = 0;
                    if (attacks_player && (dist_p_sq <= 42.0f * 42.0f || dist_u_sq <= 42.0f * 42.0f)) {
                        prio = 3;
                    } else if (hits_self && dist_u_sq <= 30.0f * 30.0f) {
                        prio = 2;
                    } else if (hits_other_minion && dist_u_sq <= 10.0f * 10.0f) {
                        // Small assist radius so distant patrol groups stay on their own route.
                        prio = 1;
                    }
                    if (prio <= 0) continue;
                    if (prio > best_prio || (prio == best_prio && dist_u_sq < best_dist_sq)) {
                        best_prio = prio;
                        best_dist_sq = dist_u_sq;
                        best_enemy = enemy_idx;
                    }
                }
                if (best_enemy >= 0) {
                    u.cached_target_idx = best_enemy;
                    u.patrol_has_target = false;
                }
            }
        } else if (m_minion_command_mode == MinionCommandMode::DefendNecromancer) {
            if (u.cached_target_idx >= 0) {
                const EnemyUnit& current = m_enemies[static_cast<size_t>(u.cached_target_idx)];
                const bool attacking_player_or_minion =
                    (current.cached_target_kind == 1 || current.cached_target_kind == 2 || current.player_threat_memory_timer > 0.0f);
                if (current.dead || current.is_culled || !attacking_player_or_minion ||
                    current.pos.getDistanceFromSQ(m_player_pos) > combat_leash_sq) {
                    u.cached_target_idx = -1;
                }
            }
            if (!in_safe && u.cached_target_idx < 0 && u.ai_timer <= 0.0f) {
                u.ai_timer = 0.22f;
                int best_enemy = -1;
                float best_dist_sq = combat_leash_sq;
                for (int enemy_idx : m_active_enemy_indices) {
                    if (enemy_idx < 0 || enemy_idx >= static_cast<int>(m_enemies.size())) continue;
                    const EnemyUnit& enemy = m_enemies[static_cast<size_t>(enemy_idx)];
                    const bool attacking_player_or_minion =
                        (enemy.cached_target_kind == 1 || enemy.cached_target_kind == 2 || enemy.player_threat_memory_timer > 0.0f);
                    if (enemy.dead || enemy.is_culled || !attacking_player_or_minion) continue;
                    if (enemy.pos.getDistanceFromSQ(m_player_pos) > combat_leash_sq) continue;
                    const float dist_sq = enemy.pos.getDistanceFromSQ(u.pos);
                    if (dist_sq < best_dist_sq) {
                        best_dist_sq = dist_sq;
                        best_enemy = enemy_idx;
                    }
                }
                u.cached_target_idx = best_enemy;
            }
        } else if (m_forced_target_enemy_idx >= 0) {
            u.cached_target_idx = m_forced_target_enemy_idx;
        } else if (in_safe) {
            u.cached_target_idx = -1;
        } else {
            if (u.cached_target_idx >= 0) {
                if (u.cached_target_idx >= static_cast<int>(m_enemies.size()) ||
                    m_enemies[static_cast<size_t>(u.cached_target_idx)].dead ||
                    m_enemies[static_cast<size_t>(u.cached_target_idx)].is_culled ||
                    m_enemies[static_cast<size_t>(u.cached_target_idx)].pos.getDistanceFromSQ(m_player_pos) > combat_leash_sq) {
                    u.cached_target_idx = -1;
                }
            }
            if (u.cached_target_idx < 0 && u.ai_timer <= 0.0f) {
                u.ai_timer = 0.22f;
                u.cached_target_idx = nearest_enemy_within(u.pos, search_lim);
                if (u.cached_target_idx < 0) {
                    u.cached_target_idx = nearest_enemy_within(m_player_pos, search_lim);
                }
            }
        }

        if (u.unit_type == "cavalry" && is_cavalry_air_mode()) {
            auto alive = [&](int idx) {
                return idx >= 0 && idx < static_cast<int>(m_enemies.size()) &&
                       !m_enemies[static_cast<size_t>(idx)].dead && !m_enemies[static_cast<size_t>(idx)].is_culled;
            };
            if (!alive(u.air_target_idx) || m_minion_command_mode == MinionCommandMode::FollowOnly || in_safe ||
                std::hypot(m_enemies[static_cast<size_t>(u.air_target_idx)].pos.X - m_player_pos.X,
                           m_enemies[static_cast<size_t>(u.air_target_idx)].pos.Z - m_player_pos.Z) > CAVALRY_AIR_LEASH) {
                u.air_target_idx = -1;
            }
            if (u.air_target_idx < 0 && !in_safe && m_minion_command_mode != MinionCommandMode::FollowOnly) {
                if (alive(m_forced_target_enemy_idx)) {
                    u.air_target_idx = m_forced_target_enemy_idx;
                } else {
                    float best_sq = CAVALRY_AIR_ENGAGE_RADIUS * CAVALRY_AIR_ENGAGE_RADIUS;
                    for (int enemy_idx : m_active_enemy_indices) {
                        if (!alive(enemy_idx)) continue;
                        const float d_sq = m_enemies[static_cast<size_t>(enemy_idx)].pos.getDistanceFromSQ(m_player_pos);
                        if (d_sq <= best_sq) {
                            best_sq = d_sq;
                            u.air_target_idx = enemy_idx;
                        }
                    }
                }
            }
            u.cached_target_idx = u.air_target_idx;
        } else {
            u.air_target_idx = -1;
        }

        if (u.cached_target_idx >= 0 && u.cached_target_idx < static_cast<int>(m_enemies.size())) {
            const size_t ti = static_cast<size_t>(u.cached_target_idx);
            if (is_ranged) minion_slot_idx[i] = ranged_slot_total[ti]++;
            else minion_slot_idx[i] = melee_slot_total[ti]++;
        }
    }

    std::vector<bool> want_run_arr(m_minions.size(), false);

    for (size_t i = 0; i < m_minions.size(); ++i) {
        MinionUnit& u = m_minions[i];
        if (!is_minion_active(u)) continue;
        if (u.hp <= 0.0f) continue;

        if (u.ring_node) {
            const bool is_sel = (u.id == m_selected_minion_id);
            u.ring_node->setScale(is_sel ? irr::core::vector3df(1.38f, 0.24f, 1.38f) : irr::core::vector3df(1.0f, 0.16f, 1.0f));
        }

        if (u.hp < u.max_hp) {
            float regen = in_safe ? 14.0f : 0.0f;
            if (m_grave_resilience_rank > 0) {
                regen += u.max_hp * (0.02f * static_cast<float>(m_grave_resilience_rank));
            }
            if (regen > 0.0f) {
                u.hp = std::min(u.max_hp, u.hp + regen * delta);
            }
        }

        if (u.windup_timer > 0.0f) {
            u.windup_timer = std::max(0.0f, u.windup_timer - delta);
            if (u.windup_timer <= 0.0f && u.pending_target_idx >= 0 && u.pending_target_idx < static_cast<int>(m_enemies.size())) {
                EnemyUnit& tgt = m_enemies[static_cast<size_t>(u.pending_target_idx)];
                if (!tgt.dead) {
                    const bool m_crit = (u.crit_chance > 0.0f && randf01() < u.crit_chance);
                    const float eff_hit = u.damage * (m_crit ? m_crit_damage_mult : 1.0f);
                    const irr::core::vector3df facing(std::sin(u.model_yaw), 0.0f, std::cos(u.model_yaw));
                    const irr::core::vector3df weapon_right(std::cos(u.model_yaw), 0.0f, -std::sin(u.model_yaw));
                    auto get_weapon_point_world = [&](const char* joint_name,
                                                      const irr::core::vector3df& local_pt_lh,
                                                      const irr::core::vector3df& fallback_world) -> irr::core::vector3df {
                        if (!u.anim_node) return fallback_world;
                        const bool had_control = u.swim_joint_active;
                        if (!had_control) {
                            u.anim_node->setJointMode(irr::scene::EJUOR_CONTROL);
                        }
                        u.anim_node->animateJoints(false);
                        if (u.root) u.root->updateAbsolutePosition();
                        u.anim_node->updateAbsolutePosition();
                        if (auto* root_j = u.anim_node->getJointNode("root")) {
                            root_j->updateAbsolutePositionOfAllChildren();
                        }
                        irr::core::vector3df result = fallback_world;
                        if (auto* jnt = u.anim_node->getJointNode(joint_name)) {
                            irr::core::vector3df wp = local_pt_lh;
                            jnt->getAbsoluteTransformation().transformVect(wp);
                            result = wp;
                        }
                        if (!had_control) {
                            u.anim_node->setJointMode(irr::scene::EJUOR_NONE);
                        }
                        return result;
                    };
                    if (u.unit_type == "mage") {
                        // Центр кристалла на вершине жезла в локальных координатах LH (glTF RH: 0.129, -0.057, +0.530).
                        const irr::core::vector3df wand_fallback = u.pos + facing * 1.02f + weapon_right * 0.26f + irr::core::vector3df(0.0f, 1.52f, 0.0f);
                        const irr::core::vector3df wand_tip = get_weapon_point_world(
                            "Equipped_Weapon_Wand", irr::core::vector3df(0.129f, -0.057f, -0.530f), wand_fallback);
                        spawn_minion_proj(wand_tip, tgt.pos + irr::core::vector3df(0, 0.85f, 0), color_f(0.75f, 0.52f, 0.99f), false, u.pending_target_idx, eff_hit);
                        if (m_audio && !m_audio->play_custom_sound("skeleton_mage.cast")) m_audio->play_minion_hit(true);
                    } else if (u.unit_type == "crossbow") {
                        // Дуло направляющей арбалета в локальных координатах LH (glTF RH: 0.293, -0.561, -0.208).
                        const irr::core::vector3df crossbow_fallback = u.pos + facing * 0.94f + weapon_right * 0.13f + irr::core::vector3df(0.0f, 1.24f, 0.0f);
                        const irr::core::vector3df crossbow_muzzle = get_weapon_point_world(
                            "Equipped_Weapon_Crossbow", irr::core::vector3df(0.293f, -0.561f, 0.208f), crossbow_fallback);
                        spawn_minion_proj(crossbow_muzzle, tgt.pos + irr::core::vector3df(0, 0.85f, 0), color_f(0.18f, 0.88f, 0.72f), true, u.pending_target_idx, eff_hit);
                        if (m_audio && !m_audio->play_custom_sound("skeleton_crossbow.shot")) m_audio->play_bolt_shot();
                    } else if (u.pos.getDistanceFrom(tgt.pos) <= u.attack_range + 1.35f) {
                        damage_enemy(u.pending_target_idx, eff_hit, 1, m_crit);
                        if (m_audio) {
                            const std::string sound_key = (u.unit_type == "tank")
                                ? "skeleton_tank.melee"
                                : ((u.unit_type == "cavalry") ? "skeleton_cavalry.melee" : "skeleton_minion.melee");
                            if (!m_audio->play_custom_sound(sound_key)) m_audio->play_minion_hit(false);
                        }
                        float total_dealt = eff_hit;
                        if (legion_rank > 0) {
                            const float cleave_dmg = eff_hit * 0.40f;
                            for (int oidx : m_active_enemy_indices) {
                                if (oidx == u.pending_target_idx || oidx < 0 || oidx >= static_cast<int>(m_enemies.size())) continue;
                                EnemyUnit& other = m_enemies[static_cast<size_t>(oidx)];
                                if (!other.dead && other.pos.getDistanceFromSQ(tgt.pos) <= 3.4f * 3.4f) {
                                    damage_enemy(oidx, cleave_dmg, 1, false);
                                    total_dealt += cleave_dmg;
                                }
                            }
                        }
                        if (!m_dead && m_minion_vampirism_ratio > 0.0f) {
                            m_hp = std::min(m_max_hp, m_hp + total_dealt * m_minion_vampirism_ratio);
                        }
                        const float self_leech = u.lifesteal_ratio + frenzy_lifesteal;
                        if (self_leech > 0.0f) {
                            u.hp = std::min(u.max_hp, u.hp + total_dealt * self_leech);
                        }
                    }
                }
                u.pending_target_idx = -1;
            }
        }

        const bool is_ranged = (u.unit_type == "mage" || u.unit_type == "crossbow");
        const bool swim_follow_behind = m_is_swimming && u.cached_target_idx < 0 && m_minion_command_mode != MinionCommandMode::Patrol;
        float eff_local_x = u.form_local_x;
        float eff_local_z = u.form_local_z;
        if (swim_follow_behind) {
            const int row = static_cast<int>(i / 2);
            const float side = (i % 2 == 0) ? -1.0f : 1.0f;
            eff_local_x = side * (1.15f + static_cast<float>(row % 3) * 0.90f);
            eff_local_z = -2.35f - static_cast<float>(row) * 1.40f;
        }
        const bool flies_with_player = (u.unit_type == "cavalry") && is_cavalry_air_mode();
        if (flies_with_player) {
            eff_local_x *= CAVALRY_AIR_SPACING;
            eff_local_z *= CAVALRY_AIR_SPACING;
        }
        const irr::core::vector3df slot_offset(
            std::sin(p_yaw) * eff_local_z + std::cos(p_yaw) * eff_local_x,
            0.0f,
            std::cos(p_yaw) * eff_local_z - std::sin(p_yaw) * eff_local_x
        );
        const irr::core::vector3df formation_pos = m_player_pos + slot_offset;
        irr::core::vector3df desired_pos = formation_pos;
        bool want_run = false;
        bool should_move = false;
        float desired_move_speed = u.move_speed * move_speed_mult;
        const float eff_run_speed = u.run_speed * move_speed_mult;

        if (m_minion_command_mode == MinionCommandMode::Patrol && !flies_with_player && u.cached_target_idx < 0 && u.action_lock_timer <= 0.0f) {
            const int g = patrol_group_for_type(u.unit_type);
            const PatrolGroupState& pg = m_patrol_groups[g];
            if (pg.has_target) {
                const int cnt = std::max(1, patrol_group_count[g]);
                const int slot = minion_patrol_slot[i];
                const float spacing = (g == 0) ? 3.10f : 1.40f;
                const int cols = (cnt <= 2) ? cnt : ((cnt <= 4) ? 2 : 3);
                const int col = slot % cols;
                const int row = slot / cols;
                const float ox = (static_cast<float>(col) - static_cast<float>(cols - 1) * 0.5f) * spacing;
                const float oz = (u.unit_type == "tank" ? 0.65f : 0.0f) - static_cast<float>(row) * spacing;
                float tx = pg.target.X + ox;
                float tz = pg.target.Z + oz;
                if (!is_dry_position(tx, tz)) {
                    tx = pg.target.X;
                    tz = pg.target.Z;
                }
                u.patrol_target.set(tx, effective_ground_y(tx, tz), tz);
                u.patrol_has_target = true;
                desired_pos = u.patrol_target;
                const float d_wp = std::hypot(desired_pos.X - u.pos.X, desired_pos.Z - u.pos.Z);
                if (d_wp > 0.70f) {
                    const float base_patrol_spd = (g == 0) ? 3.60f : 2.55f;
                    want_run = false;
                    desired_move_speed = base_patrol_spd * move_speed_mult;
                    should_move = true;
                }
            } else {
                u.patrol_has_target = false;
            }
        } else if (u.cached_target_idx >= 0 && u.action_lock_timer <= 0.0f) {
            const EnemyUnit& tgt = m_enemies[static_cast<size_t>(u.cached_target_idx)];
            const size_t ti = static_cast<size_t>(u.cached_target_idx);
            const int total_slots = std::max(1, is_ranged ? ranged_slot_total[ti] : melee_slot_total[ti]);
            const int my_slot = minion_slot_idx[i];

            float base_ang = std::atan2(m_player_pos.Z - tgt.pos.Z, m_player_pos.X - tgt.pos.X);
            if (is_ranged) {
                const float arc_span = std::min(1.8f, static_cast<float>(total_slots - 1) * 0.42f);
                const float t_ang = (total_slots <= 1) ? 0.0f : ((static_cast<float>(my_slot) / static_cast<float>(total_slots - 1)) - 0.5f) * arc_span;
                const float surround_ang = base_ang + t_ang;
                const float surround_r = std::max(6.2f, u.attack_range * 0.72f);
                desired_pos.set(tgt.pos.X + std::cos(surround_ang) * surround_r, tgt.pos.Y, tgt.pos.Z + std::sin(surround_ang) * surround_r);
            } else {
                const float step = TAU_F / static_cast<float>(total_slots);
                const float role_bias = (u.unit_type == "tank") ? 0.0f : 0.35f;
                const float surround_ang = base_ang + role_bias + static_cast<float>(my_slot) * step;
                const float surround_r = std::max(1.30f, u.attack_range * 0.74f + (tgt.tier_scale - 1.0f) * 0.45f);
                desired_pos.set(tgt.pos.X + std::cos(surround_ang) * surround_r, tgt.pos.Y, tgt.pos.Z + std::sin(surround_ang) * surround_r);
            }

            const float dx = tgt.pos.X - u.pos.X;
            const float dz = tgt.pos.Z - u.pos.Z;
            const float d_tgt = std::sqrt(dx * dx + dz * dz);
            const float d_slot = std::hypot(desired_pos.X - u.pos.X, desired_pos.Z - u.pos.Z);
            if (!(u.airborne && u.air_y - effective_ground_y(u.pos.X, u.pos.Z) > 0.4f) &&
                d_tgt <= u.attack_range && (is_ranged || d_slot <= 1.25f || u.attack_cooldown <= 0.15f)) {
                u.model_yaw = lerp_angle(u.model_yaw, std::atan2(dx, dz), std::min(1.0f, delta * 12.0f));
                if (u.attack_cooldown <= 0.0f) {
                    u.attack_cooldown = u.attack_interval / atk_speed_mult;
                    u.pending_target_idx = u.cached_target_idx;
                    if (is_ranged) {
                        const float ranged_dur = 0.78f / atk_speed_mult;
                        u.action_lock_timer = ranged_dur;
                        u.attack_anim_timer = 0.0f;
                        u.attack_anim_duration = ranged_dur;
                        u.windup_timer = 0.30f / atk_speed_mult;
                        play_minion_clip(u, "attack_ranged", 1.45f * atk_speed_mult, true);
                    } else {
                        const bool is_tank = (u.unit_type == "tank");
                        const float strike_dur = (is_tank ? 0.78f : 0.68f) / atk_speed_mult;
                        u.action_lock_timer = strike_dur * 0.90f;
                        u.attack_anim_timer = strike_dur;
                        u.attack_anim_duration = strike_dur;
                        u.windup_timer = strike_dur * (is_tank ? 0.48f : 0.46f);
                        u.attack_combo_step = (u.attack_combo_step + 1) & 1;
                        // Keep idle as base pose because GLB Weapon_Attack_Slash raises overhead without chopping down.
                        play_minion_clip(u, "idle", 0.5f, false);
                    }
                } else if (!is_ranged && d_slot > 0.65f && u.attack_cooldown > 0.25f) {
                    want_run = false;
                    should_move = true;
                }
            } else {
                want_run = (d_tgt > (is_ranged ? u.attack_range + 1.8f : 2.8f));
                desired_move_speed = want_run ? eff_run_speed : (u.move_speed * move_speed_mult);
                should_move = true;
            }
        } else if (u.action_lock_timer <= 0.0f) {
            const float d_slot = std::hypot(formation_pos.X - u.pos.X, formation_pos.Z - u.pos.Z);
            const float start_thresh = (u.cur_clip == "idle" || u.cur_clip.empty()) ? 1.05f : 0.45f;
            if (d_slot > 55.0f) {
                const auto tp_asset = m_minion_assets.find(u.unit_type);
                const float tp_y = (tp_asset != m_minion_assets.end() && tp_asset->second.valid)
                    ? compute_swim_root_y(formation_pos.X, formation_pos.Z, tp_asset->second, u.base_scale, u.base_y, 12.0f, 0.72f, 0.0f)
                    : effective_ground_y(formation_pos.X, formation_pos.Z);
                u.pos.set(formation_pos.X, tp_y, formation_pos.Z);
                u.vel.set(0, 0, 0);
            } else if (d_slot > start_thresh) {
                want_run = (m_player_cur_clip == "run") ||
                           (m_mount_phase == MountPhase::Mounted && m_player_cur_clip == "mounted_gallop");
                desired_move_speed = (player_horizontal_speed > 0.25f)
                    ? player_horizontal_speed
                    : clampf(d_slot * 2.1f, 2.2f, u.move_speed * move_speed_mult);
                if (u.airborne) {
                    // В воздухе догоняем льва: его скорость плюс добавка за отставание.
                    desired_move_speed = clampf(player_horizontal_speed + d_slot * 1.6f, 4.0f, 45.0f);
                }
                if (u.is_swimming) {
                    desired_move_speed = clampf(desired_move_speed * 0.74f, WALK_SPEED * 0.65f, RUN_SPEED * 0.78f);
                }
                should_move = true;
            } else {
                u.model_yaw = lerp_angle(u.model_yaw, p_yaw, std::min(1.0f, delta * 6.0f));
            }
        }

        want_run_arr[i] = want_run;

        if (should_move && u.action_lock_timer <= 0.0f) {
            const float dx = desired_pos.X - u.pos.X;
            const float dz = desired_pos.Z - u.pos.Z;
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist > 0.15f) {
                const float tvx = (dx / dist) * desired_move_speed;
                const float tvz = (dz / dist) * desired_move_speed;
                const float vel_blend = (m_minion_command_mode == MinionCommandMode::Patrol && u.cached_target_idx < 0)
                    ? 6.0f : 12.0f;
                u.vel.X = lerpf(u.vel.X, tvx, std::min(1.0f, delta * vel_blend));
                u.vel.Z = lerpf(u.vel.Z, tvz, std::min(1.0f, delta * vel_blend));
                u.model_yaw = lerp_angle(u.model_yaw, std::atan2(dx, dz), std::min(1.0f, delta * 10.0f));
            }
        } else {
            u.vel.X = move_toward_f(u.vel.X, 0.0f, 26.0f * delta);
            u.vel.Z = move_toward_f(u.vel.Z, 0.0f, 26.0f * delta);
        }

        const float next_x = u.pos.X + u.vel.X * delta;
        const float next_z = u.pos.Z + u.vel.Z * delta;
        if (m_minion_command_mode == MinionCommandMode::Patrol && !u.airborne && !is_dry_position(next_x, next_z)) {
            u.vel.X = 0.0f;
            u.vel.Z = 0.0f;
            u.patrol_has_target = false;
            const int g = patrol_group_for_type(u.unit_type);
            m_patrol_groups[g].has_target = false;
            m_patrol_groups[g].wait_timer = 0.35f;
        } else {
            u.pos.X = next_x;
            u.pos.Z = next_z;
        }
    }

    // Remove fallen minions after windups/timers
    for (int i = static_cast<int>(m_minions.size()) - 1; i >= 0; --i) {
        if (m_minions[static_cast<size_t>(i)].hp <= 0.0f) {
            if (m_minions[static_cast<size_t>(i)].id == m_selected_minion_id) {
                m_selected_minion_id = -1;
                if (m_selected_target_kind == TargetKind::Minion) {
                    m_selected_target_kind = TargetKind::None;
                }
            }
            if (m_minions[static_cast<size_t>(i)].root) m_minions[static_cast<size_t>(i)].root->remove();
            m_minions.erase(m_minions.begin() + i);
            want_run_arr.erase(want_run_arr.begin() + i);
        }
    }

    // Pairwise horizontal separation so minions never stack into a single overlapping model
    for (size_t a = 0; a < m_minions.size(); ++a) {
        if (!is_minion_active(m_minions[a])) continue;
        for (size_t b = a + 1; b < m_minions.size(); ++b) {
            if (!is_minion_active(m_minions[b])) continue;
            float sx = m_minions[a].pos.X - m_minions[b].pos.X;
            float sz = m_minions[a].pos.Z - m_minions[b].pos.Z;
            float d2 = sx * sx + sz * sz;
            const bool a_cav = (m_minions[a].unit_type == "cavalry");
            const bool b_cav = (m_minions[b].unit_type == "cavalry");
            const float min_sep = (a_cav && b_cav) ? ((m_minions[a].airborne || m_minions[b].airborne) ? 4.2f : 2.85f) : ((a_cav || b_cav) ? 1.95f : 1.12f);
            if (d2 < min_sep * min_sep) {
                if (d2 < 0.0001f) {
                    const float ang = static_cast<float>((a * 7 + b * 13) % 12) * (TAU_F / 12.0f);
                    sx = std::cos(ang);
                    sz = std::sin(ang);
                    d2 = 1.0f;
                }
                const float d = std::sqrt(d2);
                const float push = (min_sep - d) * 0.5f;
                const float ax = m_minions[a].pos.X + (sx / d) * push;
                const float az = m_minions[a].pos.Z + (sz / d) * push;
                const float bx = m_minions[b].pos.X - (sx / d) * push;
                const float bz = m_minions[b].pos.Z - (sz / d) * push;
                if (m_minion_command_mode != MinionCommandMode::Patrol) {
                    m_minions[a].pos.X = ax;
                    m_minions[a].pos.Z = az;
                    m_minions[b].pos.X = bx;
                    m_minions[b].pos.Z = bz;
                } else {
                    if (is_dry_position(ax, az)) {
                        m_minions[a].pos.X = ax;
                        m_minions[a].pos.Z = az;
                    }
                    if (is_dry_position(bx, bz)) {
                        m_minions[b].pos.X = bx;
                        m_minions[b].pos.Z = bz;
                    }
                }
            }
        }
        MinionUnit& u = m_minions[a];
        const bool is_ranged = (u.unit_type == "mage" || u.unit_type == "crossbow");
        if (u.cached_target_idx >= 0 && u.cached_target_idx < static_cast<int>(m_enemies.size())) {
            const EnemyUnit& tgt = m_enemies[static_cast<size_t>(u.cached_target_idx)];
            if (!tgt.dead) {
                float tx = u.pos.X - tgt.pos.X;
                float tz = u.pos.Z - tgt.pos.Z;
                float td2 = tx * tx + tz * tz;
                const float min_e = 1.05f;
                if (td2 < min_e * min_e) {
                    if (td2 < 0.0001f) { tx = std::cos(static_cast<float>(u.id)); tz = std::sin(static_cast<float>(u.id)); td2 = 1.0f; }
                    const float td = std::sqrt(td2);
                    const float p = min_e - td;
                    u.pos.X += (tx / td) * p;
                    u.pos.Z += (tz / td) * p;
                }
            }
        }
        const auto anim_asset = m_minion_assets.find(u.unit_type);
        const SkinnedModelAsset dummy_asset;
        const SkinnedModelAsset& u_asset = (anim_asset != m_minion_assets.end()) ? anim_asset->second : dummy_asset;
        const ModelAdjustment u_adj = get_model_adjustment("skeleton_" + u.unit_type);

        const float hspd = std::hypot(u.vel.X, u.vel.Z);
        const float m_ground_y = effective_ground_y(u.pos.X, u.pos.Z);
        const float m_water_y = WorldData::get_water_level_at(u.pos.X, u.pos.Z);
        const float m_water_depth = (m_water_y > -500.0f) ? (m_water_y - m_ground_y) : 0.0f;
        const float m_swim_thresh = u.is_swimming ? 0.68f : 0.86f;
        u.is_swimming = (m_water_y > -500.0f && m_water_depth > m_swim_thresh);
        u.swim_blend = lerpf(u.swim_blend, u.is_swimming ? 1.0f : 0.0f, std::min(1.0f, delta * 7.5f));
        const float m_desired_pitch = u.is_swimming
            ? ((u.action_lock_timer > 0.0f) ? 22.0f : ((hspd > 0.35f) ? 66.0f : 12.0f))
            : 0.0f;
        u.swim_pitch_deg = lerpf(u.swim_pitch_deg, m_desired_pitch, std::min(1.0f, delta * 6.5f));
        if (u.is_swimming) {
            const float m_cadence = (hspd > 0.35f) ? 5.1f : 2.3f;
            u.swim_phase = std::fmod(u.swim_phase + delta * m_cadence, TAU_F);
        }

        const float swim_move_k = clampf(hspd / 2.2f, 0.0f, 1.0f);
        const float swim_roll = std::sin(u.swim_phase) * 3.5f * swim_move_k * u.swim_blend;
        const float swim_bob = (u.is_swimming || u.swim_blend > 0.02f)
            ? ((hspd > 0.35f)
                ? (std::cos(u.swim_phase) * 0.042f)
                : (std::sin(static_cast<float>(m_elapsed_sec) * 2.5f + static_cast<float>(u.id) * 0.85f) * 0.045f)) * u.swim_blend
            : 0.0f;

        if (u.swim_blend > 0.01f && m_water_y > -500.0f) {
            const float m_swim_root_y = compute_swim_root_y(
                u.pos.X, u.pos.Z, u_asset, u.base_scale, u.base_y, u.swim_pitch_deg, 0.72f, 0.0f
            );
            u.pos.Y = std::max(m_ground_y, lerpf(m_ground_y, m_swim_root_y, u.swim_blend));
        } else {
            u.pos.Y = m_ground_y;
        }

        if (u.unit_type == "cavalry") {
            const bool want_air = is_cavalry_air_mode() && u.cached_target_idx < 0;
            const float floor_y = std::max(m_ground_y, m_water_y);
            if (want_air && !u.airborne) {
                u.airborne = true;
                u.air_y = u.pos.Y;
            }
            if (u.airborne) {
                const float goal_y = want_air ? std::max(floor_y + 2.8f, m_player_pos.Y - 0.6f) : u.pos.Y;
                const float step = (goal_y > u.air_y ? 12.0f : 16.0f) * delta;
                u.air_y = std::max(u.pos.Y, move_toward_f(u.air_y, goal_y, step));
                if (!want_air && u.air_y <= u.pos.Y + 0.05f) {
                    u.airborne = false;
                } else {
                    u.pos.Y = u.air_y;
                    if (u.air_y > floor_y + 0.4f) {
                        u.is_swimming = false;
                        u.swim_blend = 0.0f;
                        u.swim_pitch_deg = 0.0f;
                    }
                }
            }
            update_cavalry_wings(u, delta);
        }

        if (u.is_swimming && hspd > 0.55f) {
            u.water_ripple_timer -= delta;
            if (u.water_ripple_timer <= 0.0f) {
                u.water_ripple_timer = 0.75f + static_cast<float>(u.id % 3) * 0.12f;
                spawn_pulse_ring(irr::core::vector3df(u.pos.X, m_water_y + 0.03f, u.pos.Z), color_f(0.55f, 0.90f, 0.98f, 0.45f), 1.65f);
            }
        }

        if (u.root) u.root->setPosition(u.pos);
        if (u.ring_node) {
            const float ring_y = (u.is_swimming && m_water_y > -500.0f) ? ((m_water_y + 0.03f) - u.pos.Y) : 0.06f;
            u.ring_node->setPosition(irr::core::vector3df(0.0f, ring_y, 0.0f));
        }
        const bool melee_swing_active = !is_ranged && u.attack_anim_timer > 0.0f && u.attack_anim_duration > 0.01f;
        const float melee_norm = melee_swing_active
            ? clampf(1.0f - (u.attack_anim_timer / u.attack_anim_duration), 0.0f, 1.0f)
            : 0.0f;
        float attack_lunge_deg = 0.0f;
        if (melee_swing_active && u.unit_type != "cavalry") {
            const float lunge_amp = (u.unit_type == "tank") ? 13.0f : 11.0f;
            if (melee_norm < 0.36f) {
                attack_lunge_deg = -4.5f * (melee_norm / 0.36f);
            } else if (melee_norm < 0.56f) {
                const float k = (melee_norm - 0.36f) / 0.20f;
                attack_lunge_deg = lerpf(-4.5f, lunge_amp, k * k);
            } else {
                const float k = (melee_norm - 0.56f) / 0.44f;
                attack_lunge_deg = lerpf(lunge_amp, 0.0f, k);
            }
        }
        if (u.anim_node) {
            u.anim_node->setRotation(compose_model_rotation(u.model_yaw * (180.0f / PI_F) + 180.0f, u_asset, u_adj, -u.swim_pitch_deg - attack_lunge_deg, swim_roll));
        }

        std::string requested_clip = "idle";
        float clip_speed_scale = 1.0f;
        if (melee_swing_active) {
            requested_clip = "idle";
            clip_speed_scale = 0.5f;
        } else if (u.action_lock_timer > 0.0f) {
            requested_clip = is_ranged ? "attack_ranged" : "attack";
        } else if (u.is_swimming) {
            requested_clip = "idle";
            clip_speed_scale = 0.85f;
        } else if (hspd > 0.35f) {
            const bool is_non_combat_move = (u.cached_target_idx < 0);
            const bool use_run = is_non_combat_move
                ? want_run_arr[a]
                : (want_run_arr[a] || hspd > 5.8f || (u.cur_clip == "run" && hspd > 4.2f));
            if (use_run) {
                requested_clip = "run";
                clip_speed_scale = clampf(hspd / 8.0f, 0.85f, 1.45f);
            } else {
                requested_clip = (u.unit_type == "crossbow" || u.unit_type == "tank") ? "walk_alt" : "walk";
                clip_speed_scale = clampf(hspd / 4.2f, 0.80f, 1.35f);
            }
        }
        if (u.airborne && u.action_lock_timer <= 0.0f && !melee_swing_active) {
            // На месте (зависание) всадник стоит, скачет только при движении; разные пороги против мерцания.
            const bool air_moving = hspd > ((u.cur_clip == "gallop") ? 0.6f : 1.4f);
            requested_clip = air_moving ? "gallop" : "idle";
            clip_speed_scale = air_moving ? 0.75f : 1.0f;
        }
        if (u.action_lock_timer <= 0.0f && !melee_swing_active) {
            if (u.is_swimming) {
                play_minion_clip(u, "idle", 0.85f);
            } else if (requested_clip == u.cur_clip) {
                play_minion_clip(u, requested_clip, clip_speed_scale);
            } else if (u.clip_hold_timer <= 0.0f || requested_clip == "idle" ||
                       requested_clip == "run" || requested_clip == "walk" || requested_clip == "walk_alt" ||
                       u.cur_clip == "idle" || u.cur_clip.empty()) {
                play_minion_clip(u, requested_clip, clip_speed_scale);
                u.clip_hold_timer = 0.22f;
            }
        }
        const bool has_requested_clip = u_asset.valid && u_asset.clips.count(requested_clip) > 0;
        if (u.anim_node) {
            if (melee_swing_active && (u.unit_type == "minion" || u.unit_type == "tank" || u.unit_type == "cavalry")) {
                // Minion, tank, and cavalry strikes are authored clips; keep the frame in step with the gameplay swing timer.
                u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y + swim_bob, 0.0f));
                if (u.swim_joint_active) clear_swim_bone_pose(u.anim_node, u.swim_joint_active);
                const std::string strike = (u.unit_type == "cavalry")
                    ? "attack"
                    : ((u.attack_combo_step & 1) ? "attack2" : "attack");
                play_minion_clip(u, strike, 0.0f);
                const auto strike_it = u_asset.clips.find(strike);
                if (strike_it != u_asset.clips.end()) {
                    u.anim_node->setCurrentFrame(lerpf(strike_it->second.start_frame, strike_it->second.end_frame, melee_norm));
                }
            } else if (melee_swing_active) {
                u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y + swim_bob, 0.0f));
                apply_melee_attack_pose(u, melee_norm);
                u.swim_joint_active = true;
            } else if (u.is_swimming && u.action_lock_timer <= 0.0f) {
                u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y + swim_bob, 0.0f));
                apply_swim_bone_pose(u.root, nullptr, u.anim_node, u.model_yaw, u.swim_phase, hspd, false);
                u.swim_joint_active = true;
            } else {
                if (u.swim_joint_active) {
                    clear_swim_bone_pose(u.anim_node, u.swim_joint_active);
                }
                if (!has_requested_clip) {
                    u.anim_phase = std::fmod(u.anim_phase + delta * (hspd > 0.35f ? 8.0f : 2.0f), TAU_F);
                    const float bob = hspd > 0.35f ? std::fabs(std::sin(u.anim_phase)) * 0.035f : std::sin(u.anim_phase) * 0.012f;
                    const float yaw_deg = u.model_yaw * (180.0f / PI_F) + 180.0f;
                    const float attack_phase = clampf(1.0f - u.action_lock_timer / std::max(0.1f, u.attack_anim_duration), 0.0f, 1.0f);
                    const float attack_lean = (u.action_lock_timer > 0.0f) ? std::sin(attack_phase * PI_F) * 11.0f : 0.0f;
                    u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y + bob, 0.0f));
                    u.anim_node->setRotation(compose_model_rotation(yaw_deg, u_asset, u_adj, -attack_lean + std::sin(u.anim_phase) * 2.2f, std::sin(u.anim_phase) * 1.4f));
                } else {
                    u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y + swim_bob, 0.0f));
                }
            }
        }
    }
}

void GameWorld::update_enemies_and_culling(float delta) {
    (void)delta;

    // 1. Nature spatial culling: trees and rocks use the same view-cone + nearest-visible cap pattern as mobs.
    for (uint32_t idx : m_visible_nature_indices) {
        NaturePlacement& np = m_nature[idx];
        if (np.node) np.node->setVisible(false);
    }
    m_visible_nature_indices.clear();

    const int32_t ncx = static_cast<int32_t>(std::floor(m_player_pos.X / 32.0f));
    const int32_t ncz = static_cast<int32_t>(std::floor(m_player_pos.Z / 32.0f));
    const float nature_yaw = m_cam_yaw + m_orbit_offset_yaw;
    const float nature_fx = std::sin(nature_yaw);
    const float nature_fz = std::cos(nature_yaw);

    struct NatureVisCand {
        uint32_t idx;
        float d_sq;
    };
    std::vector<NatureVisCand> tree_candidates;
    std::vector<NatureVisCand> rock_candidates;

    auto show_nature = [&](uint32_t idx) {
        NaturePlacement& np = m_nature[idx];
        if (!np.node && m_smgr) {
            auto it_as = m_nature_assets.find(np.asset_id);
            if (it_as != m_nature_assets.end() && it_as->second.valid) {
                np.node = m_smgr->addMeshSceneNode(it_as->second.mesh);
                if (np.node) {
                    np.node->setPosition(irr::core::vector3df(np.x, np.y, np.z));
                    np.node->setRotation(irr::core::vector3df(0.0f, np.rot_y_deg, 0.0f));
                    np.node->setScale(irr::core::vector3df(np.scale));
                    np.node->setAutomaticCulling(irr::scene::EAC_BOX);
                }
            }
        }
        if (np.node) {
            np.node->setVisible(true);
            m_visible_nature_indices.push_back(idx);
        }
    };

    for (int32_t dz = -2; dz <= 2; ++dz) {
        for (int32_t dx = -2; dx <= 2; ++dx) {
            const int64_t key = (static_cast<int64_t>(ncx + dx) << 32) | static_cast<uint32_t>(ncz + dz);
            auto it = m_nature_grid.find(key);
            if (it == m_nature_grid.end()) continue;
            for (uint32_t idx : it->second) {
                NaturePlacement& np = m_nature[idx];
                const float ddx = np.x - m_player_pos.X;
                const float ddz = np.z - m_player_pos.Z;
                const float d_sq = ddx * ddx + ddz * ddz;
                if (d_sq > np.cull_dist_sq) continue;

                const bool is_tree = (np.asset_id.find("Tree") != std::string::npos ||
                                      np.asset_id.rfind("Pine_", 0) == 0);
                const bool is_rock = (np.asset_id.rfind("Rock_", 0) == 0);
                if (is_tree || is_rock) {
                    const float dist = std::sqrt(std::max(0.0001f, d_sq));
                    const float fwd_dot = (ddx * nature_fx + ddz * nature_fz) / dist;
                    if (d_sq > 144.0f && fwd_dot < -0.15f) continue;
                    NatureVisCand cand{idx, d_sq};
                    if (is_tree) tree_candidates.push_back(cand);
                    else rock_candidates.push_back(cand);
                } else {
                    show_nature(idx);
                }
            }
        }
    }

    std::sort(tree_candidates.begin(), tree_candidates.end(), [](const NatureVisCand& a, const NatureVisCand& b) {
        return a.d_sq < b.d_sq;
    });
    std::sort(rock_candidates.begin(), rock_candidates.end(), [](const NatureVisCand& a, const NatureVisCand& b) {
        return a.d_sq < b.d_sq;
    });

    constexpr size_t MAX_VISIBLE_NATURE_TREES = 7;
    constexpr size_t MAX_VISIBLE_NATURE_ROCKS = 7;
    for (size_t i = 0; i < std::min(tree_candidates.size(), MAX_VISIBLE_NATURE_TREES); ++i) {
        show_nature(tree_candidates[i].idx);
    }
    for (size_t i = 0; i < std::min(rock_candidates.size(), MAX_VISIBLE_NATURE_ROCKS); ++i) {
        show_nature(rock_candidates[i].idx);
    }

    // 2. Enemy spatial + view-cone culling & visible cap (keeps primitive count <= ~90K)
    const float enemy_vis_r = clampf(m_render_distance * 0.56f, 28.0f, 44.0f);
    const float enemy_vis_sq = enemy_vis_r * enemy_vis_r;
    const int32_t enemy_grid_span = static_cast<int32_t>(std::ceil(enemy_vis_r / 32.0f));
    const float vis_yaw = m_cam_yaw + m_orbit_offset_yaw;
    const float cam_fx = std::sin(vis_yaw);
    const float cam_fz = std::cos(vis_yaw);

    for (int idx : m_active_enemy_indices) {
        EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        e.is_culled = true;
        if (e.root) e.root->setVisible(false);
    }
    m_active_enemy_indices.clear();

    struct EnemyVisCand {
        int idx;
        float d_sq;
        bool priority;
    };
    std::vector<EnemyVisCand> candidates;
    candidates.reserve(32);

    for (int32_t dz = -enemy_grid_span; dz <= enemy_grid_span; ++dz) {
        for (int32_t dx = -enemy_grid_span; dx <= enemy_grid_span; ++dx) {
            const int64_t key = (static_cast<int64_t>(ncx + dx) << 32) | static_cast<uint32_t>(ncz + dz);
            auto it = m_enemy_grid.find(key);
            if (it == m_enemy_grid.end()) continue;
            for (int idx : it->second) {
                EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
                const auto it_ma = m_monster_assets.find(e.variant_id);
                const SkinnedModelAsset dummy_asset;
                const SkinnedModelAsset& m_asset = (it_ma != m_monster_assets.end()) ? it_ma->second : dummy_asset;
                const std::string adjustment_id = e.is_boss ? ("boss_" + e.variant_id) : e.variant_id;
                const ModelAdjustment adj = get_model_adjustment(adjustment_id);

                if (e.dead && m_elapsed_sec >= e.respawn_at_sec) {
                    e.dead = false;
                    e.death_elapsed = 0.0f;
                    e.corpse_visible_until_sec = 0.0;
                    e.hp = e.max_hp;
                    e.slow_timer = 0.0f;
                    e.curse_timer = 0.0f;
                    e.curse_vuln = 0.0f;
                    e.curse_weaken = 0.0f;
                    e.root_timer = 0.0f;
                    e.player_aggro_timer = 0.0f;
                    e.player_threat_memory_timer = 0.0f;
                    e.cached_target_kind = 0;
                    e.pos = e.home_pos;
                    e.patrol_anchor = e.home_pos;
                    e.vel.set(0, 0, 0);
                    if (e.ring_node) e.ring_node->setVisible(true);
                    if (e.anim_node) {
                        e.anim_node->setRotation(compose_model_rotation(e.model_yaw * (180.0f / PI_F) + 180.0f, m_asset, adj));
                        e.anim_node->setPosition(irr::core::vector3df(0.0f, e.model_base_y, 0.0f));
                    }
                    play_enemy_clip(e, "idle", 1.0f, true);
                }

                const float ddx = e.pos.X - m_player_pos.X;
                const float ddz = e.pos.Z - m_player_pos.Z;
                const float d_sq = ddx * ddx + ddz * ddz;
                if (d_sq <= enemy_vis_sq) {
                    const bool is_prio = (idx == m_selected_enemy_idx || e.is_boss || e.is_miniboss || e.cached_target_kind != 0 || e.player_aggro_timer > 0.0f);
                    const float dist = std::sqrt(std::max(0.0001f, d_sq));
                    const float fwd_dot = (ddx * cam_fx + ddz * cam_fz) / dist;
                    if (d_sq <= 144.0f || fwd_dot >= -0.15f || is_prio) {
                        candidates.push_back({idx, d_sq, is_prio});
                    }
                }
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const EnemyVisCand& a, const EnemyVisCand& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.d_sq < b.d_sq;
    });

    constexpr size_t MAX_VISIBLE_ENEMIES = 7;
    const size_t vis_limit = std::min(candidates.size(), MAX_VISIBLE_ENEMIES);
    for (size_t ci = 0; ci < vis_limit; ++ci) {
        const int idx = candidates[ci].idx;
        EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        const auto it_ma = m_monster_assets.find(e.variant_id);
        const SkinnedModelAsset dummy_asset;
        const SkinnedModelAsset& m_asset = (it_ma != m_monster_assets.end()) ? it_ma->second : dummy_asset;
        const std::string adjustment_id = e.is_boss ? ("boss_" + e.variant_id) : e.variant_id;
        const ModelAdjustment adj = get_model_adjustment(adjustment_id);

        if (!e.visual_built && m_smgr) {
            e.visual_built = true;
            e.root = m_smgr->addEmptySceneNode();
            e.root->setPosition(e.pos);
            if (m_asset.valid) {
                e.anim_node = m_smgr->addAnimatedMeshSceneNode(m_asset.mesh, e.root);
                if (e.anim_node) {
                    const float desired_h = e.target_height * e.tier_scale;
                    const float sc = (desired_h / std::max(0.05f, m_asset.height)) * adj.scale;
                    e.anim_node->setScale(irr::core::vector3df(sc));
                    e.model_base_y = model_ground_offset(m_asset, sc, adj) + e.hover_offset + adj.ground_offset;
                    e.anim_node->setPosition(irr::core::vector3df(0.0f, e.model_base_y, 0.0f));
                    e.anim_node->setRotation(compose_model_rotation(e.model_yaw * (180.0f / PI_F) + 180.0f, m_asset, adj));
                    play_enemy_clip(e, "idle", 1.0f, true);
                }
            }
            const float r_out = ((e.is_boss || e.is_miniboss) ? 1.15f : 0.68f) * e.tier_scale * 0.85f;
            irr::video::SColor rc = e.tier_color;
            rc.setAlpha(200);
            irr::scene::IMesh* rm = create_torus_mesh(r_out * 0.85f, r_out, 14, 5, rc, true);
            e.ring_node = m_smgr->addMeshSceneNode(rm, e.root);
            rm->drop();
            if (e.ring_node) {
                e.ring_node->setPosition(irr::core::vector3df(0.0f, 0.06f, 0.0f));
                e.ring_node->setScale(irr::core::vector3df(1.0f, 0.18f, 1.0f));
            }
            if (e.is_boss || e.is_miniboss) {
                irr::video::SColor cc = e.is_boss ? color_f(0.98f, 0.75f, 0.14f) : color_f(0.98f, 0.45f, 0.09f);
                irr::scene::IMesh* cm = create_torus_mesh(0.34f, 0.44f, 12, 5, cc, true);
                e.crown_node = m_smgr->addMeshSceneNode(cm, e.root);
                cm->drop();
                if (e.crown_node) {
                    e.crown_node->setPosition(irr::core::vector3df(0.0f, e.target_height * e.tier_scale + 0.25f, 0.0f));
                }
            }
        }
        e.is_culled = false;
        if (e.root) {
            e.root->setPosition(e.pos);
            e.root->setVisible(!e.dead || m_elapsed_sec < e.corpse_visible_until_sec);
        }
        if (e.ring_node) e.ring_node->setVisible(!e.dead);
        m_active_enemy_indices.push_back(idx);
    }
}

void GameWorld::update_projectiles_and_vfx(float delta) {
    for (int i = static_cast<int>(m_projectiles.size()) - 1; i >= 0; --i) {
        ProjectileVfx& p = m_projectiles[static_cast<size_t>(i)];
        p.elapsed += delta;
        const float t = clampf(p.elapsed / std::max(0.01f, p.duration), 0.0f, 1.0f);
        const irr::core::vector3df cur = p.start_pos + (p.end_pos - p.start_pos) * t;
        if (p.node) p.node->setPosition(cur);
        if (p.kind == 4 && m_audio && p.elapsed >= p.duration * 0.30f && p.elapsed - delta < p.duration * 0.30f) {
            m_audio->play_custom_sound("skeleton_crossbow.arrow");
        }
        if (t >= 1.0f) {
            if (p.node) p.node->remove();
            if (p.kind == 0) {
                float hit_total = 0.0f;
                if (p.target_enemy_idx >= 0 && p.target_enemy_idx < static_cast<int>(m_enemies.size()) &&
                    !m_enemies[static_cast<size_t>(p.target_enemy_idx)].dead) {
                    damage_enemy(p.target_enemy_idx, p.damage, 0, p.is_crit);
                    hit_total += p.damage;
                }
                if (m_audio) m_audio->play_skull_impact(p.is_crit);
                if (m_frost_nova_skull_rank > 0) {
                    spawn_pulse_ring(p.end_pos, color_f(0.22f, 0.74f, 0.97f), 4.5f);
                    for (int idx : m_active_enemy_indices) {
                        if (idx == p.target_enemy_idx) continue;
                        EnemyUnit& other = m_enemies[static_cast<size_t>(idx)];
                        if (!other.dead && other.pos.getDistanceFromSQ(p.end_pos) <= 21.16f) {
                            other.slow_timer = std::max(other.slow_timer, 3.0f);
                            const float splash = p.damage * 0.55f;
                            damage_enemy(idx, splash, 0, p.is_crit);
                            hit_total += splash;
                        }
                    }
                } else {
                    spawn_pulse_ring(p.end_pos, color_f(0.22f, 0.74f, 0.97f), 1.6f);
                }
                if (m_dark_pact_rank > 0 && hit_total > 0.0f && !m_dead) {
                    const float pact_pct = (m_dark_pact_rank >= 2) ? 0.35f : 0.20f;
                    m_hp = std::min(m_max_hp, m_hp + hit_total * pact_pct);
                }
            } else if (p.kind == 1 || p.kind == 4) {
                if (p.target_enemy_idx >= 0 && p.target_enemy_idx < static_cast<int>(m_enemies.size()) &&
                    !m_enemies[static_cast<size_t>(p.target_enemy_idx)].dead) {
                    EnemyUnit& tgt = m_enemies[static_cast<size_t>(p.target_enemy_idx)];
                    float hit_dmg = p.damage;
                    if (p.kind == 1) {
                        // Skeleton mages apply frost-chill slow on impact.
                        tgt.slow_timer = std::max(tgt.slow_timer, 1.8f);
                    } else if (p.kind == 4 && (tgt.curse_timer > 0.0f || tgt.slow_timer > 0.0f)) {
                        // Crossbow bolts pierce cursed or slowed enemies for +15% damage.
                        hit_dmg *= 1.15f;
                    }
                    damage_enemy(p.target_enemy_idx, hit_dmg, 1, p.is_crit);
                    if (!m_dead && m_minion_vampirism_ratio > 0.0f) {
                        m_hp = std::min(m_max_hp, m_hp + hit_dmg * m_minion_vampirism_ratio);
                    }
                }
            } else if (p.kind == 2) {
                if (p.target_is_player) {
                    damage_player(p.damage, -1);
                } else if (p.target_minion_idx >= 0 && p.target_minion_idx < static_cast<int>(m_minions.size()) &&
                           is_minion_active(m_minions[static_cast<size_t>(p.target_minion_idx)])) {
                    damage_minion(p.target_minion_idx, p.damage, -1);
                }
            } else if (p.kind == 3) {
                if (p.target_enemy_idx >= 0 && p.target_enemy_idx < static_cast<int>(m_enemies.size()) &&
                    !m_enemies[static_cast<size_t>(p.target_enemy_idx)].dead) {
                    damage_enemy(p.target_enemy_idx, p.damage, 0, p.is_crit);
                }
            }
            m_projectiles.erase(m_projectiles.begin() + i);
        }
    }

    for (int i = static_cast<int>(m_pulse_rings.size()) - 1; i >= 0; --i) {
        PulseRingVfx& pr = m_pulse_rings[static_cast<size_t>(i)];
        pr.elapsed += delta;
        const float k = clampf(pr.elapsed / std::max(0.01f, pr.duration), 0.0f, 1.0f);
        if (pr.node) {
            const float sc = lerpf(0.3f, pr.max_radius, k);
            pr.node->setScale(irr::core::vector3df(sc, 0.15f, sc));
        }
        if (k >= 1.0f) {
            if (pr.node) pr.node->remove();
            m_pulse_rings.erase(m_pulse_rings.begin() + i);
        }
    }
}

void GameWorld::update_pickups(float delta) {
    for (int i = static_cast<int>(m_pickups.size()) - 1; i >= 0; --i) {
        LootPickupEntity& pk = m_pickups[static_cast<size_t>(i)];
        if (pk.collected) {
            if (pk.root) pk.root->remove();
            m_pickups.erase(m_pickups.begin() + i);
            continue;
        }
        pk.age += delta;
        if (pk.age >= pk.lifetime) {
            if (pk.root) pk.root->remove();
            m_pickups.erase(m_pickups.begin() + i);
            continue;
        }
        if (pk.bob_node) {
            const float bob_base = pk.items.empty() ? 0.10f : 0.36f;
            const float bob_amplitude = pk.items.empty() ? 0.02f : 0.08f;
            pk.bob_node->setPosition(irr::core::vector3df(0.0f, bob_base + std::sin(pk.age * 3.4f) * bob_amplitude, 0.0f));
            irr::core::vector3df r = pk.bob_node->getRotation();
            r.Y += delta * 92.0f;
            pk.bob_node->setRotation(r);
        }
        if (m_auto_loot_enabled && pk.age >= 0.35f && pk.pos.getDistanceFromSQ(m_player_pos) <= 100.0f) {
            collect_pickup(static_cast<size_t>(i));
        }
    }
}

void GameWorld::refresh_minimap_blips() {
    m_minimap_blips.clear();
    for (const auto& u : m_minions) {
        if (!is_minion_active(u)) continue;
        m_minimap_blips.push_back({0, "ally", u.pos.X, u.pos.Z});
    }
    const int32_t ncx = static_cast<int32_t>(std::floor(m_player_pos.X / 32.0f));
    const int32_t ncz = static_cast<int32_t>(std::floor(m_player_pos.Z / 32.0f));
    for (int32_t dz = -7; dz <= 7; ++dz) {
        for (int32_t dx = -7; dx <= 7; ++dx) {
            const int64_t key = (static_cast<int64_t>(ncx + dx) << 32) | static_cast<uint32_t>(ncz + dz);
            auto it = m_enemy_grid.find(key);
            if (it == m_enemy_grid.end()) continue;
            for (int idx : it->second) {
                const EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
                if (e.dead || e.is_boss || e.is_miniboss) continue;
                const float ddx = e.pos.X - m_player_pos.X;
                const float ddz = e.pos.Z - m_player_pos.Z;
                if (ddx * ddx + ddz * ddz <= 220.0f * 220.0f) {
                    m_minimap_blips.push_back({1, e.tier, e.pos.X, e.pos.Z});
                }
            }
        }
    }
    for (int idx : m_boss_miniboss_indices) {
        const EnemyUnit& b = m_enemies[static_cast<size_t>(idx)];
        if (!b.dead) {
            m_minimap_blips.push_back({b.is_boss ? 3 : 2, b.tier, b.pos.X, b.pos.Z});
        }
    }
    m_minimap_blips.push_back({4, "quest_npc", m_quest_npc_pos.X, m_quest_npc_pos.Z});
    m_minimap_blips.push_back({6, "angler_npc", m_angler_npc_pos.X, m_angler_npc_pos.Z});
    m_minimap_blips.push_back({7, "stable_npc", m_stable_npc_pos.X, m_stable_npc_pos.Z});
    for (const auto& aq : m_active_quests) {
        if (aq.ready_to_turn_in) continue;
        if (const QuestDef* def = find_quest_def(aq.quest_id)) {
            float target_r = 240.0f;
            if (def->target_zone >= 1 && def->target_zone <= 6) {
                const auto& specs = WorldData::get_zone_specs();
                const auto& zs = specs[static_cast<size_t>(def->target_zone - 1)];
                target_r = (zs.min_radius + zs.max_radius) * 0.5f;
            } else if (def->target_zone >= 7) {
                target_r = (BOSS_ZONE_MIN_RADIUS + BOSS_ZONE_MAX_RADIUS) * 0.5f;
            }
            const float pr = std::hypot(m_player_pos.X, m_player_pos.Z);
            const float ang = (pr > 8.0f) ? std::atan2(m_player_pos.Z, m_player_pos.X) : 0.0f;
            m_minimap_blips.push_back({5, "quest_target", std::cos(ang) * target_r, std::sin(ang) * target_r});
            break;
        }
    }
}

void GameWorld::play_player_clip(const std::string& clip, float speed_scale, bool force) {
    if (!m_player_anim || !m_necro_asset.valid) return;
    std::string requested_action = clip;
    std::string resolved_clip = clip;
    if (!get_model_animation_enabled("necromancer", requested_action)) {
        if (requested_action == "idle" || !get_model_animation_enabled("necromancer", "idle")) return;
        resolved_clip = "idle";
    }
    auto it = m_necro_asset.clips.find(resolved_clip);
    if (it == m_necro_asset.clips.end()) it = m_necro_asset.clips.find("idle");
    if (it == m_necro_asset.clips.end()) return;
    AnimClipRange selected_range = it->second;
    const auto selection = m_model_animation_selections.find("necromancer\n" + resolved_clip);
    if (selection != m_model_animation_selections.end()) {
        const auto raw = m_necro_asset.clips.find("@" + selection->second);
        if (raw != m_necro_asset.clips.end()) { selected_range = raw->second; selected_range.loop = it->second.loop; }
    }
    if (force || m_player_cur_clip != resolved_clip ||
        m_player_anim->getStartFrame() != static_cast<irr::s32>(selected_range.start_frame) ||
        m_player_anim->getEndFrame() != static_cast<irr::s32>(selected_range.end_frame)) {
        m_player_cur_clip = resolved_clip;
        m_player_anim->setFrameLoop(static_cast<irr::s32>(selected_range.start_frame), static_cast<irr::s32>(selected_range.end_frame));
        m_player_anim->setLoopMode(selected_range.loop);
        m_player_anim->setCurrentFrame(selected_range.start_frame);
    }
    m_player_anim->setAnimationSpeed(selected_range.fps * speed_scale);
}

void GameWorld::play_minion_clip(MinionUnit& u, const std::string& clip, float speed_scale, bool force) {
    if (!u.anim_node) return;
    auto it_ma = m_minion_assets.find(u.unit_type);
    if (it_ma == m_minion_assets.end() || !it_ma->second.valid) return;
    std::string requested_action = clip;
    std::string resolved_clip = clip;
    const std::string model_id = "skeleton_" + u.unit_type;
    if (!get_model_animation_enabled(model_id, requested_action)) {
        if (requested_action == "idle" || !get_model_animation_enabled(model_id, "idle")) return;
        resolved_clip = "idle";
    }
    auto it = it_ma->second.clips.find(resolved_clip);
    if (it == it_ma->second.clips.end()) it = it_ma->second.clips.find("idle");
    if (it == it_ma->second.clips.end()) return;
    AnimClipRange selected_range = it->second;
    const auto selection = m_model_animation_selections.find(model_id + "\n" + resolved_clip);
    if (selection != m_model_animation_selections.end()) {
        const auto raw = it_ma->second.clips.find("@" + selection->second);
        if (raw != it_ma->second.clips.end()) { selected_range = raw->second; selected_range.loop = it->second.loop; }
    }
    if (force || u.cur_clip != resolved_clip ||
        u.anim_node->getStartFrame() != static_cast<irr::s32>(selected_range.start_frame) ||
        u.anim_node->getEndFrame() != static_cast<irr::s32>(selected_range.end_frame)) {
        u.cur_clip = resolved_clip;
        u.anim_node->setFrameLoop(static_cast<irr::s32>(selected_range.start_frame), static_cast<irr::s32>(selected_range.end_frame));
        u.anim_node->setLoopMode(selected_range.loop);
        u.anim_node->setCurrentFrame(selected_range.start_frame);
    }
    u.anim_node->setAnimationSpeed(selected_range.fps * speed_scale);
}

void GameWorld::play_enemy_clip(EnemyUnit& e, const std::string& clip, float speed_scale, bool force) {
    if (!e.anim_node) return;
    auto it_ma = m_monster_assets.find(e.variant_id);
    if (it_ma == m_monster_assets.end() || !it_ma->second.valid) return;
    std::string requested_action = clip;
    std::string resolved_clip = clip;
    const std::string model_id = (e.is_boss ? "boss_" : "") + e.variant_id;
    if (!get_model_animation_enabled(model_id, requested_action)) {
        if (requested_action == "idle" || !get_model_animation_enabled(model_id, "idle")) return;
        resolved_clip = "idle";
    }
    auto it = it_ma->second.clips.find(resolved_clip);
    if (it == it_ma->second.clips.end()) it = it_ma->second.clips.find("idle");
    if (it == it_ma->second.clips.end()) return;
    AnimClipRange selected_range = it->second;
    const auto selection = m_model_animation_selections.find(model_id + "\n" + resolved_clip);
    if (selection != m_model_animation_selections.end()) {
        const auto raw = it_ma->second.clips.find("@" + selection->second);
        if (raw != it_ma->second.clips.end()) { selected_range = raw->second; selected_range.loop = it->second.loop; }
    }
    if (force || e.cur_clip != resolved_clip ||
        e.anim_node->getStartFrame() != static_cast<irr::s32>(selected_range.start_frame) ||
        e.anim_node->getEndFrame() != static_cast<irr::s32>(selected_range.end_frame)) {
        e.cur_clip = resolved_clip;
        e.anim_node->setFrameLoop(static_cast<irr::s32>(selected_range.start_frame), static_cast<irr::s32>(selected_range.end_frame));
        e.anim_node->setLoopMode(selected_range.loop);
        e.anim_node->setCurrentFrame(selected_range.start_frame);
    }
    e.anim_node->setAnimationSpeed(selected_range.fps * speed_scale);
}

bool GameWorld::spend_mana(float amount) {
    const float r_sq = m_player_pos.X * m_player_pos.X + m_player_pos.Z * m_player_pos.Z;
    if (r_sq <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS) return true;
    const float final_cost = amount * m_mana_cost_mult;
    if (m_mana < final_cost) {
        push_toast("Недостаточно маны!");
        return false;
    }
    m_mana -= final_cost;
    return true;
}

void GameWorld::cast_skull() {
    if (m_dead || m_skull_cd > 0.0f) return;
    const float cost = std::max(4.0f, 12.0f - static_cast<float>(m_skull_mastery_rank) * 1.5f);
    if (!spend_mana(cost)) return;
    const bool mounted_cast = (m_mount_phase == MountPhase::Mounted);
    m_skull_cd = std::max(0.28f, 0.6f * m_cooldown_mult);
    if (mounted_cast) {
        m_mounted_cast_timer = m_mounted_cast_duration;
        m_mounted_cast_kind = 0;
    } else {
        m_action_lock_timer = 0.42f;
        play_player_clip("spell", 1.35f, true);
    }
    if (m_audio) m_audio->play_skull_cast();

    int target_idx = -1;
    if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
        const EnemyUnit& sel = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
        if (!sel.dead && !sel.is_culled && sel.pos.getDistanceFromSQ(m_player_pos) <= 900.0f) {
            target_idx = m_selected_enemy_idx;
        }
    }
    if (target_idx < 0) {
        target_idx = nearest_enemy_within(m_player_pos, 24.0f);
        if (target_idx >= 0) {
            m_selected_enemy_idx = target_idx;
            m_selected_minion_id = -1;
            m_selected_npc_id.clear();
            m_selected_target_kind = TargetKind::Enemy;
        }
    }

    irr::core::vector3df target_pos;
    if (target_idx >= 0) {
        target_pos = m_enemies[static_cast<size_t>(target_idx)].pos;
        if (!mounted_cast || std::hypot(m_player_vel.X, m_player_vel.Z) < 0.8f) {
            m_model_yaw = std::atan2(target_pos.X - m_player_pos.X, target_pos.Z - m_player_pos.Z);
            if (m_player_visual) m_player_visual->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));
        }
    } else {
        target_pos = m_player_pos + irr::core::vector3df(std::sin(m_model_yaw), 0.0f, std::cos(m_model_yaw)) * 16.0f;
    }

    const bool is_crit = (m_spell_crit_chance > 0.0f && randf01() < m_spell_crit_chance);
    const float dmg = m_spell_power * 0.2875f * m_admin_ability_damage * (is_crit ? m_crit_damage_mult : 1.0f);
    if (is_crit && target_idx >= 0) {
        char buf[96];
        snprintf(buf, sizeof(buf), "Крит! Синий череп (%d)", static_cast<int>(std::lround(dmg)));
        push_toast(buf);
        push_log(std::string("[Бой] ") + buf, "combat");
    }
    spawn_blue_skull_proj(target_idx, target_pos, dmg, is_crit);
}

void GameWorld::cast_bone_blast() {
    if (m_dead || m_nova_cd > 0.0f) return;
    if (!spend_mana(26.0f)) return;
    const bool mounted_cast = (m_mount_phase == MountPhase::Mounted);
    m_nova_cd = std::max(0.28f, 0.5f * m_cooldown_mult);
    if (mounted_cast) {
        m_mounted_cast_timer = m_mounted_cast_duration;
        m_mounted_cast_kind = 1;
    } else {
        m_action_lock_timer = 0.42f;
        play_player_clip("spell", 1.35f, true);
    }
    if (m_audio) m_audio->play_bone_blast();
    const float blast_r = 7.8f + m_nova_radius_bonus;
    spawn_pulse_ring(m_player_pos, color_f(0.51f, 0.55f, 0.97f), blast_r);

    const bool is_crit = (m_spell_crit_chance > 0.0f && randf01() < m_spell_crit_chance);
    const float dmg = m_spell_power * 0.3625f * m_nova_power_mult * m_admin_ability_damage * (is_crit ? m_crit_damage_mult : 1.0f);
    float hit_total = 0.0f;
    const float r_sq = blast_r * blast_r;
    for (int idx : m_active_enemy_indices) {
        EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        if (!e.dead && e.pos.getDistanceFromSQ(m_player_pos) <= r_sq) {
            e.slow_timer = std::max(e.slow_timer, 4.0f);
            damage_enemy(idx, dmg, 0, is_crit);
            hit_total += dmg;
        }
    }
    if (is_crit && hit_total > 0.0f) {
        char buf[96];
        snprintf(buf, sizeof(buf), "Крит! Костяной взрыв (%d)", static_cast<int>(std::lround(dmg)));
        push_toast(buf);
        push_log(std::string("[Бой] ") + buf, "combat");
    }
    if (m_dark_pact_rank > 0 && hit_total > 0.0f) {
        const float pact_pct = (m_dark_pact_rank >= 2) ? 0.35f : 0.20f;
        m_hp = std::min(m_max_hp, m_hp + hit_total * pact_pct);
    }
}

void GameWorld::cast_bone_shield() {
    if (m_dead) return;
    if (m_bone_shield_rank <= 0) {
        push_toast("Сначала изучите талант «Костяной щит» [N]!");
        return;
    }
    if (m_shield_cd > 0.0f) return;
    if (!spend_mana(18.0f)) return;
    m_shield_cd = std::max(5.0f, 12.0f * m_cooldown_mult);
    m_bone_shield_timer = 6.5f;
    activate_buff_slot("bone_shield");
    if (m_syn_magic_blood) apply_player_stats(false);
    if (m_audio) m_audio->play_bone_shield();
    spawn_pulse_ring(m_player_pos, color_f(0.88f, 0.92f, 0.98f), 3.6f);
    push_toast("Костяной щит активен!");
    push_log("[Бой] Костяной щит активен!", "combat");
}

void GameWorld::cast_dark_heal() {
    if (m_dead || m_heal_cd > 0.0f) return;
    if (!spend_mana(22.0f)) return;
    const int heal_rank = get_talent_rank("heal_mastery");
    m_heal_cd = std::max(2.5f, (8.0f - static_cast<float>(heal_rank) * 0.8f) * m_cooldown_mult);
    m_action_lock_timer = 0.42f;
    play_player_clip("spell", 1.35f, true);
    if (m_audio) m_audio->play_dark_heal();
    const float heal_amt = (m_max_hp * 0.35f + m_spell_power * 0.8f) * m_heal_mult;
    m_hp = std::min(m_max_hp, m_hp + heal_amt);
    const float minion_syn = m_syn_army_blood ? 1.25f : 1.0f;
    for (auto& u : m_minions) {
        u.hp = std::min(u.max_hp, u.hp + u.max_hp * 0.45f * m_heal_mult * minion_syn);
    }
    spawn_pulse_ring(m_player_pos, color_f(0.29f, 0.87f, 0.50f), 4.4f);
    push_toast("Тёмное лечение применено");
}

void GameWorld::cast_curse_weakness() {
    if (m_dead) return;
    if (m_curse_weakness_rank <= 0) {
        push_toast("Изучите талант «Проклятие немощи» в ветке Повелителя нежити [N]!");
        return;
    }
    if (m_curse_cd > 0.0f) return;
    if (!spend_mana(20.0f)) return;
    m_curse_cd = std::max(4.5f, 10.0f * m_cooldown_mult);
    m_action_lock_timer = 0.38f;
    play_player_clip("spell", 1.35f, true);
    if (m_audio) m_audio->play_curse_cast();

    irr::core::vector3df center = m_player_pos;
    if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
        const EnemyUnit& sel = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
        if (!sel.dead && !sel.is_culled && sel.pos.getDistanceFromSQ(m_player_pos) <= 20.0f * 20.0f) {
            center = sel.pos;
        }
    }
    spawn_pulse_ring(center, color_f(0.72f, 0.28f, 0.92f), 10.5f);
    const float weaken = (m_curse_weakness_rank >= 2) ? 0.35f : 0.25f;
    const float vuln = (m_curse_weakness_rank >= 2) ? 0.32f : 0.22f;
    int affected = 0;
    for (int idx : m_active_enemy_indices) {
        EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        if (!e.dead && e.pos.getDistanceFromSQ(center) <= 10.5f * 10.5f) {
            e.curse_timer = 10.0f;
            e.curse_weaken = weaken;
            e.curse_vuln = vuln;
            e.slow_timer = std::max(e.slow_timer, 3.5f);
            e.player_aggro_timer = std::max(e.player_aggro_timer, 12.0f);
            ++affected;
        }
    }
    if (affected > 0) push_toast("Проклятие немощи поразило врагов (" + std::to_string(affected) + ")");
    else push_toast("Проклятие немощи применено");
}

void GameWorld::cast_corpse_explosion() {
    if (m_dead) return;
    if (m_corpse_explosion_rank <= 0) {
        push_toast("Изучите талант «Взрыв трупа» в ветке Тёмной магии [N]!");
        return;
    }
    if (m_corpse_cd > 0.0f) return;
    if (!spend_mana(24.0f)) return;
    m_corpse_cd = std::max(2.5f, 6.0f * m_cooldown_mult);
    m_action_lock_timer = 0.42f;
    play_player_clip("spell", 1.35f, true);
    if (m_audio) m_audio->play_corpse_explosion();

    std::vector<irr::core::vector3df> blast_points;
    for (int idx : m_active_enemy_indices) {
        EnemyUnit& dead_e = m_enemies[static_cast<size_t>(idx)];
        if (dead_e.dead && m_elapsed_sec < dead_e.corpse_visible_until_sec &&
            dead_e.pos.getDistanceFromSQ(m_player_pos) <= 14.0f * 14.0f) {
            dead_e.corpse_visible_until_sec = 0.0;
            if (dead_e.root) dead_e.root->setVisible(false);
            blast_points.push_back(dead_e.pos);
            if (blast_points.size() >= 3) break;
        }
    }

    bool fallback_blast = false;
    if (blast_points.empty()) {
        fallback_blast = true;
        if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size()) &&
            !m_enemies[static_cast<size_t>(m_selected_enemy_idx)].dead) {
            blast_points.push_back(m_enemies[static_cast<size_t>(m_selected_enemy_idx)].pos);
        } else {
            blast_points.push_back(m_player_pos + irr::core::vector3df(std::sin(m_model_yaw), 0.0f, std::cos(m_model_yaw)) * 5.0f);
        }
    }

    const bool is_crit = (m_spell_crit_chance > 0.0f && randf01() < m_spell_crit_chance);
    const float base_blast = (m_spell_power * (0.48f + 0.14f * static_cast<float>(m_corpse_explosion_rank)) +
                              28.0f * static_cast<float>(m_corpse_explosion_rank)) * m_admin_ability_damage;
    const float dmg = base_blast * (fallback_blast ? 0.65f : 1.0f) * (is_crit ? m_crit_damage_mult : 1.0f);

    float hit_total = 0.0f;
    for (const auto& bp : blast_points) {
        spawn_pulse_ring(bp, color_f(0.95f, 0.34f, 0.18f), 5.5f);
        for (int idx : m_active_enemy_indices) {
            EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
            if (!e.dead && e.pos.getDistanceFromSQ(bp) <= 5.5f * 5.5f) {
                damage_enemy(idx, dmg, 0, is_crit);
                hit_total += dmg;
            }
        }
    }
    if (m_dark_pact_rank > 0 && hit_total > 0.0f) {
        const float pact_pct = (m_dark_pact_rank >= 2) ? 0.35f : 0.20f;
        m_hp = std::min(m_max_hp, m_hp + hit_total * pact_pct);
    }
    push_toast(fallback_blast ? "Тёмный подрыв области!" : ("Взрыв трупов x" + std::to_string(blast_points.size()) + "!"));
}

void GameWorld::cast_death_grip() {
    if (m_dead) return;
    if (m_death_grip_rank <= 0) {
        push_toast("Изучите талант «Хватка смерти» в ветке Крови и Кости [N]!");
        return;
    }
    if (m_grip_cd > 0.0f) return;

    int target_idx = -1;
    if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
        const EnemyUnit& sel = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
        if (!sel.dead && !sel.is_culled && sel.pos.getDistanceFromSQ(m_player_pos) <= 26.0f * 26.0f) {
            target_idx = m_selected_enemy_idx;
        }
    }
    if (target_idx < 0) target_idx = nearest_enemy_within(m_player_pos, 26.0f);
    if (target_idx < 0) {
        push_toast("Нет цели в радиусе 26 м для Хватки смерти!");
        return;
    }
    if (!spend_mana(18.0f)) return;

    m_grip_cd = std::max(5.0f, 11.0f * m_cooldown_mult);
    m_action_lock_timer = 0.36f;
    play_player_clip("spell", 1.35f, true);
    if (m_audio) m_audio->play_death_grip();

    EnemyUnit& e = m_enemies[static_cast<size_t>(target_idx)];
    m_selected_enemy_idx = target_idx;
    m_selected_minion_id = -1;
    m_selected_npc_id.clear();
    m_selected_target_kind = TargetKind::Enemy;
    m_forced_target_enemy_idx = target_idx;
    const float pull_yaw = std::atan2(e.pos.X - m_player_pos.X, e.pos.Z - m_player_pos.Z);
    float px = m_player_pos.X + std::sin(pull_yaw) * 2.8f;
    float pz = m_player_pos.Z + std::cos(pull_yaw) * 2.8f;
    if (px * px + pz * pz <= (SAFE_ZONE_RADIUS + 1.2f) * (SAFE_ZONE_RADIUS + 1.2f)) {
        const float r = std::max(0.01f, std::hypot(px, pz));
        px = (px / r) * (SAFE_ZONE_RADIUS + 1.4f);
        pz = (pz / r) * (SAFE_ZONE_RADIUS + 1.4f);
    }
    e.pos.set(px, effective_ground_y(px, pz), pz);
    e.vel.set(0, 0, 0);
    if (e.root) e.root->setPosition(e.pos);
    e.root_timer = (m_death_grip_rank >= 2) ? 4.0f : 2.5f;
    e.slow_timer = std::max(e.slow_timer, 4.0f);
    spawn_pulse_ring(e.pos, color_f(0.92f, 0.22f, 0.42f), 2.8f);
    damage_enemy(target_idx, (m_spell_power * 0.22f + 18.0f) * m_admin_ability_damage, 0, false);
    for (auto& u : m_minions) {
        u.cached_target_idx = target_idx;
        u.ai_timer = 0.0f;
    }
    push_toast("Хватка смерти притянула врага!");
}

void GameWorld::cast_blood_frenzy() {
    if (m_dead) return;
    if (m_blood_frenzy_rank <= 0) {
        push_toast("Изучите талант «Кровавое неистовство» в ветке Крови и Кости [N]!");
        return;
    }
    if (m_frenzy_cd > 0.0f) return;
    if (!spend_mana(22.0f)) return;
    m_frenzy_cd = std::max(7.0f, 16.0f * m_cooldown_mult);
    m_blood_frenzy_timer = 10.0f;
    activate_buff_slot("blood_frenzy");
    if (m_audio) m_audio->play_blood_frenzy();
    spawn_pulse_ring(m_player_pos, color_f(0.96f, 0.20f, 0.28f), 5.0f);
    push_toast("Кровавое неистовство: армия в ярости (10 с)!");
    push_log("[Бой] Кровавое неистовство активно (10 с)!", "combat");
}

void GameWorld::toggle_auto_attack() {
    m_auto_attack_enabled = !m_auto_attack_enabled;
    if (m_audio) m_audio->play_ui_click();
    push_toast(m_auto_attack_enabled ? "Автоатака посохом: ВКЛ" : "Автоатака посохом: ВЫКЛ");
}

bool GameWorld::is_ability_unlocked(const std::string& id) const {
    if (id == "bone_shield") return m_bone_shield_rank > 0;
    if (id == "curse_weakness") return m_curse_weakness_rank > 0;
    if (id == "corpse_explosion") return m_corpse_explosion_rank > 0;
    if (id == "death_grip") return m_death_grip_rank > 0;
    if (id == "blood_frenzy") return m_blood_frenzy_rank > 0;
    if (id == "summon_tank") return compute_squad_caps().tank > 0;
    if (id == "summon_mage") return compute_squad_caps().mage > 0;
    if (id == "summon_crossbow") return compute_squad_caps().crossbow > 0;
    if (id == "summon_cavalry") return compute_squad_caps().cavalry > 0;
    if (id == "fishing_rod" || id == "auto_fishing") return m_learned_fishing;
    if (id == "summon_raft") return m_learned_raft;
    if (id == "mount_draft_horse") return m_learned_draft_horse;
    if (id == "mount_skeleton_horse") return m_learned_skeleton_horse;
    if (id == "mount_winged_lion") return m_learned_winged_lion;
    return true;
}

int GameWorld::get_branch_points(const std::string& branch) const {
    int sum = 0;
    for (const auto& td : WorldData::get_talent_defs()) {
        if (td.branch == branch) sum += get_talent_rank(td.id);
    }
    return sum;
}

void GameWorld::spawn_floating_damage(const irr::core::vector3df& world_pos, float amount, irr::video::SColor col, bool is_crit) {
    const int val = std::max(1, static_cast<int>(std::lround(amount)));
    FloatingCombatText ft;
    ft.world_pos = world_pos;
    ft.drift_x = randf_range(-0.42f, 0.42f);
    ft.text = is_crit ? (std::to_string(val) + "!") : std::to_string(val);
    ft.color = col;
    ft.age = 0.0f;
    ft.duration = is_crit ? 1.25f : 1.05f;
    ft.is_crit = is_crit;
    m_floating_texts.push_back(std::move(ft));
    if (m_floating_texts.size() > 56) {
        m_floating_texts.erase(m_floating_texts.begin());
    }
}

void GameWorld::damage_player(float amount, int attacker_enemy_idx) {
    if (m_dead || m_god_mode) return;
    // Final melee-hit validation: mounted/flying targets must remain inside the attacker's physical reach.
    if (attacker_enemy_idx >= 0 && attacker_enemy_idx < static_cast<int>(m_enemies.size())) {
        const EnemyUnit& attacker = m_enemies[static_cast<size_t>(attacker_enemy_idx)];
        if (!attacker.is_ranged) {
            const float dx = m_player_pos.X - attacker.pos.X;
            const float dz = m_player_pos.Z - attacker.pos.Z;
            const float dy = m_player_pos.Y - (attacker.pos.Y + attacker.hover_offset);
            const float body_h = std::max(0.8f, attacker.target_height * attacker.tier_scale);
            const float body_r = ((attacker.is_boss || attacker.is_miniboss) ? 1.05f : 0.55f) * attacker.tier_scale;
            const float target_r = (m_mount_phase == MountPhase::Mounted) ? 0.55f : 0.35f;
            const float melee_reach = std::min(attacker.attack_range, body_r + target_r + 0.25f);
            if (dx * dx + dz * dz > melee_reach * melee_reach ||
                dy > body_h * 0.95f || dy < -1.25f) {
                return;
            }
        }
    }
    if (m_player_pos.X * m_player_pos.X + m_player_pos.Z * m_player_pos.Z <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS) return;
    float final_dmg = amount;
    if (m_armor_rating > 0) {
        const float mit = std::min(0.65f, static_cast<float>(m_armor_rating) / (static_cast<float>(m_armor_rating) + 120.0f));
        final_dmg *= (1.0f - mit);
    }
    if (m_bone_shield_timer > 0.0f) {
        const float dr = (m_bone_shield_rank >= 3) ? 0.60f : ((m_bone_shield_rank == 2) ? 0.52f : 0.45f);
        final_dmg *= (1.0f - dr);
    }
    const float applied = std::max(1.0f, final_dmg);
    m_hp = std::max(0.0f, m_hp - applied);
    spawn_floating_damage(m_player_pos + irr::core::vector3df(0.0f, 2.05f, 0.0f), applied, color_f(0.98f, 0.22f, 0.22f), false);

    if (attacker_enemy_idx >= 0 && attacker_enemy_idx < static_cast<int>(m_enemies.size())) {
        EnemyUnit& attacker = m_enemies[static_cast<size_t>(attacker_enemy_idx)];
        attacker.player_threat_memory_timer = std::max(attacker.player_threat_memory_timer, 8.0f);
        if (m_crimson_fortitude_rank > 0) {
            const float reflect_ratio = 0.15f * static_cast<float>(m_crimson_fortitude_rank);
            damage_enemy(attacker_enemy_idx, applied * reflect_ratio, 0, false);
        }
    }

    if (m_hp <= 0.0f) {
        cancel_fishing(false);
        force_dismount_instant();
        m_on_raft = false;
        if (m_raft_node) m_raft_node->setVisible(false);
        set_minions_raft_state(false);
        m_dead = true;
        if (m_audio) {
            m_audio->set_ambient(Ambient::Heartbeat, 0.0f);
            m_audio->play_ui(UiSfx::Death);
        }
        m_respawn_timer = 2.5f;
        play_player_clip("death", 1.0f, true);
        push_toast("Некромант пал! Возрождение в Святилище...");
        push_log("[Бой] Некромант пал!", "combat");
    } else if (m_audio && m_hurt_sfx_timer <= 0.0f) {
        m_hurt_sfx_timer = 0.45f;   // частый урон не должен сливаться в треск
        m_audio->play_ui(UiSfx::Hurt);
    }
    if (m_hp > 0.0f && m_action_lock_timer <= 0.0f) {
        m_action_lock_timer = 0.25f;
        play_player_clip("hit", 1.2f, true);
    }
}

void GameWorld::damage_minion(int minion_idx, float amount, int attacker_enemy_idx) {
    if (minion_idx < 0 || minion_idx >= static_cast<int>(m_minions.size())) return;
    MinionUnit& u = m_minions[static_cast<size_t>(minion_idx)];
    if (!is_minion_active(u) || u.airborne) return;
    if (u.pos.X * u.pos.X + u.pos.Z * u.pos.Z <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS) return;
    const float tank_dr = (u.unit_type == "tank") ? 0.85f : 1.0f;
    const float res_mult = std::max(0.55f, 1.0f - static_cast<float>(m_grave_resilience_rank) * 0.10f) * tank_dr;
    const float applied = std::max(1.0f, amount * res_mult);
    u.hp = std::max(0.0f, u.hp - applied);
    spawn_floating_damage(u.pos + irr::core::vector3df(0.0f, 1.55f, 0.0f), applied, color_f(0.98f, 0.22f, 0.22f), false);
    if (u.unit_type == "tank" && attacker_enemy_idx >= 0 && attacker_enemy_idx < static_cast<int>(m_enemies.size())) {
        if (m_audio && !m_audio->play_custom_sound("skeleton_tank.shield")) m_audio->play_minion_hit(false);
        // Armored tank reflects 15% melee damage back onto its attacker.
        damage_enemy(attacker_enemy_idx, applied * 0.15f, 1, false);
    }
}

void GameWorld::damage_enemy(int enemy_idx, float amount, int source_kind, bool is_crit) {
    if (enemy_idx < 0 || enemy_idx >= static_cast<int>(m_enemies.size())) return;
    EnemyUnit& e = m_enemies[static_cast<size_t>(enemy_idx)];
    if (e.dead) return;
    const float curse_army_bonus = (e.curse_timer > 0.0f && source_kind == 1) ? 0.20f : 0.0f;
    const float curse_mult = (e.curse_timer > 0.0f) ? (1.0f + e.curse_vuln + curse_army_bonus) : 1.0f;
    const float applied = std::max(1.0f, amount * curse_mult);
    e.hp = std::max(0.0f, e.hp - applied);
    e.last_damage_source_kind = source_kind;
    e.hit_flash_timer = 0.22f;
    e.player_aggro_timer = std::max(e.player_aggro_timer, (source_kind == 0) ? 14.0f : 12.0f);
    if (is_crit && !m_dead) {
        if (m_soul_conduit_rank > 0) {
            m_mana = std::min(m_max_mana, m_mana + static_cast<float>(m_soul_conduit_rank) * 8.0f);
        }
        if (m_syn_magic_blood && source_kind == 0) {
            m_hp = std::min(m_max_hp, m_hp + m_max_hp * 0.04f);
        }
    }
    const irr::video::SColor dmg_col = (source_kind == 1)
        ? color_f(0.28f, 0.68f, 1.0f)
        : (is_crit ? color_f(1.0f, 0.58f, 0.14f) : color_f(1.0f, 0.90f, 0.28f));
    spawn_floating_damage(
        e.pos + irr::core::vector3df(0.0f, e.target_height * e.tier_scale + e.hover_offset + 0.35f, 0.0f),
        applied, dmg_col, is_crit
    );
    if (e.hp <= 0.0f) {
        e.dead = true;
        e.death_elapsed = 0.0f;
        e.corpse_visible_until_sec = m_elapsed_sec + 3.0;
        e.player_aggro_timer = 0.0f;
        e.cached_target_kind = 0;
        e.respawn_at_sec = m_elapsed_sec + static_cast<double>(randf_range(35.0f, 45.0f));
        e.vel.set(0, 0, 0);
        if (e.ring_node) e.ring_node->setVisible(false);
        if (m_selected_enemy_idx >= 0 &&
            m_selected_enemy_idx < static_cast<int>(m_enemies.size()) &&
            &e == &m_enemies[static_cast<size_t>(m_selected_enemy_idx)]) {
            m_selected_enemy_idx = -1;
            if (m_selected_target_kind == TargetKind::Enemy) {
                m_selected_target_kind = TargetKind::None;
            }
        }
        if (m_audio) m_audio->play_enemy_death(enemy_voice_of(e.variant_id), e.is_boss || e.is_miniboss);
        play_enemy_clip(e, "death", 1.0f, true);
        on_enemy_killed(e);
    } else {
        if (m_audio) m_audio->play_enemy_hit(enemy_voice_of(e.variant_id), e.is_boss || e.is_miniboss);
        play_enemy_clip(e, "hit", 1.15f, true);
    }
}

void GameWorld::on_enemy_killed(EnemyUnit& e) {
    m_kills_count += 1;
    update_quests_on_kill(e);
    award_xp(e.xp_reward);
    const int harvest_rank = get_talent_rank("soul_harvest");
    if (harvest_rank > 0) {
        m_mana = std::min(m_max_mana, m_mana + static_cast<float>(harvest_rank) * 14.0f);
        m_hp = std::min(m_max_hp, m_hp + static_cast<float>(harvest_rank) * 18.0f);
    }
    const int gold = LootSystem::roll_gold_for_kill(e.zone_level, e.tier);
    const auto drops = LootSystem::roll_drops_for_kill(e.zone_level, e.tier, e.mob_level);
    if (gold <= 0 && drops.empty()) return;

    if (m_minion_command_mode == MinionCommandMode::Patrol && e.last_damage_source_kind == 1) {
        auto leftover = grant_loot_bundle(gold, drops);
        if (!leftover.empty()) spawn_loot_pickup(e.pos, 0, leftover);
    } else if (m_auto_loot_enabled && e.last_damage_source_kind != 1) {
        auto leftover = grant_loot_bundle(gold, drops);
        if (!leftover.empty()) {
            spawn_loot_pickup(e.pos, 0, leftover);
        }
    } else {
        spawn_loot_pickup(e.pos, gold, drops);
    }
}

void GameWorld::award_xp(int amount) {
    if (m_player_level >= MAX_PLAYER_LEVEL) {
        m_player_xp = m_player_xp_next;
        return;
    }
    m_player_xp += amount * clampi(m_xp_multiplier, 1, 100);
    bool leveled = false;
    while (m_player_level < MAX_PLAYER_LEVEL && m_player_xp >= m_player_xp_next) {
        m_player_xp -= m_player_xp_next;
        m_player_level += 1;
        m_talent_points += 1;
        m_player_xp_next = static_cast<int>(std::lround(static_cast<float>(m_player_xp_next) * 1.42f + 87.75f));
        leveled = true;
    }
    if (m_player_level >= MAX_PLAYER_LEVEL) {
        m_player_level = MAX_PLAYER_LEVEL;
        m_player_xp = m_player_xp_next;
    }
    if (leveled) {
        m_merchant_stock = LootSystem::generate_merchant_stock(m_player_level);
        apply_player_stats(true);
        if (m_audio) m_audio->play_level_up();
        char buf[96];
        snprintf(buf, sizeof(buf), "Новый уровень %d! +1 очко талантов [N]", m_player_level);
        push_toast(buf);
        push_log(std::string("[Система] Достигнут уровень ") + std::to_string(m_player_level) + "!", "system");
    }
}

void GameWorld::trigger_ability(const std::string& ability_id) {
    if (ability_id == "auto_fishing") {
        if (!m_learned_fishing) {
            push_toast("Изучите умение «Рыбалка» у Старого Рыболова в Святилище!");
            return;
        }
        m_auto_fishing_enabled = !m_auto_fishing_enabled;
        m_auto_fishing_restart_timer = 0.0f;
        if (m_audio) m_audio->play_ui_click();
        if (m_auto_fishing_enabled) {
            push_toast("Авторыбалка ВКЛ — заброс и подсечка выполняются автоматически");
            if (m_fishing_phase == FishingPhase::Idle) start_fishing();
        } else {
            push_toast("Авторыбалка ВЫКЛ — рыбалка в ручном режиме");
        }
        return;
    }
    if (ability_id == "fishing_rod") {
        if (m_auto_fishing_enabled) {
            m_auto_fishing_enabled = false;
            m_auto_fishing_restart_timer = 0.0f;
            push_toast("Авторыбалка выключена — ручное управление удочкой");
        }
        if (!m_learned_fishing) {
            push_toast("Изучите умение «Рыбалка» у Старого Рыболова в Святилище!");
            return;
        }
        if (m_fishing_phase == FishingPhase::Biting) {
            try_reel_fish();
        } else if (m_fishing_phase == FishingPhase::Casting || m_fishing_phase == FishingPhase::Waiting) {
            cancel_fishing(true);
        } else if (m_fishing_phase == FishingPhase::Idle) {
            start_fishing();
        }
        return;
    }
    if (ability_id == "summon_raft") {
        if (m_mount_phase != MountPhase::None || m_active_mount_node != nullptr) {
            force_dismount_instant();
        }
        toggle_raft();
        return;
    }
    if (ability_id == "mount_draft_horse") {
        toggle_mount("draft");
        return;
    }
    if (ability_id == "mount_skeleton_horse") {
        toggle_mount("skeleton");
        return;
    }
    if (ability_id == "mount_winged_lion") {
        toggle_mount("lion");
        return;
    }

    if (m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Mounting) {
        push_toast("Спешитесь, чтобы использовать способности.");
        return;
    }

    if (m_fishing_phase != FishingPhase::Idle && ability_id != "auto_attack") {
        m_auto_fishing_enabled = false;
        m_auto_fishing_restart_timer = 0.0f;
        cancel_fishing(false);
    }

    if (ability_id == "summon_minion") summon_unit_type("minion", true);
    else if (ability_id == "summon_tank") summon_unit_type("tank", true);
    else if (ability_id == "summon_mage") summon_unit_type("mage", true);
    else if (ability_id == "summon_crossbow") summon_unit_type("crossbow", true);
    else if (ability_id == "summon_cavalry") summon_unit_type("cavalry", true);
    else if (ability_id == "summon_squad") summon_squad();
    else if (ability_id == "blue_skull") cast_skull();
    else if (ability_id == "bone_blast") cast_bone_blast();
    else if (ability_id == "bone_shield") cast_bone_shield();
    else if (ability_id == "dark_heal") cast_dark_heal();
    else if (ability_id == "curse_weakness") cast_curse_weakness();
    else if (ability_id == "corpse_explosion") cast_corpse_explosion();
    else if (ability_id == "death_grip") cast_death_grip();
    else if (ability_id == "blood_frenzy") cast_blood_frenzy();
    else if (ability_id == "auto_attack") toggle_auto_attack();
    else if (ability_id == "attack_target") command_minions_attack();
    else if (ability_id == "recall_sanctuary") {
        if (m_recall_cd > 0.0f || m_portal_cast_remaining > 0.0f) return;
        if (m_portal_pair_active) {
            push_toast("Парные порталы уже открыты");
            return;
        }
        m_recall_cd = 8.0f;
        m_portal_cast_remaining = 3.0f;
        m_portal_return_pos = m_player_pos;
        m_portal_field_pos = m_player_pos;
        m_player_vel.X = 0.0f;
        m_player_vel.Z = 0.0f;
        push_toast("Создание порталов: не двигайтесь 3 секунды");
    }
}

SquadCaps GameWorld::compute_squad_caps() const {
    const GearBonuses gear = LootSystem::compute_gear_bonuses(m_equipped_gear);
    SquadCaps c;
    c.tank = std::min(MAX_ARMY, std::min(2, get_talent_rank("tank_ranks")) + gear.max_tanks);
    c.crossbow = std::min(MAX_ARMY, std::min(5, get_talent_rank("crossbow_ranks")) + gear.max_crossbow);
    c.mage = std::min(MAX_ARMY, std::min(5, get_talent_rank("mage_ranks")) + gear.max_mages);
    c.cavalry = std::min(MAX_ARMY, std::min(4, get_talent_rank("cavalry_ranks")) + gear.max_cavalry);
    const int m_rank = get_talent_rank("minion_ranks");
    const int base_minions = (m_rank == 0) ? 1 : (2 + m_rank);
    const int legion_bonus = (get_talent_rank("legion") > 0) ? 2 : 0;
    const int triad_bonus = m_syn_triad ? 1 : 0;
    // Clamp non-minion caps safely if stacked gear pushes total above MAX_ARMY (25)
    int rem = MAX_ARMY;
    c.tank = std::min(c.tank, rem); rem -= c.tank;
    c.cavalry = std::min(c.cavalry, rem); rem -= c.cavalry;
    c.crossbow = std::min(c.crossbow, rem); rem -= c.crossbow;
    c.mage = std::min(c.mage, rem); rem -= c.mage;
    c.minion = std::min(base_minions + legion_bonus + triad_bonus + gear.max_minions, std::max(0, rem));
    c.total = std::min(MAX_ARMY, c.tank + c.cavalry + c.crossbow + c.mage + c.minion);
    return c;
}

float GameWorld::minion_hp_mult() const {
    const int armor_rank = get_talent_rank("bone_armor");
    const GearBonuses gear = LootSystem::compute_gear_bonuses(m_equipped_gear);
    const float syn_hp = m_syn_army_blood ? 0.20f : 0.0f;
    const float triad_hp = m_syn_triad ? 0.10f : 0.0f;
    return 1.0f + static_cast<float>(armor_rank) * 0.15f + syn_hp + triad_hp + static_cast<float>(m_player_level - 1) * 0.05f + static_cast<float>(gear.stamina) * 0.015f;
}

float GameWorld::minion_dmg_mult() const {
    const int unholy_rank = get_talent_rank("unholy_might");
    const int legion_rank = get_talent_rank("legion");
    const GearBonuses gear = LootSystem::compute_gear_bonuses(m_equipped_gear);
    const float scroll_bonus = (m_scroll_power_timer > 0.0f) ? 0.25f : 0.0f;
    const float triad_dmg = m_syn_triad ? 0.10f : 0.0f;
    const float magic_scale = m_syn_army_magic ? (static_cast<float>(gear.spell_power) * 0.0020f) : 0.0f;
    return 1.0f + static_cast<float>(unholy_rank) * 0.15f + (legion_rank > 0 ? 0.35f : 0.0f) +
           static_cast<float>(m_player_level - 1) * 0.04f + static_cast<float>(gear.spell_power) * 0.008f +
           scroll_bonus + triad_dmg + magic_scale;
}

static void configure_minion_stats(MinionUnit& u, float hp_mult, float dmg_mult, float admin_hp_mult, float admin_dmg_mult,
                                   bool syn_army_magic, int grave_rank, int unholy_rank, int vamp_rank, bool heal_partial) {
    float base_hp = 155.0f;
    float base_dmg = 22.0f;
    float extra_ranged = 1.0f;
    if (u.unit_type == "tank") {
        base_hp = 230.0f; base_dmg = 24.0f; u.attack_range = 2.3f; u.attack_interval = 1.35f;
    } else if (u.unit_type == "mage") {
        base_hp = 115.0f; base_dmg = 28.0f; u.attack_range = 14.0f; u.attack_interval = 1.55f;
        if (syn_army_magic) extra_ranged = 1.20f;
    } else if (u.unit_type == "crossbow") {
        base_hp = 130.0f; base_dmg = 26.0f; u.attack_range = 13.0f; u.attack_interval = 1.05f;
        if (syn_army_magic) extra_ranged = 1.20f;
    } else if (u.unit_type == "cavalry") {
        base_hp = 265.0f; base_dmg = 44.0f; u.attack_range = 3.4f; u.attack_interval = 1.15f;
    } else {
        u.attack_range = 2.1f; u.attack_interval = 1.25f;
    }
    const float old_max = u.max_hp;
    u.base_max_hp = std::round(base_hp * hp_mult);
    u.base_damage = std::round(base_dmg * dmg_mult * extra_ranged);
    u.max_hp = std::max(1.0f, std::round(u.base_max_hp * admin_hp_mult));
    u.damage = std::max(1.0f, std::round(u.base_damage * admin_dmg_mult));
    u.crit_chance = std::min(0.45f, static_cast<float>(grave_rank) * 0.06f + static_cast<float>(unholy_rank) * 0.01f);
    u.lifesteal_ratio = static_cast<float>(vamp_rank) * 0.08f;
    u.hp = heal_partial ? std::min(u.max_hp, u.hp + std::max(25.0f, u.max_hp - old_max)) : u.max_hp;
}

void GameWorld::reconcile_squad_caps() {
    const SquadCaps caps = compute_squad_caps();
    m_known_minions = clampi(m_known_minions, 1, caps.minion);
    m_known_tanks = clampi(m_known_tanks, 0, caps.tank);
    m_known_crossbows = clampi(m_known_crossbows, 0, caps.crossbow);
    m_known_mages = clampi(m_known_mages, 0, caps.mage);
    m_known_cavalry = clampi(m_known_cavalry, 0, caps.cavalry);

    const auto slots = build_formation_slots(caps);
    const float hp_m = minion_hp_mult();
    const float dmg_m = minion_dmg_mult();
    const int vamp_rank = get_talent_rank("minion_vampirism");
    const int unholy_rank = get_talent_rank("unholy_might");

    std::unordered_map<std::string, std::vector<MinionUnit>> buckets;
    for (auto& u : m_minions) {
        buckets[u.unit_type].push_back(u);
    }

    std::vector<MinionUnit> updated;
    for (const auto& sl : slots) {
        auto& vec = buckets[sl.kind];
        if (!vec.empty()) {
            MinionUnit u = vec.front();
            vec.erase(vec.begin());
            u.form_local_x = sl.lx;
            u.form_local_z = sl.lz;
            configure_minion_stats(u, hp_m, dmg_m, m_admin_minion_hp, m_admin_minion_damage,
                                   m_syn_army_magic, m_grave_resilience_rank, unholy_rank, vamp_rank, true);
            updated.push_back(u);
        }
    }
    for (auto& kv : buckets) {
        for (auto& extra : kv.second) {
            if (extra.id == m_selected_minion_id) {
                m_selected_minion_id = -1;
                if (m_selected_target_kind == TargetKind::Minion) {
                    m_selected_target_kind = TargetKind::None;
                }
            }
            if (extra.root) extra.root->remove();
        }
    }
    m_minions = std::move(updated);
}

void GameWorld::summon_squad() {
    if (m_dead) return;
    if (m_on_raft) {
        push_toast("На плоту некромант путешествует один. Сойдите на берег, чтобы восстановить отряд.");
        return;
    }
    const SquadCaps caps = compute_squad_caps();
    m_known_minions = clampi(m_known_minions, 1, caps.minion);
    m_known_tanks = clampi(m_known_tanks, 0, caps.tank);
    m_known_crossbows = clampi(m_known_crossbows, 0, caps.crossbow);
    m_known_mages = clampi(m_known_mages, 0, caps.mage);
    m_known_cavalry = clampi(m_known_cavalry, 0, caps.cavalry);

    const auto slots = build_formation_slots(caps);
    const float hp_m = minion_hp_mult();
    const float dmg_m = minion_dmg_mult();
    const int vamp_rank = get_talent_rank("minion_vampirism");
    const int unholy_rank = get_talent_rank("unholy_might");

    auto known_limit = [&](const std::string& kind) -> int {
        if (kind == "tank") return m_known_tanks;
        if (kind == "crossbow") return m_known_crossbows;
        if (kind == "mage") return m_known_mages;
        if (kind == "cavalry") return m_known_cavalry;
        return m_known_minions;
    };

    std::unordered_map<std::string, std::vector<MinionUnit>> buckets;
    for (auto& u : m_minions) {
        buckets[u.unit_type].push_back(u);
    }

    std::unordered_map<std::string, int> count_for_kind;
    int resurrected = 0;
    std::vector<MinionUnit> updated;
    for (const auto& sl : slots) {
        int& cnt = count_for_kind[sl.kind];
        auto& vec = buckets[sl.kind];
        if (!vec.empty()) {
            MinionUnit u = vec.front();
            vec.erase(vec.begin());
            u.form_local_x = sl.lx;
            u.form_local_z = sl.lz;
            configure_minion_stats(u, hp_m, dmg_m, m_admin_minion_hp, m_admin_minion_damage,
                                   m_syn_army_magic, m_grave_resilience_rank, unholy_rank, vamp_rank, true);
            updated.push_back(u);
            ++cnt;
        } else if (cnt < known_limit(sl.kind) && static_cast<int>(updated.size()) < MAX_ARMY) {
            MinionUnit u;
            u.id = m_next_minion_id++;
            u.unit_type = sl.kind;
            u.form_local_x = sl.lx;
            u.form_local_z = sl.lz;
            u.swim_phase = std::fmod(static_cast<float>(u.id) * 1.13f, TAU_F);
            u.ai_timer = randf_range(0.0f, 0.22f);
            configure_minion_stats(u, hp_m, dmg_m, m_admin_minion_hp, m_admin_minion_damage,
                                   m_syn_army_magic, m_grave_resilience_rank, unholy_rank, vamp_rank, false);
            const float sx = m_player_pos.X + std::sin(m_model_yaw) * sl.lz + std::cos(m_model_yaw) * sl.lx;
            const float sz = m_player_pos.Z + std::cos(m_model_yaw) * sl.lz - std::sin(m_model_yaw) * sl.lx;
            u.pos.set(sx, effective_ground_y(sx, sz), sz);
            if (m_smgr) {
                u.root = m_smgr->addEmptySceneNode();
                u.root->setPosition(u.pos);
                auto it_ma = m_minion_assets.find(sl.kind);
                if (it_ma != m_minion_assets.end() && it_ma->second.valid) {
                    u.anim_node = m_smgr->addAnimatedMeshSceneNode(it_ma->second.mesh, u.root);
                    if (u.anim_node) {
                        const float desired_h = (u.unit_type == "cavalry") ? CAVALRY_UNIFORM_HEIGHT : SKELETON_UNIFORM_HEIGHT;
                        const std::string model_id = "skeleton_" + u.unit_type;
                        const ModelAdjustment adj = get_model_adjustment(model_id);
                        u.base_scale = (desired_h / std::max(0.05f, it_ma->second.height)) * adj.scale;
                        u.base_y = model_ground_offset(it_ma->second, u.base_scale, adj) + adj.ground_offset;
                        u.pos.Y = compute_swim_root_y(sx, sz, it_ma->second, u.base_scale, u.base_y, 12.0f, 0.72f, 0.0f);
                        u.root->setPosition(u.pos);
                        u.anim_node->setScale(irr::core::vector3df(u.base_scale));
                        u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y, 0.0f));
                        u.anim_node->setRotation(compose_model_rotation(u.model_yaw * (180.0f / PI_F) + 180.0f, it_ma->second, adj));
                        u.action_lock_timer = (u.unit_type == "cavalry") ? 1.15f : 0.55f;
                        play_minion_clip(u, "spawn", 1.0f, true);
                    }
                }
                const irr::video::SColor rc = (sl.kind == "tank")
                    ? color_f(0.22f, 0.74f, 0.97f, 0.72f)
                    : ((sl.kind == "mage") ? color_f(0.75f, 0.52f, 0.99f, 0.72f)
                    : ((sl.kind == "crossbow") ? color_f(0.20f, 0.83f, 0.60f, 0.72f)
                    : ((sl.kind == "cavalry") ? color_f(0.95f, 0.36f, 0.42f, 0.78f) : color_f(0.18f, 0.83f, 0.75f, 0.65f))));
                const float r_in = (sl.kind == "cavalry") ? 0.95f : 0.40f;
                const float r_out = (sl.kind == "cavalry") ? 1.08f : 0.46f;
                irr::scene::IMesh* rm = create_torus_mesh(r_in, r_out, 14, 5, rc, true);
                u.ring_node = m_smgr->addMeshSceneNode(rm, u.root);
                rm->drop();
                if (u.ring_node) {
                    u.ring_node->setPosition(irr::core::vector3df(0.0f, 0.06f, 0.0f));
                    u.ring_node->setScale(irr::core::vector3df(1.0f, 0.16f, 1.0f));
                }
            }
            updated.push_back(u);
            ++cnt;
            ++resurrected;
        }
    }

    for (auto& kv : buckets) {
        for (auto& extra : kv.second) {
            if (extra.root) extra.root->remove();
        }
    }

    m_minions = std::move(updated);
    if (resurrected > 0) {
        m_action_lock_timer = 0.42f;
        play_player_clip("spell", 1.35f, true);
        if (m_audio) m_audio->play_summon();
        push_toast("Восстановлен строй: поднято павших миньонов (" + std::to_string(resurrected) + ")");
    } else {
        push_toast("Все ранее призванные миньоны уже в строю");
    }
}

void GameWorld::summon_unit_type(const std::string& kind, bool consume_mana) {
    if (m_on_raft) {
        push_toast("На плоту нельзя призывать миньонов. Сойдите на берег.");
        return;
    }
    const SquadCaps caps = compute_squad_caps();
    const int cap_for_kind = (kind == "tank") ? caps.tank
        : ((kind == "mage") ? caps.mage
        : ((kind == "crossbow") ? caps.crossbow
        : ((kind == "cavalry") ? caps.cavalry : caps.minion)));
    if (cap_for_kind <= 0) {
        push_toast("Откройте этот тип войск в окне талантов [N]!");
        return;
    }

    int existing_count = 0;
    for (const auto& u : m_minions) {
        if (u.unit_type == kind) ++existing_count;
    }
    if (existing_count >= cap_for_kind || static_cast<int>(m_minions.size()) >= MAX_ARMY) {
        push_toast("Достигнут лимит этого типа миньонов!");
        return;
    }

    if (consume_mana) {
        const float cost = (kind == "cavalry") ? 22.0f
            : ((kind == "tank") ? 18.0f : ((kind == "mage" || kind == "crossbow") ? 16.0f : 12.0f));
        if (!spend_mana(cost)) return;
        m_action_lock_timer = 0.42f;
        play_player_clip("spell", 1.35f, true);
        if (m_audio) m_audio->play_summon();
    }

    const auto slots = build_formation_slots(caps);
    std::vector<SquadSlotSpec> kind_slots;
    for (const auto& s : slots) {
        if (s.kind == kind) kind_slots.push_back(s);
    }
    const float hp_m = minion_hp_mult();
    const float dmg_m = minion_dmg_mult();
    const int vamp_rank = get_talent_rank("minion_vampirism");
    const int unholy_rank = get_talent_rank("unholy_might");

    size_t next_slot = 0;
    for (size_t i = 0; i < m_minions.size() && next_slot < kind_slots.size(); ++i) {
        MinionUnit& u = m_minions[i];
        if (u.unit_type != kind) continue;
        u.form_local_x = kind_slots[next_slot].lx;
        u.form_local_z = kind_slots[next_slot].lz;
        configure_minion_stats(u, hp_m, dmg_m, m_admin_minion_hp, m_admin_minion_damage,
                               m_syn_army_magic, m_grave_resilience_rank, unholy_rank, vamp_rank, true);
        ++next_slot;
    }

    if (next_slot < kind_slots.size()) {
        MinionUnit u;
        u.id = m_next_minion_id++;
        u.unit_type = kind;
        u.form_local_x = kind_slots[next_slot].lx;
        u.form_local_z = kind_slots[next_slot].lz;
        u.swim_phase = std::fmod(static_cast<float>(u.id) * 1.13f, TAU_F);
        u.ai_timer = randf_range(0.0f, 0.22f);
        configure_minion_stats(u, hp_m, dmg_m, m_admin_minion_hp, m_admin_minion_damage,
                               m_syn_army_magic, m_grave_resilience_rank, unholy_rank, vamp_rank, false);
        const float sx = m_player_pos.X + std::sin(m_model_yaw) * u.form_local_z + std::cos(m_model_yaw) * u.form_local_x;
        const float sz = m_player_pos.Z + std::cos(m_model_yaw) * u.form_local_z - std::sin(m_model_yaw) * u.form_local_x;
        u.pos.set(sx, effective_ground_y(sx, sz), sz);
        if (m_smgr) {
            u.root = m_smgr->addEmptySceneNode();
            u.root->setPosition(u.pos);
            auto it_ma = m_minion_assets.find(kind);
            if (it_ma != m_minion_assets.end() && it_ma->second.valid) {
                u.anim_node = m_smgr->addAnimatedMeshSceneNode(it_ma->second.mesh, u.root);
                if (u.anim_node) {
                    const float desired_h = (u.unit_type == "cavalry") ? CAVALRY_UNIFORM_HEIGHT : SKELETON_UNIFORM_HEIGHT;
                    const std::string model_id = "skeleton_" + u.unit_type;
                    const ModelAdjustment adj = get_model_adjustment(model_id);
                    u.base_scale = (desired_h / std::max(0.05f, it_ma->second.height)) * adj.scale;
                    u.base_y = model_ground_offset(it_ma->second, u.base_scale, adj) + adj.ground_offset;
                    u.pos.Y = compute_swim_root_y(sx, sz, it_ma->second, u.base_scale, u.base_y, 12.0f, 0.72f, 0.0f);
                    u.root->setPosition(u.pos);
                    u.anim_node->setScale(irr::core::vector3df(u.base_scale));
                    u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y, 0.0f));
                    u.anim_node->setRotation(compose_model_rotation(u.model_yaw * (180.0f / PI_F) + 180.0f, it_ma->second, adj));
                    u.action_lock_timer = (u.unit_type == "cavalry") ? 1.15f : 0.55f;
                    play_minion_clip(u, "spawn", 1.0f, true);
                }
            }
            const irr::video::SColor rc = (kind == "tank")
                ? color_f(0.22f, 0.74f, 0.97f, 0.72f)
                : ((kind == "mage") ? color_f(0.75f, 0.52f, 0.99f, 0.72f)
                : ((kind == "crossbow") ? color_f(0.20f, 0.83f, 0.60f, 0.72f)
                : ((kind == "cavalry") ? color_f(0.95f, 0.36f, 0.42f, 0.78f) : color_f(0.18f, 0.83f, 0.75f, 0.65f))));
            const float r_in = (kind == "cavalry") ? 0.95f : 0.40f;
            const float r_out = (kind == "cavalry") ? 1.08f : 0.46f;
            irr::scene::IMesh* rm = create_torus_mesh(r_in, r_out, 14, 5, rc, true);
            u.ring_node = m_smgr->addMeshSceneNode(rm, u.root);
            rm->drop();
            if (u.ring_node) {
                u.ring_node->setPosition(irr::core::vector3df(0.0f, 0.06f, 0.0f));
                u.ring_node->setScale(irr::core::vector3df(1.0f, 0.16f, 1.0f));
            }
            if (u.root && !is_minion_active(u)) u.root->setVisible(false);
        }
        m_minions.push_back(u);
    }

    const int new_alive = existing_count + 1;
    if (kind == "tank") m_known_tanks = clampi(std::max(m_known_tanks, new_alive), 0, cap_for_kind);
    else if (kind == "crossbow") m_known_crossbows = clampi(std::max(m_known_crossbows, new_alive), 0, cap_for_kind);
    else if (kind == "mage") m_known_mages = clampi(std::max(m_known_mages, new_alive), 0, cap_for_kind);
    else if (kind == "cavalry") m_known_cavalry = clampi(std::max(m_known_cavalry, new_alive), 0, cap_for_kind);
    else m_known_minions = clampi(std::max(m_known_minions, new_alive), 1, cap_for_kind);
}

int GameWorld::get_talent_rank(const std::string& id) const {
    auto it = m_talent_ranks.find(id);
    return (it != m_talent_ranks.end()) ? it->second : 0;
}

void GameWorld::allocate_talent(const std::string& talent_id) {
    if (m_talent_points <= 0) return;
    const auto& defs = WorldData::get_talent_defs();
    const TalentDef* found = nullptr;
    for (const auto& td : defs) {
        if (td.id == talent_id) { found = &td; break; }
    }
    if (!found) return;
    const int cur = get_talent_rank(talent_id);
    if (cur >= found->max_rank || m_player_level < found->min_level) return;
    if (!found->req_id.empty() && get_talent_rank(found->req_id) < found->req_rank) return;

    m_talent_ranks[talent_id] = cur + 1;
    m_talent_points -= 1;
    if (m_audio) m_audio->play_ui(UiSfx::Talent);
    apply_player_stats(false);
    reconcile_squad_caps();
}

void GameWorld::respec_talents() {
    int spent = 0;
    for (const auto& kv : m_talent_ranks) spent += kv.second;
    if (spent == 0) return;
    const int cost = get_respec_cost();
    if (m_player_gold < cost) {
        char buf[96];
        snprintf(buf, sizeof(buf), "Недостаточно золота для сброса (%d зол.)!", cost);
        push_toast(buf);
        return;
    }
    m_player_gold -= cost;
    for (auto& kv : m_talent_ranks) kv.second = 0;
    m_talent_points += spent;
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    if (cost == 0) push_toast("Таланты сброшены!");
    else {
        char buf[96];
        snprintf(buf, sizeof(buf), "Таланты сброшены (-%d зол.)", cost);
        push_toast(buf);
    }
    apply_player_stats(false);
    reconcile_squad_caps();
}

void GameWorld::apply_player_stats(bool restore_full) {
    const int lvl_bonus = std::max(0, m_player_level - 1);
    const int skull_rank = get_talent_rank("skull_mastery");
    const int mana_rank = get_talent_rank("mana_well");
    const int dark_crit_rank = get_talent_rank("dark_crit");
    const int nova_rank = get_talent_rank("bone_nova_power");
    const int imbue_rank = get_talent_rank("arcane_imbue");
    const int eff_rank = get_talent_rank("mana_efficiency");
    const int conduit_rank = get_talent_rank("soul_conduit");
    const int armor_rank = get_talent_rank("bone_armor");
    const int heal_rank = get_talent_rank("heal_mastery");
    const int fort_rank = get_talent_rank("crimson_fortitude");
    const int vamp_rank = get_talent_rank("minion_vampirism");
    const int pact_rank = get_talent_rank("dark_pact");

    const int pts_army = get_branch_points("army");
    const int pts_magic = get_branch_points("magic");
    const int pts_blood = get_branch_points("blood");
    m_syn_army_magic = (pts_army >= 6 && pts_magic >= 6);
    m_syn_army_blood = (pts_army >= 6 && pts_blood >= 6);
    m_syn_magic_blood = (pts_magic >= 6 && pts_blood >= 6);
    m_syn_triad = (pts_army >= 5 && pts_magic >= 5 && pts_blood >= 5);

    const GearBonuses gear = LootSystem::compute_gear_bonuses(m_equipped_gear);

    const int intellect = 10 + lvl_bonus * 2 + gear.intellect;
    const int stamina = 12 + lvl_bonus * 2 + gear.stamina;
    const int armor_val = gear.armor + armor_rank * 16 + ((m_scroll_armor_timer > 0.0f) ? 65 : 0);

    const float prev_hp = m_max_hp;
    const float prev_mana = m_max_mana;
    const float triad_mult = m_syn_triad ? 1.10f : 1.0f;
    const float hp_mult = (1.0f + static_cast<float>(armor_rank) * 0.08f) * ((m_scroll_armor_timer > 0.0f) ? 1.20f : 1.0f) * triad_mult;
    const float hp_flat = ((pact_rank == 1) ? 120.0f : ((pact_rank >= 2) ? 220.0f : 0.0f)) + static_cast<float>(fort_rank) * 45.0f;

    m_max_hp = std::round((28.0f + static_cast<float>(stamina) * 3.0f + hp_flat) * hp_mult * m_admin_player_hp);
    m_max_mana = (40.0f + static_cast<float>(intellect) * 12.0f + static_cast<float>(mana_rank) * 45.0f) * 0.80f * triad_mult;
    m_mana_regen = (4.5f + static_cast<float>(intellect) * 0.12f + static_cast<float>(lvl_bonus) * 0.25f) * (1.0f + static_cast<float>(mana_rank) * 0.25f);

    const float sp_scroll = (m_scroll_power_timer > 0.0f) ? 1.25f : 1.0f;
    const float sp_shield_syn = (m_syn_magic_blood && m_bone_shield_timer > 0.0f) ? 1.15f : 1.0f;
    m_spell_power = std::round((36.0f + static_cast<float>(intellect) * 1.2f + static_cast<float>(gear.spell_power) + static_cast<float>(lvl_bonus) * 3.5f) *
                               (1.0f + static_cast<float>(skull_rank) * 0.16f + static_cast<float>(imbue_rank) * 0.10f) *
                               sp_scroll * sp_shield_syn * triad_mult);
    m_armor_rating = armor_val;
    m_skull_mastery_rank = skull_rank;
    m_frost_nova_skull_rank = get_talent_rank("frost_nova_skull");
    m_bone_shield_rank = get_talent_rank("bone_shield");
    m_dark_pact_rank = pact_rank;
    m_curse_weakness_rank = get_talent_rank("curse_weakness");
    m_corpse_explosion_rank = get_talent_rank("corpse_explosion");
    m_death_grip_rank = get_talent_rank("death_grip");
    m_blood_frenzy_rank = get_talent_rank("blood_frenzy");
    m_soul_conduit_rank = conduit_rank;
    m_crimson_fortitude_rank = fort_rank;
    m_grave_resilience_rank = get_talent_rank("grave_resilience");
    m_arcane_imbue_rank = imbue_rank;
    m_skeletal_swiftness_rank = get_talent_rank("skeletal_swiftness");

    m_spell_crit_chance = std::min(0.65f, 0.05f + static_cast<float>(dark_crit_rank) * 0.06f);
    m_crit_damage_mult = 1.75f + static_cast<float>(conduit_rank) * 0.12f;
    m_mana_cost_mult = std::max(0.50f, 1.0f - static_cast<float>(eff_rank) * 0.08f);
    m_cooldown_mult = std::max(0.55f, (1.0f - static_cast<float>(eff_rank) * 0.07f) * (m_syn_army_magic ? 0.90f : 1.0f));
    m_nova_power_mult = 1.0f + static_cast<float>(nova_rank) * 0.22f;
    m_nova_radius_bonus = static_cast<float>(nova_rank) * 0.5f;
    m_nova_cd_reduction = 0.0f;
    m_heal_mult = 1.0f + static_cast<float>(heal_rank) * 0.20f;
    m_minion_vampirism_ratio = static_cast<float>(vamp_rank) * 0.06f;

    m_stats.intellect = intellect;
    m_stats.stamina = stamina;
    m_stats.spell_power = m_spell_power;
    m_stats.armor = armor_val;
    m_stats.crit_pct = static_cast<int>(std::lround(m_spell_crit_chance * 100.0f));
    m_stats.max_minions_bonus = gear.max_minions + gear.max_tanks + gear.max_crossbow + gear.max_mages + gear.max_cavalry;
    const float staff_imbue_mult = 1.0f + static_cast<float>(imbue_rank) * 0.14f;
    m_staff_attack_damage = std::max(6, static_cast<int>(std::lround(
        (6.0f + static_cast<float>(lvl_bonus) * 2.0f + static_cast<float>(gear.attack_damage)) * sp_scroll * staff_imbue_mult * sp_shield_syn
    )));
    m_stats.attack_damage = m_staff_attack_damage;

    if (restore_full) {
        m_hp = m_max_hp;
        m_mana = m_max_mana;
    } else {
        m_hp = std::min(m_max_hp, m_hp + std::max(0.0f, m_max_hp - prev_hp));
        m_mana = std::min(m_max_mana, m_mana + std::max(0.0f, m_max_mana - prev_mana));
    }
}

void GameWorld::activate_buff_slot(const std::string& id) {
    if (std::find(m_active_buff_order.begin(), m_active_buff_order.end(), id) == m_active_buff_order.end()) {
        m_active_buff_order.push_back(id);
    }
}

std::vector<ActiveBuffDisplay> GameWorld::get_active_buffs() const {
    std::vector<ActiveBuffDisplay> out;
    for (const auto& id : m_active_buff_order) {
        if (out.size() >= 4) break;
        if (id == "scroll_power" && m_scroll_power_timer > 0.0f) {
            out.push_back({
                "scroll_power",
                "Тёмная мощь",
                "+25% к силе заклинаний и урону армии и посоха.",
                m_scroll_power_timer, 60.0f,
                color_f(0.75f, 0.42f, 0.98f)
            });
        } else if (id == "scroll_armor" && m_scroll_armor_timer > 0.0f) {
            out.push_back({
                "scroll_armor",
                "Костяная броня",
                "+65 к броне и +20% к максимальному здоровью.",
                m_scroll_armor_timer, 60.0f,
                color_f(0.95f, 0.76f, 0.24f)
            });
        } else if (id == "bone_shield" && m_bone_shield_timer > 0.0f) {
            out.push_back({
                "bone_shield",
                "Костяной щит",
                (m_bone_shield_rank >= 3) ? "-60% урона и +26% скорости." : ((m_bone_shield_rank == 2) ? "-52% урона и +22% скорости." : "-45% урона и +18% скорости."),
                m_bone_shield_timer, 6.5f,
                color_f(0.32f, 0.84f, 0.98f)
            });
        } else if (id == "blood_frenzy" && m_blood_frenzy_timer > 0.0f) {
            out.push_back({
                "blood_frenzy",
                "Кровавое неистовство",
                "Ускорение атак армии/посоха и +15% вампиризма.",
                m_blood_frenzy_timer, 10.0f,
                color_f(0.95f, 0.26f, 0.34f)
            });
        }
    }
    return out;
}

void GameWorld::update_portals(float delta) {
    m_portal_touch_cooldown = std::max(0.0f, m_portal_touch_cooldown - delta);
    if (m_portal_cast_remaining > 0.0f) {
        m_portal_cast_remaining = std::max(0.0f, m_portal_cast_remaining - delta);
        if (m_portal_cast_remaining <= 0.0f) create_portal_pair();
    }
    if (!m_portal_pair_active) return;

    m_portal_lifetime = std::max(0.0f, m_portal_lifetime - delta);
    if (m_portal_lifetime <= 0.0f) {
        if (m_portal_field_root) { m_portal_field_root->remove(); m_portal_field_root = nullptr; }
        if (m_portal_sanctuary_root) { m_portal_sanctuary_root->remove(); m_portal_sanctuary_root = nullptr; }
        m_portal_pair_active = false;
        m_portal_entry_armed = false;
        push_toast("Парные порталы закрылись");
        return;
    }

    const float field_d2 = m_player_pos.getDistanceFromSQ(m_portal_field_pos);
    const float sanctuary_d2 = m_player_pos.getDistanceFromSQ(m_portal_sanctuary_pos);
    if (!m_portal_entry_armed) {
        if (field_d2 > 9.0f && sanctuary_d2 > 9.0f) m_portal_entry_armed = true;
        return;
    }
    if (m_portal_touch_cooldown > 0.0f) return;
    if (field_d2 <= 3.24f) {
        teleport_to_portal_destination(m_portal_sanctuary_pos, irr::core::vector3df(0.0f, 0.0f, 2.8f));
        m_portal_touch_cooldown = 1.25f;
        push_toast("Переход через портал в Святилище");
    } else if (sanctuary_d2 <= 3.24f) {
        teleport_to_portal_destination(m_portal_return_pos, irr::core::vector3df(0.0f, 0.0f, 0.0f));
        m_portal_touch_cooldown = 1.25f;
        push_toast("Переход через портал в исходную зону");
    }
}

void GameWorld::create_portal_pair() {
    // Place the field gate a short step in front of the caster so the cast
    // cannot count as entering the portal on the same frame it appears.
    const irr::core::vector3df forward(std::sin(m_cam_yaw), 0.0f, std::cos(m_cam_yaw));
    m_portal_field_pos = m_portal_return_pos + forward * 2.2f;
    m_portal_field_pos.Y = WorldData::get_terrain_height(m_portal_field_pos.X, m_portal_field_pos.Z);
    const float sanctuary_gate_z = 26.0f;
    m_portal_sanctuary_pos.set(0.0f, WorldData::get_terrain_height(0.0f, sanctuary_gate_z), sanctuary_gate_z);
    auto make_portal = [&](const irr::core::vector3df& pos, irr::video::SColor color) -> irr::scene::ISceneNode* {
        if (!m_smgr) return nullptr;
        irr::scene::ISceneNode* root = m_smgr->addEmptySceneNode();
        if (!root) return nullptr;
        root->setPosition(pos + irr::core::vector3df(0.0f, 0.02f, 0.0f));
        irr::scene::IMesh* ring_mesh = create_torus_mesh(0.70f, 0.88f, 32, 8, color, true);
        if (ring_mesh) {
            irr::scene::IMeshSceneNode* ring = m_smgr->addMeshSceneNode(ring_mesh, root);
            ring_mesh->drop();
            if (ring) {
                ring->setPosition(irr::core::vector3df(0.0f, 1.15f, 0.0f));
                ring->setRotation(irr::core::vector3df(90.0f, 0.0f, 0.0f));
                ring->setScale(irr::core::vector3df(1.0f, 1.65f, 1.0f));
            }
        }
        irr::scene::IMesh* inner_mesh = create_torus_mesh(0.48f, 0.57f, 28, 6, color, true);
        if (inner_mesh) {
            irr::scene::IMeshSceneNode* inner = m_smgr->addMeshSceneNode(inner_mesh, root);
            inner_mesh->drop();
            if (inner) {
                inner->setPosition(irr::core::vector3df(0.0f, 1.15f, 0.0f));
                inner->setRotation(irr::core::vector3df(90.0f, 0.0f, 0.0f));
                inner->setScale(irr::core::vector3df(1.0f, 1.65f, 1.0f));
            }
        }
        return root;
    };
    if (m_portal_field_root) m_portal_field_root->remove();
    if (m_portal_sanctuary_root) m_portal_sanctuary_root->remove();
    m_portal_field_root = make_portal(m_portal_field_pos, color_f(0.18f, 0.74f, 0.98f));
    m_portal_sanctuary_root = make_portal(m_portal_sanctuary_pos, color_f(0.36f, 0.92f, 0.72f));
    m_portal_pair_active = true;
    m_portal_entry_armed = true;
    m_portal_lifetime = 300.0f;
    push_toast("Парные порталы открыты на 5 минут");
}

void GameWorld::teleport_to_portal_destination(const irr::core::vector3df& destination, const irr::core::vector3df& exit_offset) {
    cancel_fishing(false);
    if (m_on_raft) {
        m_on_raft = false;
        if (m_raft_node) m_raft_node->setVisible(false);
    }
    const float tx = destination.X + exit_offset.X;
    const float tz = destination.Z + exit_offset.Z;
    m_player_pos.set(tx, effective_ground_y(tx, tz), tz);
    m_player_vel.set(0.0f, 0.0f, 0.0f);
    m_on_floor = true;
    if (m_player_root) m_player_root->setPosition(m_player_pos);
    for (auto& u : m_minions) {
        const float sx = m_player_pos.X + std::sin(m_model_yaw) * u.form_local_z + std::cos(m_model_yaw) * u.form_local_x;
        const float sz = m_player_pos.Z + std::cos(m_model_yaw) * u.form_local_z - std::sin(m_model_yaw) * u.form_local_x;
        u.pos.set(sx, effective_ground_y(sx, sz), sz);
        u.vel.set(0.0f, 0.0f, 0.0f);
        if (u.root) u.root->setPosition(u.pos);
    }
    update_enemies_and_culling(0.0f);
    refresh_minimap_blips();
}

void GameWorld::teleport_to_zone(int zone_level) {
    if (m_dead) return;
    cancel_fishing(false);
    if (m_on_raft) {
        m_on_raft = false;
        if (m_raft_node) m_raft_node->setVisible(false);
    }
    float target_r = 0.0f;
    if (zone_level >= 1 && zone_level <= 6) {
        const auto& specs = WorldData::get_zone_specs();
        target_r = specs[static_cast<size_t>(zone_level - 1)].min_radius + 8.0f;
    } else if (zone_level == 7) {
        target_r = BOSS_ZONE_MIN_RADIUS + 8.0f;
    }
    const float ty = effective_ground_y(0.0f, target_r);
    m_player_pos.set(0.0f, ty, target_r);
    m_player_vel.set(0, 0, 0);
    m_on_floor = true;
    if (m_player_root) m_player_root->setPosition(m_player_pos);

    for (auto& u : m_minions) {
        const float sx = m_player_pos.X + std::sin(m_model_yaw) * u.form_local_z + std::cos(m_model_yaw) * u.form_local_x;
        const float sz = m_player_pos.Z + std::cos(m_model_yaw) * u.form_local_z - std::sin(m_model_yaw) * u.form_local_x;
        u.pos.set(sx, effective_ground_y(sx, sz), sz);
        u.vel.set(0.0f, 0.0f, 0.0f);
        if (u.root) u.root->setPosition(u.pos);
    }
    update_enemies_and_culling(0.0f);
    refresh_minimap_blips();
}

int GameWorld::get_inventory_capacity() const {
    int total = BASE_BAG_SLOTS;
    for (const auto& b : m_bag_slots) {
        if (b.valid) total += b.bag_capacity;
    }
    return total;
}

void GameWorld::sync_inventory_size() {
    const size_t cap = static_cast<size_t>(get_inventory_capacity());
    while (m_inventory.size() < cap) {
        Item empty;
        empty.valid = false;
        m_inventory.push_back(empty);
    }
    if (m_inventory.size() > cap) {
        m_inventory.resize(cap);
    }
}

bool GameWorld::add_item_to_inventory(Item item) {
    sync_inventory_size();
    const size_t cap = m_inventory.size();
    if (item.kind == "consumable") {
        int add_cnt = std::max(1, item.count);
        for (size_t i = 0; i < cap; ++i) {
            if (m_inventory[i].valid && m_inventory[i].kind == "consumable" && m_inventory[i].effect_id == item.effect_id) {
                const int cur_cnt = m_inventory[i].count;
                if (cur_cnt < 20) {
                    const int take = std::min(add_cnt, 20 - cur_cnt);
                    m_inventory[i].count = cur_cnt + take;
                    add_cnt -= take;
                    if (add_cnt <= 0) return true;
                }
            }
        }
        item.count = add_cnt;
    }
    for (size_t i = 0; i < cap; ++i) {
        if (!m_inventory[i].valid) {
            m_inventory[i] = item;
            return true;
        }
    }
    return false;
}

std::vector<Item> GameWorld::grant_loot_bundle(int gold, const std::vector<Item>& items) {
    std::vector<Item> leftover;
    if (gold > 0) m_player_gold += gold;
    std::string names;
    for (const auto& it : items) {
        if (add_item_to_inventory(it)) {
            if (!names.empty()) names += ", ";
            names += it.name;
        } else {
            leftover.push_back(it);
        }
    }
    if (gold > 0 || !names.empty()) {
        if (m_audio) m_audio->play_loot();
        if (!names.empty()) {
            push_toast("Получено: " + names + " (+" + std::to_string(gold) + " зол.)");
        } else if (gold > 0 && !m_auto_loot_enabled) {
            push_toast("Получено золото: +" + std::to_string(gold));
        }
    }
    return leftover;
}

void GameWorld::spawn_loot_pickup(const irr::core::vector3df& pos, int gold, const std::vector<Item>& items) {
    LootPickupEntity pk;
    pk.id = m_next_pickup_id++;
    pk.pos.set(pos.X, WorldData::get_terrain_height(pos.X, pos.Z) + 0.02f, pos.Z);
    pk.gold_amount = gold;
    pk.items = items;

    std::string best_rarity = "common";
    bool has_bag = false;
    auto rarity_rank = [](const std::string& r) -> int {
        if (r == "poor") return 0;
        if (r == "common") return 1;
        if (r == "uncommon") return 2;
        if (r == "rare") return 3;
        if (r == "epic") return 4;
        return 5;
    };
    for (const auto& it : items) {
        if (it.kind == "bag") {
            has_bag = true;
            best_rarity = "epic";
        } else if (rarity_rank(it.rarity) > rarity_rank(best_rarity)) {
            best_rarity = it.rarity;
        }
    }
    pk.color = items.empty() ? color_f(0.98f, 0.80f, 0.22f) : LootSystem::get_rarity_color(best_rarity);
    pk.label = items.empty() ? (std::to_string(gold) + " зол.") : items.front().name;

    if (m_smgr) {
        pk.root = m_smgr->addEmptySceneNode();
        pk.root->setPosition(pk.pos);
        irr::scene::IMesh* bm = items.empty()
            ? create_cylinder_mesh(0.044f, 0.048f, 0.028f, 12, pk.color, true)
            : create_box_mesh(has_bag ? irr::core::vector3df(0.52f, 0.38f, 0.42f) : irr::core::vector3df(0.46f, 0.34f, 0.36f), pk.color, true);
        pk.bob_node = m_smgr->addMeshSceneNode(bm, pk.root);
        bm->drop();
        if (pk.bob_node) pk.bob_node->setPosition(irr::core::vector3df(0.0f, items.empty() ? 0.10f : 0.34f, 0.0f));

        if (!items.empty()) {
            irr::video::SColor bc = pk.color;
            bc.setAlpha(95);
            irr::scene::IMesh* beam_m = create_cylinder_mesh(0.04f, 0.14f, 1.85f, 10, bc, true);
            beam_m->getMeshBuffer(0)->getMaterial().MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
            pk.beam_node = m_smgr->addMeshSceneNode(beam_m, pk.root);
            beam_m->drop();
            if (pk.beam_node) pk.beam_node->setPosition(irr::core::vector3df(0.0f, 0.95f, 0.0f));
        }
    }
    m_pickups.push_back(pk);
}

void GameWorld::collect_pickup(size_t pickup_idx) {
    if (pickup_idx >= m_pickups.size()) return;
    LootPickupEntity& pk = m_pickups[pickup_idx];
    if (pk.collected) return;
    auto leftover = grant_loot_bundle(pk.gold_amount, pk.items);
    if (leftover.empty()) {
        pk.collected = true;
    } else {
        pk.gold_amount = 0;
        pk.items = leftover;
        push_toast("Инвентарь переполнен!");
    }
}

void GameWorld::collect_nearby_loot() {
    bool any = false;
    for (int i = static_cast<int>(m_pickups.size()) - 1; i >= 0; --i) {
        if (m_pickups[static_cast<size_t>(i)].collected) continue;
        if (m_pickups[static_cast<size_t>(i)].pos.getDistanceFromSQ(m_player_pos) <= 144.0f) {
            collect_pickup(static_cast<size_t>(i));
            any = true;
        }
    }
    if (!any) push_toast("Рядом нет трофеев для сбора");
}

void GameWorld::equip_or_use_item(int inv_idx) {
    if (inv_idx < 0 || inv_idx >= static_cast<int>(m_inventory.size())) return;
    Item& item = m_inventory[static_cast<size_t>(inv_idx)];
    if (!item.valid) return;

    if (item.kind == "consumable") {
        if (m_dead) return;
        bool used = false;
        if (item.effect_id == "potion_hp") {
            m_hp = std::min(m_max_hp, m_hp + m_max_hp * 0.55f);
            spawn_pulse_ring(m_player_pos, color_f(0.92f, 0.24f, 0.30f), 2.5f);
            push_toast("Здоровье восстановлено зельем!");
            used = true;
        } else if (item.effect_id == "potion_mana") {
            m_mana = std::min(m_max_mana, m_mana + m_max_mana * 0.60f);
            spawn_pulse_ring(m_player_pos, color_f(0.22f, 0.62f, 0.98f), 2.5f);
            push_toast("Мана восстановлена флаконом!");
            used = true;
        } else if (item.effect_id == "scroll_power") {
            m_scroll_power_timer = 60.0f;
            activate_buff_slot("scroll_power");
            spawn_pulse_ring(m_player_pos, color_f(0.75f, 0.42f, 0.98f), 3.0f);
            push_toast("Свиток тёмной мощи активен (60с)!");
            used = true;
        } else if (item.effect_id == "scroll_armor") {
            m_scroll_armor_timer = 60.0f;
            activate_buff_slot("scroll_armor");
            spawn_pulse_ring(m_player_pos, color_f(0.92f, 0.78f, 0.28f), 3.0f);
            push_toast("Свиток костяной брони активен (60с)!");
            used = true;
        }
        if (used) {
            item.count -= 1;
            if (item.count <= 0) item.valid = false;
            if (m_audio) m_audio->play_ui(item.effect_id.rfind("scroll", 0) == 0 ? UiSfx::Scroll : UiSfx::Drink);
            apply_player_stats(false);
            reconcile_squad_caps();
        }
        return;
    }

    if (item.kind == "bag") {
        int empty_bag = -1;
        for (int i = 0; i < EXTRA_BAG_SLOTS; ++i) {
            if (!m_bag_slots[static_cast<size_t>(i)].valid) { empty_bag = i; break; }
        }
        if (empty_bag == -1) {
            push_toast("Все 8 слотов сумок уже заняты!");
            return;
        }
        m_bag_slots[static_cast<size_t>(empty_bag)] = item;
        item.valid = false;
        sync_inventory_size();
        if (m_audio) m_audio->play_ui(UiSfx::Equip);
        char buf[96];
        snprintf(buf, sizeof(buf), "Надета сумка +%d яч. (всего %d)", m_bag_slots[static_cast<size_t>(empty_bag)].bag_capacity, get_inventory_capacity());
        push_toast(buf);
        return;
    }

    if (item.kind == "fish") {
        push_toast("Улов можно выгодно продать Интенданту Моргрейну!");
        return;
    }

    if (item.item_level > m_player_level) {
        push_toast("Нельзя надеть предмет выше вашего уровня!");
        return;
    }
    auto it_eq = m_equipped_gear.find(item.slot);
    if (it_eq == m_equipped_gear.end()) return;
    Item prev = it_eq->second;
    it_eq->second = item;
    m_inventory[static_cast<size_t>(inv_idx)] = prev;
    if (m_audio) m_audio->play_ui(UiSfx::Equip);
    m_char_equip_anim_req = true;
    apply_player_stats(false);
    reconcile_squad_caps();
}

void GameWorld::unequip_gear(const std::string& slot_id) {
    auto it = m_equipped_gear.find(slot_id);
    if (it == m_equipped_gear.end() || !it->second.valid) return;
    if (!add_item_to_inventory(it->second)) {
        push_toast("Нет свободного места в сумках!");
        return;
    }
    it->second.valid = false;
    if (m_audio) m_audio->play_ui(UiSfx::Unequip);
    apply_player_stats(false);
    reconcile_squad_caps();
}

void GameWorld::unequip_bag(int bag_idx) {
    if (bag_idx < 0 || bag_idx >= EXTRA_BAG_SLOTS) return;
    Item& b = m_bag_slots[static_cast<size_t>(bag_idx)];
    if (!b.valid) return;
    const int new_cap = get_inventory_capacity() - b.bag_capacity;
    std::vector<Item> non_empty;
    for (const auto& it : m_inventory) {
        if (it.valid) non_empty.push_back(it);
    }
    if (static_cast<int>(non_empty.size()) >= new_cap) {
        push_toast("Освободите место, чтобы снять эту сумку!");
        return;
    }
    Item removed = b;
    b.valid = false;
    m_inventory.clear();
    for (const auto& it : non_empty) m_inventory.push_back(it);
    m_inventory.push_back(removed);
    sync_inventory_size();
    if (m_audio) m_audio->play_ui(UiSfx::Unequip);
}

void GameWorld::sell_item(int inv_idx) {
    if (inv_idx < 0 || inv_idx >= static_cast<int>(m_inventory.size())) return;
    Item& it = m_inventory[static_cast<size_t>(inv_idx)];
    if (!it.valid) return;
    const int val = std::max(1, it.gold_value);
    m_player_gold += val;
    const std::string nm = it.name;
    it.valid = false;
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    push_toast("Продано: " + nm + " (+" + std::to_string(val) + " зол.)");
}

void GameWorld::discard_item(int inv_idx) {
    if (inv_idx < 0 || inv_idx >= static_cast<int>(m_inventory.size())) return;
    if (!m_inventory[static_cast<size_t>(inv_idx)].valid) return;
    m_inventory[static_cast<size_t>(inv_idx)].valid = false;
    if (m_audio) m_audio->play_ui(UiSfx::Discard);
}

void GameWorld::buy_merchant_item(int stock_idx) {
    if (stock_idx < 0 || stock_idx >= static_cast<int>(m_merchant_stock.size())) {
        push_toast("Этот товар больше недоступен. Обновите лавку.");
        return;
    }
    Item& stock_item = m_merchant_stock[static_cast<size_t>(stock_idx)];
    if (!stock_item.valid) {
        push_toast("Этот товар уже продан.");
        return;
    }
    const Item it = stock_item;
    const int price = std::max(1, it.buy_price);
    if (m_player_gold < price) {
        push_toast("Недостаточно золота (" + std::to_string(price) + " зол.)!");
        return;
    }
    if (!add_item_to_inventory(it)) {
        push_toast("Нет свободного места в сумках!");
        return;
    }
    m_player_gold -= price;
    // Keep the slot stable: UI click zones refer to stock indices for the current frame.
    // Marking a purchased item as sold avoids index shifts and accidental stale clicks.
    stock_item.valid = false;
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    push_toast("Куплено: " + it.name + " (-" + std::to_string(price) + " зол.)");
}

void GameWorld::buy_consumable(const std::string& effect_id) {
    const Item it = LootSystem::make_consumable(effect_id, 1);
    const int price = std::max(1, it.buy_price);
    if (m_player_gold < price) {
        push_toast("Недостаточно золота (" + std::to_string(price) + " зол.)!");
        return;
    }
    if (!add_item_to_inventory(it)) {
        push_toast("Нет свободного места в сумках!");
        return;
    }
    m_player_gold -= price;
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    push_toast("Куплено: " + it.name + " (-" + std::to_string(price) + " зол.)");
}

void GameWorld::refresh_merchant() {
    const int cost = 15;
    if (m_player_gold < cost) {
        push_toast("Нужно 15 золота для обновления лавки!");
        return;
    }
    m_player_gold -= cost;
    m_merchant_stock = LootSystem::generate_merchant_stock(m_player_level);
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    push_toast("Ассортимент лавки обновлён (-15 зол.)");
}

void GameWorld::upgrade_equipped(const std::string& slot_id) {
    auto it = m_equipped_gear.find(slot_id);
    if (it == m_equipped_gear.end() || !it->second.valid) return;
    if (it->second.upgrade_level >= 3) {
        push_toast("Предмет уже улучшен до максимума (+3)!");
        return;
    }
    const int cost = LootSystem::get_upgrade_cost(it->second);
    if (m_player_gold < cost) {
        push_toast("Недостаточно золота для заточки (" + std::to_string(cost) + " зол.)!");
        return;
    }
    m_player_gold -= cost;
    LootSystem::apply_upgrade_to_item(it->second);
    if (m_audio) m_audio->play_ui(UiSfx::Anvil);
    apply_player_stats(false);
    reconcile_squad_caps();
    push_toast("Улучшено: " + it->second.name + " (-" + std::to_string(cost) + " зол.)");
}

void GameWorld::sell_all_junk() {
    int gained = 0;
    int cnt = 0;
    for (auto& it : m_inventory) {
        if (it.valid && it.kind == "equipment" && (it.rarity == "poor" || it.rarity == "common")) {
            gained += std::max(1, it.gold_value);
            it.valid = false;
            cnt += 1;
        }
    }
    if (cnt == 0) {
        push_toast("В сумках нет серых/белых вещей для продажи");
        return;
    }
    m_player_gold += gained;
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    char buf[96];
    snprintf(buf, sizeof(buf), "Продано %d вещей (+%d зол.)", cnt, gained);
    push_toast(buf);
}

void GameWorld::set_auto_loot(bool enabled) {
    m_auto_loot_enabled = enabled;
    if (m_audio) m_audio->play_ui_click();
}

const SkinnedModelAsset* GameWorld::find_model_asset(const std::string& model_id) const {
    if (model_id == "necromancer") return &m_necro_asset;
    if (model_id == "quest_npc") return &m_quest_npc_asset;
    if (model_id == "angler_npc") return &m_angler_npc_asset;
    if (model_id == "stable_npc") return &m_stable_npc_asset;
    if (model_id == "horse_draft") return &m_horse_draft_asset;
    if (model_id == "horse_skeleton") return &m_horse_skeleton_asset;
    if (model_id == "winged_lion") return &m_winged_lion_asset;
    if (model_id.rfind("skeleton_", 0) == 0) {
        const auto it = m_minion_assets.find(model_id.substr(9));
        return it != m_minion_assets.end() ? &it->second : nullptr;
    }
    const std::string variant_id = model_id.rfind("boss_", 0) == 0 ? model_id.substr(5) : model_id;
    const auto it = m_monster_assets.find(variant_id);
    return it != m_monster_assets.end() ? &it->second : nullptr;
}

std::vector<std::string> GameWorld::get_model_animation_actions(const std::string& model_id) const {
    std::vector<std::string> actions;
    const SkinnedModelAsset* asset = find_model_asset(model_id);
    if (!asset || !asset->valid) return actions;
    static const std::vector<std::string> order = {
        "idle", "idle_folded", "walk", "walk_alt", "run",
        "trot", "gallop", "jump", "rear", "takeoff", "fly", "glide", "hover", "land", "summon", "dismiss",
        "mount", "dismount", "mounted_idle", "mounted_walk", "mounted_trot", "mounted_gallop", "mounted_jump",
        "spell", "attack", "attack2", "attack_ranged", "hit", "spawn", "death"
    };
    for (const auto& action : order) {
        const auto it = asset->clips.find(action);
        if (it != asset->clips.end() && it->second.valid) actions.push_back(action);
    }
    return actions;
}

std::vector<std::string> GameWorld::get_model_animation_clips(const std::string& model_id) const {
    const SkinnedModelAsset* asset = find_model_asset(model_id);
    return (asset && asset->valid) ? asset->animation_names : std::vector<std::string>{};
}

std::vector<std::string> GameWorld::get_model_animation_clips(const std::string& model_id, const std::string& action) const {
    const SkinnedModelAsset* asset = find_model_asset(model_id);
    if (!asset || !asset->valid) return {};
    if (model_id == "horse_draft" || model_id == "horse_skeleton" || model_id == "winged_lion" || model_id == "skeleton_cavalry") return asset->animation_names;

    (void)action;
    std::vector<std::string> result;
    for (const auto& name : asset->animation_names) {
        const auto raw_clip = asset->clips.find("@" + name);
        if (raw_clip == asset->clips.end() || !raw_clip->second.valid) continue;
        result.push_back(name);
    }
    if (result.empty()) {
        const auto source = asset->clip_source_names.find(action);
        if (source != asset->clip_source_names.end()) {
            const auto raw_clip = asset->clips.find("@" + source->second);
            if (raw_clip != asset->clips.end() && raw_clip->second.valid) result.push_back(source->second);
        }
    }
    return result;
}

bool GameWorld::get_model_animation_enabled(const std::string& model_id, const std::string& action) const {
    const auto it = m_model_animation_enabled.find(model_id + "\n" + action);
    return it == m_model_animation_enabled.end() || it->second;
}

void GameWorld::set_model_animation_enabled(const std::string& model_id, const std::string& action, bool enabled) {
    const SkinnedModelAsset* asset = find_model_asset(model_id);
    if (!asset || !asset->valid || asset->clips.find(action) == asset->clips.end()) return;
    if (model_id == "horse_draft" || model_id == "horse_skeleton" || model_id == "winged_lion" || model_id == "skeleton_cavalry") return;
    const std::string key = model_id + "\n" + action;
    if (enabled) m_model_animation_enabled.erase(key);
    else m_model_animation_enabled[key] = false;
    std::ofstream settings("model_animation_enabled.ini", std::ios::trunc);
    if (settings) {
        for (const auto& entry : m_model_animation_enabled) {
            const size_t split = entry.first.find('\n');
            if (split == std::string::npos) continue;
            settings << entry.first.substr(0, split) << " " << entry.first.substr(split + 1)
                    << " " << (entry.second ? 1 : 0) << "\n";
        }
    }
    if (model_id == "necromancer" && m_player_cur_clip == action) play_player_clip(action, 1.0f, true);
    else if (model_id.rfind("skeleton_", 0) == 0) {
        const std::string kind = model_id.substr(9);
        for (auto& unit : m_minions) if (unit.unit_type == kind && unit.cur_clip == action) play_minion_clip(unit, action, 1.0f, true);
    } else {
        const bool boss_only = model_id.rfind("boss_", 0) == 0;
        const std::string variant_id = boss_only ? model_id.substr(5) : model_id;
        for (auto& enemy : m_enemies) if (enemy.variant_id == variant_id && enemy.is_boss == boss_only && enemy.cur_clip == action) play_enemy_clip(enemy, action, 1.0f, true);
    }
}

std::string GameWorld::get_model_animation_selection(const std::string& model_id, const std::string& action) const {
    const SkinnedModelAsset* asset = find_model_asset(model_id);
    if (!asset || !asset->valid) return {};
    const std::string key = model_id + "\n" + action;
    const auto selected = m_model_animation_selections.find(key);
    if (selected != m_model_animation_selections.end()) {
        const auto raw_clip = asset->clips.find("@" + selected->second);
        if (raw_clip != asset->clips.end() && raw_clip->second.valid) return selected->second;
    }
    const auto source = asset->clip_source_names.find(action);
    return source != asset->clip_source_names.end() ? source->second : std::string{};
}

void GameWorld::set_model_animation_selection(const std::string& model_id, const std::string& action, const std::string& clip_name) {
    const SkinnedModelAsset* asset = find_model_asset(model_id);
    if (!asset || !asset->valid || asset->clips.find(action) == asset->clips.end()) return;
    if (!clip_name.empty()) {
        const auto raw_clip = asset->clips.find("@" + clip_name);
        if (raw_clip == asset->clips.end() || !raw_clip->second.valid) return;
    }
    const std::string key = model_id + "\n" + action;
    if (clip_name.empty()) m_model_animation_selections.erase(key);
    else m_model_animation_selections[key] = clip_name;
    std::ofstream settings("model_animations.ini", std::ios::trunc);
    if (settings) {
        for (const auto& entry : m_model_animation_selections) {
            const size_t split = entry.first.find('\n');
            if (split == std::string::npos) continue;
            settings << entry.first.substr(0, split) << " " << entry.first.substr(split + 1) << " "
                     << std::quoted(entry.second) << "\n";
        }
    }
    auto apply_static_clip = [&](irr::scene::IAnimatedMeshSceneNode* node, const SkinnedModelAsset& source_asset) {
        if (!node) return;
        auto base = source_asset.clips.find(action);
        if (base == source_asset.clips.end()) return;
        AnimClipRange range = base->second;
        const auto selected = m_model_animation_selections.find(key);
        if (selected != m_model_animation_selections.end()) {
            const auto raw = source_asset.clips.find("@" + selected->second);
            if (raw != source_asset.clips.end()) { range = raw->second; range.loop = base->second.loop; }
        }
        node->setFrameLoop(static_cast<irr::s32>(range.start_frame), static_cast<irr::s32>(range.end_frame));
        node->setLoopMode(range.loop);
        node->setCurrentFrame(range.start_frame);
        node->setAnimationSpeed(range.fps);
    };
    if (model_id == "necromancer" && m_player_cur_clip == action) play_player_clip(action, 1.0f, true);
    else if (model_id.rfind("skeleton_", 0) == 0) {
        const std::string kind = model_id.substr(9);
        for (auto& unit : m_minions) if (unit.unit_type == kind && unit.cur_clip == action) play_minion_clip(unit, action, 1.0f, true);
        if (kind == "mage" && action == "idle") {
            const auto it = m_minion_assets.find(kind);
            if (it != m_minion_assets.end()) apply_static_clip(m_merchant_node, it->second);
        }
    } else if (model_id == "quest_npc" && action == "idle") {
        apply_static_clip(m_quest_npc_node, m_quest_npc_asset);
    } else if (model_id == "angler_npc" && action == "idle") {
        apply_static_clip(m_angler_npc_node, m_angler_npc_asset);
    } else if (model_id == "stable_npc" && action == "idle") {
        apply_static_clip(m_stable_npc_node, m_stable_npc_asset);
    } else if (model_id == "horse_draft" || model_id == "horse_skeleton" || model_id == "winged_lion") {
        const bool is_lion = (model_id == "winged_lion");
        const bool is_draft = (model_id == "horse_draft");
        const std::string mount_id = is_lion ? "lion" : (is_draft ? "draft" : "skeleton");
        const SkinnedModelAsset& ha = is_lion ? m_winged_lion_asset : (is_draft ? m_horse_draft_asset : m_horse_skeleton_asset);
        irr::scene::IAnimatedMeshSceneNode* sn = is_lion ? m_showcase_lion_node : (is_draft ? m_showcase_draft_node : m_showcase_skel_node);
        std::string& sclip = is_lion ? m_showcase_lion_clip : (is_draft ? m_showcase_draft_clip : m_showcase_skel_clip);
        if (action == "idle" || (is_lion && action == "idle_folded")) {
            play_horse_clip(sn, ha, model_id, sclip, is_lion ? "idle_folded" : "idle", 1.0f, true);
        }
        if (m_active_mount_node && m_active_mount_id == mount_id && m_active_mount_clip == action) {
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, action, 1.0f, true);
        }
        if (m_dismiss_horse_node && m_dismiss_horse_id == mount_id && m_dismiss_horse_clip == action) {
            play_horse_clip(m_dismiss_horse_node, ha, model_id, m_dismiss_horse_clip, action, 1.0f, true);
        }
    } else {
        const bool boss_only = model_id.rfind("boss_", 0) == 0;
        const std::string variant_id = boss_only ? model_id.substr(5) : model_id;
        for (auto& enemy : m_enemies) {
            if (enemy.variant_id == variant_id && enemy.is_boss == boss_only && enemy.cur_clip == action) play_enemy_clip(enemy, action, 1.0f, true);
        }
    }
}

ModelAdjustment GameWorld::get_model_adjustment(const std::string& model_id) const {
    const auto it = m_model_adjustments.find(model_id);
    return (it != m_model_adjustments.end()) ? it->second : ModelAdjustment{};
}

void GameWorld::set_xp_multiplier(int multiplier) {
    m_xp_multiplier = clampi(multiplier, 1, 100);
    std::ofstream settings("admin_settings.ini", std::ios::trunc);
    if (settings) {
        settings << m_xp_multiplier << "\n"
                 << "ability_damage " << m_admin_ability_damage << "\n"
                 << "enemy_damage " << m_admin_enemy_damage << "\n"
                 << "enemy_hp " << m_admin_enemy_hp << "\n"
                 << "player_hp " << m_admin_player_hp << "\n"
                 << "minion_hp " << m_admin_minion_hp << "\n"
                 << "minion_damage " << m_admin_minion_damage << "\n";
    }
}

void GameWorld::set_admin_balance(float ability_damage, float enemy_damage, float enemy_hp, float player_hp, float minion_hp, float minion_damage) {
    m_admin_ability_damage = clampf(ability_damage, 0.25f, 3.0f);
    m_admin_enemy_damage = clampf(enemy_damage, 0.25f, 3.0f);
    m_admin_enemy_hp = clampf(enemy_hp, 0.25f, 3.0f);
    m_admin_player_hp = clampf(player_hp, 0.25f, 3.0f);
    m_admin_minion_hp = clampf(minion_hp, 0.25f, 3.0f);
    m_admin_minion_damage = clampf(minion_damage, 0.25f, 3.0f);
    for (auto& e : m_enemies) {
        const float ratio = clampf(e.hp / std::max(1.0f, e.max_hp), 0.0f, 1.0f);
        e.max_hp = std::max(1.0f, std::round(e.base_max_hp * m_admin_enemy_hp));
        e.hp = e.max_hp * ratio;
        e.damage = std::max(1.0f, std::round(e.base_damage * m_admin_enemy_damage));
    }
    for (auto& u : m_minions) {
        const float ratio = clampf(u.hp / std::max(1.0f, u.max_hp), 0.0f, 1.0f);
        u.max_hp = std::max(1.0f, std::round(u.base_max_hp * m_admin_minion_hp));
        u.hp = u.max_hp * ratio;
        u.damage = std::max(1.0f, std::round(u.base_damage * m_admin_minion_damage));
    }
    apply_player_stats(false);
    std::ofstream settings("admin_settings.ini", std::ios::trunc);
    if (settings) {
        settings << m_xp_multiplier << "\n"
                 << "ability_damage " << m_admin_ability_damage << "\n"
                 << "enemy_damage " << m_admin_enemy_damage << "\n"
                 << "enemy_hp " << m_admin_enemy_hp << "\n"
                 << "player_hp " << m_admin_player_hp << "\n"
                 << "minion_hp " << m_admin_minion_hp << "\n"
                 << "minion_damage " << m_admin_minion_damage << "\n";
    }
}

void GameWorld::set_walk_mode(bool enabled) {
    m_walk_mode = enabled;
    std::ofstream settings("movement_settings.ini", std::ios::trunc);
    if (settings) settings << (m_walk_mode ? 1 : 0) << "\n";
}

void GameWorld::set_model_adjustment(const std::string& model_id, const ModelAdjustment& next) {
    if (model_id.empty()) return;
    const ModelAdjustment adj{
        clampf(next.scale, 0.35f, 3.0f),
        clampf(next.ground_offset, -2.0f, 2.0f),
        wrap_deg_360(next.rot_x_deg),
        wrap_deg_360(next.rot_y_deg),
        wrap_deg_360(next.rot_z_deg)
    };
    m_model_adjustments[model_id] = adj;

    std::ofstream settings("model_settings.ini", std::ios::trunc);
    if (settings) {
        for (const auto& entry : m_model_adjustments) {
            settings << entry.first << " "
                     << entry.second.scale << " "
                     << entry.second.ground_offset << " "
                     << entry.second.rot_x_deg << " "
                     << entry.second.rot_y_deg << " "
                     << entry.second.rot_z_deg << "\n";
        }
    }

    if (model_id == "necromancer" && m_necro_asset.valid) {
        m_player_portrait_dirty = true;
        m_player_base_scale = (1.70f / std::max(0.1f, m_necro_asset.height)) * adj.scale;
        m_player_base_y = model_ground_offset(m_necro_asset, m_player_base_scale, adj) + adj.ground_offset;
        if (m_player_anim) {
            m_player_anim->setScale(irr::core::vector3df(m_player_base_scale));
            m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y, 0.0f));
            m_player_anim->setRotation(compose_model_rotation(0.0f, m_necro_asset, adj));
        }
        if (m_rtt_necro) {
            const float paper_scale = m_player_base_scale * (2.0f / 2.05f);
            m_rtt_necro->setScale(irr::core::vector3df(paper_scale));
            m_rtt_necro->setPosition(irr::core::vector3df(0.0f, model_ground_offset(m_necro_asset, paper_scale, adj) + adj.ground_offset, 0.0f));
            m_rtt_necro->setRotation(compose_model_rotation(180.0f, m_necro_asset, adj));
        }
        return;
    }

    if (model_id == "quest_npc") {
        if (!m_quest_npc_asset.valid || !m_quest_npc_node) return;
        const float yaw_deg = std::atan2(-m_quest_npc_pos.X, -m_quest_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
        const float sc = (1.92f / std::max(0.1f, m_quest_npc_asset.height)) * adj.scale;
        const float gy = model_ground_offset(m_quest_npc_asset, sc, adj) + adj.ground_offset;
        m_quest_npc_node->setScale(irr::core::vector3df(sc));
        m_quest_npc_node->setPosition(irr::core::vector3df(m_quest_npc_pos.X, m_quest_npc_pos.Y + gy, m_quest_npc_pos.Z));
        m_quest_npc_node->setRotation(compose_model_rotation(yaw_deg, m_quest_npc_asset, adj));
        return;
    }

    if (model_id == "angler_npc") {
        if (!m_angler_npc_asset.valid || !m_angler_npc_node) return;
        const float yaw_deg = std::atan2(-m_angler_npc_pos.X, -m_angler_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
        const float sc = (1.86f / std::max(0.1f, m_angler_npc_asset.height)) * adj.scale;
        const float gy = model_ground_offset(m_angler_npc_asset, sc, adj) + adj.ground_offset;
        m_angler_npc_node->setScale(irr::core::vector3df(sc));
        m_angler_npc_node->setPosition(irr::core::vector3df(m_angler_npc_pos.X, m_angler_npc_pos.Y + gy, m_angler_npc_pos.Z));
        m_angler_npc_node->setRotation(compose_model_rotation(yaw_deg, m_angler_npc_asset, adj));
        return;
    }

    if (model_id == "stable_npc") {
        if (!m_stable_npc_asset.valid || !m_stable_npc_node) return;
        const float yaw_deg = std::atan2(0.0f - m_stable_npc_pos.X, 46.0f - m_stable_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
        const float sc = (2.00f / std::max(0.1f, m_stable_npc_asset.height)) * adj.scale;
        const float gy = model_ground_offset(m_stable_npc_asset, sc, adj) + adj.ground_offset;
        m_stable_npc_node->setScale(irr::core::vector3df(sc));
        m_stable_npc_node->setPosition(irr::core::vector3df(m_stable_npc_pos.X, m_stable_npc_pos.Y + gy, m_stable_npc_pos.Z));
        m_stable_npc_node->setRotation(compose_model_rotation(yaw_deg, m_stable_npc_asset, adj));
        return;
    }

    if (model_id == "horse_draft" || model_id == "horse_skeleton" || model_id == "winged_lion") {
        const bool is_lion = (model_id == "winged_lion");
        const bool is_draft = (model_id == "horse_draft");
        const std::string mount_id = is_lion ? "lion" : (is_draft ? "draft" : "skeleton");
        const SkinnedModelAsset& ha = is_lion ? m_winged_lion_asset : (is_draft ? m_horse_draft_asset : m_horse_skeleton_asset);
        if (!ha.valid) return;
        const float stable_yaw_deg = 90.0f;
        const float sc = (is_lion ? WINGED_LION_SCALE : (2.50f / 2.46f)) * adj.scale;
        if (auto* sn = is_lion ? m_showcase_lion_node : (is_draft ? m_showcase_draft_node : m_showcase_skel_node)) {
            const irr::core::vector3df& sp = is_lion ? m_showcase_lion_pos : (is_draft ? m_showcase_draft_pos : m_showcase_skel_pos);
            sn->setScale(irr::core::vector3df(sc));
            sn->setPosition(irr::core::vector3df(sp.X, sp.Y + adj.ground_offset, sp.Z));
            sn->setRotation(compose_model_rotation(stable_yaw_deg, ha, adj));
        }
        if (m_active_mount_node && m_active_mount_id == mount_id) {
            const float mount_x = (m_mount_phase == MountPhase::Mounting) ? -MOUNT_SIDE_OFFSET : 0.0f;
            m_active_mount_node->setScale(irr::core::vector3df(sc));
            m_active_mount_node->setPosition(irr::core::vector3df(mount_x, adj.ground_offset, 0.0f));
            m_active_mount_node->setRotation(compose_model_rotation(0.0f, ha, adj));
        }
        return;
    }

    if (model_id.rfind("skeleton_", 0) == 0) {
        const std::string kind = model_id.substr(9);
        auto asset_it = m_minion_assets.find(kind);
        if (asset_it == m_minion_assets.end() || !asset_it->second.valid) return;
        for (auto& u : m_minions) {
            if (u.unit_type != kind || !u.anim_node) continue;
            const float desired_h = (kind == "cavalry") ? CAVALRY_UNIFORM_HEIGHT : SKELETON_UNIFORM_HEIGHT;
            u.base_scale = (desired_h / std::max(0.05f, asset_it->second.height)) * adj.scale;
            u.base_y = model_ground_offset(asset_it->second, u.base_scale, adj) + adj.ground_offset;
            u.anim_node->setScale(irr::core::vector3df(u.base_scale));
            u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y, 0.0f));
            u.anim_node->setRotation(compose_model_rotation(u.model_yaw * (180.0f / PI_F) + 180.0f, asset_it->second, adj));
        }
        if (kind == "mage" && m_merchant_node) {
            const float yaw_deg = std::atan2(-m_merchant_pos.X, -m_merchant_pos.Z) * (180.0f / PI_F) + 180.0f;
            const float sc = (SKELETON_UNIFORM_HEIGHT / std::max(0.1f, asset_it->second.height)) * adj.scale;
            const float gy = model_ground_offset(asset_it->second, sc, adj) + adj.ground_offset;
            m_merchant_node->setScale(irr::core::vector3df(sc));
            m_merchant_node->setPosition(irr::core::vector3df(m_merchant_pos.X, m_merchant_pos.Y + gy, m_merchant_pos.Z));
            m_merchant_node->setRotation(compose_model_rotation(yaw_deg, asset_it->second, adj));
        }
        return;
    }

    const bool boss_only = model_id.rfind("boss_", 0) == 0;
    const std::string variant_id = boss_only ? model_id.substr(5) : model_id;
    m_monster_portrait_dirty[(boss_only ? "boss_" : "mob_") + variant_id] = true;
    auto asset_it = m_monster_assets.find(variant_id);
    if (asset_it == m_monster_assets.end() || !asset_it->second.valid) return;
    for (auto& e : m_enemies) {
        if (e.variant_id != variant_id || (boss_only && !e.is_boss) || (!boss_only && e.is_boss) || !e.anim_node) continue;
        const float desired_h = e.target_height * e.tier_scale;
        const float sc = (desired_h / std::max(0.05f, asset_it->second.height)) * adj.scale;
        e.model_base_y = model_ground_offset(asset_it->second, sc, adj) + e.hover_offset + adj.ground_offset;
        e.anim_node->setScale(irr::core::vector3df(sc));
        e.anim_node->setPosition(irr::core::vector3df(0.0f, e.model_base_y, 0.0f));
        e.anim_node->setRotation(compose_model_rotation(e.model_yaw * (180.0f / PI_F) + 180.0f, asset_it->second, adj));
    }
}

bool GameWorld::replace_model_file(const std::string& model_id, const std::string& path) {
    if (model_id.empty() || path.empty()) return false;
    std::string asset_id = model_id;
    if (asset_id.rfind("boss_", 0) == 0) asset_id = asset_id.substr(5);

    std::string ext;
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) {
        ext = path.substr(dot);
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }
    if (ext != ".fbx" && ext != ".gltf" && ext != ".glb") return false;
    const bool is_fbx = (ext == ".fbx");
    auto load_asset = [&](irr::video::SColor tint, const std::vector<ClipRequest>& clips) {
        return is_fbx ? m_loader.load_skinned_fbx(path, tint, clips) : m_loader.load_skinned_gltf(path, clips);
    };

    if (asset_id == "necromancer") {
        SkinnedModelAsset fresh = load_asset(color_f(0.72f, 0.72f, 0.78f), ModelLoader::necromancer_clips());
        if (!fresh.valid) return false;
        irr::scene::ISkinnedMesh* old_mesh = m_necro_asset.mesh;
        m_necro_asset = fresh;
        m_player_portrait_dirty = true;
        if (m_player_anim) m_player_anim->setMesh(m_necro_asset.mesh);
        if (m_rtt_necro) m_rtt_necro->setMesh(m_necro_asset.mesh);
        const ModelAdjustment adj = get_model_adjustment("necromancer");
        m_player_base_scale = (1.70f / std::max(0.1f, m_necro_asset.height)) * adj.scale;
        m_player_base_y = model_ground_offset(m_necro_asset, m_player_base_scale, adj) + adj.ground_offset;
        if (m_player_anim) {
            m_player_anim->setScale(irr::core::vector3df(m_player_base_scale));
            m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y, 0.0f));
            m_player_anim->setRotation(compose_model_rotation(0.0f, m_necro_asset, adj));
            m_player_cur_clip.clear();
            play_player_clip("idle", 1.0f, true);
        }
        if (m_rtt_necro) {
            const float paper_scale = m_player_base_scale * (2.0f / 2.05f);
            m_rtt_necro->setScale(irr::core::vector3df(paper_scale));
            m_rtt_necro->setPosition(irr::core::vector3df(0.0f, model_ground_offset(m_necro_asset, paper_scale, adj) + adj.ground_offset, 0.0f));
            m_rtt_necro->setRotation(compose_model_rotation(180.0f, m_necro_asset, adj));
            auto it_idle = m_necro_asset.clips.find("idle");
            if (it_idle != m_necro_asset.clips.end()) {
                const irr::f32 f = it_idle->second.start_frame;
                m_rtt_necro->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_rtt_necro->setAnimationSpeed(0.0f);
                m_rtt_necro->setLoopMode(false);
                m_rtt_necro->setCurrentFrame(f);
            }
        }
        if (old_mesh) old_mesh->drop();
    } else if (asset_id.rfind("skeleton_", 0) == 0) {
        const std::string kind = asset_id.substr(9);
        auto old_it = m_minion_assets.find(kind);
        irr::scene::ISkinnedMesh* old_mesh = (old_it != m_minion_assets.end()) ? old_it->second.mesh : nullptr;
        SkinnedModelAsset fresh = load_asset(color_f(0.82f, 0.84f, 0.88f),
            (kind == "cavalry") ? ModelLoader::cavalry_clips() : ModelLoader::skeleton_clips());
        if (!fresh.valid) return false;
        m_minion_assets[kind] = fresh;
        const ModelAdjustment adj = get_model_adjustment(asset_id);
        for (auto& u : m_minions) {
            if (u.unit_type != kind || !u.anim_node) continue;
            u.anim_node->setMesh(fresh.mesh);
            const float desired_h = (kind == "cavalry") ? CAVALRY_UNIFORM_HEIGHT : SKELETON_UNIFORM_HEIGHT;
            u.base_scale = (desired_h / std::max(0.05f, fresh.height)) * adj.scale;
            u.base_y = model_ground_offset(fresh, u.base_scale, adj) + adj.ground_offset;
            u.anim_node->setScale(irr::core::vector3df(u.base_scale));
            u.anim_node->setPosition(irr::core::vector3df(0.0f, u.base_y, 0.0f));
            u.anim_node->setRotation(compose_model_rotation(u.model_yaw * (180.0f / PI_F) + 180.0f, fresh, adj));
            u.cur_clip.clear();
            play_minion_clip(u, "idle", 1.0f, true);
        }
        if (kind == "mage" && m_merchant_node) {
            m_merchant_node->setMesh(fresh.mesh);
            const float yaw_deg = std::atan2(-m_merchant_pos.X, -m_merchant_pos.Z) * (180.0f / PI_F) + 180.0f;
            const float sc = (SKELETON_UNIFORM_HEIGHT / std::max(0.1f, fresh.height)) * adj.scale;
            const float gy = model_ground_offset(fresh, sc, adj) + adj.ground_offset;
            m_merchant_node->setScale(irr::core::vector3df(sc));
            m_merchant_node->setPosition(irr::core::vector3df(m_merchant_pos.X, m_merchant_pos.Y + gy, m_merchant_pos.Z));
            m_merchant_node->setRotation(compose_model_rotation(yaw_deg, fresh, adj));
            auto it_clip = fresh.clips.find("idle");
            if (it_clip != fresh.clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_merchant_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_merchant_node->setAnimationSpeed(0.0f);
                m_merchant_node->setLoopMode(false);
                m_merchant_node->setCurrentFrame(f);
            }
        }
        if (old_mesh) old_mesh->drop();
    } else if (asset_id == "quest_npc") {
        SkinnedModelAsset fresh = load_asset(color_f(0.46f, 0.72f, 0.68f), ModelLoader::monster_clips());
        if (!fresh.valid) return false;
        irr::scene::ISkinnedMesh* old_mesh = m_quest_npc_asset.mesh;
        m_quest_npc_asset = fresh;
        const ModelAdjustment qadj = get_model_adjustment("quest_npc");
        if (m_quest_npc_node) {
            m_quest_npc_node->setMesh(fresh.mesh);
            const float yaw_deg = std::atan2(-m_quest_npc_pos.X, -m_quest_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
            const float sc = (1.92f / std::max(0.1f, fresh.height)) * qadj.scale;
            const float gy = model_ground_offset(fresh, sc, qadj) + qadj.ground_offset;
            m_quest_npc_node->setScale(irr::core::vector3df(sc));
            m_quest_npc_node->setPosition(irr::core::vector3df(m_quest_npc_pos.X, m_quest_npc_pos.Y + gy, m_quest_npc_pos.Z));
            m_quest_npc_node->setRotation(compose_model_rotation(yaw_deg, fresh, qadj));
            auto it_clip = fresh.clips.find("idle");
            if (it_clip != fresh.clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_quest_npc_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_quest_npc_node->setAnimationSpeed(0.0f);
                m_quest_npc_node->setLoopMode(false);
                m_quest_npc_node->setCurrentFrame(f);
            }
        }
        if (old_mesh) old_mesh->drop();
    } else if (asset_id == "angler_npc") {
        SkinnedModelAsset fresh = load_asset(color_f(0.46f, 0.72f, 0.88f), ModelLoader::monster_clips());
        if (!fresh.valid) return false;
        irr::scene::ISkinnedMesh* old_mesh = m_angler_npc_asset.mesh;
        m_angler_npc_asset = fresh;
        const ModelAdjustment aadj = get_model_adjustment("angler_npc");
        if (m_angler_npc_node) {
            m_angler_npc_node->setMesh(fresh.mesh);
            const float yaw_deg = std::atan2(-m_angler_npc_pos.X, -m_angler_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
            const float sc = (1.86f / std::max(0.1f, fresh.height)) * aadj.scale;
            const float gy = model_ground_offset(fresh, sc, aadj) + aadj.ground_offset;
            m_angler_npc_node->setScale(irr::core::vector3df(sc));
            m_angler_npc_node->setPosition(irr::core::vector3df(m_angler_npc_pos.X, m_angler_npc_pos.Y + gy, m_angler_npc_pos.Z));
            m_angler_npc_node->setRotation(compose_model_rotation(yaw_deg, fresh, aadj));
            auto it_clip = fresh.clips.find("idle");
            if (it_clip != fresh.clips.end()) {
                const irr::f32 f = it_clip->second.start_frame;
                m_angler_npc_node->setFrameLoop(static_cast<irr::s32>(f), static_cast<irr::s32>(f));
                m_angler_npc_node->setAnimationSpeed(0.0f);
                m_angler_npc_node->setLoopMode(false);
                m_angler_npc_node->setCurrentFrame(f);
            }
        }
        if (old_mesh) old_mesh->drop();
    } else if (asset_id == "stable_npc") {
        SkinnedModelAsset fresh = load_asset(color_f(0.56f, 0.68f, 0.44f), ModelLoader::monster_clips());
        if (!fresh.valid) return false;
        irr::scene::ISkinnedMesh* old_mesh = m_stable_npc_asset.mesh;
        m_stable_npc_asset = fresh;
        const ModelAdjustment sadj = get_model_adjustment("stable_npc");
        if (m_stable_npc_node) {
            m_stable_npc_node->setMesh(fresh.mesh);
            const float yaw_deg = std::atan2(0.0f - m_stable_npc_pos.X, 46.0f - m_stable_npc_pos.Z) * (180.0f / PI_F) + 180.0f;
            const float sc = (2.00f / std::max(0.1f, fresh.height)) * sadj.scale;
            const float gy = model_ground_offset(fresh, sc, sadj) + sadj.ground_offset;
            m_stable_npc_node->setScale(irr::core::vector3df(sc));
            m_stable_npc_node->setPosition(irr::core::vector3df(m_stable_npc_pos.X, m_stable_npc_pos.Y + gy, m_stable_npc_pos.Z));
            m_stable_npc_node->setRotation(compose_model_rotation(yaw_deg, fresh, sadj));
            auto it_clip = fresh.clips.find("idle");
            if (it_clip != fresh.clips.end()) {
                m_stable_npc_node->setFrameLoop(static_cast<irr::s32>(it_clip->second.start_frame), static_cast<irr::s32>(it_clip->second.end_frame));
                m_stable_npc_node->setAnimationSpeed(it_clip->second.fps * 0.85f);
                m_stable_npc_node->setLoopMode(true);
                m_stable_npc_node->setCurrentFrame(it_clip->second.start_frame);
            }
        }
        if (old_mesh) old_mesh->drop();
    } else if (asset_id == "horse_draft" || asset_id == "horse_skeleton" || asset_id == "winged_lion") {
        const bool is_lion = (asset_id == "winged_lion");
        const bool is_draft = (asset_id == "horse_draft");
        const std::string mount_id = is_lion ? "lion" : (is_draft ? "draft" : "skeleton");
        const auto& req_clips = is_lion ? ModelLoader::lion_clips() : ModelLoader::horse_clips();
        SkinnedModelAsset fresh = is_fbx
            ? m_loader.load_skinned_fbx(path, color_f(0.75f, 0.75f, 0.80f), req_clips)
            : m_loader.load_skinned_gltf(path, req_clips, true);
        if (!fresh.valid) return false;
        SkinnedModelAsset& dst = is_lion ? m_winged_lion_asset : (is_draft ? m_horse_draft_asset : m_horse_skeleton_asset);
        irr::scene::ISkinnedMesh* old_mesh = dst.mesh;
        dst = fresh;
        const ModelAdjustment hadj = get_model_adjustment(asset_id);
        const float sc = (is_lion ? WINGED_LION_SCALE : (2.50f / 2.46f)) * hadj.scale;
        const float stable_yaw_deg = 90.0f;
        irr::scene::IAnimatedMeshSceneNode* sn = is_lion ? m_showcase_lion_node : (is_draft ? m_showcase_draft_node : m_showcase_skel_node);
        std::string& sclip = is_lion ? m_showcase_lion_clip : (is_draft ? m_showcase_draft_clip : m_showcase_skel_clip);
        const irr::core::vector3df& sp = is_lion ? m_showcase_lion_pos : (is_draft ? m_showcase_draft_pos : m_showcase_skel_pos);
        if (sn) {
            sn->setMesh(fresh.mesh);
            sn->setScale(irr::core::vector3df(sc));
            sn->setPosition(irr::core::vector3df(sp.X, sp.Y + hadj.ground_offset, sp.Z));
            sn->setRotation(compose_model_rotation(stable_yaw_deg, fresh, hadj));
            sclip.clear();
            play_horse_clip(sn, dst, asset_id, sclip, is_lion ? "idle_folded" : "idle", 1.0f, true);
        }
        if (m_active_mount_node && m_active_mount_id == mount_id) {
            const float mount_x = (m_mount_phase == MountPhase::Mounting) ? -MOUNT_SIDE_OFFSET : 0.0f;
            m_active_mount_node->setMesh(fresh.mesh);
            m_active_mount_node->setScale(irr::core::vector3df(sc));
            m_active_mount_node->setPosition(irr::core::vector3df(mount_x, hadj.ground_offset, 0.0f));
            m_active_mount_node->setRotation(compose_model_rotation(0.0f, fresh, hadj));
            play_horse_clip(m_active_mount_node, dst, asset_id, m_active_mount_clip,
                            m_active_mount_clip.empty() ? "idle" : m_active_mount_clip, 1.0f, true);
        }
        if (old_mesh) old_mesh->drop();
    } else {
        const auto defs = WorldData::get_monster_defs();
        auto def_it = defs.find(asset_id);
        const irr::video::SColor tint = (def_it != defs.end()) ? def_it->second.color : color_f(0.82f, 0.82f, 0.82f);
        auto old_it = m_monster_assets.find(asset_id);
        irr::scene::ISkinnedMesh* old_mesh = (old_it != m_monster_assets.end()) ? old_it->second.mesh : nullptr;
        SkinnedModelAsset fresh = load_asset(tint, ModelLoader::monster_clips());
        if (!fresh.valid) return false;
        m_monster_assets[asset_id] = fresh;
        m_monster_portrait_dirty["mob_" + asset_id] = true;
        m_monster_portrait_dirty["boss_" + asset_id] = true;
        for (auto& e : m_enemies) {
            if (e.variant_id != asset_id || !e.anim_node) continue;
            e.anim_node->setMesh(fresh.mesh);
            const std::string adj_id = e.is_boss ? ("boss_" + asset_id) : asset_id;
            const ModelAdjustment adj = get_model_adjustment(adj_id);
            const float desired_h = e.target_height * e.tier_scale;
            const float sc = (desired_h / std::max(0.05f, fresh.height)) * adj.scale;
            e.model_base_y = model_ground_offset(fresh, sc, adj) + e.hover_offset + adj.ground_offset;
            e.anim_node->setScale(irr::core::vector3df(sc));
            e.anim_node->setPosition(irr::core::vector3df(0.0f, e.model_base_y, 0.0f));
            e.anim_node->setRotation(compose_model_rotation(e.model_yaw * (180.0f / PI_F) + 180.0f, fresh, adj));
            e.cur_clip.clear();
            play_enemy_clip(e, "idle", 1.0f, true);
        }
        if (old_mesh) old_mesh->drop();
    }

    m_model_paths[asset_id] = path;
    std::ofstream path_file("model_paths.ini", std::ios::trunc);
    if (path_file) {
        for (const auto& entry : m_model_paths) path_file << entry.first << " " << std::quoted(entry.second) << "\n";
    }
    return true;
}

void GameWorld::apply_graphics_settings(float render_dist, bool shadows_on, int fps_limit) {
    (void)shadows_on;
    (void)fps_limit;
    m_render_distance = clampf(render_dist, 48.0f, 160.0f);
    if (m_camera) m_camera->setFarValue(m_render_distance);
    if (m_driver) {
        m_driver->setFog(
            irr::video::SColor(255, 86, 112, 132),
            irr::video::EFT_FOG_LINEAR,
            std::max(24.0f, m_render_distance - 26.0f),
            m_render_distance,
            0.015f,
            false,
            false
        );
    }
}

float GameWorld::get_ability_cooldown(const std::string& id) const {
    if (id == "blue_skull") return m_skull_cd;
    if (id == "bone_blast") return m_nova_cd;
    if (id == "bone_shield") return m_shield_cd;
    if (id == "dark_heal") return m_heal_cd;
    if (id == "curse_weakness") return m_curse_cd;
    if (id == "corpse_explosion") return m_corpse_cd;
    if (id == "death_grip") return m_grip_cd;
    if (id == "blood_frenzy") return m_frenzy_cd;
    if (id == "recall_sanctuary") return m_recall_cd;
    return 0.0f;
}

float GameWorld::get_ability_max_cooldown(const std::string& id) const {
    if (id == "blue_skull") return std::max(0.28f, 0.6f * m_cooldown_mult);
    if (id == "bone_blast") return std::max(0.28f, 0.5f * m_cooldown_mult);
    if (id == "bone_shield") return std::max(5.0f, 12.0f * m_cooldown_mult);
    if (id == "dark_heal") return std::max(2.5f, (8.0f - static_cast<float>(get_talent_rank("heal_mastery")) * 0.8f) * m_cooldown_mult);
    if (id == "curse_weakness") return std::max(4.5f, 10.0f * m_cooldown_mult);
    if (id == "corpse_explosion") return std::max(2.5f, 6.0f * m_cooldown_mult);
    if (id == "death_grip") return std::max(5.0f, 11.0f * m_cooldown_mult);
    if (id == "blood_frenzy") return std::max(7.0f, 16.0f * m_cooldown_mult);
    if (id == "recall_sanctuary") return 8.0f;
    return 0.0f;
}

const EnemyUnit* GameWorld::get_selected_target() const {
    if (m_selected_enemy_idx >= 0 && m_selected_enemy_idx < static_cast<int>(m_enemies.size())) {
        const EnemyUnit& e = m_enemies[static_cast<size_t>(m_selected_enemy_idx)];
        if (!e.dead && !e.is_culled) return &e;
    }
    return nullptr;
}

const MinionUnit* GameWorld::get_selected_minion() const {
    if (m_selected_minion_id <= 0) return nullptr;
    for (const auto& u : m_minions) {
        if (u.id == m_selected_minion_id && is_minion_active(u)) return &u;
    }
    return nullptr;
}

NpcTargetInfo GameWorld::get_selected_npc_info() const {
    if (m_selected_npc_id == "merchant") return {"merchant", "Моргрейн", "Торговец"};
    if (m_selected_npc_id == "quest_npc") return {"quest_npc", "Хранитель Заветов", "Задания"};
    if (m_selected_npc_id == "angler_npc") return {"angler_npc", "Старый Рыболов", "Рыбалка"};
    if (m_selected_npc_id == "stable_npc") return {"stable_npc", "Конюх", "Скакуны"};
    return {};
}

std::vector<std::string> GameWorld::consume_pending_toasts() {
    auto out = std::move(m_pending_toasts);
    m_pending_toasts.clear();
    return out;
}

bool GameWorld::pop_shop_open_request() {
    const bool r = m_shop_open_req;
    m_shop_open_req = false;
    return r;
}

bool GameWorld::pop_quest_open_request() {
    const bool r = m_quest_open_req;
    m_quest_open_req = false;
    return r;
}

bool GameWorld::pop_angler_open_request() {
    const bool r = m_angler_open_req;
    m_angler_open_req = false;
    return r;
}

bool GameWorld::is_near_angler_npc() const {
    const float dx = m_player_pos.X - m_angler_npc_pos.X;
    const float dz = m_player_pos.Z - m_angler_npc_pos.Z;
    return (dx * dx + dz * dz) <= (2.0f * 2.0f);
}

bool GameWorld::buy_fishing_skill() {
    if (!is_near_angler_npc()) {
        push_toast("Подойдите ближе к Старому Рыболову!");
        return false;
    }
    if (m_learned_fishing) {
        push_toast("Умение «Рыбалка» уже изучено!");
        return false;
    }
    const int cost = get_fishing_skill_cost();
    if (m_player_gold < cost) {
        push_toast("Недостаточно золота (" + std::to_string(cost) + " зол.)!");
        return false;
    }
    m_player_gold -= cost;
    m_learned_fishing = true;
    m_pending_auto_slots.push_back("fishing_rod");
    if (m_audio) m_audio->play_ui(UiSfx::Coins);
    if (m_audio) m_audio->play_level_up();
    push_toast("Изучено умение: Рыбалка (Удочка)!");
    push_log("[Обучение] Изучено умение «Рыбалка» (" + std::to_string(cost) + " зол.).", "system");
    return true;
}

bool GameWorld::buy_raft_skill() {
    if (!is_near_angler_npc()) {
        push_toast("Подойдите ближе к Старому Рыболову!");
        return false;
    }
    if (m_learned_raft) {
        push_toast("Умение «Плот» уже изучено!");
        return false;
    }
    const int cost = get_raft_skill_cost();
    if (m_player_gold < cost) {
        push_toast("Недостаточно золота (" + std::to_string(cost) + " зол.)!");
        return false;
    }
    m_player_gold -= cost;
    m_learned_raft = true;
    m_pending_auto_slots.push_back("summon_raft");
    if (m_audio) m_audio->play_level_up();
    push_toast("Изучено умение: Плот!");
    push_log("[Обучение] Изучено умение «Плот» (" + std::to_string(cost) + " зол.).", "system");
    return true;
}

bool GameWorld::pop_stable_open_request() {
    const bool r = m_stable_open_req;
    m_stable_open_req = false;
    return r;
}

bool GameWorld::is_near_stable_npc() const {
    const float dx = m_player_pos.X - m_stable_npc_pos.X;
    const float dz = m_player_pos.Z - m_stable_npc_pos.Z;
    return (dx * dx + dz * dz) <= (2.0f * 2.0f);
}

bool GameWorld::buy_draft_horse_skill() {
    if (!is_near_stable_npc()) {
        push_toast("Подойдите ближе к Конюху!");
        return false;
    }
    if (m_learned_draft_horse) {
        push_toast("Вороной тяжеловоз уже куплен!");
        return false;
    }
    const int cost = get_horse_skill_cost();
    if (m_player_gold < cost) {
        push_toast("Недостаточно золота (" + std::to_string(cost) + " зол.)!");
        return false;
    }
    m_player_gold -= cost;
    m_learned_draft_horse = true;
    m_pending_auto_slots.push_back("mount_draft_horse");
    if (m_audio) m_audio->play_level_up();
    push_toast("Куплен скакун: Вороной тяжеловоз!");
    push_log("[Конюшня] Куплен «Вороной тяжеловоз» (" + std::to_string(cost) + " зол.).", "system");
    return true;
}

bool GameWorld::buy_skeleton_horse_skill() {
    if (!is_near_stable_npc()) {
        push_toast("Подойдите ближе к Конюху!");
        return false;
    }
    if (m_learned_skeleton_horse) {
        push_toast("Костяной конь уже куплен!");
        return false;
    }
    const int cost = get_horse_skill_cost();
    if (m_player_gold < cost) {
        push_toast("Недостаточно золота (" + std::to_string(cost) + " зол.)!");
        return false;
    }
    m_player_gold -= cost;
    m_learned_skeleton_horse = true;
    m_pending_auto_slots.push_back("mount_skeleton_horse");
    if (m_audio) m_audio->play_level_up();
    push_toast("Куплен скакун: Костяной конь!");
    push_log("[Конюшня] Куплен «Костяной конь» (" + std::to_string(cost) + " зол.).", "system");
    return true;
}

bool GameWorld::buy_winged_lion_skill() {
    if (!is_near_stable_npc()) {
        push_toast("Подойдите ближе к Конюху!");
        return false;
    }
    if (m_learned_winged_lion) {
        push_toast("Крылатый лев уже куплен!");
        return false;
    }
    const int cost = get_winged_lion_skill_cost();
    if (m_player_gold < cost) {
        push_toast("Недостаточно золота (" + std::to_string(cost) + " зол.)!");
        return false;
    }
    m_player_gold -= cost;
    m_learned_winged_lion = true;
    m_pending_auto_slots.push_back("mount_winged_lion");
    if (m_audio) m_audio->play_level_up();
    push_toast("Куплен скакун: Крылатый лев! (Пробел — взлёт)");
    push_log("[Конюшня] Куплен «Крылатый лев» (" + std::to_string(cost) + " зол.).", "system");
    return true;
}

void GameWorld::play_horse_clip(irr::scene::IAnimatedMeshSceneNode* node, const SkinnedModelAsset& asset,
                                const std::string& model_id, std::string& cur_clip,
                                const std::string& clip, float speed_scale, bool force) {
    if (!node || !asset.valid) return;
    auto it = asset.clips.find(clip);
    if (it == asset.clips.end()) it = asset.clips.find("idle");
    if (it == asset.clips.end()) return;
    AnimClipRange selected_range = it->second;
    const auto selection = m_model_animation_selections.find(model_id + "\n" + clip);
    if (selection != m_model_animation_selections.end()) {
        const auto raw = asset.clips.find("@" + selection->second);
        if (raw != asset.clips.end()) {
            selected_range = raw->second;
            selected_range.loop = it->second.loop;
        }
    }
    if (force || cur_clip != clip) {
        cur_clip = clip;
        node->setFrameLoop(static_cast<irr::s32>(selected_range.start_frame), static_cast<irr::s32>(selected_range.end_frame));
        node->setLoopMode(selected_range.loop);
        node->setCurrentFrame(selected_range.start_frame);
    }
    node->setAnimationSpeed(selected_range.fps * speed_scale);
}

void GameWorld::force_dismount_instant() {
    const bool was_mounted = (m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Dismounting);
    if (m_active_mount_node) {
        m_active_mount_node->remove();
        m_active_mount_node = nullptr;
    }
    if (m_dismiss_horse_root) {
        m_dismiss_horse_root->remove();
        m_dismiss_horse_root = nullptr;
        m_dismiss_horse_node = nullptr;
    }
    m_active_mount_clip.clear();
    m_active_mount_id.clear();
    m_dismiss_horse_id.clear();
    m_dismiss_horse_clip.clear();
    m_dismiss_horse_timer = 0.0f;
    m_mount_phase = MountPhase::None;
    m_mount_phase_timer = 0.0f;
    m_mount_rider_anim_started = false;
    m_dismount_horse_anim_started = false;
    m_horse_rear_timer = 0.0f;
    m_lion_flying = false;
    m_lion_takeoff_timer = 0.0f;
    m_lion_land_timer = 0.0f;
    m_lion_pitch_deg = 0.0f;
    m_lion_bank_deg = 0.0f;
    m_mounted_cast_timer = 0.0f;
    clear_swim_bone_pose(m_player_anim, m_mounted_cast_joint_active);
    if (was_mounted) {
        sync_mount_minion_visibility();
    }
    if (m_player_anim && !m_dead) {
        play_player_clip("idle", 1.0f, true);
    }
}

void GameWorld::toggle_mount(const std::string& horse_id) {
    if (m_dead || !m_smgr || !m_player_visual) return;
    const bool is_lion = (horse_id == "lion");
    const bool is_draft = (horse_id == "draft");
    if (is_draft && !m_learned_draft_horse) {
        push_toast("Купите «Вороного тяжеловоза» у Конюха в Святилище!");
        return;
    }
    if (horse_id == "skeleton" && !m_learned_skeleton_horse) {
        push_toast("Купите «Костяного коня» у Конюха в Святилище!");
        return;
    }
    if (is_lion && !m_learned_winged_lion) {
        push_toast("Купите «Крылатого льва» у Конюха в Святилище!");
        return;
    }
    if (m_portal_cast_remaining > 0.0f) return;

    const std::string model_id = is_lion ? "winged_lion" : (is_draft ? "horse_draft" : "horse_skeleton");
    const SkinnedModelAsset& ha = is_lion ? m_winged_lion_asset : (is_draft ? m_horse_draft_asset : m_horse_skeleton_asset);

    // Repeated press on active mount -> dismount & dismiss sequence
    if ((m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Mounting) && m_active_mount_id == horse_id) {
        if (m_mount_phase == MountPhase::Mounting) {
            force_dismount_instant();
            push_toast("Призыв скакуна отменён");
            return;
        }
        m_lion_flying = false;
        m_lion_takeoff_timer = 0.0f;
        m_lion_land_timer = 0.0f;
        m_lion_pitch_deg = 0.0f;
        m_lion_bank_deg = 0.0f;
        m_mount_phase = MountPhase::Dismounting;
        m_mount_phase_timer = 0.0f;
        m_dismount_horse_anim_started = false;
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, is_lion ? "idle_folded" : "idle", 1.0f, true);
        play_player_clip("dismount", 1.0f, true);
        push_toast("Некромант спешивается...");
        return;
    }

    if (m_on_raft) {
        push_toast("Нельзя призвать скакуна на плоту!");
        return;
    }
    if (m_is_swimming) {
        push_toast("Нельзя призвать скакуна в глубокой воде!");
        return;
    }

    if (!ha.valid) {
        push_toast("Модель скакуна не загружена!");
        return;
    }

    cancel_fishing(false);
    if (m_mount_phase != MountPhase::None || m_active_mount_node != nullptr) {
        force_dismount_instant();
    } else if (m_dismiss_horse_root) {
        m_dismiss_horse_root->remove();
        m_dismiss_horse_root = nullptr;
        m_dismiss_horse_node = nullptr;
        m_dismiss_horse_id.clear();
        m_dismiss_horse_clip.clear();
        m_dismiss_horse_timer = 0.0f;
    }

    const irr::core::vector3df right_dir(std::cos(m_model_yaw), 0.0f, -std::sin(m_model_yaw));
    m_active_mount_id = horse_id;
    m_active_mount_node = m_smgr->addAnimatedMeshSceneNode(ha.mesh, m_player_visual);
    if (m_active_mount_node) {
        const ModelAdjustment hadj = get_model_adjustment(model_id);
        const float sc = (is_lion ? WINGED_LION_SCALE : (2.50f / 2.46f)) * hadj.scale;
        m_active_mount_node->setScale(irr::core::vector3df(sc, sc, sc));
        // Спавним скакуна и портал справа от некроманта (-X в локальной системе после yaw+180°).
        m_active_mount_node->setPosition(irr::core::vector3df(-MOUNT_SIDE_OFFSET, hadj.ground_offset, 0.0f));
        m_active_mount_node->setRotation(compose_model_rotation(0.0f, ha, hadj));
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "summon", 1.0f, true);
    }
    m_mount_phase = MountPhase::Mounting;
    m_mount_phase_timer = 0.0f;
    m_mount_rider_anim_started = false;
    m_dismount_horse_anim_started = false;
    if (m_audio) m_audio->play_ui(UiSfx::MountCall);
    const irr::video::SColor ring_col = is_lion
        ? color_f(0.98f, 0.80f, 0.28f, 0.90f)
        : (is_draft ? color_f(0.88f, 0.66f, 0.24f, 0.85f) : color_f(0.28f, 0.86f, 1.0f, 0.85f));
    spawn_pulse_ring(m_player_pos + right_dir * MOUNT_SIDE_OFFSET + irr::core::vector3df(0.0f, 0.08f, 0.0f), ring_col, 2.8f);
    push_toast(is_lion ? "Призыв справа: Крылатый лев..."
                       : (is_draft ? "Призыв справа: Вороной тяжеловоз..." : "Призыв справа: Костяной конь..."));
}

void GameWorld::update_mount_state(float delta, float horiz_spd, bool airborne_now, bool is_sprinting, bool is_turning) {
    // Handle background mount dismiss after Necromancer has already stepped off.
    if (m_dismiss_horse_timer > 0.0f) {
        m_dismiss_horse_timer -= delta;
        if (m_dismiss_horse_timer <= 0.0f) {
            if (m_dismiss_horse_root) {
                m_dismiss_horse_root->remove();
                m_dismiss_horse_root = nullptr;
                m_dismiss_horse_node = nullptr;
            }
            m_dismiss_horse_id.clear();
            m_dismiss_horse_clip.clear();
            if (m_mount_phase == MountPhase::Dismounting && m_dismount_horse_anim_started) {
                m_mount_phase = MountPhase::None;
                m_dismount_horse_anim_started = false;
            }
        }
    }

    if (m_mount_phase == MountPhase::None) return;

    const bool is_lion = (m_active_mount_id == "lion");
    const bool is_draft = (m_active_mount_id == "draft");
    const std::string model_id = is_lion ? "winged_lion" : (is_draft ? "horse_draft" : "horse_skeleton");
    const SkinnedModelAsset& ha = is_lion ? m_winged_lion_asset : (is_draft ? m_horse_draft_asset : m_horse_skeleton_asset);

    if (m_mount_phase == MountPhase::Mounting) {
        m_mount_phase_timer += delta;
        if (m_mount_phase_timer >= 1.20f && !m_mount_rider_anim_started) {
            m_mount_rider_anim_started = true;
            play_player_clip("mount", 1.0f, true);
        }
        if (m_mount_phase_timer >= 2.60f) {
            const irr::core::vector3df right_dir(std::cos(m_model_yaw), 0.0f, -std::sin(m_model_yaw));
            m_player_pos.X += right_dir.X * MOUNT_SIDE_OFFSET;
            m_player_pos.Z += right_dir.Z * MOUNT_SIDE_OFFSET;
            m_player_pos.Y = effective_ground_y(m_player_pos.X, m_player_pos.Z);
            if (m_player_root) m_player_root->setPosition(m_player_pos);
            if (m_active_mount_node) {
                const ModelAdjustment hadj = get_model_adjustment(model_id);
                m_active_mount_node->setPosition(irr::core::vector3df(0.0f, hadj.ground_offset, 0.0f));
            }
            if (m_player_anim) {
                const ModelAdjustment hadj = get_model_adjustment(model_id);
                const float horse_sc = (2.50f / 2.46f) * hadj.scale;
                const float full_lift = is_lion
                    ? (WINGED_LION_SEAT_LIFT + hadj.ground_offset)
                    : ((horse_sc - (2.00f / 2.46f)) * 1.8408f + hadj.ground_offset);
                m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y + full_lift, 0.0f));
            }
            m_mount_phase = MountPhase::Mounted;
            m_mount_phase_timer = 0.0f;
            m_horse_rear_timer = 0.0f;
            m_lion_flying = false;
            m_lion_takeoff_timer = 0.0f;
            m_lion_land_timer = 0.0f;
            m_lion_pitch_deg = 0.0f;
            m_lion_bank_deg = 0.0f;
            m_prev_cam_yaw_lion = m_cam_yaw;
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, is_lion ? "idle_folded" : "idle", 1.0f, true);
            play_player_clip("mounted_idle", 1.0f, true);
            sync_mount_minion_visibility();
            push_toast(is_lion ? "Крылатый лев: Пробел — взлёт, X/C/Ctrl — вниз"
                               : "Верхом: активны только всадники (череп и взрыв — с руки)");
        } else if (!m_mount_rider_anim_started) {
            play_player_clip("idle", 0.90f);
        }
        return;
    }

    if (m_mount_phase == MountPhase::Dismounting) {
        if (!m_dismount_horse_anim_started) {
            m_mount_phase_timer += delta;
            if (m_mount_phase_timer >= 1.40f) {
                m_dismount_horse_anim_started = true;
                const irr::core::vector3df horse_pos = m_player_pos;
                const irr::core::vector3df left_dir(-std::cos(m_model_yaw), 0.0f, std::sin(m_model_yaw));
                // Скакун остаётся на месте, а некромант после клипа Dismount стоит слева (+MOUNT_SIDE_OFFSET по локальной X).
                m_player_pos.X = horse_pos.X + left_dir.X * MOUNT_SIDE_OFFSET;
                m_player_pos.Z = horse_pos.Z + left_dir.Z * MOUNT_SIDE_OFFSET;
                m_player_pos.Y = effective_ground_y(m_player_pos.X, m_player_pos.Z);
                if (m_player_root) m_player_root->setPosition(m_player_pos);
                if (m_player_anim) {
                    m_player_anim->setPosition(irr::core::vector3df(0.0f, m_player_base_y, 0.0f));
                }
                if (m_active_mount_node && m_smgr) {
                    if (m_dismiss_horse_root) {
                        m_dismiss_horse_root->remove();
                        m_dismiss_horse_root = nullptr;
                        m_dismiss_horse_node = nullptr;
                    }
                    m_dismiss_horse_root = m_smgr->addEmptySceneNode();
                    m_dismiss_horse_root->setPosition(horse_pos);
                    m_dismiss_horse_root->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));
                    m_active_mount_node->setParent(m_dismiss_horse_root);
                    m_dismiss_horse_node = m_active_mount_node;
                    m_dismiss_horse_id = m_active_mount_id;
                    m_dismiss_horse_clip.clear();
                    play_horse_clip(m_dismiss_horse_node, ha, model_id, m_dismiss_horse_clip, "dismiss", 1.0f, true);
                    m_active_mount_node = nullptr;
                    m_active_mount_id.clear();
                    m_active_mount_clip.clear();
                    m_dismiss_horse_timer = 2.20f;
                    m_mount_phase = MountPhase::None;
                    m_dismount_horse_anim_started = false;
                    m_horse_rear_timer = 0.0f;
                    m_lion_flying = false;
                    m_lion_takeoff_timer = 0.0f;
                    m_lion_land_timer = 0.0f;
                    m_lion_pitch_deg = 0.0f;
                    m_lion_bank_deg = 0.0f;
                    m_mounted_cast_timer = 0.0f;
                    clear_swim_bone_pose(m_player_anim, m_mounted_cast_joint_active);
                    sync_mount_minion_visibility();
                    const irr::video::SColor ring_col = is_lion
                        ? color_f(0.98f, 0.80f, 0.28f, 0.78f)
                        : (is_draft ? color_f(0.88f, 0.66f, 0.24f, 0.72f) : color_f(0.28f, 0.86f, 1.0f, 0.72f));
                    spawn_pulse_ring(horse_pos + irr::core::vector3df(0.0f, 0.08f, 0.0f), ring_col, 2.5f);
                } else {
                    m_mount_phase = MountPhase::None;
                    m_dismount_horse_anim_started = false;
                    m_horse_rear_timer = 0.0f;
                    m_lion_flying = false;
                    m_lion_takeoff_timer = 0.0f;
                    m_lion_land_timer = 0.0f;
                    m_lion_pitch_deg = 0.0f;
                    m_lion_bank_deg = 0.0f;
                    m_mounted_cast_timer = 0.0f;
                    clear_swim_bone_pose(m_player_anim, m_mounted_cast_joint_active);
                    sync_mount_minion_visibility();
                }
                play_player_clip("idle", 1.0f, true);
            }
        }
        return;
    }

    // MountPhase::Mounted — synchronized mount & rider animations
    if (is_lion) {
        const float safe_dt = std::max(0.001f, delta);
        float yaw_diff = m_cam_yaw - m_prev_cam_yaw_lion;
        while (yaw_diff > PI_F) yaw_diff -= TAU_F;
        while (yaw_diff < -PI_F) yaw_diff += TAU_F;
        m_prev_cam_yaw_lion = m_cam_yaw;

        const float target_pitch = (m_lion_flying && horiz_spd > 0.4f)
            ? clampf(m_cam_pitch * (180.0f / PI_F) * 0.72f, -34.0f, 34.0f)
            : 0.0f;
        const float target_bank = (m_lion_flying && horiz_spd > 0.8f)
            ? clampf((yaw_diff / safe_dt) * 12.0f, -22.0f, 22.0f)
            : 0.0f;
        m_lion_pitch_deg = lerpf(m_lion_pitch_deg, target_pitch, std::min(1.0f, delta * 6.5f));
        m_lion_bank_deg = lerpf(m_lion_bank_deg, target_bank, std::min(1.0f, delta * 6.5f));
        if (!m_lion_flying && m_cam_pitch > 0.28f) {
            m_cam_pitch = lerpf(m_cam_pitch, 0.28f, std::min(1.0f, delta * 6.0f));
        }
        if (m_active_mount_node) {
            const ModelAdjustment hadj = get_model_adjustment(model_id);
            m_active_mount_node->setRotation(compose_model_rotation(0.0f, ha, hadj, m_lion_pitch_deg, m_lion_bank_deg));
        }

        // Скачка/шаг из лошадиных клипов раскачивают всадника на льве: держим одну посадку в седле.
        play_player_clip("mounted_idle", 1.0f);
        if (m_lion_takeoff_timer > 0.0f) {
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "takeoff", 1.0f);
        } else if (m_lion_flying) {
            if (horiz_spd > 0.8f && m_cam_pitch < -0.22f) {
                play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "glide", 1.0f);
            } else if (horiz_spd > 0.8f) {
                play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "fly", clampf(horiz_spd / 13.0f, 0.85f, 1.0f));
            } else {
                play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "hover", 1.0f);
            }
        } else if (m_lion_land_timer > 0.0f) {
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "land", 1.0f);
        } else if (horiz_spd <= 0.35f) {
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, is_turning ? "walk" : "idle_folded", is_turning ? 0.85f : 1.0f);
        } else if (m_walk_mode) {
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "walk", clampf(horiz_spd / 2.2f, 0.65f, 1.30f));
        } else {
            const float run_rate = clampf(horiz_spd / (RUN_SPEED * 1.45f), 0.80f, 1.0f);
            play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "run", run_rate);
        }
        return;
    }

    if (airborne_now && !m_god_mode) {
        const float jump_speed = clampf(1.10f / std::max(0.42f, m_mounted_jump_flight_time), 1.05f, 1.90f);
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "jump", jump_speed);
        play_player_clip("mounted_jump", jump_speed);
    } else if (m_horse_rear_timer > 0.0f) {
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "rear", 1.0f);
        play_player_clip("mounted_idle", 0.90f);
    } else if (horiz_spd <= 0.35f) {
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, is_turning ? "walk" : "idle", is_turning ? 0.85f : 1.0f);
        play_player_clip(is_turning ? "mounted_walk" : "mounted_idle", is_turning ? 0.85f : 1.0f);
    } else if (is_sprinting) {
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "gallop", clampf(horiz_spd / 13.5f, 0.85f, 1.35f));
        play_player_clip("mounted_gallop", clampf(horiz_spd / 13.5f, 0.85f, 1.35f));
    } else if (m_walk_mode) {
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "walk", clampf(horiz_spd / 2.2f, 0.65f, 1.30f));
        play_player_clip("mounted_walk", clampf(horiz_spd / 2.2f, 0.65f, 1.30f));
    } else {
        play_horse_clip(m_active_mount_node, ha, model_id, m_active_mount_clip, "trot", clampf(horiz_spd / 8.0f, 0.85f, 1.30f));
        play_player_clip("mounted_trot", clampf(horiz_spd / 8.0f, 0.85f, 1.30f));
    }
}

// Всадник повторяет все движения седла (кость RiderSeat): качку на бегу и в полёте, наклон и крен льва.
void GameWorld::attach_rider_to_lion_saddle(float seat_lift) {
    if (!m_player_anim || !m_active_mount_node || !m_winged_lion_asset.mesh) return;
    irr::scene::ISkinnedMesh* mesh = m_winged_lion_asset.mesh;
    mesh->animateMesh(m_active_mount_node->getFrameNr(), 1.0f);
    mesh->skinMesh();
    const irr::scene::ISkinnedMesh::SJoint* seat = nullptr;
    const irr::scene::ISkinnedMesh::SJoint* head = nullptr;
    const auto& joints = mesh->getAllJoints();
    for (irr::u32 i = 0; i < joints.size(); ++i) {
        if (joints[i]->Name == "RiderSeat") seat = joints[i];
        else if (joints[i]->Name == "Head") head = joints[i];
    }
    if (!seat || !head) return;

    auto node_matrix = [](const irr::core::vector3df& pos, const irr::core::vector3df& rot,
                          const irr::core::vector3df& scale) {
        irr::core::matrix4 m, sm;
        m.setRotationDegrees(rot);
        m.setTranslation(pos);
        sm.setScale(scale);
        return m * sm;
    };
    // Седло в покое: лев без наклона, RiderSeat в позе привязки (0, 1.47, -0.02).
    const ModelAdjustment hadj = get_model_adjustment("winged_lion");
    const irr::core::matrix4 rest_lion = node_matrix(
        m_active_mount_node->getPosition(),
        compose_model_rotation(0.0f, m_winged_lion_asset, hadj, 0.0f, 0.0f),
        m_active_mount_node->getScale());
    irr::core::matrix4 rest_seat_local;
    rest_seat_local.setTranslation(irr::core::vector3df(0.0f, 1.47f, -0.02f));
    const irr::core::matrix4 rest_seat = rest_lion * rest_seat_local;
    const irr::core::matrix4 now_seat = node_matrix(
        m_active_mount_node->getPosition(), m_active_mount_node->getRotation(),
        m_active_mount_node->getScale()) * seat->GlobalAnimatedMatrix;
    irr::core::matrix4 rest_seat_inv;
    if (!rest_seat.getInverse(rest_seat_inv)) return;

    const ModelAdjustment p_adj = get_model_adjustment("necromancer");
    irr::core::matrix4 upright;
    upright.setRotationDegrees(compose_model_rotation(0.0f, m_necro_asset, p_adj, 0.0f, 0.0f));
    upright.setTranslation(irr::core::vector3df(0.0f, m_player_base_y + seat_lift, 0.0f));

    const float toward_head = (head->GlobalAnimatedMatrix.getTranslation().Z >
                               seat->GlobalAnimatedMatrix.getTranslation().Z) ? 1.0f : -1.0f;
    // Посадка прямая; сдвиг вперёд к холке, чтобы всадник сидел в седле и держал поводья.
    irr::core::vector3df forward(0.0f, 0.0f, toward_head);
    rest_lion.rotateVect(forward);
    forward.normalize();
    irr::core::matrix4 shift;
    shift.setTranslation(forward * LION_RIDER_FORWARD);
    const irr::core::matrix4 rider = now_seat * rest_seat_inv * shift * upright;
    m_player_anim->setPosition(rider.getTranslation());
    m_player_anim->setRotation(rider.getRotationDegrees());
}

std::vector<std::string> GameWorld::consume_pending_auto_slots() {
    auto out = std::move(m_pending_auto_slots);
    m_pending_auto_slots.clear();
    return out;
}

bool GameWorld::pop_char_equip_anim_trigger() {
    const bool r = m_char_equip_anim_req;
    m_char_equip_anim_req = false;
    return r;
}

const QuestDef* GameWorld::find_quest_def(const std::string& quest_id) {
    for (const auto& q : WorldData::get_quest_defs()) {
        if (q.id == quest_id) return &q;
    }
    return nullptr;
}

bool GameWorld::is_near_quest_npc() const {
    const float dx = m_player_pos.X - m_quest_npc_pos.X;
    const float dz = m_player_pos.Z - m_quest_npc_pos.Z;
    return (dx * dx + dz * dz) <= (2.0f * 2.0f);
}

bool GameWorld::is_quest_completed(const std::string& quest_id) const {
    return std::find(m_completed_quests.begin(), m_completed_quests.end(), quest_id) != m_completed_quests.end();
}

int GameWorld::get_available_quest_count() const {
    int count = 0;
    for (const auto& q : WorldData::get_quest_defs()) {
        if (m_player_level < q.min_level || m_player_level > q.max_level) continue;
        if (is_quest_completed(q.id)) continue;
        bool active = false;
        for (const auto& aq : m_active_quests) {
            if (aq.quest_id == q.id) { active = true; break; }
        }
        if (!active) ++count;
    }
    return count;
}

std::vector<QuestDef> GameWorld::get_available_quests() const {
    std::vector<QuestDef> out;
    for (const auto& q : WorldData::get_quest_defs()) {
        if (m_player_level < q.min_level || m_player_level > q.max_level) continue;
        if (is_quest_completed(q.id)) continue;
        bool active = false;
        for (const auto& aq : m_active_quests) {
            if (aq.quest_id == q.id) {
                active = true;
                break;
            }
        }
        if (!active) out.push_back(q);
    }
    return out;
}

int GameWorld::get_quest_npc_marker_state() const {
    for (const auto& aq : m_active_quests) {
        if (aq.ready_to_turn_in) return 2;
    }
    if (get_available_quest_count() > 0) return 1;
    if (!m_active_quests.empty()) return 3;
    return 0;
}

bool GameWorld::accept_quest(const std::string& quest_id) {
    if (!is_near_quest_npc()) {
        push_toast("Подойдите к Хранителю Заветов в Святилище!");
        return false;
    }
    const QuestDef* def = find_quest_def(quest_id);
    if (!def) return false;
    if (m_player_level < def->min_level || m_player_level > def->max_level) return false;
    if (is_quest_completed(quest_id)) return false;
    for (const auto& aq : m_active_quests) {
        if (aq.quest_id == quest_id) return false;
    }
    ActiveQuestState st;
    st.quest_id = quest_id;
    st.progress.assign(def->objectives.size(), 0);
    st.ready_to_turn_in = def->objectives.empty();
    m_active_quests.push_back(std::move(st));
    if (m_audio) m_audio->play_ui(UiSfx::QuestAccept);
    push_toast("Принят квест: " + def->title);
    push_log("[Квест] Принят: " + def->title, "system");
    refresh_minimap_blips();
    return true;
}

bool GameWorld::turn_in_quest(const std::string& quest_id) {
    if (!is_near_quest_npc()) {
        push_toast("Сдать квест можно только лично у Хранителя Заветов!");
        return false;
    }
    for (size_t i = 0; i < m_active_quests.size(); ++i) {
        if (m_active_quests[i].quest_id != quest_id) continue;
        if (!m_active_quests[i].ready_to_turn_in) return false;
        const QuestDef* def = find_quest_def(quest_id);
        if (!def) return false;
        m_active_quests.erase(m_active_quests.begin() + static_cast<std::ptrdiff_t>(i));
        m_completed_quests.push_back(quest_id);
        m_player_gold += def->reward_gold;
        if (!def->reward_rarity.empty()) {
            const Item reward_item = LootSystem::make_quest_reward_item(def->target_zone, def->reward_rarity, def->reward_item_level);
            if (!add_item_to_inventory(reward_item)) {
                spawn_loot_pickup(m_player_pos + irr::core::vector3df(0.8f, 0.0f, 0.8f), 0, {reward_item});
            } else {
                push_log("[Квест] Получена награда: " + reward_item.name, "loot");
            }
        }
        award_xp(def->reward_xp);
        if (m_audio) m_audio->play_ui(UiSfx::QuestDone);
        char tbuf[128];
        snprintf(tbuf, sizeof(tbuf), "Квест сдан: %s (+%d оп., +%d зол.)",
                      def->title.c_str(), def->reward_xp, def->reward_gold);
        push_toast(tbuf);
        push_log(std::string("[Квест] Выполнен: ") + def->title, "loot");
        refresh_minimap_blips();
        return true;
    }
    return false;
}

bool GameWorld::cancel_quest(const std::string& quest_id) {
    for (size_t i = 0; i < m_active_quests.size(); ++i) {
        if (m_active_quests[i].quest_id != quest_id) continue;
        const QuestDef* def = find_quest_def(quest_id);
        const std::string title = def ? def->title : quest_id;
        m_active_quests.erase(m_active_quests.begin() + static_cast<std::ptrdiff_t>(i));
        if (m_audio) m_audio->play_ui_click();
        push_toast("Квест отменён: " + title);
        push_log("[Квест] Отменён: " + title, "system");
        refresh_minimap_blips();
        return true;
    }
    return false;
}

void GameWorld::update_quests_on_kill(const EnemyUnit& e) {
    for (auto& aq : m_active_quests) {
        if (aq.ready_to_turn_in) continue;
        const QuestDef* def = find_quest_def(aq.quest_id);
        if (!def || aq.progress.size() != def->objectives.size()) continue;
        bool updated_this_quest = false;
        for (size_t oi = 0; oi < def->objectives.size(); ++oi) {
            const QuestObjectiveDef& obj = def->objectives[oi];
            if (aq.progress[oi] >= obj.required_count) continue;
            if (e.zone_level < obj.min_zone || e.zone_level > obj.max_zone) continue;

            bool variant_match = false;
            for (const auto& tv : obj.target_variants) {
                if (tv == e.variant_id || (tv == "any_boss" && e.is_boss)) {
                    variant_match = true;
                    break;
                }
            }
            if (!variant_match) continue;

            if (obj.kind == "kill") {
                aq.progress[oi] = std::min(obj.required_count, aq.progress[oi] + 1);
                updated_this_quest = true;
            } else if (obj.kind == "collect") {
                const float eff_chance = e.is_boss ? 1.0f : (e.is_miniboss ? std::min(1.0f, obj.drop_chance * 1.35f) : obj.drop_chance);
                if (randf01() <= eff_chance) {
                    aq.progress[oi] = std::min(obj.required_count, aq.progress[oi] + 1);
                    updated_this_quest = true;
                    char lbuf[128];
                    snprintf(lbuf, sizeof(lbuf), "[Квест] %s (%d/%d)", obj.label.c_str(), aq.progress[oi], obj.required_count);
                    push_log(lbuf, "loot");
                }
            }
        }
        if (updated_this_quest) {
            bool all_done = true;
            for (size_t oi = 0; oi < def->objectives.size(); ++oi) {
                if (aq.progress[oi] < def->objectives[oi].required_count) {
                    all_done = false;
                    break;
                }
            }
            if (all_done) {
                aq.ready_to_turn_in = true;
                if (m_audio) m_audio->play_ui(UiSfx::QuestReady);
                push_toast("Квест готов: " + def->title + "! Вернитесь к Хранителю Заветов.");
                push_log("[Квест] Все цели выполнены: " + def->title + " — вернитесь в Святилище.", "system");
            }
        }
    }
}

void GameWorld::push_toast(const std::string& text) {
    m_pending_toasts.push_back(text);
}

void GameWorld::push_log(const std::string& text, const std::string& cat) {
    m_chat_log.push_back({text, cat});
    while (m_chat_log.size() > 36) m_chat_log.pop_front();
}

void GameWorld::resolve_cylinder_collisions(float& x, float& z, float actor_radius) const {
    const int32_t cx = static_cast<int32_t>(std::floor(x / 16.0f));
    const int32_t cz = static_cast<int32_t>(std::floor(z / 16.0f));
    for (int32_t dz = -1; dz <= 1; ++dz) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const int64_t key = (static_cast<int64_t>(cx + dx) << 32) | static_cast<uint32_t>(cz + dz);
            auto it = m_collider_grid.find(key);
            if (it == m_collider_grid.end()) continue;
            for (uint32_t cid : it->second) {
                const CylinderCollider& col = m_colliders[cid];
                const float vx = x - col.x;
                const float vz = z - col.z;
                const float min_d = col.radius + actor_radius;
                const float d_sq = vx * vx + vz * vz;
                if (d_sq < min_d * min_d && d_sq > 0.00001f) {
                    const float d = std::sqrt(d_sq);
                    const float push = (min_d - d) / d;
                    x += vx * push;
                    z += vz * push;
                }
            }
        }
    }

    // Oriented box colliders for Sanctuary walls, buildings, stalls, and half-open gate leaves
    const float safe_r_chk = SAFE_ZONE_RADIUS + 8.0f;
    if (x * x + z * z <= safe_r_chk * safe_r_chk) {
        for (const OrientedBoxCollider& obb : m_box_colliders) {
            const float dx = x - obb.cx;
            const float dz = z - obb.cz;
            // Transform into OBB local frame: +X = (cos_a, sin_a), +Z = (-sin_a, cos_a)
            const float lx = dx * obb.cos_a + dz * obb.sin_a;
            const float lz = -dx * obb.sin_a + dz * obb.cos_a;
            const float qx = clampf(lx, -obb.half_x, obb.half_x);
            const float qz = clampf(lz, -obb.half_z, obb.half_z);
            const float ox = lx - qx;
            const float oz = lz - qz;
            const float d_sq = ox * ox + oz * oz;
            if (d_sq > actor_radius * actor_radius) continue;
            if (d_sq > 0.000001f) {
                const float d = std::sqrt(d_sq);
                const float push = (actor_radius - d) / d;
                const float plx = ox * push;
                const float plz = oz * push;
                x += plx * obb.cos_a - plz * obb.sin_a;
                z += plx * obb.sin_a + plz * obb.cos_a;
            } else {
                // Center is inside box: push out along shortest axis
                const float pen_x = (obb.half_x + actor_radius) - std::fabs(lx);
                const float pen_z = (obb.half_z + actor_radius) - std::fabs(lz);
                float plx = 0.0f, plz = 0.0f;
                if (pen_x < pen_z) plx = (lx >= 0.0f ? pen_x : -pen_x);
                else plz = (lz >= 0.0f ? pen_z : -pen_z);
                x += plx * obb.cos_a - plz * obb.sin_a;
                z += plx * obb.sin_a + plz * obb.cos_a;
            }
        }
    }
}

int GameWorld::nearest_enemy_within(const irr::core::vector3df& origin, float max_dist) const {
    int best = -1;
    float best_d_sq = max_dist * max_dist;
    for (int idx : m_active_enemy_indices) {
        const EnemyUnit& e = m_enemies[static_cast<size_t>(idx)];
        if (e.dead || e.is_culled) continue;
        const float d_sq = origin.getDistanceFromSQ(e.pos);
        if (d_sq < best_d_sq) {
            best_d_sq = d_sq;
            best = idx;
        }
    }
    return best;
}

void GameWorld::spawn_pulse_ring(const irr::core::vector3df& center, irr::video::SColor col, float max_radius) {
    if (!m_smgr) return;
    irr::video::SColor c = col;
    c.setAlpha(210);
    irr::scene::IMesh* rm = create_torus_mesh(0.82f, 1.0f, 24, 6, c, true);
    rm->getMeshBuffer(0)->getMaterial().MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
    auto* node = m_smgr->addMeshSceneNode(rm);
    rm->drop();
    if (!node) return;
    const float gy = WorldData::ground_height_at(center.X, center.Z);
    node->setPosition(irr::core::vector3df(center.X, gy + 0.12f, center.Z));
    node->setScale(irr::core::vector3df(0.3f, 0.15f, 0.3f));
    m_pulse_rings.push_back({node, 0.0f, 0.48f, max_radius, col});
}

void GameWorld::spawn_blue_skull_proj(int target_enemy_idx, const irr::core::vector3df& target_pos, float dmg, bool is_crit) {
    if (!m_smgr) return;
    auto* root = m_smgr->addEmptySceneNode();
    irr::scene::IMesh* cran = create_sphere_mesh(0.28f, 10, color_f(0.88f, 0.95f, 1.0f), true);
    m_smgr->addMeshSceneNode(cran, root);
    cran->drop();

    irr::scene::IMesh* eye_m = create_sphere_mesh(0.06f, 6, color_f(0.22f, 0.78f, 1.0f), true);
    if (auto* el = m_smgr->addMeshSceneNode(eye_m, root)) el->setPosition(irr::core::vector3df(-0.10f, 0.04f, 0.25f));
    if (auto* er = m_smgr->addMeshSceneNode(eye_m, root)) er->setPosition(irr::core::vector3df(0.10f, 0.04f, 0.25f));
    eye_m->drop();

    irr::scene::IMesh* flame = create_cylinder_mesh(0.02f, 0.26f, 0.95f, 10, color_f(0.15f, 0.65f, 1.0f, 0.78f), true);
    flame->getMeshBuffer(0)->getMaterial().MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
    if (auto* tn = m_smgr->addMeshSceneNode(flame, root)) {
        tn->setRotation(irr::core::vector3df(90.0f, 0.0f, 0.0f));
        tn->setPosition(irr::core::vector3df(0.0f, 0.0f, -0.48f));
    }
    flame->drop();

    irr::core::vector3df sp = m_player_pos + irr::core::vector3df(0.0f, 1.35f, 0.0f);
    if (m_mount_phase == MountPhase::Mounted) {
        const irr::core::vector3df fwd(std::sin(m_model_yaw), 0.0f, std::cos(m_model_yaw));
        const irr::core::vector3df right(std::cos(m_model_yaw), 0.0f, -std::sin(m_model_yaw));
        // Spawn from the free casting LEFT hand (no staff!) while mounted.
        sp = m_player_pos + fwd * 0.55f - right * 0.34f + irr::core::vector3df(0.0f, 2.58f, 0.0f);
        if (m_player_anim) {
            const bool had_ctrl = m_mounted_cast_joint_active;
            if (!had_ctrl) m_player_anim->setJointMode(irr::scene::EJUOR_CONTROL);
            m_player_anim->animateJoints(false);
            if (m_player_root) m_player_root->updateAbsolutePosition();
            if (m_player_visual) m_player_visual->updateAbsolutePosition();
            m_player_anim->updateAbsolutePosition();
            if (auto* root_j = m_player_anim->getJointNode("Root")) root_j->updateAbsolutePositionOfAllChildren();
            irr::scene::IBoneSceneNode* hand_j = m_player_anim->getJointNode("Fist.L");
            if (!hand_j) hand_j = m_player_anim->getJointNode("LowerArm.L");
            if (hand_j) sp = hand_j->getAbsolutePosition() + fwd * 0.14f;
            if (!had_ctrl) m_player_anim->setJointMode(irr::scene::EJUOR_NONE);
        }
    }
    const irr::core::vector3df ep = target_pos + irr::core::vector3df(0.0f, 1.0f, 0.0f);
    root->setPosition(sp);
    const irr::core::vector3df dir = ep - sp;
    if (dir.getLengthSQ() > 0.001f) {
        root->setRotation(irr::core::vector3df(0.0f, std::atan2(dir.X, dir.Z) * (180.0f / PI_F), 0.0f));
    }

    const float dur = clampf(sp.getDistanceFrom(ep) / 22.0f, 0.12f, 0.75f);
    m_projectiles.push_back({root, sp, ep, 0.0f, dur, 0, target_enemy_idx, -1, false, dmg, is_crit});
}

void GameWorld::spawn_minion_proj(const irr::core::vector3df& start, const irr::core::vector3df& end, irr::video::SColor col, bool is_bolt, int target_enemy_idx, float dmg) {
    if (!m_smgr) return;
    irr::scene::IMesh* pm = is_bolt
        ? create_cylinder_mesh(0.03f, 0.03f, 0.65f, 8, col, true)
        : create_sphere_mesh(0.16f, 8, col, true);
    auto* node = m_smgr->addMeshSceneNode(pm);
    pm->drop();
    if (!node) return;
    node->setPosition(start);
    if (is_bolt) {
        const irr::core::vector3df d = end - start;
        if (d.getLengthSQ() > 0.001f) {
            node->setRotation(irr::core::vector3df(90.0f, std::atan2(d.X, d.Z) * (180.0f / PI_F), 0.0f));
        }
    }
    const float dur = clampf(start.getDistanceFrom(end) / (is_bolt ? 24.0f : 18.0f), 0.10f, 0.75f);
    m_projectiles.push_back({node, start, end, 0.0f, dur, is_bolt ? 4 : 1, target_enemy_idx, -1, false, dmg, false});
}

void GameWorld::spawn_enemy_orb(const irr::core::vector3df& start, const irr::core::vector3df& end, int target_kind, int target_minion_idx, float dmg) {
    if (!m_smgr) return;
    irr::scene::IMesh* pm = create_sphere_mesh(0.22f, 8, color_f(0.96f, 0.25f, 0.37f), true);
    auto* node = m_smgr->addMeshSceneNode(pm);
    pm->drop();
    if (!node) return;
    node->setPosition(start);
    const float dur = clampf(start.getDistanceFrom(end) / 16.0f, 0.15f, 0.8f);
    m_projectiles.push_back({node, start, end, 0.0f, dur, 2, -1, target_minion_idx, (target_kind == 1), dmg, false});
}

irr::scene::IMesh* GameWorld::create_torus_mesh(float inner_r, float outer_r, int rings, int segs, irr::video::SColor col, bool unlit) {
    auto* buf = new irr::scene::SMeshBuffer();
    const float mid_r = (inner_r + outer_r) * 0.5f;
    const float tube_r = std::max(0.01f, (outer_r - inner_r) * 0.5f);
    const int stride = segs + 1;
    for (int i = 0; i <= rings; ++i) {
        const float u = (static_cast<float>(i % rings) / static_cast<float>(rings)) * TAU_F;
        const float cu = std::cos(u);
        const float su = std::sin(u);
        for (int j = 0; j < stride; ++j) {
            const float v = (static_cast<float>(j % segs) / static_cast<float>(segs)) * TAU_F;
            const float cv = std::cos(v);
            const float sv = std::sin(v);
            const float r = mid_r + tube_r * cv;
            const irr::core::vector3df pos(cu * r, tube_r * sv, su * r);
            irr::core::vector3df nrm(cu * cv, sv, su * cv);
            nrm.normalize();
            buf->Vertices.push_back(irr::video::S3DVertex(pos, nrm, col, irr::core::vector2df(0, 0)));
        }
    }
    for (int i = 0; i < rings; ++i) {
        for (int j = 0; j < segs; ++j) {
            const irr::u16 a = static_cast<irr::u16>(i * stride + j);
            const irr::u16 b = static_cast<irr::u16>((i + 1) * stride + j);
            const irr::u16 c = static_cast<irr::u16>((i + 1) * stride + j + 1);
            const irr::u16 d = static_cast<irr::u16>(i * stride + j + 1);
            buf->Indices.push_back(a); buf->Indices.push_back(b); buf->Indices.push_back(d);
            buf->Indices.push_back(b); buf->Indices.push_back(c); buf->Indices.push_back(d);
        }
    }
    buf->recalculateBoundingBox();
    buf->Material.Lighting = !unlit;
    buf->Material.BackfaceCulling = true;
    buf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
    if (col.getAlpha() < 250) buf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;

    auto* mesh = new irr::scene::SMesh();
    mesh->addMeshBuffer(buf);
    mesh->recalculateBoundingBox();
    mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
    buf->drop();
    return mesh;
}

irr::scene::IMesh* GameWorld::create_cylinder_mesh(float top_r, float bot_r, float height, int segs, irr::video::SColor col, bool unlit) {
    auto* buf = new irr::scene::SMeshBuffer();
    const float hy = height * 0.5f;
    for (int i = 0; i <= segs; ++i) {
        const float a = (static_cast<float>(i % segs) / static_cast<float>(segs)) * TAU_F;
        const float cs = std::cos(a);
        const float sn = std::sin(a);
        buf->Vertices.push_back(irr::video::S3DVertex(cs * top_r, hy, sn * top_r, cs, 0, sn, col, 0, 0));
        buf->Vertices.push_back(irr::video::S3DVertex(cs * bot_r, -hy, sn * bot_r, cs, 0, sn, col, 0, 1));
    }
    for (int i = 0; i < segs; ++i) {
        const irr::u16 t0 = static_cast<irr::u16>(i * 2);
        const irr::u16 b0 = static_cast<irr::u16>(i * 2 + 1);
        const irr::u16 t1 = static_cast<irr::u16>(i * 2 + 2);
        const irr::u16 b1 = static_cast<irr::u16>(i * 2 + 3);
        buf->Indices.push_back(t0); buf->Indices.push_back(t1); buf->Indices.push_back(b0);
        buf->Indices.push_back(b0); buf->Indices.push_back(t1); buf->Indices.push_back(b1);
    }
    // Top & bottom caps
    const irr::u16 tc = static_cast<irr::u16>(buf->Vertices.size());
    buf->Vertices.push_back(irr::video::S3DVertex(0, hy, 0, 0, 1, 0, col, 0.5f, 0.5f));
    const irr::u16 bc = static_cast<irr::u16>(buf->Vertices.size());
    buf->Vertices.push_back(irr::video::S3DVertex(0, -hy, 0, 0, -1, 0, col, 0.5f, 0.5f));
    for (int i = 0; i < segs; ++i) {
        buf->Indices.push_back(tc); buf->Indices.push_back(static_cast<irr::u16>(i * 2 + 2)); buf->Indices.push_back(static_cast<irr::u16>(i * 2));
        buf->Indices.push_back(bc); buf->Indices.push_back(static_cast<irr::u16>(i * 2 + 1)); buf->Indices.push_back(static_cast<irr::u16>(i * 2 + 3));
    }
    buf->recalculateBoundingBox();
    buf->Material.Lighting = !unlit;
    buf->Material.BackfaceCulling = true;
    buf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
    if (col.getAlpha() < 250) buf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;

    auto* mesh = new irr::scene::SMesh();
    mesh->addMeshBuffer(buf);
    mesh->recalculateBoundingBox();
    mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
    buf->drop();
    return mesh;
}

irr::scene::IMesh* GameWorld::create_sphere_mesh(float radius, int poly, irr::video::SColor col, bool unlit) {
    if (!m_smgr) return new irr::scene::SMesh();
    irr::scene::IMesh* sm = m_smgr->getGeometryCreator()->createSphereMesh(radius, static_cast<irr::u32>(poly), static_cast<irr::u32>(poly));
    m_smgr->getMeshManipulator()->setVertexColors(sm, col);
    for (irr::u32 b = 0; b < sm->getMeshBufferCount(); ++b) {
        auto& mt = sm->getMeshBuffer(b)->getMaterial();
        mt.Lighting = !unlit;
        mt.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
        if (col.getAlpha() < 250) mt.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
    }
    sm->setHardwareMappingHint(irr::scene::EHM_STATIC);
    return sm;
}

irr::scene::IMesh* GameWorld::create_box_mesh(const irr::core::vector3df& sz, irr::video::SColor col, bool unlit) {
    if (!m_smgr) return new irr::scene::SMesh();
    irr::scene::IMesh* bm = m_smgr->getGeometryCreator()->createCubeMesh(sz);
    m_smgr->getMeshManipulator()->setVertexColors(bm, col);
    for (irr::u32 b = 0; b < bm->getMeshBufferCount(); ++b) {
        auto& mt = bm->getMeshBuffer(b)->getMaterial();
        mt.Lighting = !unlit;
        mt.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
        if (col.getAlpha() < 250) mt.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;
    }
    bm->setHardwareMappingHint(irr::scene::EHM_STATIC);
    return bm;
}

namespace {

void append_mesh_with_offset(irr::scene::SMeshBuffer* dst,
                             irr::scene::IMesh* src,
                             const irr::core::vector3df& offset,
                             const irr::core::vector3df& rot_deg) {
    if (!dst || !src) return;
    irr::core::matrix4 mat;
    mat.setRotationDegrees(rot_deg);
    mat.setTranslation(offset);
    irr::core::matrix4 nmat;
    nmat.setRotationDegrees(rot_deg);

    for (irr::u32 b = 0; b < src->getMeshBufferCount(); ++b) {
        irr::scene::IMeshBuffer* sb = src->getMeshBuffer(b);
        if (!sb) continue;
        const irr::u16 base_v = static_cast<irr::u16>(dst->Vertices.size());
        const irr::u32 vcnt = sb->getVertexCount();
        const irr::video::S3DVertex* verts = static_cast<const irr::video::S3DVertex*>(sb->getVertices());
        for (irr::u32 i = 0; i < vcnt; ++i) {
            irr::video::S3DVertex v = verts[i];
            mat.transformVect(v.Pos);
            nmat.rotateVect(v.Normal);
            v.Normal.normalize();
            dst->Vertices.push_back(v);
        }
        const irr::u32 icnt = sb->getIndexCount();
        const irr::u16* idx = sb->getIndices();
        for (irr::u32 i = 0; i < icnt; ++i) {
            dst->Indices.push_back(static_cast<irr::u16>(base_v + idx[i]));
        }
    }
}

void rotate_bone_around_world_axis(irr::scene::IBoneSceneNode* bone,
                                   const irr::core::vector3df& world_axis,
                                   float angle_deg) {
    if (!bone || !bone->getParent()) return;
    irr::core::matrix4 parent_abs = bone->getParent()->getAbsoluteTransformation();
    irr::core::matrix4 parent_inv;
    if (!parent_abs.getInverse(parent_inv)) return;
    irr::core::vector3df local_axis;
    parent_inv.rotateVect(local_axis, world_axis);
    if (local_axis.getLengthSQ() < 0.00001f) return;
    local_axis.normalize();

    irr::core::matrix4 d_rot;
    d_rot.setRotationAxisRadians(angle_deg * (PI_F / 180.0f), local_axis);
    irr::core::matrix4 cur_local;
    cur_local.setRotationDegrees(bone->getRotation());
    const irr::core::matrix4 combined = d_rot * cur_local;
    bone->setRotation(combined.getRotationDegrees());
}

} // namespace

void GameWorld::clear_swim_bone_pose(irr::scene::IAnimatedMeshSceneNode* anim_node, bool& active_flag) {
    if (anim_node) {
        anim_node->setJointMode(irr::scene::EJUOR_NONE);
    }
    active_flag = false;
}

bool GameWorld::is_minion_active(const MinionUnit& u) const {
    return !((m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Dismounting) &&
             u.unit_type != "cavalry");
}

void GameWorld::update_movement_audio(float delta, float horiz_spd) {
    if (!m_audio) return;
    const bool mounted = m_mount_phase == MountPhase::Mounted;
    const bool lion = m_active_mount_id == "lion";
    const bool flying = mounted && lion && m_lion_flying;

    const bool lion_summon = lion && m_mount_phase == MountPhase::Mounting;
    if (lion_summon && !m_prev_audio_lion_summon) m_audio->play_movement(MoveSfx::LionRoar);
    m_prev_audio_lion_summon = lion_summon;

    const bool takeoff = m_lion_takeoff_timer > 0.0f;
    if (takeoff && !m_prev_audio_takeoff) {
        m_audio->play_movement(MoveSfx::Wing, 1.2f);
        m_move_audio_timer = 0.45f;
    }
    m_prev_audio_takeoff = takeoff;
    const bool landing = m_lion_land_timer > 0.0f;
    if (landing && !m_prev_audio_landing) m_audio->play_movement(MoveSfx::Land, 1.2f);
    m_prev_audio_landing = landing;

    // Прыжок и приземление (не в воде, не на льве в полёте).
    if (!flying && !m_is_swimming && !m_on_raft) {
        if (m_prev_audio_floor && !m_on_floor && m_player_vel.Y > 2.0f) m_audio->play_movement(MoveSfx::Jump);
        if (!m_prev_audio_floor && m_on_floor && m_prev_vel_y < -3.0f && !landing) m_audio->play_movement(MoveSfx::Land);
    }
    m_prev_audio_floor = m_on_floor;
    m_prev_vel_y = m_player_vel.Y;

    m_move_audio_timer -= delta;
    if (flying) {
        // Взмахи: на месте чаще, вперёд реже; при планировании крылья молчат.
        const bool gliding = horiz_spd > 0.8f && m_cam_pitch < -0.22f;
        if (!gliding && m_move_audio_timer <= 0.0f) {
            m_audio->play_movement(MoveSfx::Wing, horiz_spd > 0.8f ? 0.9f : 0.7f);
            m_move_audio_timer = horiz_spd > 0.8f ? 1.05f : 1.2f;
        }
    } else if (m_is_swimming) {
        if (horiz_spd > 0.4f && m_move_audio_timer <= 0.0f) {
            m_audio->play_movement(MoveSfx::Swim);
            m_move_audio_timer = 0.85f;
        }
    } else if (m_on_floor && !m_on_raft && horiz_spd > 0.5f) {
        m_step_distance += horiz_spd * delta;
        const float x = m_player_pos.X, z = m_player_pos.Z;
        const bool stone = x * x + z * z <= SAFE_ZONE_RADIUS * SAFE_ZONE_RADIUS;
        if (!mounted) {
            if (m_step_distance >= (m_walk_mode ? 0.95f : 1.9f)) {
                m_step_distance = 0.0f;
                m_audio->play_movement(stone ? MoveSfx::StepStone : MoveSfx::StepGrass);
            }
        } else if (lion) {
            if (m_step_distance >= (m_walk_mode ? 1.1f : 2.6f)) {
                m_step_distance = 0.0f;
                m_audio->play_movement(MoveSfx::Paw);
            }
        } else if (horiz_spd > 5.0f) {
            if (m_move_audio_timer <= 0.0f) {
                m_audio->play_movement(MoveSfx::Gallop);
                m_move_audio_timer = clampf(5.5f / horiz_spd, 0.40f, 0.62f);
            }
        } else if (m_step_distance >= 0.9f) {
            m_step_distance = 0.0f;
            m_audio->play_movement(MoveSfx::Hoof);
        }
    }

    // Костяные крылья всадников: один общий негромкий взмах на весь отряд.
    m_bone_audio_timer -= delta;
    if (m_bone_audio_timer <= 0.0f) {
        for (const auto& u : m_minions) {
            if (u.airborne && u.root && u.root->isVisible()) {
                m_audio->play_movement(MoveSfx::BoneWings, 0.8f);
                m_bone_audio_timer = TAU_F / 5.2f;  // период взмаха из update_cavalry_wings
                break;
            }
        }
    }
}

void GameWorld::update_ambient_audio(float delta) {
    if (!m_audio) return;
    // Телепорт: гул во время чтения, вспышка по завершении.
    m_audio->set_ambient(Ambient::Portal, m_portal_cast_remaining > 0.0f ? 1.0f : 0.0f);
    if (m_portal_cast_remaining <= 0.0f && m_prev_portal_remaining > 0.0f && m_prev_portal_remaining < 0.15f) {
        m_audio->play_portal_arrival();
    }
    m_prev_portal_remaining = m_portal_cast_remaining;

    m_hurt_sfx_timer = std::max(0.0f, m_hurt_sfx_timer - delta);
    m_ambient_timer -= delta;
    if (m_ambient_timer > 0.0f) return;
    m_ambient_timer = 0.4f;
    const float x = m_player_pos.X, z = m_player_pos.Z;
    const ZoneRadiusInfo zone = WorldData::get_zone_info_by_radius(std::sqrt(x * x + z * z));

    // Близость воды: проверяем точки вокруг некроманта, ближние громче.
    float shore = 0.0f;
    const float radii[4] = {0.0f, 10.0f, 22.0f, 36.0f};
    for (int ring = 0; ring < 4 && shore <= 0.0f; ++ring) {
        for (int k = 0; k < 8; ++k) {
            const float px = x + std::cos(k * TAU_F / 8.0f) * radii[ring];
            const float pz = z + std::sin(k * TAU_F / 8.0f) * radii[ring];
            const float water = WorldData::get_water_level_at(px, pz);
            if (water > -900.0f && water > WorldData::ground_height_at(px, pz) + 0.15f) {
                shore = 1.0f - ring * 0.22f;
                break;
            }
        }
    }
    const float height = m_player_pos.Y - effective_ground_y(x, z);
    const float altitude = clampf(height / 30.0f, 0.0f, 1.0f);
    const bool danger = !zone.in_safe && zone.level >= 4;
    m_audio->set_ambient(Ambient::Wind, zone.in_safe ? 0.25f + 0.6f * altitude : 0.55f + 0.45f * altitude);
    m_audio->set_ambient(Ambient::Shore, shore * (1.0f - altitude));
    m_audio->set_ambient(Ambient::Birds, danger ? 0.0f : (1.0f - altitude) * (zone.in_safe ? 0.7f : 1.0f));
    m_audio->set_ambient(Ambient::Drone, danger ? 0.45f + 0.15f * static_cast<float>(std::min(zone.level, 7) - 4) : 0.0f);
    m_audio->set_ambient(Ambient::Sanctuary, zone.in_safe ? 1.0f - altitude : 0.0f);
    m_audio->set_ambient(Ambient::Heartbeat, (!m_dead && m_hp < m_max_hp * 0.30f) ? 1.0f : 0.0f);
}

bool GameWorld::is_cavalry_air_mode() const {
    return m_mount_phase == MountPhase::Mounted && m_active_mount_id == "lion" && m_lion_flying;
}

void GameWorld::update_cavalry_wings(MinionUnit& u, float delta) {
    if (!m_smgr || !u.root) return;
    const bool show = u.airborne && u.air_y - effective_ground_y(u.pos.X, u.pos.Z) > 0.35f;
    if (!u.wing_root) {
        if (!show) return;
        auto make_mesh = [](const bonewings::Vertex* v, size_t vn, const unsigned short* idx, size_t in, float side) {
            auto* buf = new irr::scene::SMeshBuffer();
            for (size_t i = 0; i < vn; ++i) {
                buf->Vertices.push_back(irr::video::S3DVertex(
                    irr::core::vector3df(v[i].x * side, v[i].y, v[i].z), irr::core::vector3df(0.0f, 1.0f, 0.0f),
                    irr::video::SColor(255, v[i].r, v[i].g, v[i].b), irr::core::vector2df(0.0f, 0.0f)));
            }
            for (size_t i = 0; i < in; ++i) buf->Indices.push_back(idx[i]);
            buf->recalculateBoundingBox();
            buf->Material.Lighting = false;
            buf->Material.FogEnable = true;
            buf->Material.BackfaceCulling = false;
            auto* mesh = new irr::scene::SMesh();
            mesh->addMeshBuffer(buf);
            mesh->recalculateBoundingBox();
            buf->drop();
            return mesh;
        };
        u.wing_root = m_smgr->addEmptySceneNode(u.root);
        for (int s = 0; s < 2; ++s) {
            const float side = (s == 0) ? 1.0f : -1.0f;
            irr::scene::ISceneNode* parent = u.wing_root;
            const float* offsets[3] = {bonewings::mount_offset, bonewings::elbow_offset, bonewings::wrist_offset};
            irr::scene::SMesh* meshes[3] = {
                make_mesh(bonewings::arm_vertices, std::size(bonewings::arm_vertices), bonewings::arm_indices, std::size(bonewings::arm_indices), side),
                make_mesh(bonewings::fore_vertices, std::size(bonewings::fore_vertices), bonewings::fore_indices, std::size(bonewings::fore_indices), side),
                make_mesh(bonewings::hand_vertices, std::size(bonewings::hand_vertices), bonewings::hand_indices, std::size(bonewings::hand_indices), side)};
            for (int j = 0; j < 3; ++j) {
                u.wing_joint[s][j] = m_smgr->addMeshSceneNode(meshes[j], parent, -1,
                    irr::core::vector3df(offsets[j][0] * side, offsets[j][1], offsets[j][2]));
                meshes[j]->drop();
                parent = u.wing_joint[s][j];
            }
        }
        u.wing_phase = static_cast<float>(u.id) * 1.7f;
    }
    u.wing_root->setVisible(show);
    if (!show) return;
    u.wing_root->setPosition(irr::core::vector3df(0.0f, u.base_y, 0.0f));
    u.wing_root->setScale(irr::core::vector3df(u.base_scale));
    u.wing_root->setRotation(irr::core::vector3df(0.0f, u.model_yaw * (180.0f / PI_F), 0.0f));
    u.wing_phase = std::fmod(u.wing_phase + delta * 5.2f, TAU_F);
    // Углы те же, что flap() в tools/bone_wings.py.
    const float angle[3] = {8.0f + 30.0f * std::sin(u.wing_phase),
                            16.0f * std::sin(u.wing_phase - 0.7f),
                            20.0f * std::sin(u.wing_phase - 1.4f)};
    for (int s = 0; s < 2; ++s) {
        const float side = (s == 0) ? 1.0f : -1.0f;
        for (int j = 0; j < 3; ++j) {
            if (u.wing_joint[s][j]) u.wing_joint[s][j]->setRotation(irr::core::vector3df(0.0f, 0.0f, angle[j] * side));
        }
    }
}

void GameWorld::sync_mount_minion_visibility() {
    const bool mounted = (m_mount_phase == MountPhase::Mounted || m_mount_phase == MountPhase::Dismounting);
    const float p_yaw = m_model_yaw;
    auto reset_minion_orientation = [&](MinionUnit& u) {
        if (u.root) {
            u.root->setPosition(u.pos);
            // Minion facing lives on anim_node; rotating root double-rotates the model!
            u.root->setRotation(irr::core::vector3df(0.0f, 0.0f, 0.0f));
        }
        if (u.anim_node) {
            const auto anim_asset = m_minion_assets.find(u.unit_type);
            const SkinnedModelAsset dummy_asset;
            const SkinnedModelAsset& u_asset = (anim_asset != m_minion_assets.end()) ? anim_asset->second : dummy_asset;
            const ModelAdjustment u_adj = get_model_adjustment("skeleton_" + u.unit_type);
            u.anim_node->setRotation(compose_model_rotation(u.model_yaw * (180.0f / PI_F) + 180.0f, u_asset, u_adj));
        }
    };
    for (auto& u : m_minions) {
        if (u.unit_type == "cavalry") {
            if (!mounted) {
                const float dx = u.pos.X - m_player_pos.X;
                const float dz = u.pos.Z - m_player_pos.Z;
                if (dx * dx + dz * dz > 14.0f * 14.0f) {
                    const float sx = m_player_pos.X + std::sin(p_yaw) * u.form_local_z + std::cos(p_yaw) * u.form_local_x;
                    const float sz = m_player_pos.Z + std::cos(p_yaw) * u.form_local_z - std::sin(p_yaw) * u.form_local_x;
                    u.pos.set(sx, effective_ground_y(sx, sz), sz);
                    u.vel.set(0.0f, 0.0f, 0.0f);
                    u.model_yaw = p_yaw;
                    u.patrol_has_target = false;
                    u.patrol_wait_timer = 0.0f;
                    u.cached_target_idx = -1;
                    u.pending_target_idx = -1;
                    u.windup_timer = 0.0f;
                    reset_minion_orientation(u);
                    play_minion_clip(u, "idle", 1.0f, true);
                }
            }
            if (u.root) u.root->setVisible(true);
            continue;
        }
        if (mounted) {
            if (u.root) u.root->setVisible(false);
            u.cached_target_idx = -1;
            u.pending_target_idx = -1;
            u.windup_timer = 0.0f;
            u.vel.set(0.0f, 0.0f, 0.0f);
            if (m_selected_minion_id == u.id) {
                m_selected_minion_id = -1;
                if (m_selected_target_kind == TargetKind::Minion) {
                    m_selected_target_kind = TargetKind::None;
                }
            }
        } else {
            const bool was_hidden = (u.root && !u.root->isVisible());
            if (!was_hidden) continue;
            const float sx = m_player_pos.X + std::sin(p_yaw) * u.form_local_z + std::cos(p_yaw) * u.form_local_x;
            const float sz = m_player_pos.Z + std::cos(p_yaw) * u.form_local_z - std::sin(p_yaw) * u.form_local_x;
            u.pos.set(sx, effective_ground_y(sx, sz), sz);
            u.vel.set(0.0f, 0.0f, 0.0f);
            u.model_yaw = p_yaw;
            u.patrol_has_target = false;
            u.patrol_wait_timer = 0.0f;
            u.cached_target_idx = -1;
            u.pending_target_idx = -1;
            u.windup_timer = 0.0f;
            reset_minion_orientation(u);
            if (u.root) {
                u.root->setVisible(true);
            }
            play_minion_clip(u, "idle", 1.0f, true);
        }
    }
    if (!mounted && m_minion_command_mode == MinionCommandMode::Patrol) {
        for (int g = 1; g < 3; ++g) {
            m_patrol_groups[g].has_target = false;
            m_patrol_groups[g].wait_timer = 0.0f;
            m_patrol_groups[g].phase = m_model_yaw + static_cast<float>(g) * (TAU_F / 3.0f);
        }
    }
    if (mounted) {
        for (auto& e : m_enemies) {
            if (e.cached_target_kind == 2 && e.cached_target_minion >= 0 &&
                e.cached_target_minion < static_cast<int>(m_minions.size()) &&
                !is_minion_active(m_minions[static_cast<size_t>(e.cached_target_minion)])) {
                e.cached_target_kind = 0;
                e.cached_target_minion = -1;
            }
        }
    }
    refresh_minimap_blips();
}

void GameWorld::apply_mounted_cast_pose(float norm_t, int cast_kind) {
    if (!m_player_anim) return;
    // Animate ONLY the free LEFT arm (UpperArm.L/LowerArm.L/Fist.L) + subtle torso twist so the right-hand staff stays idle!
    m_player_anim->setJointMode(irr::scene::EJUOR_CONTROL);
    m_player_anim->animateJoints(false);
    if (m_player_root) m_player_root->updateAbsolutePosition();
    if (m_player_visual) m_player_visual->updateAbsolutePosition();
    m_player_anim->updateAbsolutePosition();
    if (auto* root_j = m_player_anim->getJointNode("Root")) root_j->updateAbsolutePositionOfAllChildren();

    const irr::core::vector3df actor_right(std::cos(m_model_yaw), 0.0f, -std::sin(m_model_yaw));
    const irr::core::vector3df actor_up(0.0f, 1.0f, 0.0f);

    float env = 0.0f;
    if (norm_t < 0.25f) {
        const float k = norm_t / 0.25f;
        env = k * k * (3.0f - 2.0f * k);
    } else if (norm_t < 0.55f) {
        env = 1.0f;
    } else {
        const float k = (norm_t - 0.55f) / 0.45f;
        env = 1.0f - k * k * (3.0f - 2.0f * k);
    }

    if (auto* torso = m_player_anim->getJointNode("Torso")) {
        const float twist = (cast_kind == 0) ? (12.0f * env) : (18.0f * env * std::sin(norm_t * PI_F));
        rotate_bone_around_world_axis(torso, actor_up, twist);
        torso->updateAbsolutePositionOfAllChildren();
    }
    if (auto* upper_l = m_player_anim->getJointNode("UpperArm.L")) {
        if (cast_kind == 0) {
            // Skull cast: raise left arm forward and thrust hand straight ahead.
            rotate_bone_around_world_axis(upper_l, actor_right, -82.0f * env);
            upper_l->updateAbsolutePositionOfAllChildren();
            rotate_bone_around_world_axis(upper_l, actor_up, 12.0f * env);
            upper_l->updateAbsolutePositionOfAllChildren();
        } else {
            // Bone blast: raise left arm high and sweep outward in an arcane burst.
            const float sweep = (norm_t < 0.42f) ? -118.0f : lerpf(-118.0f, -42.0f, clampf((norm_t - 0.42f) / 0.30f, 0.0f, 1.0f));
            rotate_bone_around_world_axis(upper_l, actor_right, sweep * env);
            upper_l->updateAbsolutePositionOfAllChildren();
            rotate_bone_around_world_axis(upper_l, actor_up, -38.0f * env);
            upper_l->updateAbsolutePositionOfAllChildren();
        }
        if (auto* lower_l = m_player_anim->getJointNode("LowerArm.L")) {
            const float elbow = (cast_kind == 0) ? (-14.0f * env) : (-28.0f * env);
            rotate_bone_around_world_axis(lower_l, actor_right, elbow);
            lower_l->updateAbsolutePositionOfAllChildren();
        }
    }
}

void GameWorld::apply_swim_bone_pose(irr::scene::ISceneNode* root_node,
                                     irr::scene::ISceneNode* visual_or_parent,
                                     irr::scene::IAnimatedMeshSceneNode* anim_node,
                                     float actor_yaw,
                                     float swim_phase,
                                     float horiz_spd,
                                     bool is_necromancer) {
    if (!anim_node) return;
    anim_node->setJointMode(irr::scene::EJUOR_CONTROL);
    anim_node->animateJoints(false);

    if (root_node) root_node->updateAbsolutePosition();
    if (visual_or_parent) visual_or_parent->updateAbsolutePosition();
    anim_node->updateAbsolutePosition();

    const char* root_name = is_necromancer ? "Root" : "root";
    auto* root_j = anim_node->getJointNode(root_name);
    if (root_j) root_j->updateAbsolutePositionOfAllChildren();

    const irr::core::vector3df actor_right(std::cos(actor_yaw), 0.0f, -std::sin(actor_yaw));
    const irr::core::vector3df actor_up(0.0f, 1.0f, 0.0f);
    const float move_k = clampf(horiz_spd / 2.2f, 0.0f, 1.0f);

    // Subtle torso pitch for rhythmic swimming breathing surge
    auto* torso = anim_node->getJointNode(is_necromancer ? "Torso" : "chest");
    if (torso) {
        const float torso_bob = std::sin(swim_phase) * lerpf(2.0f, 4.5f, move_k);
        rotate_bone_around_world_axis(torso, actor_right, torso_bob);
        torso->updateAbsolutePositionOfAllChildren();
    }

    // Counter-pitch neck/head upward so the character looks forward across the waterline
    // (Use "Neck" on Necromancer.gltf because "Head" matches a non-bone mesh node first.)
    auto* head_j = anim_node->getJointNode(is_necromancer ? "Neck" : "head");
    if (head_j) {
        const float head_lift = lerpf(-6.0f, -48.0f, move_k) + std::sin(swim_phase) * 3.5f * move_k;
        rotate_bone_around_world_axis(head_j, actor_right, head_lift);
        head_j->updateAbsolutePositionOfAllChildren();
    }

    // Breaststroke arm cycle (reads clearly from behind-the-back 3rd-person camera)
    const float swim_arm_pitch = -86.0f - 48.0f * std::cos(swim_phase);
    const float swim_arm_flare = 22.0f + 44.0f * std::max(0.0f, std::sin(swim_phase));
    const float swim_elbow = -22.0f - 26.0f * std::max(0.0f, std::sin(swim_phase));

    const float tread_arm_pitch = -38.0f - 18.0f * std::sin(swim_phase);
    const float tread_arm_flare = 34.0f + 18.0f * std::cos(swim_phase);
    const float tread_elbow = -26.0f;

    const float arm_pitch = lerpf(tread_arm_pitch, swim_arm_pitch, move_k);
    const float arm_flare = lerpf(tread_arm_flare, swim_arm_flare, move_k);
    const float elbow_bend = lerpf(tread_elbow, swim_elbow, move_k);

    auto pose_arm = [&](const char* upper_name, const char* lower_name, float side_sign) {
        auto* upper = anim_node->getJointNode(upper_name);
        if (!upper) return;
        rotate_bone_around_world_axis(upper, actor_right, arm_pitch);
        upper->updateAbsolutePositionOfAllChildren();
        rotate_bone_around_world_axis(upper, actor_up, side_sign * arm_flare);
        upper->updateAbsolutePositionOfAllChildren();
        auto* lower = anim_node->getJointNode(lower_name);
        if (lower) {
            rotate_bone_around_world_axis(lower, actor_right, elbow_bend);
            lower->updateAbsolutePositionOfAllChildren();
        }
    };
    pose_arm(is_necromancer ? "UpperArm.L" : "upperarm.l",
             is_necromancer ? "LowerArm.L" : "lowerarm.l", -1.0f);
    pose_arm(is_necromancer ? "UpperArm.R" : "upperarm.r",
             is_necromancer ? "LowerArm.R" : "lowerarm.r", 1.0f);

    // Opposite-phase flutter kick (conservative on Necromancer because Foot.L/R are IK bones under Root)
    const float kick_amp = is_necromancer ? lerpf(8.0f, 14.0f, move_k) : lerpf(16.0f, 26.0f, move_k);
    const float kick_wave = std::sin(swim_phase * 2.0f);
    const float knee_base = is_necromancer ? 6.0f : lerpf(18.0f, 6.0f, move_k);
    const float knee_amp = is_necromancer ? 10.0f : 24.0f;

    auto pose_leg = [&](const char* upper_name, const char* lower_name, float sign) {
        auto* upper = anim_node->getJointNode(upper_name);
        if (!upper) return;
        rotate_bone_around_world_axis(upper, actor_right, sign * kick_wave * kick_amp);
        upper->updateAbsolutePositionOfAllChildren();
        auto* lower = anim_node->getJointNode(lower_name);
        if (lower) {
            const float bend = knee_base + std::max(0.0f, sign * kick_wave) * knee_amp;
            rotate_bone_around_world_axis(lower, actor_right, bend);
            lower->updateAbsolutePositionOfAllChildren();
        }
    };
    pose_leg(is_necromancer ? "UpperLeg.L" : "upperleg.l",
             is_necromancer ? "LowerLeg.L" : "lowerleg.l", 1.0f);
    pose_leg(is_necromancer ? "UpperLeg.R" : "upperleg.r",
             is_necromancer ? "LowerLeg.R" : "lowerleg.r", -1.0f);

    if (root_j) root_j->updateAbsolutePositionOfAllChildren();
}

void GameWorld::apply_melee_attack_pose(MinionUnit& u, float norm_progress) {
    if (!u.anim_node) return;
    u.anim_node->setJointMode(irr::scene::EJUOR_CONTROL);
    u.anim_node->animateJoints(false);

    if (u.root) u.root->updateAbsolutePosition();
    u.anim_node->updateAbsolutePosition();

    auto* root_j = u.anim_node->getJointNode("root");
    if (root_j) root_j->updateAbsolutePositionOfAllChildren();

    const irr::core::vector3df actor_right(std::cos(u.model_yaw), 0.0f, -std::sin(u.model_yaw));
    const irr::core::vector3df actor_up(0.0f, 1.0f, 0.0f);

    const float p = clampf(norm_progress, 0.0f, 1.0f);
    const bool is_tank = (u.unit_type == "tank");
    const bool alt_combo = ((u.attack_combo_step & 1) == 1);

    auto smooth_t = [](float t) -> float {
        const float c = clampf(t, 0.0f, 1.0f);
        return c * c * (3.0f - 2.0f * c);
    };
    auto ease_in_fast = [](float t) -> float {
        const float c = clampf(t, 0.0f, 1.0f);
        return c * c;
    };

    float chest_pitch = 0.0f;
    float chest_twist = 0.0f;
    float arm_r_pitch = 0.0f;
    float arm_r_flare = 0.0f;
    float elbow_r_bend = 0.0f;
    float wrist_r_snap = 0.0f;
    float arm_l_pitch = 0.0f;
    float arm_l_flare = 0.0f;
    float elbow_l_bend = 0.0f;

    if (!alt_combo) {
        // Combo 0: Full overhead diagonal chop (windup high overhead -> explosive downward strike -> low follow-through -> recover)
        const float w_end = is_tank ? 0.38f : 0.36f;
        const float s_end = is_tank ? 0.58f : 0.56f;
        const float h_end = is_tank ? 0.74f : 0.72f;

        const float wind_chest_p = is_tank ? -18.0f : -14.0f;
        const float wind_chest_t = is_tank ? 22.0f : 18.0f;
        const float wind_arm_p = is_tank ? -202.0f : -188.0f;
        const float wind_arm_f = is_tank ? 14.0f : 16.0f;
        const float wind_elbow = is_tank ? -58.0f : -52.0f;
        const float wind_wrist = is_tank ? -36.0f : -32.0f;

        const float hit_chest_p = is_tank ? 22.0f : 18.0f;
        const float hit_chest_t = is_tank ? -26.0f : -24.0f;
        const float hit_arm_p = is_tank ? -18.0f : -24.0f;
        const float hit_arm_f = is_tank ? -14.0f : -18.0f;
        const float hit_elbow = is_tank ? -10.0f : -8.0f;
        const float hit_wrist = is_tank ? 40.0f : 36.0f;

        if (p < w_end) {
            const float k = smooth_t(p / w_end);
            chest_pitch = lerpf(0.0f, wind_chest_p, k);
            chest_twist = lerpf(0.0f, wind_chest_t, k);
            arm_r_pitch = lerpf(0.0f, wind_arm_p, k);
            arm_r_flare = lerpf(0.0f, wind_arm_f, k);
            elbow_r_bend = lerpf(0.0f, wind_elbow, k);
            wrist_r_snap = lerpf(0.0f, wind_wrist, k);
            arm_l_pitch = lerpf(0.0f, is_tank ? -62.0f : 18.0f, k);
            arm_l_flare = lerpf(0.0f, is_tank ? -22.0f : -10.0f, k);
            elbow_l_bend = lerpf(0.0f, is_tank ? -48.0f : -18.0f, k);
        } else if (p < s_end) {
            const float k = ease_in_fast((p - w_end) / (s_end - w_end));
            chest_pitch = lerpf(wind_chest_p, hit_chest_p, k);
            chest_twist = lerpf(wind_chest_t, hit_chest_t, k);
            arm_r_pitch = lerpf(wind_arm_p, hit_arm_p, k);
            arm_r_flare = lerpf(wind_arm_f, hit_arm_f, k);
            elbow_r_bend = lerpf(wind_elbow, hit_elbow, k);
            wrist_r_snap = lerpf(wind_wrist, hit_wrist, k);
            arm_l_pitch = lerpf(is_tank ? -62.0f : 18.0f, is_tank ? -46.0f : 28.0f, k);
            arm_l_flare = lerpf(is_tank ? -22.0f : -10.0f, is_tank ? -14.0f : -16.0f, k);
            elbow_l_bend = lerpf(is_tank ? -48.0f : -18.0f, is_tank ? -36.0f : -12.0f, k);
        } else if (p < h_end) {
            const float k = smooth_t((p - s_end) / (h_end - s_end));
            chest_pitch = lerpf(hit_chest_p, hit_chest_p * 0.72f, k);
            chest_twist = lerpf(hit_chest_t, hit_chest_t * 0.76f, k);
            arm_r_pitch = lerpf(hit_arm_p, hit_arm_p + 10.0f, k);
            arm_r_flare = lerpf(hit_arm_f, hit_arm_f * 0.75f, k);
            elbow_r_bend = lerpf(hit_elbow, -16.0f, k);
            wrist_r_snap = lerpf(hit_wrist, hit_wrist * 0.65f, k);
            arm_l_pitch = lerpf(is_tank ? -46.0f : 28.0f, is_tank ? -38.0f : 20.0f, k);
            arm_l_flare = lerpf(is_tank ? -14.0f : -16.0f, is_tank ? -10.0f : -10.0f, k);
            elbow_l_bend = lerpf(is_tank ? -36.0f : -12.0f, is_tank ? -28.0f : -10.0f, k);
        } else {
            const float k = smooth_t((p - h_end) / (1.0f - h_end));
            chest_pitch = lerpf(hit_chest_p * 0.72f, 0.0f, k);
            chest_twist = lerpf(hit_chest_t * 0.76f, 0.0f, k);
            arm_r_pitch = lerpf(hit_arm_p + 10.0f, 0.0f, k);
            arm_r_flare = lerpf(hit_arm_f * 0.75f, 0.0f, k);
            elbow_r_bend = lerpf(-16.0f, 0.0f, k);
            wrist_r_snap = lerpf(hit_wrist * 0.65f, 0.0f, k);
            arm_l_pitch = lerpf(is_tank ? -38.0f : 20.0f, 0.0f, k);
            arm_l_flare = lerpf(is_tank ? -10.0f : -10.0f, 0.0f, k);
            elbow_l_bend = lerpf(is_tank ? -28.0f : -10.0f, 0.0f, k);
        }
    } else if (is_tank) {
        // Tank Combo 1: Heavy diagonal cleave with shield thrust
        const float w_end = 0.38f;
        const float s_end = 0.58f;
        const float h_end = 0.74f;
        if (p < w_end) {
            const float k = smooth_t(p / w_end);
            chest_pitch = lerpf(0.0f, -12.0f, k);
            chest_twist = lerpf(0.0f, 28.0f, k);
            arm_r_pitch = lerpf(0.0f, -156.0f, k);
            arm_r_flare = lerpf(0.0f, 52.0f, k);
            elbow_r_bend = lerpf(0.0f, -54.0f, k);
            wrist_r_snap = lerpf(0.0f, -28.0f, k);
            arm_l_pitch = lerpf(0.0f, -44.0f, k);
            arm_l_flare = lerpf(0.0f, -28.0f, k);
            elbow_l_bend = lerpf(0.0f, -42.0f, k);
        } else if (p < s_end) {
            const float k = ease_in_fast((p - w_end) / (s_end - w_end));
            chest_pitch = lerpf(-12.0f, 18.0f, k);
            chest_twist = lerpf(28.0f, -30.0f, k);
            arm_r_pitch = lerpf(-156.0f, -34.0f, k);
            arm_r_flare = lerpf(52.0f, -46.0f, k);
            elbow_r_bend = lerpf(-54.0f, -10.0f, k);
            wrist_r_snap = lerpf(-28.0f, 34.0f, k);
            arm_l_pitch = lerpf(-44.0f, -88.0f, k);
            arm_l_flare = lerpf(-28.0f, -12.0f, k);
            elbow_l_bend = lerpf(-42.0f, -18.0f, k);
        } else if (p < h_end) {
            const float k = smooth_t((p - s_end) / (h_end - s_end));
            chest_pitch = lerpf(18.0f, 12.0f, k);
            chest_twist = lerpf(-30.0f, -22.0f, k);
            arm_r_pitch = lerpf(-34.0f, -24.0f, k);
            arm_r_flare = lerpf(-46.0f, -32.0f, k);
            elbow_r_bend = lerpf(-10.0f, -18.0f, k);
            wrist_r_snap = lerpf(34.0f, 20.0f, k);
            arm_l_pitch = lerpf(-88.0f, -64.0f, k);
            arm_l_flare = lerpf(-12.0f, -10.0f, k);
            elbow_l_bend = lerpf(-18.0f, -24.0f, k);
        } else {
            const float k = smooth_t((p - h_end) / (1.0f - h_end));
            chest_pitch = lerpf(12.0f, 0.0f, k);
            chest_twist = lerpf(-22.0f, 0.0f, k);
            arm_r_pitch = lerpf(-24.0f, 0.0f, k);
            arm_r_flare = lerpf(-32.0f, 0.0f, k);
            elbow_r_bend = lerpf(-18.0f, 0.0f, k);
            wrist_r_snap = lerpf(20.0f, 0.0f, k);
            arm_l_pitch = lerpf(-64.0f, 0.0f, k);
            arm_l_flare = lerpf(-10.0f, 0.0f, k);
            elbow_l_bend = lerpf(-24.0f, 0.0f, k);
        }
    } else {
        // Minion Combo 1: Wide horizontal cross-body sword slash
        const float w_end = 0.34f;
        const float s_end = 0.58f;
        const float h_end = 0.72f;
        if (p < w_end) {
            const float k = smooth_t(p / w_end);
            chest_pitch = lerpf(0.0f, -8.0f, k);
            chest_twist = lerpf(0.0f, 34.0f, k);
            arm_r_pitch = lerpf(0.0f, -112.0f, k);
            arm_r_flare = lerpf(0.0f, 68.0f, k);
            elbow_r_bend = lerpf(0.0f, -48.0f, k);
            wrist_r_snap = lerpf(0.0f, -24.0f, k);
            arm_l_pitch = lerpf(0.0f, 16.0f, k);
            arm_l_flare = lerpf(0.0f, -12.0f, k);
            elbow_l_bend = lerpf(0.0f, -16.0f, k);
        } else if (p < s_end) {
            const float k = ease_in_fast((p - w_end) / (s_end - w_end));
            chest_pitch = lerpf(-8.0f, 12.0f, k);
            chest_twist = lerpf(34.0f, -34.0f, k);
            arm_r_pitch = lerpf(-112.0f, -86.0f, k);
            arm_r_flare = lerpf(68.0f, -56.0f, k);
            elbow_r_bend = lerpf(-48.0f, -8.0f, k);
            wrist_r_snap = lerpf(-24.0f, 24.0f, k);
            arm_l_pitch = lerpf(16.0f, 26.0f, k);
            arm_l_flare = lerpf(-12.0f, -18.0f, k);
            elbow_l_bend = lerpf(-16.0f, -12.0f, k);
        } else if (p < h_end) {
            const float k = smooth_t((p - s_end) / (h_end - s_end));
            chest_pitch = lerpf(12.0f, 8.0f, k);
            chest_twist = lerpf(-34.0f, -24.0f, k);
            arm_r_pitch = lerpf(-86.0f, -68.0f, k);
            arm_r_flare = lerpf(-56.0f, -36.0f, k);
            elbow_r_bend = lerpf(-8.0f, -16.0f, k);
            wrist_r_snap = lerpf(24.0f, 14.0f, k);
            arm_l_pitch = lerpf(26.0f, 18.0f, k);
            arm_l_flare = lerpf(-18.0f, -10.0f, k);
            elbow_l_bend = lerpf(-12.0f, -10.0f, k);
        } else {
            const float k = smooth_t((p - h_end) / (1.0f - h_end));
            chest_pitch = lerpf(8.0f, 0.0f, k);
            chest_twist = lerpf(-24.0f, 0.0f, k);
            arm_r_pitch = lerpf(-68.0f, 0.0f, k);
            arm_r_flare = lerpf(-36.0f, 0.0f, k);
            elbow_r_bend = lerpf(-16.0f, 0.0f, k);
            wrist_r_snap = lerpf(14.0f, 0.0f, k);
            arm_l_pitch = lerpf(18.0f, 0.0f, k);
            arm_l_flare = lerpf(-10.0f, 0.0f, k);
            elbow_l_bend = lerpf(-10.0f, 0.0f, k);
        }
    }

    auto* chest = u.anim_node->getJointNode("chest");
    if (chest) {
        rotate_bone_around_world_axis(chest, actor_right, chest_pitch);
        chest->updateAbsolutePositionOfAllChildren();
        rotate_bone_around_world_axis(chest, actor_up, chest_twist);
        chest->updateAbsolutePositionOfAllChildren();
    }

    auto* head_j = u.anim_node->getJointNode("head");
    if (head_j) {
        // Keep skull tracking forward toward target while torso coils and lunges
        rotate_bone_around_world_axis(head_j, actor_right, -chest_pitch * 0.55f);
        head_j->updateAbsolutePositionOfAllChildren();
        rotate_bone_around_world_axis(head_j, actor_up, -chest_twist * 0.65f);
        head_j->updateAbsolutePositionOfAllChildren();
    }

    auto* upper_r = u.anim_node->getJointNode("upperarm.r");
    if (upper_r) {
        rotate_bone_around_world_axis(upper_r, actor_right, arm_r_pitch);
        upper_r->updateAbsolutePositionOfAllChildren();
        rotate_bone_around_world_axis(upper_r, actor_up, arm_r_flare);
        upper_r->updateAbsolutePositionOfAllChildren();
    }
    auto* lower_r = u.anim_node->getJointNode("lowerarm.r");
    if (lower_r) {
        rotate_bone_around_world_axis(lower_r, actor_right, elbow_r_bend);
        lower_r->updateAbsolutePositionOfAllChildren();
    }
    auto* wrist_r = u.anim_node->getJointNode("wrist.r");
    if (wrist_r) {
        rotate_bone_around_world_axis(wrist_r, actor_right, wrist_r_snap);
        wrist_r->updateAbsolutePositionOfAllChildren();
    } else if (auto* hand_r = u.anim_node->getJointNode("hand.r")) {
        rotate_bone_around_world_axis(hand_r, actor_right, wrist_r_snap);
        hand_r->updateAbsolutePositionOfAllChildren();
    }

    auto* upper_l = u.anim_node->getJointNode("upperarm.l");
    if (upper_l) {
        rotate_bone_around_world_axis(upper_l, actor_right, arm_l_pitch);
        upper_l->updateAbsolutePositionOfAllChildren();
        rotate_bone_around_world_axis(upper_l, actor_up, arm_l_flare);
        upper_l->updateAbsolutePositionOfAllChildren();
    }
    auto* lower_l = u.anim_node->getJointNode("lowerarm.l");
    if (lower_l) {
        rotate_bone_around_world_axis(lower_l, actor_right, elbow_l_bend);
        lower_l->updateAbsolutePositionOfAllChildren();
    }

    if (root_j) root_j->updateAbsolutePositionOfAllChildren();

    const float weapon_wind_end = is_tank ? 0.38f : (alt_combo ? 0.34f : 0.36f);
    const float weapon_hit_end = is_tank ? 0.58f : (alt_combo ? 0.58f : 0.56f);
    const float weapon_follow_end = is_tank ? 0.74f : 0.72f;
    float weapon_align = 0.0f;
    if (p >= weapon_wind_end && p < weapon_hit_end) {
        weapon_align = ease_in_fast((p - weapon_wind_end) / (weapon_hit_end - weapon_wind_end));
    } else if (p >= weapon_hit_end && p < weapon_follow_end) {
        weapon_align = 1.0f;
    } else if (p >= weapon_follow_end) {
        weapon_align = 1.0f - smooth_t((p - weapon_follow_end) / (1.0f - weapon_follow_end));
    }

    if (weapon_align > 0.0001f) {
        const char* weapon_name = is_tank ? "Equipped_Weapon_BattleAxe" : "Equipped_Weapon_Sword";
        auto* weapon_node = u.anim_node->getJointNode(weapon_name);
        auto* weapon_slot = u.anim_node->getJointNode("handslot.r");
        if (weapon_node && weapon_slot) {
            irr::core::vector3df weapon_forward(0.0f, 0.0f, -1.0f);
            weapon_node->getAbsoluteTransformation().rotateVect(weapon_forward);
            weapon_forward.Y = 0.0f;
            if (weapon_forward.getLengthSQ() > 0.0001f) {
                weapon_forward.normalize();
                const irr::core::vector3df actor_forward(std::sin(u.model_yaw), 0.0f, std::cos(u.model_yaw));
                const float yaw_error = std::atan2(weapon_forward.dotProduct(actor_right),
                                                   weapon_forward.dotProduct(actor_forward));
                rotate_bone_around_world_axis(weapon_slot, actor_up,
                                              -yaw_error * (180.0f / PI_F) * weapon_align);
                weapon_slot->updateAbsolutePositionOfAllChildren();
            }
        }
    }
}

irr::scene::IMesh* GameWorld::create_raft_mesh() {
    auto* buf = new irr::scene::SMeshBuffer();
    // 5 longitudinal timber logs along Z (rotated from Y cylinder by +90 X)
    const float log_x[5] = {-0.72f, -0.36f, 0.0f, 0.36f, 0.72f};
    const irr::video::SColor log_cols[5] = {
        color_f(0.45f, 0.28f, 0.14f),
        color_f(0.52f, 0.34f, 0.18f),
        color_f(0.49f, 0.31f, 0.16f),
        color_f(0.54f, 0.35f, 0.19f),
        color_f(0.44f, 0.27f, 0.14f)
    };
    for (int i = 0; i < 5; ++i) {
        irr::scene::IMesh* lm = create_cylinder_mesh(0.155f, 0.16f, 2.55f, 10, log_cols[i], false);
        append_mesh_with_offset(buf, lm, irr::core::vector3df(log_x[i], 0.0f, 0.0f), irr::core::vector3df(90.0f, 0.0f, 0.0f));
        lm->drop();
    }
    // Two transverse crossbeams binding the logs together
    const float beam_z[2] = {-0.82f, 0.82f};
    irr::scene::IMesh* bm = create_box_mesh(irr::core::vector3df(1.86f, 0.11f, 0.16f), color_f(0.36f, 0.22f, 0.10f), false);
    for (int i = 0; i < 2; ++i) {
        append_mesh_with_offset(buf, bm, irr::core::vector3df(0.0f, 0.11f, beam_z[i]), irr::core::vector3df(0, 0, 0));
    }
    bm->drop();
    // Hemp rope lashings at corners
    irr::scene::IMesh* rm = create_box_mesh(irr::core::vector3df(0.14f, 0.14f, 0.22f), color_f(0.76f, 0.66f, 0.42f), false);
    for (int zi = 0; zi < 2; ++zi) {
        append_mesh_with_offset(buf, rm, irr::core::vector3df(-0.72f, 0.12f, beam_z[zi]), irr::core::vector3df(0, 0, 0));
        append_mesh_with_offset(buf, rm, irr::core::vector3df(0.72f, 0.12f, beam_z[zi]), irr::core::vector3df(0, 0, 0));
    }
    rm->drop();
    // Bow lantern post + warm glowing amber lantern
    irr::scene::IMesh* post_m = create_cylinder_mesh(0.04f, 0.05f, 0.68f, 8, color_f(0.40f, 0.25f, 0.12f), false);
    append_mesh_with_offset(buf, post_m, irr::core::vector3df(-0.56f, 0.42f, 1.05f), irr::core::vector3df(0, 0, 0));
    post_m->drop();
    irr::scene::IMesh* lant_m = create_sphere_mesh(0.09f, 8, color_f(0.98f, 0.80f, 0.30f), true);
    append_mesh_with_offset(buf, lant_m, irr::core::vector3df(-0.56f, 0.78f, 1.05f), irr::core::vector3df(0, 0, 0));
    lant_m->drop();

    buf->recalculateBoundingBox();
    buf->Material.Lighting = true;
    buf->Material.BackfaceCulling = true;
    buf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
    auto* mesh = new irr::scene::SMesh();
    mesh->addMeshBuffer(buf);
    mesh->recalculateBoundingBox();
    mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
    buf->drop();
    return mesh;
}

irr::scene::IMesh* GameWorld::create_fishing_rod_mesh() {
    auto* buf = new irr::scene::SMeshBuffer();
    // Cork handle at origin extending +Z
    irr::scene::IMesh* handle_m = create_cylinder_mesh(0.036f, 0.032f, 0.36f, 8, color_f(0.62f, 0.42f, 0.24f), false);
    append_mesh_with_offset(buf, handle_m, irr::core::vector3df(0.0f, 0.0f, 0.18f), irr::core::vector3df(90.0f, 0.0f, 0.0f));
    handle_m->drop();
    // Reel spool under handle
    irr::scene::IMesh* reel_m = create_cylinder_mesh(0.048f, 0.048f, 0.08f, 10, color_f(0.74f, 0.78f, 0.84f), false);
    append_mesh_with_offset(buf, reel_m, irr::core::vector3df(0.0f, -0.055f, 0.28f), irr::core::vector3df(0.0f, 0.0f, 90.0f));
    reel_m->drop();
    // Lower bamboo/oak shaft (z = 0.36 -> 1.24)
    irr::scene::IMesh* lower_m = create_cylinder_mesh(0.020f, 0.030f, 0.88f, 8, color_f(0.46f, 0.30f, 0.15f), false);
    append_mesh_with_offset(buf, lower_m, irr::core::vector3df(0.0f, 0.0f, 0.80f), irr::core::vector3df(90.0f, 0.0f, 0.0f));
    lower_m->drop();
    // Upper flexible rod blank (z = 1.24 -> 2.10)
    irr::scene::IMesh* upper_m = create_cylinder_mesh(0.008f, 0.020f, 0.86f, 8, color_f(0.76f, 0.62f, 0.34f), false);
    append_mesh_with_offset(buf, upper_m, irr::core::vector3df(0.0f, 0.0f, 1.67f), irr::core::vector3df(90.0f, 0.0f, 0.0f));
    upper_m->drop();
    // Glowing silver tip eyelet at z = 2.10
    irr::scene::IMesh* tip_m = create_sphere_mesh(0.024f, 6, color_f(0.88f, 0.96f, 1.0f), true);
    append_mesh_with_offset(buf, tip_m, irr::core::vector3df(0.0f, 0.0f, 2.10f), irr::core::vector3df(0, 0, 0));
    tip_m->drop();

    buf->recalculateBoundingBox();
    buf->Material.Lighting = true;
    buf->Material.BackfaceCulling = true;
    buf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
    auto* mesh = new irr::scene::SMesh();
    mesh->addMeshBuffer(buf);
    mesh->recalculateBoundingBox();
    mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
    buf->drop();
    return mesh;
}

irr::scene::IMesh* GameWorld::create_fishing_bobber_mesh() {
    auto* buf = new irr::scene::SMeshBuffer();
    // Red-orange upper float + white lower bulb
    irr::scene::IMesh* top_m = create_sphere_mesh(0.115f, 8, color_f(0.95f, 0.24f, 0.16f), true);
    append_mesh_with_offset(buf, top_m, irr::core::vector3df(0.0f, 0.06f, 0.0f), irr::core::vector3df(0, 0, 0));
    top_m->drop();
    irr::scene::IMesh* bot_m = create_sphere_mesh(0.105f, 8, color_f(0.95f, 0.96f, 0.98f), true);
    append_mesh_with_offset(buf, bot_m, irr::core::vector3df(0.0f, -0.02f, 0.0f), irr::core::vector3df(0, 0, 0));
    bot_m->drop();
    // Antenna peg on top
    irr::scene::IMesh* ant_m = create_cylinder_mesh(0.015f, 0.018f, 0.18f, 6, color_f(0.98f, 0.88f, 0.24f), true);
    append_mesh_with_offset(buf, ant_m, irr::core::vector3df(0.0f, 0.17f, 0.0f), irr::core::vector3df(0, 0, 0));
    ant_m->drop();
    // Submerged line leader & curved metallic hook below the float
    irr::scene::IMesh* shank_m = create_cylinder_mesh(0.008f, 0.008f, 0.28f, 6, color_f(0.84f, 0.88f, 0.94f), true);
    append_mesh_with_offset(buf, shank_m, irr::core::vector3df(0.0f, -0.22f, 0.0f), irr::core::vector3df(0, 0, 0));
    shank_m->drop();
    irr::scene::IMesh* hook_bend_m = create_cylinder_mesh(0.012f, 0.012f, 0.09f, 6, color_f(0.86f, 0.90f, 0.96f), true);
    append_mesh_with_offset(buf, hook_bend_m, irr::core::vector3df(0.035f, -0.35f, 0.0f), irr::core::vector3df(0.0f, 0.0f, -60.0f));
    append_mesh_with_offset(buf, hook_bend_m, irr::core::vector3df(0.070f, -0.32f, 0.0f), irr::core::vector3df(0.0f, 0.0f, 20.0f));
    hook_bend_m->drop();

    buf->recalculateBoundingBox();
    buf->Material.Lighting = false;
    buf->Material.BackfaceCulling = false;
    buf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
    auto* mesh = new irr::scene::SMesh();
    mesh->addMeshBuffer(buf);
    mesh->recalculateBoundingBox();
    mesh->setHardwareMappingHint(irr::scene::EHM_STATIC);
    buf->drop();
    return mesh;
}

void GameWorld::create_fishing_nodes() {
    if (!m_smgr) return;
    if (!m_raft_node) {
        irr::scene::IMesh* rm = create_raft_mesh();
        m_raft_node = m_smgr->addMeshSceneNode(rm);
        rm->drop();
        if (m_raft_node) {
            m_raft_node->setVisible(false);
            m_raft_node->setAutomaticCulling(irr::scene::EAC_OFF);
        }
    }
    if (!m_fishing_rod_node) {
        irr::scene::IMesh* rdm = create_fishing_rod_mesh();
        m_fishing_rod_node = m_smgr->addMeshSceneNode(rdm);
        rdm->drop();
        if (m_fishing_rod_node) {
            m_fishing_rod_node->setVisible(false);
            m_fishing_rod_node->setAutomaticCulling(irr::scene::EAC_OFF);
        }
    }
    if (!m_fishing_bobber_node) {
        irr::scene::IMesh* bbm = create_fishing_bobber_mesh();
        m_fishing_bobber_node = m_smgr->addMeshSceneNode(bbm);
        bbm->drop();
        if (m_fishing_bobber_node) {
            m_fishing_bobber_node->setVisible(false);
            m_fishing_bobber_node->setAutomaticCulling(irr::scene::EAC_OFF);
        }
    }
    if (!m_fishing_line_node) {
        m_fishing_line_buf = new irr::scene::SMeshBuffer();
        const int segs = 16;
        const irr::video::SColor line_col(230, 226, 240, 255);
        for (int i = 0; i <= segs; ++i) {
            m_fishing_line_buf->Vertices.push_back(irr::video::S3DVertex(0, 0, 0, 0, 1, 0, line_col, 0, 0));
            m_fishing_line_buf->Vertices.push_back(irr::video::S3DVertex(0, 0, 0, 0, 1, 0, line_col, 1, 0));
        }
        for (int i = 0; i < segs; ++i) {
            const irr::u16 i0 = static_cast<irr::u16>(i * 2);
            const irr::u16 i1 = static_cast<irr::u16>(i * 2 + 1);
            const irr::u16 i2 = static_cast<irr::u16>(i * 2 + 2);
            const irr::u16 i3 = static_cast<irr::u16>(i * 2 + 3);
            m_fishing_line_buf->Indices.push_back(i0);
            m_fishing_line_buf->Indices.push_back(i2);
            m_fishing_line_buf->Indices.push_back(i1);
            m_fishing_line_buf->Indices.push_back(i1);
            m_fishing_line_buf->Indices.push_back(i2);
            m_fishing_line_buf->Indices.push_back(i3);
        }
        m_fishing_line_buf->recalculateBoundingBox();
        m_fishing_line_buf->Material.Lighting = false;
        m_fishing_line_buf->Material.BackfaceCulling = false;
        m_fishing_line_buf->Material.FogEnable = true;
        m_fishing_line_buf->Material.ColorMaterial = irr::video::ECM_DIFFUSE_AND_AMBIENT;
        m_fishing_line_buf->Material.MaterialType = irr::video::EMT_TRANSPARENT_VERTEX_ALPHA;

        m_fishing_line_mesh = new irr::scene::SMesh();
        m_fishing_line_mesh->addMeshBuffer(m_fishing_line_buf);
        m_fishing_line_mesh->recalculateBoundingBox();
        m_fishing_line_mesh->setHardwareMappingHint(irr::scene::EHM_DYNAMIC);
        m_fishing_line_buf->drop();

        m_fishing_line_node = m_smgr->addMeshSceneNode(m_fishing_line_mesh);
        m_fishing_line_mesh->drop();
        if (m_fishing_line_node) {
            m_fishing_line_node->setVisible(false);
            m_fishing_line_node->setAutomaticCulling(irr::scene::EAC_OFF);
        }
    }
}

bool GameWorld::find_fishing_water_target(irr::core::vector3df& out_water_pos, int& out_zone) const {
    const float offsets_deg[9] = {0.0f, 18.0f, -18.0f, 38.0f, -38.0f, 68.0f, -68.0f, 110.0f, -110.0f};
    for (int oi = 0; oi < 9; ++oi) {
        const float yaw = m_model_yaw + offsets_deg[oi] * (PI_F / 180.0f);
        const float dx = std::sin(yaw);
        const float dz = std::cos(yaw);
        for (float d = 4.2f; d <= 14.5f; d += 0.85f) {
            const float tx = m_player_pos.X + dx * d;
            const float tz = m_player_pos.Z + dz * d;
            const float wy = WorldData::get_water_level_at(tx, tz);
            if (wy > -500.0f) {
                const float ty = WorldData::get_terrain_height(tx, tz);
                if (wy - ty > 0.14f) {
                    out_water_pos.set(tx, wy, tz);
                    const int z = WorldData::get_zone_info_by_radius(std::hypot(tx, tz)).level;
                    out_zone = clampi((z <= 0) ? 1 : z, 1, 7);
                    return true;
                }
            }
        }
    }
    return false;
}

void GameWorld::start_fishing() {
    if (m_dead || !m_learned_fishing) return;
    if (m_is_swimming && !m_on_raft) {
        push_toast("Для рыбалки выйдите на берег или встаньте на плот!");
        return;
    }
    if (m_portal_cast_remaining > 0.0f) {
        push_toast("Завершите создание порталов перед рыбалкой!");
        return;
    }
    irr::core::vector3df target_water;
    int zone_lvl = 1;
    if (!find_fishing_water_target(target_water, zone_lvl)) {
        push_toast("Подойдите к озеру или морю, чтобы забросить удочку!");
        return;
    }

    m_model_yaw = std::atan2(target_water.X - m_player_pos.X, target_water.Z - m_player_pos.Z);
    if (m_player_visual) m_player_visual->setRotation(irr::core::vector3df(0.0f, m_model_yaw * (180.0f / PI_F) + 180.0f, 0.0f));
    m_player_vel.X = 0.0f;
    m_player_vel.Z = 0.0f;

    m_auto_fishing_restart_timer = 0.0f;
    m_fishing_zone_level = zone_lvl;
    m_fishing_bobber_pos = target_water;
    m_fishing_cast_start = m_player_pos + irr::core::vector3df(std::sin(m_model_yaw) * 1.1f, 2.2f, std::cos(m_model_yaw) * 1.1f);
    m_fishing_phase = FishingPhase::Casting;
    m_fishing_phase_timer = 0.42f;
    m_fishing_wait_duration = (randf01() < 0.25f)
        ? randf_range(10.0f, 20.0f)
        : randf_range(20.0f, 60.0f);
    m_fishing_bite_remaining = 0.0f;
    m_fishing_splash_timer = 0.0f;

    if (m_player_anim) {
        m_player_anim->setJointMode(irr::scene::EJUOR_CONTROL);
    }
    if (m_audio) m_audio->play_fishing_cast();
    push_toast("Заброс удочки... Ждите поклёвки!");
}

void GameWorld::cancel_fishing(bool with_toast) {
    if (m_fishing_phase == FishingPhase::Idle) return;
    m_fishing_phase = FishingPhase::Idle;
    m_fishing_phase_timer = 0.0f;
    m_fishing_bite_remaining = 0.0f;
    if (m_player_anim) {
        if (auto* staff = m_player_anim->getJointNode("Cleric_Staff")) {
            staff->setScale(irr::core::vector3df(1.0f, 1.0f, 1.0f));
        }
        m_player_anim->setJointMode(irr::scene::EJUOR_NONE);
    }
    if (m_fishing_rod_node) m_fishing_rod_node->setVisible(false);
    if (m_fishing_bobber_node) m_fishing_bobber_node->setVisible(false);
    if (m_fishing_line_node) m_fishing_line_node->setVisible(false);
    if (with_toast) push_toast("Рыбалка прервана");
}

void GameWorld::try_reel_fish() {
    if (m_fishing_phase != FishingPhase::Biting) return;
    const Item fish = LootSystem::make_caught_fish(m_fishing_zone_level);
    if (m_audio) { m_audio->play_fishing_hook(); m_audio->play_fishing_catch(); }
    spawn_pulse_ring(m_fishing_bobber_pos, color_f(0.45f, 0.94f, 1.0f, 0.85f), 2.8f);

    if (add_item_to_inventory(fish)) {
        push_toast("Улов: " + fish.name + " (" + std::to_string(fish.gold_value) + " зол.)!");
        push_log("[Рыбалка] Поймана рыба: " + fish.name + " (цена " + std::to_string(fish.gold_value) + " зол.)", "loot");
    } else {
        spawn_loot_pickup(m_player_pos + irr::core::vector3df(0.6f, 0.0f, 0.6f), 0, {fish});
        push_toast("Улов: " + fish.name + " (сумки полны — упало рядом)!");
    }
    award_xp(15 + m_fishing_zone_level * 10);

    m_fishing_phase = FishingPhase::Reeling;
    m_fishing_phase_timer = 0.42f;
    m_fishing_bite_remaining = 0.0f;
}

void GameWorld::set_minions_raft_state(bool aboard) {
    if (aboard) {
        m_forced_target_enemy_idx = -1;
        m_minion_command_mode = MinionCommandMode::AutoAggro;
        m_selected_minion_id = -1;

        for (auto& u : m_minions) {
            u.vel.set(0.0f, 0.0f, 0.0f);
            u.cached_target_idx = -1;
            u.pending_target_idx = -1;
            u.windup_timer = 0.0f;
            u.attack_anim_timer = 0.0f;
            u.is_swimming = false;
            u.swim_blend = 0.0f;
            u.swim_pitch_deg = 0.0f;
            clear_swim_bone_pose(u.anim_node, u.swim_joint_active);
            if (u.root) u.root->setVisible(false);
        }
        for (auto& enemy : m_enemies) {
            if (enemy.cached_target_kind == 2) {
                enemy.cached_target_kind = 0;
                enemy.cached_target_minion = -1;
            }
        }
        return;
    }

    // Restore the preserved army in formation beside the Necromancer.
    for (size_t i = 0; i < m_minions.size(); ++i) {
        MinionUnit& u = m_minions[i];
        const float ox = std::sin(m_model_yaw) * u.form_local_z + std::cos(m_model_yaw) * u.form_local_x;
        const float oz = std::cos(m_model_yaw) * u.form_local_z - std::sin(m_model_yaw) * u.form_local_x;
        float sx = m_player_pos.X + ox;
        float sz = m_player_pos.Z + oz;

        if (WorldData::get_water_level_at(sx, sz) > -500.0f) {
            bool found_dry = false;
            for (int ring = 0; ring < 8 && !found_dry; ++ring) {
                const float radius = (ring == 0) ? 0.0f : 0.9f + static_cast<float>(ring - 1) * 0.8f;
                for (int step = 0; step < 16; ++step) {
                    const float angle = (static_cast<float>(step) / 16.0f) * TAU_F;
                    const float tx = sx + std::cos(angle) * radius;
                    const float tz = sz + std::sin(angle) * radius;
                    if (std::sqrt(tx * tx + tz * tz) >= ARENA_RADIUS - 2.5f) continue;
                    if (WorldData::get_water_level_at(tx, tz) < -500.0f) {
                        sx = tx;
                        sz = tz;
                        found_dry = true;
                        break;
                    }
                }
            }
        }

        const auto it_ma = m_minion_assets.find(u.unit_type);
        const float restore_y = (it_ma != m_minion_assets.end() && it_ma->second.valid)
            ? compute_swim_root_y(sx, sz, it_ma->second, u.base_scale, u.base_y, 12.0f, 0.72f, 0.0f)
            : effective_ground_y(sx, sz);
        u.pos.set(sx, restore_y, sz);
        u.vel.set(0.0f, 0.0f, 0.0f);
        u.model_yaw = m_model_yaw;
        u.cached_target_idx = -1;
        u.pending_target_idx = -1;
        u.windup_timer = 0.0f;
        u.ai_timer = 0.0f;
        if (u.root) {
            u.root->setPosition(u.pos);
            u.root->setVisible(true);
        }
    }
}

void GameWorld::toggle_raft() {
    if (m_dead) return;
    if (!m_learned_raft) {
        push_toast("Изучите умение «Плот» у Старого Рыболова в Святилище!");
        return;
    }
    if (m_portal_cast_remaining > 0.0f) return;

    if (m_on_raft) {
        m_on_raft = false;
        if (m_raft_node) m_raft_node->setVisible(false);
        set_minions_raft_state(false);
        cancel_fishing(false);
        if (m_audio) m_audio->play_water_splash();
        push_toast("Плот убран");
        return;
    }

    const float cur_wy = WorldData::get_water_level_at(m_player_pos.X, m_player_pos.Z);
    const float cur_ty = WorldData::get_terrain_height(m_player_pos.X, m_player_pos.Z);
    float mount_x = m_player_pos.X;
    float mount_z = m_player_pos.Z;
    float mount_wy = cur_wy;
    bool found_water = (cur_wy > -500.0f && (cur_wy - cur_ty) > 0.08f);

    if (!found_water) {
        const float dists[4] = {2.4f, 4.2f, 5.8f, 7.2f};
        for (int di = 0; di < 4 && !found_water; ++di) {
            for (int ai = 0; ai < 9; ++ai) {
                const float ang = m_model_yaw + static_cast<float>((ai % 2 == 0) ? ai / 2 : -(ai + 1) / 2) * (PI_F / 4.0f);
                const float tx = m_player_pos.X + std::sin(ang) * dists[di];
                const float tz = m_player_pos.Z + std::cos(ang) * dists[di];
                const float wy = WorldData::get_water_level_at(tx, tz);
                if (wy > -500.0f && (wy - WorldData::get_terrain_height(tx, tz)) > 0.14f) {
                    mount_x = tx;
                    mount_z = tz;
                    mount_wy = wy;
                    found_water = true;
                    break;
                }
            }
        }
    }

    if (!found_water) {
        push_toast("Подойдите ближе к воде, чтобы спустить плот!");
        return;
    }

    cancel_fishing(false);
    m_on_raft = true;
    set_minions_raft_state(true);
    m_raft_yaw = m_model_yaw;
    m_raft_pos.set(mount_x, mount_wy + 0.06f, mount_z);
    m_player_pos.set(mount_x, mount_wy + 0.21f, mount_z);
    m_player_vel.set(0.0f, 0.0f, 0.0f);
    m_on_floor = true;
    m_is_swimming = false;
    if (m_player_root) m_player_root->setPosition(m_player_pos);
    if (m_raft_node) {
        m_raft_node->setPosition(m_raft_pos);
        m_raft_node->setRotation(irr::core::vector3df(0.0f, m_raft_yaw * (180.0f / PI_F), 0.0f));
        m_raft_node->setVisible(true);
    }
    if (m_audio) m_audio->play_water_splash();
    spawn_pulse_ring(irr::core::vector3df(mount_x, mount_wy + 0.05f, mount_z), color_f(0.55f, 0.90f, 1.0f, 0.72f), 2.8f);
    push_toast("Плот спущен на воду!");
}

void GameWorld::update_fishing(float delta) {
    if (m_fishing_phase == FishingPhase::Idle) {
        if (m_auto_fishing_enabled && m_auto_fishing_restart_timer > 0.0f) {
            m_auto_fishing_restart_timer = std::max(0.0f, m_auto_fishing_restart_timer - delta);
            if (m_auto_fishing_restart_timer <= 0.0f) start_fishing();
        }
        return;
    }

    if (m_fishing_phase == FishingPhase::Biting && m_auto_fishing_enabled) {
        try_reel_fish();
        return;
    }

    if (m_fishing_phase == FishingPhase::Casting) {
        m_fishing_phase_timer -= delta;
        if (m_fishing_phase_timer <= 0.0f) {
            m_fishing_phase = FishingPhase::Waiting;
            m_fishing_phase_timer = m_fishing_wait_duration;
            if (m_audio) m_audio->play_water_splash();
            spawn_pulse_ring(m_fishing_bobber_pos, color_f(0.62f, 0.92f, 1.0f, 0.65f), 2.1f);
        }
    } else if (m_fishing_phase == FishingPhase::Waiting) {
        m_fishing_phase_timer -= delta;
        if (m_fishing_phase_timer <= 0.0f) {
            m_fishing_phase = FishingPhase::Biting;
            m_fishing_bite_remaining = 3.2f;
            m_fishing_splash_timer = 0.0f;
            if (m_audio) m_audio->play_fishing_bite();
            spawn_pulse_ring(m_fishing_bobber_pos, color_f(0.98f, 0.84f, 0.24f, 0.88f), 2.5f);
            push_toast(m_auto_fishing_enabled
                ? "КЛЮЁТ! Автоматическая подсечка..."
                : "КЛЮЁТ! Нажмите кнопку Удочки!");
        }
    } else if (m_fishing_phase == FishingPhase::Biting) {
        m_fishing_bite_remaining -= delta;
        m_fishing_splash_timer -= delta;
        if (m_fishing_splash_timer <= 0.0f) {
            m_fishing_splash_timer = 0.42f;
            spawn_pulse_ring(m_fishing_bobber_pos, color_f(0.75f, 0.95f, 1.0f, 0.72f), 1.8f);
        }
        if (m_fishing_bite_remaining <= 0.0f) {
            if (m_audio) m_audio->play_fishing_lost();
            if (m_auto_fishing_enabled) {
                push_toast("Рыба сорвалась — повторный заброс...");
                cancel_fishing(false);
                m_auto_fishing_restart_timer = 0.75f;
            } else {
                push_toast("Рыба сорвалась...");
                cancel_fishing(false);
            }
        }
    } else if (m_fishing_phase == FishingPhase::Reeling) {
        m_fishing_phase_timer -= delta;
        if (m_fishing_phase_timer <= 0.0f) {
            const bool repeat_auto_cast = m_auto_fishing_enabled;
            if (m_audio) m_audio->play_fishing_reel();
            cancel_fishing(false);
            if (repeat_auto_cast) m_auto_fishing_restart_timer = 0.40f;
        }
    }
}

void GameWorld::update_fishing_line_geometry(const irr::core::vector3df& rod_tip, const irr::core::vector3df& bobber_top) {
    if (!m_fishing_line_buf || !m_fishing_line_mesh || !m_fishing_line_node) return;
    const int segs = 16;
    const irr::core::vector3df cam_pos = m_camera ? m_camera->getAbsolutePosition() : (m_player_pos + irr::core::vector3df(0.0f, 6.0f, -8.0f));
    irr::core::vector3df line_dir = bobber_top - rod_tip;
    if (line_dir.getLengthSQ() < 0.0001f) line_dir.set(0.0f, -1.0f, 0.0f);
    line_dir.normalize();

    const irr::core::vector3df mid = (rod_tip + bobber_top) * 0.5f;
    irr::core::vector3df to_cam = cam_pos - mid;
    if (to_cam.getLengthSQ() < 0.0001f) to_cam.set(0.0f, 0.0f, -1.0f);
    to_cam.normalize();

    irr::core::vector3df side = line_dir.crossProduct(to_cam);
    if (side.getLengthSQ() < 0.0001f) side.set(1.0f, 0.0f, 0.0f);
    side.normalize();
    const irr::core::vector3df half_w = side * 0.011f;

    const float dist = rod_tip.getDistanceFrom(bobber_top);
    const float sag = (m_fishing_phase == FishingPhase::Waiting)
        ? clampf(dist * 0.11f, 0.20f, 0.95f)
        : ((m_fishing_phase == FishingPhase::Biting) ? clampf(dist * 0.045f, 0.08f, 0.45f) : 0.06f);

    for (int i = 0; i <= segs; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(segs);
        irr::core::vector3df p = rod_tip + (bobber_top - rod_tip) * t;
        p.Y -= std::sin(t * PI_F) * sag;
        m_fishing_line_buf->Vertices[static_cast<irr::u32>(i * 2 + 0)].Pos = p - half_w;
        m_fishing_line_buf->Vertices[static_cast<irr::u32>(i * 2 + 1)].Pos = p + half_w;
    }
    m_fishing_line_buf->recalculateBoundingBox();
    m_fishing_line_buf->setDirty(irr::scene::EBT_VERTEX);
    m_fishing_line_mesh->recalculateBoundingBox();
}

void GameWorld::update_fishing_visuals() {
    if (m_fishing_phase == FishingPhase::Idle || !m_player_anim) {
        if (m_fishing_rod_node && m_fishing_rod_node->isVisible()) m_fishing_rod_node->setVisible(false);
        if (m_fishing_bobber_node && m_fishing_bobber_node->isVisible()) m_fishing_bobber_node->setVisible(false);
        if (m_fishing_line_node && m_fishing_line_node->isVisible()) m_fishing_line_node->setVisible(false);
        return;
    }

    m_player_anim->setJointMode(irr::scene::EJUOR_CONTROL);
    m_player_anim->animateJoints(false);
    if (auto* staff = m_player_anim->getJointNode("Cleric_Staff")) {
        staff->setScale(irr::core::vector3df(0.0001f, 0.0001f, 0.0001f));
    }

    if (m_player_root) m_player_root->updateAbsolutePosition();
    if (m_player_visual) m_player_visual->updateAbsolutePosition();
    m_player_anim->updateAbsolutePosition();
    if (auto* root_j = m_player_anim->getJointNode("Root")) {
        root_j->updateAbsolutePositionOfAllChildren();
    }

    const float t_elapsed = static_cast<float>(m_elapsed_sec);
    float arm_swing_deg = 0.0f;
    float rod_pitch_deg = 36.0f;
    if (m_fishing_phase == FishingPhase::Casting) {
        const float k = clampf(1.0f - m_fishing_phase_timer / 0.42f, 0.0f, 1.0f);
        arm_swing_deg = lerpf(-22.0f, 24.0f, k);
        rod_pitch_deg = lerpf(66.0f, 24.0f, k);
    } else if (m_fishing_phase == FishingPhase::Waiting) {
        arm_swing_deg = std::sin(t_elapsed * 2.1f) * 2.0f;
        rod_pitch_deg = 36.0f + std::sin(t_elapsed * 2.1f) * 1.6f;
    } else if (m_fishing_phase == FishingPhase::Biting) {
        const float tug = std::fabs(std::sin(t_elapsed * 16.0f));
        arm_swing_deg = 10.0f * tug;
        rod_pitch_deg = 33.0f - 11.0f * tug;
    } else if (m_fishing_phase == FishingPhase::Reeling) {
        const float k = clampf(1.0f - m_fishing_phase_timer / 0.42f, 0.0f, 1.0f);
        arm_swing_deg = lerpf(6.0f, -24.0f, k);
        rod_pitch_deg = lerpf(34.0f, 64.0f, k);
    }

    const irr::core::vector3df player_right(std::cos(m_model_yaw), 0.0f, -std::sin(m_model_yaw));
    auto* upper = m_player_anim->getJointNode("UpperArm.R");
    auto* lower = m_player_anim->getJointNode("LowerArm.R");
    auto* fist = m_player_anim->getJointNode("Fist.R");
    auto* weapon = m_player_anim->getJointNode("Weapon.R");

    if (upper) {
        rotate_bone_around_world_axis(upper, player_right, -34.0f + arm_swing_deg * 0.45f);
        upper->updateAbsolutePositionOfAllChildren();
    }
    if (lower) {
        rotate_bone_around_world_axis(lower, player_right, -48.0f + arm_swing_deg * 0.55f);
        lower->updateAbsolutePositionOfAllChildren();
    }
    if (fist) {
        rotate_bone_around_world_axis(fist, player_right, -12.0f + arm_swing_deg * 0.20f);
        fist->updateAbsolutePositionOfAllChildren();
    }

    irr::core::vector3df hand_pos = m_player_pos + irr::core::vector3df(std::cos(m_model_yaw) * 0.42f, 1.18f, -std::sin(m_model_yaw) * 0.42f);
    if (weapon) hand_pos = weapon->getAbsolutePosition();
    else if (fist) hand_pos = fist->getAbsolutePosition();

    const float dx = m_fishing_bobber_pos.X - hand_pos.X;
    const float dz = m_fishing_bobber_pos.Z - hand_pos.Z;
    const float yaw_rad = std::atan2(dx, dz);
    const float yaw_deg = yaw_rad * (180.0f / PI_F);
    const float pitch_rad = rod_pitch_deg * (PI_F / 180.0f);

    if (m_fishing_rod_node) {
        m_fishing_rod_node->setPosition(hand_pos);
        m_fishing_rod_node->setRotation(irr::core::vector3df(-rod_pitch_deg, yaw_deg, 0.0f));
        m_fishing_rod_node->setVisible(true);
    }

    const irr::core::vector3df rod_dir(
        std::cos(pitch_rad) * std::sin(yaw_rad),
        std::sin(pitch_rad),
        std::cos(pitch_rad) * std::cos(yaw_rad)
    );
    const irr::core::vector3df rod_tip = hand_pos + rod_dir * 2.10f;

    irr::core::vector3df cur_bobber = m_fishing_bobber_pos;
    if (m_fishing_phase == FishingPhase::Casting) {
        const float k = clampf(1.0f - m_fishing_phase_timer / 0.42f, 0.0f, 1.0f);
        cur_bobber = rod_tip + (m_fishing_bobber_pos - rod_tip) * k;
        cur_bobber.Y += std::sin(k * PI_F) * 1.45f;
    } else if (m_fishing_phase == FishingPhase::Waiting) {
        cur_bobber.Y += std::sin(t_elapsed * 3.4f) * 0.032f;
    } else if (m_fishing_phase == FishingPhase::Biting) {
        cur_bobber.Y -= 0.05f + std::fabs(std::sin(t_elapsed * 18.0f)) * 0.14f;
        cur_bobber.X += std::sin(t_elapsed * 23.0f) * 0.06f;
        cur_bobber.Z += std::cos(t_elapsed * 19.0f) * 0.06f;
    } else if (m_fishing_phase == FishingPhase::Reeling) {
        const float k = clampf(1.0f - m_fishing_phase_timer / 0.42f, 0.0f, 1.0f);
        cur_bobber = m_fishing_bobber_pos + (rod_tip + irr::core::vector3df(0.0f, -0.45f, 0.0f) - m_fishing_bobber_pos) * k;
    }

    if (m_fishing_bobber_node) {
        m_fishing_bobber_node->setPosition(cur_bobber);
        m_fishing_bobber_node->setRotation(irr::core::vector3df(
            (m_fishing_phase == FishingPhase::Biting) ? std::sin(t_elapsed * 16.0f) * 16.0f : 0.0f,
            yaw_deg,
            0.0f
        ));
        m_fishing_bobber_node->setVisible(true);
    }

    if (m_fishing_line_node) {
        update_fishing_line_geometry(rod_tip, cur_bobber + irr::core::vector3df(0.0f, 0.16f, 0.0f));
        m_fishing_line_node->setVisible(true);
    }
}

} // namespace necro
