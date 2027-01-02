#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace necro {

enum class SfxWave {
    Sine = 0,
    Triangle = 1,
    Saw = 2,
    SoftSquare = 3
};

// Звуки передвижения; порядок совпадает с Sample начиная со StepGrass.
enum class MoveSfx { StepGrass, StepStone, Swim, Hoof, Gallop, Paw, Wing, BoneWings, Jump, Land, LionRoar };

// Непрерывные слои окружения; порядок совпадает с Sample начиная с AmbWind.
enum class Ambient { Wind, Shore, Birds, Drone, Sanctuary, Portal, Heartbeat, Count };

// Некромант и интерфейс; порядок совпадает с Sample начиная с Click.
enum class UiSfx { Click, Open, Close, Coins, Loot, Equip, Unequip, Drink, Scroll, Discard, Anvil,
                   LevelUp, Talent, QuestAccept, QuestReady, QuestDone, Hurt, Death, MountCall };

// Голоса врагов; порядок совпадает с Sample начиная с VoiceSmall.
enum class EnemyVoice { Small, Wet, Grunt, Beast, Demon };

class AudioSystem {
public:
    AudioSystem();
    ~AudioSystem();

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    void init();
    void shutdown();
    void update(float delta);

    void set_music_volume(float v);
    void set_sfx_volume(float v);
    void set_muted(bool muted);
    void set_soft_filter(bool enabled);
    bool is_soft_filter() const { return m_soft_filter.load(); }
    bool choose_music_file();
    const std::string& get_music_file_name() const { return m_music_file_name; }
    void set_custom_sound(const std::string& event_id, const std::string& path);
    std::string get_custom_sound_path(const std::string& event_id) const;
    bool play_custom_sound(const std::string& event_id);

    // Полный список встроенных звуковых эффектов (для окна «Настройки -> Звук»).
    struct SfxMeta {
        const char* id;
        const char* title;
        const char* desc;
        int category; // 0=бой и магия, 1=окружение, 2=движение, 3=рыбалка, 4=интерфейс и мир
    };
    static int get_sfx_count();
    static const SfxMeta& get_sfx_meta(int index);
    float get_sfx_item_volume(int index) const;
    void set_sfx_item_volume(int index, float v, bool save_now = false);
    bool is_sfx_item_muted(int index) const;
    void set_sfx_item_muted(int index, bool muted);
    std::string get_sfx_replacement_path(int index) const;
    std::string get_sfx_replacement_name(int index) const;
    bool set_sfx_replacement(int index, const std::string& path);
    bool choose_sfx_replacement(int index);
    void reset_sfx_item(int index);
    void reset_all_sfx_items();
    bool preview_sfx(int index);
    void load_sound_settings(const std::string& filename = "sound_settings.ini");
    void save_sound_settings(const std::string& filename = "sound_settings.ini") const;
    static bool load_wav_mono_pcm(const std::string& path, std::vector<int16_t>& out_pcm, int target_rate = 22050);

    float get_music_volume() const { return m_music_volume.load(); }
    float get_sfx_volume() const { return m_sfx_volume.load(); }
    bool is_muted() const { return m_muted.load(); }

    void play_tone(float f0, float f1, float dur, float amp = 0.22f);
    void play_ui_click();
    void play_cast();
    void play_skull_cast();
    void play_skull_impact(bool is_crit);
    void play_bone_blast();
    void play_curse_cast();
    void play_corpse_explosion();
    void play_death_grip();
    void play_blood_frenzy();
    void play_dark_heal();
    void play_bone_shield();
    void play_staff_hit(bool is_crit);
    void play_bolt_shot();
    void play_minion_hit(bool ranged);
    void play_enemy_attack(EnemyVoice voice, bool boss);
    void play_enemy_hit(EnemyVoice voice, bool boss);
    void play_enemy_death(EnemyVoice voice, bool boss);
    void play_summon();
    void play_loot();
    void play_level_up();
    void play_fishing_cast();
    void play_water_splash();
    void play_fishing_bite();
    void play_fishing_hook();
    void play_fishing_reel();
    void play_fishing_catch();
    void play_raft_move();
    void play_fishing_lost();
    void play_movement(MoveSfx sfx, float gain = 1.0f);
    void set_ambient(Ambient layer, float level) { m_amb_target[static_cast<int>(layer)].store(level); }
    void play_ui(UiSfx sfx) { play_sample(static_cast<Sample>(Click + static_cast<int>(sfx))); }
    void play_portal_arrival() { play_sample(PortalOut); }
    // Непрерывный плеск плота, пока он плывёт.
    void set_raft_moving(bool moving) { m_raft_moving.store(moving); }

private:
    struct SfxVoice {
        float f0 = 440.0f;
        float f1 = 440.0f;
        float dur = 0.1f;
        float amp = 0.2f;
        float t = 0.0f;
        float phase = 0.0f;
        float delay = 0.0f;
        float pitch_curve = 1.0f;
        float env_decay = 1.5f;
        SfxWave wave = SfxWave::Sine;
        float harm2 = 0.0f;
        float noise_mix = 0.0f;
        float lp_alpha = 0.35f;
        float lp_state = 0.0f;
        float pan = 0.0f;
    };

