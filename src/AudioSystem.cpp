#include "AudioSystem.hpp"
#include "Common.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iomanip>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <mmsystem.h>
#endif

namespace necro {

namespace {
constexpr int AUDIO_SAMPLE_RATE = 22050;
constexpr int AUDIO_BUF_FRAMES = 1024;
constexpr int AUDIO_NUM_BUFS = 4;

std::wstring custom_sound_path_to_wide(const std::string& value) {
#ifdef _WIN32
    if (value.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    if (count <= 1) return std::wstring(value.begin(), value.end());
    std::wstring out(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, out.data(), count);
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return out;
#else
    return std::wstring(value.begin(), value.end());
#endif
}

float sample_wave(SfxWave w, float p) {
    const float fp = p - std::floor(p);
    switch (w) {
        case SfxWave::Triangle:
            return 1.0f - 4.0f * std::fabs(fp - 0.5f);
        case SfxWave::Saw:
            return 2.0f * fp - 1.0f;
        case SfxWave::SoftSquare:
            return std::tanh(2.4f * std::sin(fp * TAU_F));
        case SfxWave::Sine:
        default:
            return std::sin(fp * TAU_F);
    }
}
const char* extract_file_name_utf8(const std::string& path) {
    const size_t p1 = path.find_last_of("/\\");
    return (p1 == std::string::npos) ? path.c_str() : path.c_str() + p1 + 1;
}

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

int32_t read_i24_le(const uint8_t* p) {
    int32_t v = static_cast<int32_t>(p[0]) |
                (static_cast<int32_t>(p[1]) << 8) |
                (static_cast<int32_t>(p[2]) << 16);
    if (v & 0x800000) v |= ~0xFFFFFF;
    return v;
}

// Порядок строго соответствует enum AudioSystem::Sample (69 эффектов).
// category: 0=бой и магия, 1=окружение, 2=движение, 3=рыбалка, 4=интерфейс и мир
const AudioSystem::SfxMeta kSfxMeta[] = {
    // Рыбалка и плот (7)
    {"fish_cast",     "Заброс удочки",          "Свист лески при забросе поплавка в воду во время рыбалки.", 3},
    {"fish_plop",     "Всплеск поплавка",       "Звук падения поплавка или брызги воды при соприкосновении с озером.", 3},
    {"fish_bite",     "Поклёвка",               "Сигнал, когда рыба начинает клевать — пора нажимать подсечку.", 3},
    {"fish_pull",     "Вытягивание рыбы",       "Звук катушки и натяжения лески при выуживании рыбы (довольно резкий).", 3},
    {"fish_catch",    "Улов пойман",            "Короткая радостная мелодия, когда рыба успешно поймана.", 3},
    {"fish_lost",     "Срыв рыбы",              "Звук обрыва или ухода рыбы, если не успели подсечь вовремя.", 3},
    {"raft_loop",     "Плеск плота (фон)",      "Повторяющийся звук гребли и плеска воды, пока плот плывёт.", 3},

    // Передвижение и маунты (11)
    {"step_grass",    "Шаги по траве",          "Мягкий шорох шагов некроманта при ходьбе и беге по траве.", 2},
    {"step_stone",    "Шаги по камню",          "Цокот шагов по каменной мостовой безопасной зоны и постройкам.", 2},
    {"swim",          "Плавание",               "Гребки и всплески воды, когда персонаж плывёт в водоёме.", 2},
    {"hoof",          "Шаг коня (копыта)",      "Удар копыт о землю при шаге верхом на лошади.", 2},
    {"gallop",        "Галоп коня",             "Быстрый топот копыт при ускоренном беге (галопе) на маунте.", 2},
    {"paw",           "Шаг льва (лапы)",        "Глухой звук мягких шагов крылатого льва по земле.", 2},
    {"wing",          "Взмах крыльев",          "Шум перьев при взмахе крыльев верхового крылатого льва.", 2},
    {"bone_wings",    "Костяные крылья",        "Шелест и щелчок при взмахе костяных крыльев нежити.", 2},
    {"jump",          "Прыжок",                 "Короткий рывок воздуха, когда персонаж или маунт прыгает.", 2},
    {"land",          "Приземление",            "Удар о землю после прыжка или падения с высоты.", 2},
    {"lion_roar",     "Рёв крылатого льва",     "Громкий рык маунта при призыве или прыжке на льве.", 2},

    // Окружение и портал (8)
    {"amb_wind",      "Ветер (фон)",            "Непрерывный фоновый шум ветра на открытых локациях мира.", 1},
    {"amb_shore",     "Шум берега (фон)",       "Мягкий фоновый прибой и плеск воды рядом с рекой и озером.", 1},
    {"amb_birds",     "Птицы (фон)",            "Фоновое пение птиц днём. Содержит высокие частоты — можно приглушить.", 1},
    {"amb_drone",     "Гул тёмных земель (фон)","Низкий мрачный фоновый гул за пределами безопасной зоны.", 1},
    {"amb_sanctuary", "Атмосфера святилища",    "Спокойный фоновый звук внутри защищённой зоны поселения.", 1},
    {"amb_portal",    "Гул портала (фон)",      "Мистическое вибрирующее звучание рядом с порталами.", 1},
    {"amb_heartbeat", "Сердцебиение (фон)",     "Глухие удары сердца при критически низком здоровье героя.", 1},
    {"portal_out",    "Выход из портала",       "Магический хлопок и эхо при телепортации в святилище или зону.", 1},

    // Интерфейс и персонаж (19)
    {"ui_click",      "Клик по кнопке",         "Короткий щелчок при нажатии кнопок и вкладок интерфейса.", 4},
    {"ui_open",       "Открытие окна",          "Звук открытия инвентаря, карты, талантов или книги умений.", 4},
    {"ui_close",      "Закрытие окна",          "Тихий звук закрытия любого игрового окна.", 4},
    {"coins",         "Звон монет",             "Звон золота при продаже, покупке и получении награды (высокие частоты!).", 4},
    {"loot",          "Подбор добычи",          "Сигнал при сборе трофеев и предметов с поверженных врагов.", 4},
    {"equip",         "Надеть предмет",         "Звук надевания брони, оружия или аксессуара в слот персонажа.", 4},
    {"unequip",       "Снять предмет",          "Звук снятия экипировки обратно в сумку.", 4},
    {"drink",         "Зелье (питьё)",          "Звук использования лечебного или защитного эликсира.", 4},
    {"scroll",        "Свиток",                 "Шорох пергамента и лёгкий звон при применении свитка.", 4},
    {"discard",       "Выбросить предмет",      "Глухой звук при выбрасывании или удалении предмета из сумки.", 4},
    {"anvil",         "Наковальня (улучшение)", "Удар молота по металлу при улучшении снаряжения у кузнеца.", 4},
    {"level_up",      "Новый уровень",          "Торжественный аккорд при повышении уровня некроманта.", 4},
    {"talent",        "Изучение таланта",       "Короткий мистический перезвон при прокачке таланта.", 4},
    {"quest_accept",  "Принятие квеста",        "Сигнал, когда вы берёте новое задание у хранителя квестов.", 4},
    {"quest_ready",   "Квест выполнен",         "Оповещение, когда все цели задания достигнуты и можно сдать.", 4},
    {"quest_done",    "Награда за квест",       "Финальный аккорд после сдачи выполненного задания.", 4},
    {"hurt",          "Получение урона",        "Короткий звук боли, когда враг попадает по некроманту.", 4},
    {"death",         "Гибель персонажа",       "Мрачный звук смерти некроманта при падении здоровья до нуля.", 4},
    {"mount_call",    "Призыв маунта",          "Свист и магический сигнал при посадке на коня или льва.", 4},

    // Бой, заклинания и голоса врагов (24)
    {"staff_hit",     "Удар посохом",           "Звук ближней атаки посохом некроманта по цели.", 0},
    {"bolt_shot",     "Выстрел сгустком",       "Резкий запуск магического снаряда в бою.", 0},
    {"minion_hit",    "Удар миньона",           "Звук атаки скелета-воина, танка или всадника в ближнем бою.", 0},
    {"minion_magic",  "Магия миньона",          "Магический выстрел скелета-мага (довольно высокий тон).", 0},
    {"enemy_hit",     "Попадание по врагу",     "Глухой удар при нанесении урона любому противнику.", 0},
    {"swing",         "Замах врага",            "Короткий свист оружия или лапы врага во время атаки.", 0},
    {"crit",          "Критическое попадание",  "Усиленный яркий звон при нанесении критического урона.", 0},
    {"skull_cast",    "Запуск черепа",          "Заклинание выстрела синего черепа некроманта.", 0},
    {"skull_impact",  "Удар черепа",            "Взрыв синего черепа при столкновении с противником.", 0},
    {"bone_blast",    "Костяной взрыв",         "Основное ударное заклинание костяной волны некроманта.", 0},
    {"curse",         "Проклятие слабости",     "Тёмный нисходящий звук наложения дебаффа на врагов.", 0},
    {"corpse_boom",   "Взрыв трупа",            "Мощный хлопок при подрыве павшего врага заклинанием.", 0},
    {"death_grip",    "Хватка смерти",          "Тяжёлый лязг и рывок при притягивании врага к себе.", 0},
    {"blood_frenzy",  "Кровавое неистовство",   "Рёв ярости при усилении армии миньонов.", 0},
    {"dark_heal",     "Тёмное исцеление",       "Мягкий восстанавливающий перелив при лечении себя и армии.", 0},
    {"bone_shield",   "Костяной щит",           "Треск костяных пластин при активации защитного барьера.", 0},
    {"summon",        "Призыв скелета",         "Мрачный звук появления миньона-скелета из-под земли.", 0},
    {"voice_small",   "Голос: мелкий враг",     "Писк или вскрик мелких существ (кролик, лягушка, птица).", 0},
    {"voice_wet",     "Голос: слизь/рыба",      "Влажное бульканье водных и болотных противников.", 0},
    {"voice_grunt",   "Голос: воин/орк",        "Грубое рычание и клич гуманоидов, орков и гоблинов.", 0},
    {"voice_beast",   "Голос: зверь/динозавр",  "Тяжёлый звериный рык крупных монстров и ящеров.", 0},
    {"voice_demon",   "Голос: демон",           "Глубокий искажённый голос демонов и нежити-боссов.", 0},
    {"body_fall",     "Падение тела",           "Глухой звук падения обычного поверженного противника.", 0},
    {"boss_death",    "Гибель босса",           "Длинный мощный грохот при победе над боссом.", 0}
};

constexpr int kSfxMetaCount = static_cast<int>(sizeof(kSfxMeta) / sizeof(kSfxMeta[0]));
} // namespace

struct AudioSystem::PlatformState {
#ifdef _WIN32
    HWAVEOUT h_wave = nullptr;
    WAVEHDR headers[AUDIO_NUM_BUFS]{};
    int16_t buffers[AUDIO_NUM_BUFS][AUDIO_BUF_FRAMES * 2]{};
    bool active = false;
#else
    int dummy = 0;
#endif
};

AudioSystem::AudioSystem() {
    for (int i = 0; i < SampleCount; ++i) {
        m_sfx_item_vol[i].store(1.0f);
        m_sfx_item_muted[i].store(false);
    }
}

AudioSystem::~AudioSystem() {
    shutdown();
}

int AudioSystem::get_sfx_count() {
    static_assert(kSfxMetaCount == SampleCount, "kSfxMeta must match SampleCount");
    return SampleCount;
}

const AudioSystem::SfxMeta& AudioSystem::get_sfx_meta(int index) {
    const int safe = clampi(index, 0, SampleCount - 1);
    return kSfxMeta[safe];
}

bool AudioSystem::load_wav_mono_pcm(const std::string& path, std::vector<int16_t>& out_pcm, int target_rate) {
    out_pcm.clear();
    if (path.empty() || target_rate <= 0) return false;
#ifdef _WIN32
    const std::wstring wpath = custom_sound_path_to_wide(path);
    FILE* fp = _wfopen(wpath.c_str(), L"rb");
#else
    FILE* fp = std::fopen(path.c_str(), "rb");
#endif
    if (!fp) return false;
    if (std::fseek(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    const long fsize_long = std::ftell(fp);
    if (fsize_long < 16 || fsize_long > 64L * 1024L * 1024L) {
        std::fclose(fp);
        return false;
    }
    std::fseek(fp, 0, SEEK_SET);
    std::vector<uint8_t> data(static_cast<size_t>(fsize_long));
    const size_t read_bytes = std::fread(data.data(), 1, data.size(), fp);
    std::fclose(fp);
    if (read_bytes != data.size()) return false;
    if (std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0) return false;

    uint16_t audio_fmt = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    const uint8_t* pcm_ptr = nullptr;
    uint32_t pcm_size = 0;

    size_t pos = 12;
    while (pos + 8 <= data.size()) {
        const uint8_t* ch = data.data() + pos;
        const uint32_t ch_size = read_u32_le(ch + 4);
        pos += 8;
        if (pos + ch_size > data.size()) break;
        if (std::memcmp(ch, "fmt ", 4) == 0 && ch_size >= 16) {
            audio_fmt = read_u16_le(data.data() + pos);
            channels = read_u16_le(data.data() + pos + 2);
            sample_rate = read_u32_le(data.data() + pos + 4);
            bits_per_sample = read_u16_le(data.data() + pos + 14);
        } else if (std::memcmp(ch, "data", 4) == 0) {
            pcm_ptr = data.data() + pos;
            pcm_size = ch_size;
        }
        pos += ch_size + (ch_size & 1u);
    }

    if (!pcm_ptr || pcm_size == 0 || channels == 0 || sample_rate < 4000 || sample_rate > 192000) return false;
    const bool is_pcm = (audio_fmt == 1);
    const bool is_float = (audio_fmt == 3 && bits_per_sample == 32);
    if (!is_pcm && !is_float) return false;
    const int bytes_per_sample = static_cast<int>(bits_per_sample / 8);
    if (bytes_per_sample != 1 && bytes_per_sample != 2 && bytes_per_sample != 3 && bytes_per_sample != 4) return false;

    const size_t frame_bytes = static_cast<size_t>(channels) * static_cast<size_t>(bytes_per_sample);
    if (frame_bytes == 0) return false;
    const size_t src_frames = pcm_size / frame_bytes;
    if (src_frames == 0) return false;

    const size_t max_src_frames = static_cast<size_t>(sample_rate) * 60u; // не длиннее 60 сек
    const size_t used_frames = std::min(src_frames, max_src_frames);
    std::vector<float> mono(used_frames, 0.0f);
    for (size_t f = 0; f < used_frames; ++f) {
        float sum = 0.0f;
        const uint8_t* frame = pcm_ptr + f * frame_bytes;
        for (uint16_t c = 0; c < channels; ++c) {
            const uint8_t* sp = frame + static_cast<size_t>(c) * static_cast<size_t>(bytes_per_sample);
            float val = 0.0f;
            if (is_float) {
                std::memcpy(&val, sp, 4);
                if (!std::isfinite(val)) val = 0.0f;
            } else if (bytes_per_sample == 1) {
                val = (static_cast<float>(sp[0]) - 128.0f) / 128.0f;
            } else if (bytes_per_sample == 2) {
                const int16_t s = static_cast<int16_t>(read_u16_le(sp));
                val = static_cast<float>(s) / 32768.0f;
            } else if (bytes_per_sample == 3) {
                val = static_cast<float>(read_i24_le(sp)) / 8388608.0f;
            } else {
                const int32_t s = static_cast<int32_t>(read_u32_le(sp));
                val = static_cast<float>(s) / 2147483648.0f;
            }
            sum += val;
        }
        mono[f] = clampf(sum / static_cast<float>(channels), -1.0f, 1.0f);
    }

    const double ratio = static_cast<double>(sample_rate) / static_cast<double>(target_rate);
    const size_t dst_frames = std::max<size_t>(1, static_cast<size_t>(std::llround(static_cast<double>(used_frames) / ratio)));
    out_pcm.resize(dst_frames);
    for (size_t i = 0; i < dst_frames; ++i) {
        const double src_pos = static_cast<double>(i) * ratio;
        const size_t i0 = std::min(static_cast<size_t>(src_pos), used_frames - 1);
        const size_t i1 = std::min(i0 + 1, used_frames - 1);
        const float frac = static_cast<float>(src_pos - static_cast<double>(i0));
        const float s = lerpf(mono[i0], mono[i1], frac);
        out_pcm[i] = static_cast<int16_t>(clampf(s, -0.99f, 0.99f) * 32760.0f);
    }
    return true;
}

void AudioSystem::init() {
    if (m_platform) return;
    {
        std::ifstream in("custom_sounds.ini");
        std::string key, path;
        while (in >> std::quoted(key) >> std::quoted(path)) {
            if (!key.empty() && !path.empty()) m_custom_sounds[key] = path;
        }
    }
    {
        std::ifstream wav("assets/audio/music_necro.wav", std::ios::binary);
        char header[44] = {};
        // Файл создаёт tools/gen_music.py: стандартный заголовок 44 байта.
        if (wav.read(header, sizeof(header)) && std::memcmp(header, "RIFF", 4) == 0 &&
            std::memcmp(header + 36, "data", 4) == 0) {
            uint32_t bytes = 0;
            std::memcpy(&bytes, header + 40, 4);
            if (bytes > 0 && bytes <= 32u * 1024u * 1024u) {
                m_music_pcm.resize((bytes / 4) * 2);
                wav.read(reinterpret_cast<char*>(m_music_pcm.data()),
                         static_cast<std::streamsize>(m_music_pcm.size() * sizeof(int16_t)));
                if (!wav) m_music_pcm.clear();
            }
        }
    }
    for (int i = 0; i < SampleCount; ++i) {
        std::ifstream wav("assets/audio/sfx/" + std::string(kSfxMeta[i].id) + ".wav", std::ios::binary);
        char header[44] = {};
        if (!wav.read(header, sizeof(header)) || std::memcmp(header, "RIFF", 4) != 0) continue;
        uint32_t bytes = 0;
        std::memcpy(&bytes, header + 40, 4);
        if (bytes == 0 || bytes > 4u * 1024u * 1024u) continue;
        m_samples[i].resize(bytes / 2);
        if (!wav.read(reinterpret_cast<char*>(m_samples[i].data()), static_cast<std::streamsize>(bytes / 2 * 2))) m_samples[i].clear();
    }
    load_sound_settings();
    m_platform = new PlatformState();
#ifdef _WIN32
    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = AUDIO_SAMPLE_RATE;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = static_cast<WORD>(wfx.nChannels * (wfx.wBitsPerSample / 8));
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    if (waveOutOpen(&m_platform->h_wave, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        m_platform->h_wave = nullptr;
        return;
    }

    m_platform->active = true;
    for (int i = 0; i < AUDIO_NUM_BUFS; ++i) {
        WAVEHDR& hdr = m_platform->headers[i];
        std::memset(&hdr, 0, sizeof(hdr));
        hdr.lpData = reinterpret_cast<LPSTR>(m_platform->buffers[i]);
        hdr.dwBufferLength = static_cast<DWORD>(AUDIO_BUF_FRAMES * 2 * sizeof(int16_t));
        waveOutPrepareHeader(m_platform->h_wave, &hdr, sizeof(WAVEHDR));
        synthesize_frames(m_platform->buffers[i], AUDIO_BUF_FRAMES);
        waveOutWrite(m_platform->h_wave, &hdr, sizeof(WAVEHDR));
    }
#endif
}

void AudioSystem::shutdown() {
    save_sound_settings();
#ifdef _WIN32
    mciSendStringW(L"stop necro_user_music", nullptr, 0, nullptr);
    mciSendStringW(L"close necro_user_music", nullptr, 0, nullptr);
    for (const auto& entry : m_custom_sound_aliases) {
        const std::wstring alias(entry.second.begin(), entry.second.end());
        const std::wstring stop = L"stop " + alias;
        const std::wstring close = L"close " + alias;
        mciSendStringW(stop.c_str(), nullptr, 0, nullptr);
        mciSendStringW(close.c_str(), nullptr, 0, nullptr);
    }
#endif
    m_custom_sound_aliases.clear();
    if (!m_platform) return;
#ifdef _WIN32
    if (m_platform->h_wave) {
        m_platform->active = false;
        waveOutReset(m_platform->h_wave);
        for (int i = 0; i < AUDIO_NUM_BUFS; ++i) {
            if (m_platform->headers[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(m_platform->h_wave, &m_platform->headers[i], sizeof(WAVEHDR));
            }
        }
        waveOutClose(m_platform->h_wave);
        m_platform->h_wave = nullptr;
    }
#endif
    delete m_platform;
    m_platform = nullptr;
}

void AudioSystem::update(float delta) {
    (void)delta;
    if (!m_platform) return;
    m_music_started.store(true);
#ifdef _WIN32
    if (!m_platform->active || !m_platform->h_wave) return;
    for (int i = 0; i < AUDIO_NUM_BUFS; ++i) {
        WAVEHDR& hdr = m_platform->headers[i];
        if (hdr.dwFlags & WHDR_DONE) {
            synthesize_frames(m_platform->buffers[i], AUDIO_BUF_FRAMES);
            waveOutWrite(m_platform->h_wave, &hdr, sizeof(WAVEHDR));
        }
    }
#endif
}

void AudioSystem::set_custom_sound(const std::string& event_id, const std::string& path) {
    if (event_id.empty()) return;
#ifdef _WIN32
    const auto alias_it = m_custom_sound_aliases.find(event_id);
    if (alias_it != m_custom_sound_aliases.end()) {
        const std::wstring alias(alias_it->second.begin(), alias_it->second.end());
        const std::wstring stop = L"stop " + alias;
        const std::wstring close = L"close " + alias;
        mciSendStringW(stop.c_str(), nullptr, 0, nullptr);
        mciSendStringW(close.c_str(), nullptr, 0, nullptr);
        m_custom_sound_aliases.erase(alias_it);
    }
#endif
    if (path.empty()) m_custom_sounds.erase(event_id);
    else m_custom_sounds[event_id] = path;
    std::ofstream out("custom_sounds.ini", std::ios::trunc);
    for (const auto& entry : m_custom_sounds)
        out << std::quoted(entry.first) << ' ' << std::quoted(entry.second) << '\n';
}

std::string AudioSystem::get_custom_sound_path(const std::string& event_id) const {
    const auto it = m_custom_sounds.find(event_id);
    return (it == m_custom_sounds.end()) ? std::string() : it->second;
}

bool AudioSystem::play_custom_sound(const std::string& event_id) {
    const auto it = m_custom_sounds.find(event_id);
    if (it == m_custom_sounds.end() || it->second.empty() || m_muted.load()) return false;
#ifdef _WIN32
    std::string alias_name;
    auto alias_it = m_custom_sound_aliases.find(event_id);
    if (alias_it == m_custom_sound_aliases.end()) {
        alias_name = "necro_custom_" + std::to_string(m_next_custom_sound_alias++);
        const std::wstring alias(alias_name.begin(), alias_name.end());
        const std::wstring path = custom_sound_path_to_wide(it->second);
        const std::wstring open = L"open \"" + path + L"\" type waveaudio alias " + alias;
        if (mciSendStringW(open.c_str(), nullptr, 0, nullptr) != 0) return false;
        m_custom_sound_aliases[event_id] = alias_name;
    } else {
        alias_name = alias_it->second;
    }
    const std::wstring alias(alias_name.begin(), alias_name.end());
    const std::wstring stop = L"stop " + alias;
    const std::wstring volume = L"setaudio " + alias + L" volume to " +
        std::to_wstring(static_cast<int>(std::lround(m_sfx_volume.load() * 1000.0f)));
    const std::wstring play = L"play " + alias + L" from 0";
    mciSendStringW(stop.c_str(), nullptr, 0, nullptr);
    mciSendStringW(volume.c_str(), nullptr, 0, nullptr);
    return mciSendStringW(play.c_str(), nullptr, 0, nullptr) == 0;
#else
    return false;
#endif
}

void AudioSystem::set_music_volume(float v) {
    m_music_volume.store(clampf(v, 0.0f, 1.0f));
    apply_music_volume();
}

void AudioSystem::set_sfx_volume(float v) {
    m_sfx_volume.store(clampf(v, 0.0f, 1.0f));
}

void AudioSystem::set_muted(bool muted) {
    m_muted.store(muted);
    apply_music_volume();
    save_sound_settings();
}

void AudioSystem::set_soft_filter(bool enabled) {
    m_soft_filter.store(enabled);
    save_sound_settings();
}

float AudioSystem::get_sfx_item_volume(int index) const {
    if (index < 0 || index >= SampleCount) return 1.0f;
    return m_sfx_item_vol[index].load();
}

void AudioSystem::set_sfx_item_volume(int index, float v, bool save_now) {
    if (index < 0 || index >= SampleCount) return;
    m_sfx_item_vol[index].store(clampf(v, 0.0f, 1.5f));
    if (save_now) save_sound_settings();
}

bool AudioSystem::is_sfx_item_muted(int index) const {
    if (index < 0 || index >= SampleCount) return false;
    return m_sfx_item_muted[index].load();
}

void AudioSystem::set_sfx_item_muted(int index, bool muted) {
    if (index < 0 || index >= SampleCount) return;
    m_sfx_item_muted[index].store(muted);
    save_sound_settings();
}

std::string AudioSystem::get_sfx_replacement_path(int index) const {
    if (index < 0 || index >= SampleCount) return {};
    std::lock_guard<std::mutex> lock(m_sfx_mutex);
    return m_sfx_custom_path[index];
}

std::string AudioSystem::get_sfx_replacement_name(int index) const {
    const std::string p = get_sfx_replacement_path(index);
    if (p.empty()) return {};
    return extract_file_name_utf8(p);
}

bool AudioSystem::set_sfx_replacement(int index, const std::string& path) {
    if (index < 0 || index >= SampleCount) return false;
    if (path.empty()) {
        {
            std::lock_guard<std::mutex> lock(m_sfx_mutex);
            m_custom_pcm[index].clear();
            m_sfx_custom_path[index].clear();
        }
        save_sound_settings();
        return true;
    }
    std::vector<int16_t> loaded;
    if (!load_wav_mono_pcm(path, loaded, AUDIO_SAMPLE_RATE)) return false;
    {
        std::lock_guard<std::mutex> lock(m_sfx_mutex);
        m_custom_pcm[index].swap(loaded);
        m_sfx_custom_path[index] = path;
        if (index == RaftLoop) m_raft_pos = 0;
        if (index >= AmbWind && index < AmbWind + static_cast<int>(Ambient::Count)) {
            m_amb_pos[index - AmbWind] = 0;
        }
    }
    save_sound_settings();
    return true;
}

bool AudioSystem::choose_sfx_replacement(int index) {
    if (index < 0 || index >= SampleCount) return false;
#ifdef _WIN32
    wchar_t file_name[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetForegroundWindow();
    ofn.lpstrFilter = L"Звуковые файлы WAV (*.wav)\0*.wav\0Все файлы (*.*)\0*.*\0";
    ofn.lpstrFile = file_name;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(file_name) / sizeof(file_name[0]));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    char path_buf[MAX_PATH * 6] = {};
    WideCharToMultiByte(CP_UTF8, 0, file_name, -1, path_buf, static_cast<int>(sizeof(path_buf)), nullptr, nullptr);
    return set_sfx_replacement(index, path_buf);
#else
    return false;
#endif
}

void AudioSystem::reset_sfx_item(int index) {
    if (index < 0 || index >= SampleCount) return;
    {
        std::lock_guard<std::mutex> lock(m_sfx_mutex);
        m_custom_pcm[index].clear();
        m_sfx_custom_path[index].clear();
        m_sfx_item_vol[index].store(1.0f);
        m_sfx_item_muted[index].store(false);
        if (index == RaftLoop) m_raft_pos = 0;
        if (index >= AmbWind && index < AmbWind + static_cast<int>(Ambient::Count)) {
            m_amb_pos[index - AmbWind] = 0;
        }
    }
    save_sound_settings();
}

void AudioSystem::reset_all_sfx_items() {
    {
        std::lock_guard<std::mutex> lock(m_sfx_mutex);
        for (int i = 0; i < SampleCount; ++i) {
            m_sfx_item_vol[i].store(1.0f);
            m_sfx_item_muted[i].store(false);
        }
    }
    save_sound_settings();
}

bool AudioSystem::preview_sfx(int index) {
    if (index < 0 || index >= SampleCount) return false;
    if (m_muted.load()) return false;
    const float vol = m_sfx_item_vol[index].load();
    if (vol <= 0.001f) return false;
    play_sample(static_cast<Sample>(index), 1.0f, 1.0f, true);
    return true;
}

void AudioSystem::load_sound_settings(const std::string& filename) {
    std::ifstream in(filename);
    if (!in) return;
    std::string key;
    while (in >> key) {
        if (key == "music_vol") {
            float v = 0.45f;
            if (in >> v) m_music_volume.store(clampf(v, 0.0f, 1.0f));
        } else if (key == "sfx_vol") {
            float v = 0.70f;
            if (in >> v) m_sfx_volume.store(clampf(v, 0.0f, 1.0f));
        } else if (key == "muted") {
            int m = 0;
            if (in >> m) m_muted.store(m != 0);
        } else if (key == "soft_filter") {
            int sf = 1;
            if (in >> sf) m_soft_filter.store(sf != 0);
        } else if (key == "sfx") {
            std::string id, path;
            float vol = 1.0f;
            int muted = 0;
            if (in >> std::quoted(id) >> vol >> muted >> std::quoted(path)) {
                int found = -1;
                for (int i = 0; i < SampleCount; ++i) {
                    if (id == kSfxMeta[i].id) { found = i; break; }
                }
                if (found >= 0) {
                    m_sfx_item_vol[found].store(clampf(vol, 0.0f, 1.5f));
                    m_sfx_item_muted[found].store(muted != 0);
                    if (!path.empty()) {
                        std::vector<int16_t> loaded;
                        if (load_wav_mono_pcm(path, loaded, AUDIO_SAMPLE_RATE)) {
                            std::lock_guard<std::mutex> lock(m_sfx_mutex);
                            m_custom_pcm[found].swap(loaded);
                            m_sfx_custom_path[found] = path;
                        }
                    }
                }
            }
        }
    }
    apply_music_volume();
}

void AudioSystem::save_sound_settings(const std::string& filename) const {
    std::ofstream out(filename, std::ios::trunc);
    if (!out) return;
    out << "music_vol " << m_music_volume.load() << '\n';
    out << "sfx_vol " << m_sfx_volume.load() << '\n';
    out << "muted " << (m_muted.load() ? 1 : 0) << '\n';
    out << "soft_filter " << (m_soft_filter.load() ? 1 : 0) << '\n';
    std::lock_guard<std::mutex> lock(m_sfx_mutex);
    for (int i = 0; i < SampleCount; ++i) {
        const float vol = m_sfx_item_vol[i].load();
        const bool muted = m_sfx_item_muted[i].load();
        const std::string& path = m_sfx_custom_path[i];
        if (std::fabs(vol - 1.0f) > 0.001f || muted || !path.empty()) {
            out << "sfx " << std::quoted(kSfxMeta[i].id) << ' ' << vol << ' '
                << (muted ? 1 : 0) << ' ' << std::quoted(path) << '\n';
        }
    }
}

const std::vector<int16_t>& AudioSystem::active_pcm(int id) const {
    if (!m_custom_pcm[id].empty()) return m_custom_pcm[id];
    return m_samples[id];
}

void AudioSystem::apply_music_volume() {
#ifdef _WIN32
    const int volume = m_muted.load() ? 0 : static_cast<int>(std::lround(m_music_volume.load() * 1000.0f));
    wchar_t cmd[96];
    swprintf_s(cmd, L"setaudio necro_user_music volume to %d", volume);
    mciSendStringW(cmd, nullptr, 0, nullptr);
#endif
}

bool AudioSystem::choose_music_file() {
#ifdef _WIN32
    wchar_t path[MAX_PATH * 4] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFile = path;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(path) / sizeof(path[0]));
    ofn.lpstrFilter = L"Музыка (*.mp3;*.wav;*.wma;*.mid)\0*.mp3;*.wav;*.wma;*.mid\0Все файлы (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return false;
    mciSendStringW(L"stop necro_user_music", nullptr, 0, nullptr);
    mciSendStringW(L"close necro_user_music", nullptr, 0, nullptr);
    std::wstring cmd = L"open \"";
    cmd += path;
    cmd += L"\" alias necro_user_music";
    if (mciSendStringW(cmd.c_str(), nullptr, 0, nullptr) != 0) {
        m_user_music.store(false);
        m_music_file_name = "Не удалось открыть файл";
        return false;
    }
    if (mciSendStringW(L"play necro_user_music repeat", nullptr, 0, nullptr) != 0) {
        mciSendStringW(L"close necro_user_music", nullptr, 0, nullptr);
        m_user_music.store(false);
        m_music_file_name = "Формат файла не поддерживается";
        return false;
    }
    m_user_music.store(true);
    const wchar_t* base = wcsrchr(path, L'\\');
    if (!base) base = wcsrchr(path, L'/');
    base = base ? base + 1 : path;
    const int n = WideCharToMultiByte(CP_UTF8, 0, base, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1) {
        std::string name(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, base, -1, name.data(), n, nullptr, nullptr);
        name.resize(static_cast<size_t>(n - 1));
        m_music_file_name = name;
    }
    apply_music_volume();
    return true;
#else
    return false;
#endif
}

void AudioSystem::push_voice(const SfxVoice& v) {
    std::lock_guard<std::mutex> lock(m_sfx_mutex);
    if (m_active_sfx.size() >= 22) {
        m_active_sfx.erase(m_active_sfx.begin());
    }
    SfxVoice copy = v;
    copy.dur = std::max(0.015f, copy.dur);
    copy.t = 0.0f;
    copy.phase = 0.0f;
    copy.lp_state = 0.0f;
    m_active_sfx.push_back(copy);
}

void AudioSystem::play_tone(float f0, float f1, float dur, float amp) {
    SfxVoice v;
    v.f0 = f0;
    v.f1 = f1;
    v.dur = dur;
    v.amp = amp;
    v.wave = SfxWave::Triangle;
    v.harm2 = 0.18f;
    v.env_decay = 1.4f;
    push_voice(v);
}

void AudioSystem::play_ui_click() { play_sample(Click); }

void AudioSystem::play_cast() {
    SfxVoice whoosh;
    whoosh.f0 = 260.0f;
    whoosh.f1 = 580.0f;
    whoosh.dur = 0.18f;
    whoosh.amp = 0.16f;
    whoosh.wave = SfxWave::Triangle;
    whoosh.harm2 = 0.25f;
    whoosh.noise_mix = 0.35f;
    whoosh.lp_alpha = 0.32f;
    whoosh.pitch_curve = 1.4f;
    push_voice(whoosh);

    SfxVoice chime;
    chime.f0 = 520.0f;
    chime.f1 = 780.0f;
    chime.dur = 0.14f;
    chime.delay = 0.04f;
    chime.amp = 0.11f;
    chime.wave = SfxWave::Sine;
    chime.pan = 0.15f;
    push_voice(chime);
}

void AudioSystem::play_skull_cast() {
    if (play_custom_sound("necromancer.skull_cast")) return;
    play_sample(SkullCast, 1.0f, vary());
}

void AudioSystem::play_skull_impact(bool is_crit) {
    if (play_custom_sound("necromancer.skull_impact")) return;
    play_sample(SkullImpact, 1.0f, vary());
    if (is_crit) play_sample(Crit);
}

void AudioSystem::play_bone_blast() {
    if (play_custom_sound("necromancer.bone_blast")) return;
    play_sample(BoneBlast, 1.0f, vary());
}

void AudioSystem::play_curse_cast() {
    play_sample(Curse, 1.0f, vary());
}

void AudioSystem::play_corpse_explosion() {
    play_sample(CorpseBoom, 1.0f, vary());
}

void AudioSystem::play_death_grip() {
    play_sample(DeathGrip, 1.0f, vary());
}

void AudioSystem::play_blood_frenzy() {
    play_sample(BloodFrenzy, 1.0f, vary());
}

void AudioSystem::play_dark_heal() {
    play_sample(DarkHeal, 1.0f, vary());
}

void AudioSystem::play_bone_shield() {
    play_sample(BoneShield, 1.0f, vary());
}

void AudioSystem::play_staff_hit(bool is_crit) {
    play_sample(StaffHit, 1.0f, vary());
    if (is_crit) play_sample(Crit, 0.8f);
}

void AudioSystem::play_bolt_shot() {
    play_sample(BoltShot, 1.0f, vary());
}

void AudioSystem::play_minion_hit(bool ranged) {
    play_sample(ranged ? MinionMagic : MinionHit, 1.0f, vary());
}

void AudioSystem::play_enemy_attack(EnemyVoice voice, bool boss) {
    play_sample(Swing, boss ? 1.4f : 1.0f, boss ? 0.75f : vary());
    // Обычные мобы подают голос не каждый раз.
    if (boss || random01() < 0.45f) {
        play_sample(static_cast<Sample>(VoiceSmall + static_cast<int>(voice)), boss ? 1.25f : 0.8f, boss ? 0.72f : vary());
    }
}

void AudioSystem::play_enemy_hit(EnemyVoice voice, bool boss) {
    play_sample(EnemyHit, 1.0f, vary());
    if (random01() < 0.25f) {   // вскрик боли — выше и тише
        play_sample(static_cast<Sample>(VoiceSmall + static_cast<int>(voice)), 0.6f, (boss ? 0.9f : 1.25f) * vary());
    }
}

void AudioSystem::play_enemy_death(EnemyVoice voice, bool boss) {
    play_sample(static_cast<Sample>(VoiceSmall + static_cast<int>(voice)), boss ? 1.2f : 0.9f, boss ? 0.6f : 0.8f * vary());
    play_sample(boss ? BossDeath : BodyFall);
}

void AudioSystem::play_summon() {
    play_sample(Summon, 1.0f, vary());
}

void AudioSystem::play_loot() { play_sample(Loot); }

void AudioSystem::play_level_up() { play_sample(LevelUp); }

void AudioSystem::play_sample(Sample id, float gain, float rate, bool is_preview) {
    if (id < 0 || id >= SampleCount) return;
    if (!is_preview && m_sfx_item_muted[id].load()) return;
    const float item_vol = m_sfx_item_vol[id].load();
    if (item_vol <= 0.001f) return;
    std::lock_guard<std::mutex> lock(m_sfx_mutex);
    if (active_pcm(id).empty()) return;
    if (is_preview) {
        // При прослушивании заменяем предыдущее превью этого же эффекта.
        for (size_t i = m_sample_voices.size(); i-- > 0;) {
            if (m_sample_voices[i].is_preview) m_sample_voices.erase(m_sample_voices.begin() + static_cast<ptrdiff_t>(i));
        }
    } else {
        int same = 0;
        for (const SampleVoice& v : m_sample_voices) {
            if (v.id != id) continue;
            if (v.pos < 1100.0f || ++same >= 3) return;   // тот же звук только что начался или их уже три
        }
    }
    if (m_sample_voices.size() >= 24) m_sample_voices.erase(m_sample_voices.begin());
    m_sample_voices.push_back({id, 0.0f, gain, rate, is_preview});
}

float AudioSystem::random01() {
    m_noise_rng_main = m_noise_rng_main * 1103515245u + 12345u;
    return static_cast<float>((m_noise_rng_main >> 16) & 255u) / 255.0f;
}

void AudioSystem::play_movement(MoveSfx sfx, float gain) {
    // Лёгкий разброс высоты, чтобы шаги не звучали одинаково.
    m_noise_rng_main = m_noise_rng_main * 1103515245u + 12345u;
    const float rate = 0.93f + static_cast<float>((m_noise_rng_main >> 16) & 255u) / 255.0f * 0.14f;
    play_sample(static_cast<Sample>(StepGrass + static_cast<int>(sfx)), gain, rate);
}

void AudioSystem::play_fishing_cast() {
    if (!play_custom_sound("fishing.cast")) play_sample(FishCast);
}

void AudioSystem::play_water_splash() { play_sample(FishPlop); }

void AudioSystem::play_fishing_bite() {
    if (!play_custom_sound("fishing.bite")) play_sample(FishBite);
}

void AudioSystem::play_fishing_hook() {
    if (!play_custom_sound("fishing.hook")) play_sample(FishPull);
}

// Вытягивание целиком звучит в fish_pull; в конце анимации — только свой звук, если задан.
void AudioSystem::play_fishing_reel() { play_custom_sound("fishing.reel"); }

void AudioSystem::play_fishing_catch() {
    if (!play_custom_sound("fishing.catch")) play_sample(FishCatch);
}

void AudioSystem::play_fishing_lost() { play_sample(FishLost); }

void AudioSystem::play_raft_move() { play_custom_sound("raft.move"); }

void AudioSystem::synthesize_frames(int16_t* stereo_pcm, int num_frames) {
    const bool muted = m_muted.load();
    const float s_vol = muted ? 0.0f : m_sfx_volume.load();
    const float f_step = 1.0f / static_cast<float>(AUDIO_SAMPLE_RATE);

    std::lock_guard<std::mutex> lock(m_sfx_mutex);
    for (int i = 0; i < num_frames; ++i) {
        // Xorshift32 white noise [-1..1]
        m_noise_rng ^= m_noise_rng << 13;
        m_noise_rng ^= m_noise_rng >> 17;
        m_noise_rng ^= m_noise_rng << 5;
        const float white = (static_cast<float>(m_noise_rng & 0xFFFFu) / 32767.5f) - 1.0f;

        float out_l = 0.0f;
        float out_r = 0.0f;

        for (int j = static_cast<int>(m_active_sfx.size()) - 1; j >= 0; --j) {
            SfxVoice& v = m_active_sfx[static_cast<size_t>(j)];
            if (v.delay > 0.0f) {
                v.delay -= f_step;
                continue;
            }
            if (v.t >= v.dur) {
                m_active_sfx.erase(m_active_sfx.begin() + j);
                continue;
            }
            const float k = clampf(v.t / v.dur, 0.0f, 1.0f);
            const float pk = (v.pitch_curve == 1.0f) ? k : std::pow(k, v.pitch_curve);
            const float freq = lerpf(v.f0, v.f1, pk);
            const float attack = clampf(v.t / 0.005f, 0.0f, 1.0f);
            const float decay = std::pow(std::max(0.0f, 1.0f - k), v.env_decay);
            const float amp = v.amp * attack * decay;

            v.phase += freq * f_step;
            if (v.phase >= 1024.0f) v.phase -= std::floor(v.phase);
            v.t += f_step;

            float sig = sample_wave(v.wave, v.phase);
            if (v.harm2 > 0.0f) {
                sig += v.harm2 * sample_wave(SfxWave::Sine, v.phase * 2.0f);
                sig /= (1.0f + v.harm2);
            }

            if (v.noise_mix > 0.0f) {
                v.lp_state += v.lp_alpha * (white - v.lp_state);
                sig = lerpf(sig, v.lp_state, v.noise_mix);
            } else if (v.lp_alpha < 0.99f) {
                v.lp_state += v.lp_alpha * (sig - v.lp_state);
                sig = v.lp_state;
            }

            const float val = sig * amp;
            const float gain_l = 1.0f - std::max(0.0f, v.pan) * 0.45f;
            const float gain_r = 1.0f - std::max(0.0f, -v.pan) * 0.45f;
            out_l += val * gain_l;
            out_r += val * gain_r;
        }

        out_l = std::tanh(out_l * 1.15f) * 0.85f * s_vol;
        out_r = std::tanh(out_r * 1.15f) * 0.85f * s_vol;
        for (size_t j = m_sample_voices.size(); j-- > 0;) {
            SampleVoice& voice = m_sample_voices[j];
            const std::vector<int16_t>& pcm = active_pcm(voice.id);
            const size_t at = static_cast<size_t>(voice.pos);
            // Для очень длинных фоновых слоёв ограничиваем предпрослушивание ~4 секундами.
            const size_t max_pos = voice.is_preview ? std::min<size_t>(pcm.size(), AUDIO_SAMPLE_RATE * 4) : pcm.size();
            if (at >= max_pos) {
                m_sample_voices.erase(m_sample_voices.begin() + static_cast<ptrdiff_t>(j));
                continue;
            }
            const float item_vol = (!voice.is_preview && m_sfx_item_muted[voice.id].load()) ? 0.0f : m_sfx_item_vol[voice.id].load();
            float env = 1.0f;
            if (voice.is_preview && max_pos > AUDIO_SAMPLE_RATE && at > max_pos - AUDIO_SAMPLE_RATE / 2) {
                env = clampf(static_cast<float>(max_pos - at) / static_cast<float>(AUDIO_SAMPLE_RATE / 2), 0.0f, 1.0f);
            }
            const float val = static_cast<float>(pcm[at]) * s_vol * voice.gain * item_vol * env / 32768.0f;
            voice.pos += voice.rate;
            out_l += val;
            out_r += val;
        }
        const bool raft = m_raft_moving.load() && m_custom_sounds.count("raft.move") == 0;
        m_raft_fade = clampf(m_raft_fade + (raft ? f_step / 0.6f : -f_step / 0.9f), 0.0f, 1.0f);
        const std::vector<int16_t>& raft_pcm = active_pcm(RaftLoop);
        if (m_raft_fade > 0.0f && !raft_pcm.empty()) {
            const float raft_vol = m_sfx_item_muted[RaftLoop].load() ? 0.0f : m_sfx_item_vol[RaftLoop].load();
            const size_t rpos = m_raft_pos % raft_pcm.size();
            const float val = static_cast<float>(raft_pcm[rpos]) * s_vol * m_raft_fade * raft_vol / 32768.0f;
            out_l += val;
            out_r += val;
            m_raft_pos = (rpos + 1) % raft_pcm.size();
        }
        for (int a = 0; a < static_cast<int>(Ambient::Count); ++a) {
            const int sid = AmbWind + a;
            const std::vector<int16_t>& pcm = active_pcm(sid);
            const float goal = m_amb_target[a].load();
            const float step = f_step / (a == static_cast<int>(Ambient::Portal) ? 0.4f : 2.5f);  // плавные переходы
            m_amb_level[a] += clampf(goal - m_amb_level[a], -step, step);
            if (m_amb_level[a] <= 0.0f || pcm.empty()) continue;
            const float amb_vol = m_sfx_item_muted[sid].load() ? 0.0f : m_sfx_item_vol[sid].load();
            const size_t apos = m_amb_pos[a] % pcm.size();
            const float val = static_cast<float>(pcm[apos]) * s_vol * m_amb_level[a] * amb_vol / 32768.0f;
            out_l += val;
            out_r += val;
            m_amb_pos[a] = (apos + 1) % pcm.size();
        }
        // Мягкий двухступенчатый фильтр нижних частот (~3.4 кГц при 22050 Гц) только для эффектов и фона:
        // убирает резкий писк и головную боль от высоких частот, не затрагивая музыку.
        if (m_soft_filter.load()) {
            constexpr float kAlpha = 0.620f;
            m_sfx_lp1_l += kAlpha * (out_l - m_sfx_lp1_l);
            m_sfx_lp2_l += kAlpha * (m_sfx_lp1_l - m_sfx_lp2_l);
            m_sfx_lp1_r += kAlpha * (out_r - m_sfx_lp1_r);
            m_sfx_lp2_r += kAlpha * (m_sfx_lp1_r - m_sfx_lp2_r);
            out_l = m_sfx_lp2_l;
            out_r = m_sfx_lp2_r;
        }
        if (m_music_started.load() && !m_user_music.load() && m_music_pcm.size() >= 2) {
            m_music_fade = std::min(1.0f, m_music_fade + f_step / 4.0f);  // плавное начало 4 с
            const float gain = m_music_fade * (muted ? 0.0f : m_music_volume.load()) / 32768.0f;
            out_l += static_cast<float>(m_music_pcm[m_music_pos]) * gain;
            out_r += static_cast<float>(m_music_pcm[m_music_pos + 1]) * gain;
            m_music_pos = (m_music_pos + 2) % m_music_pcm.size();
        }
        stereo_pcm[i * 2 + 0] = static_cast<int16_t>(clampf(out_l, -0.95f, 0.95f) * 32760.0f);
        stereo_pcm[i * 2 + 1] = static_cast<int16_t>(clampf(out_r, -0.95f, 0.95f) * 32760.0f);
    }
}

} // namespace necro