    void push_voice(const SfxVoice& v);
    void synthesize_frames(int16_t* stereo_pcm, int num_frames);
    void apply_music_volume();

    std::atomic<float> m_music_volume{0.45f};
    std::atomic<float> m_sfx_volume{0.70f};
    std::atomic<bool> m_muted{false};
    std::atomic<bool> m_soft_filter{true};

    std::string m_music_file_name = "Тема некроманта";
    std::unordered_map<std::string, std::string> m_custom_sounds;
    std::unordered_map<std::string, std::string> m_custom_sound_aliases;
    int m_next_custom_sound_alias = 0;

    // Встроенная фоновая тема (assets/audio/music_necro.wav), стерео 22050 Гц.
    std::vector<int16_t> m_music_pcm;
    size_t m_music_pos = 0;
    float m_music_fade = 0.0f;
    std::atomic<bool> m_music_started{false};   // после загрузки игры, чтобы не заикалась
    std::atomic<bool> m_user_music{false};      // выбран свой файл — встроенная молчит

    // Готовые эффекты из assets/audio/sfx (моно, создаёт tools/gen_sfx.py).
    enum Sample { FishCast, FishPlop, FishBite, FishPull, FishCatch, FishLost, RaftLoop,
                  StepGrass, StepStone, Swim, Hoof, Gallop, Paw, Wing, BoneWings, Jump, Land, LionRoar,
                  AmbWind, AmbShore, AmbBirds, AmbDrone, AmbSanctuary, AmbPortal, AmbHeartbeat, PortalOut,
                  Click, Open, Close, Coins, Loot, Equip, Unequip, Drink, Scroll, Discard, Anvil,
                  LevelUp, Talent, QuestAccept, QuestReady, QuestDone, Hurt, Death, MountCall,
                  StaffHit, BoltShot, MinionHit, MinionMagic, EnemyHit, Swing, Crit, SkullCast, SkullImpact, BoneBlast, Curse, CorpseBoom, DeathGrip, BloodFrenzy, DarkHeal, BoneShield, Summon, VoiceSmall, VoiceWet, VoiceGrunt, VoiceBeast, VoiceDemon, BodyFall, BossDeath, SampleCount };
    const std::vector<int16_t>& active_pcm(int id) const; // вызывается под m_sfx_mutex
    void play_sample(Sample id, float gain = 1.0f, float rate = 1.0f, bool is_preview = false);
    float random01();
    float vary() { return 0.92f + 0.16f * random01(); }   // разброс высоты
    std::vector<int16_t> m_samples[SampleCount];
    std::vector<int16_t> m_custom_pcm[SampleCount];
    std::string m_sfx_custom_path[SampleCount];
    std::atomic<float> m_sfx_item_vol[SampleCount]{};
    std::atomic<bool> m_sfx_item_muted[SampleCount]{};
    struct SampleVoice { Sample id; float pos; float gain; float rate; bool is_preview; };
    std::vector<SampleVoice> m_sample_voices;
    std::atomic<bool> m_raft_moving{false};
    uint32_t m_noise_rng_main = 0x2468ACEu;
    float m_raft_fade = 0.0f;
    size_t m_raft_pos = 0;

    // Мягкий двухступенчатый фильтр нижних частот для шины эффектов (сглаживает резь и звон).
    float m_sfx_lp1_l = 0.0f;
    float m_sfx_lp1_r = 0.0f;
    float m_sfx_lp2_l = 0.0f;
    float m_sfx_lp2_r = 0.0f;

    std::atomic<float> m_amb_target[static_cast<int>(Ambient::Count)]{};
    float m_amb_level[static_cast<int>(Ambient::Count)] = {};
    size_t m_amb_pos[static_cast<int>(Ambient::Count)] = {};

    mutable std::mutex m_sfx_mutex;
    std::vector<SfxVoice> m_active_sfx;
    uint32_t m_noise_rng = 0x13579BDFu;
    int m_hit_variation = 0;

    struct PlatformState;
    PlatformState* m_platform = nullptr;
};

} // namespace necro
