#pragma once

#include "AudioSystem.hpp"
#include "Common.hpp"
#include "GameWorld.hpp"
#include "HudCanvas.hpp"

#include <array>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace necro {

enum class HudModal {
    None = 0,
    Inventory,
    Talents,
    Spellbook,
    QuestLog,
    QuestGiver,
    WorldMap,
    Shop,
    FishingTrainer,
    StableMaster,
    Settings
};

struct ActionAbilityDef {
    std::string id;
    std::string short_name;
    std::string full_name;
    std::string cost;
    std::string cd_key;
    irr::video::SColor color;
    std::string desc;
};

struct TooltipData {
    bool visible = false;
    irr::video::SColor border_col{255, 190, 158, 70};
    irr::video::SColor title_col{255, 252, 248, 236};
    irr::video::SColor compare_col{255, 82, 238, 142};
    std::string title;
    std::string sub;
    std::string stats;
    std::string compare;
    std::string hint;
};

class GameHUD : public irr::IEventReceiver {
public:
    GameHUD(irr::IrrlichtDevice* device, GameWorld* world, AudioSystem* audio);
    ~GameHUD() override;

    GameHUD(const GameHUD&) = delete;
    GameHUD& operator=(const GameHUD&) = delete;

    void init();
    void update(float delta);
    void render();
    void notify_autosave() { m_autosave_timer = 1.35f; }

    bool OnEvent(const irr::SEvent& event) override;

    const KeyBindings& get_keybinds() const { return m_keybinds; }
    const bool* get_key_down_state() const { return m_key_down.data(); }
    bool is_ui_blocking_world() const { return !m_rebinding_action.empty() || m_layout_edit; }
    int get_fps_limit() const { return m_fps_limit; }
    void apply_display_mode(int width, int height, bool fullscreen, bool pick_resolution = false);
    // Оконный режим и разрешение (display_settings.ini).
    void save_display_settings() const;
    void restore_display_settings();

private:
    struct ClickZone {
        irr::core::recti rect;
        std::function<void()> on_lmb;
        std::function<void()> on_rmb;
        std::function<void()> on_hover;
        std::string drag_source;
        int drag_index = -1;
        std::string drag_slot;
        Item drag_item;
        bool can_drag = false;
    };

    void reset_default_keybinds();
    void load_fonts();
    void build_static_textures();
    void ensure_shape_textures();
    void update_rotated_minimap(float px, float pz, float yaw, float view_r);

    irr::video::ITexture* get_portrait_texture(const std::string& kind);
    irr::video::ITexture* get_endcap_texture(bool right_side);
    irr::video::ITexture* get_minimap_bezel_texture();
    irr::video::ITexture* get_island_map_texture();
    irr::video::ITexture* get_talent_backdrop_texture();
    irr::video::ITexture* get_item_icon(const std::string& icon_key, irr::video::SColor accent);
    irr::video::ITexture* get_ability_icon(const std::string& ability_id, irr::video::SColor accent);
    irr::video::ITexture* get_talent_icon(const std::string& talent_id, irr::video::SColor branch_col);

    // 2D drawing primitives (Cartoon Fantasy Style)
    irr::video::ITexture* get_skin_texture(const std::string& name);
    // Draws the player's own background picture for a HUD panel; false if none was imported.
    bool draw_hud_skin(const std::string& id, const irr::core::recti& r);
    // Loads an imported picture, clears its flat margins and finds the frame inside it.
    irr::video::ITexture* load_fitted_skin(const std::string& id, const std::string& path);
    // Where the frame corners are in each fitted picture (pixels of the picture).
    std::unordered_map<std::string, irr::core::recti> m_skin_frames;
    // The window being drawn has its own picture: large section backgrounds are left out.
    bool m_own_window = false;

    // Layout editor: every HUD block can be moved, stretched and faded.
    struct BlockLayout { float dx = 0.0f, dy = 0.0f, sx = 1.0f, sy = 1.0f; };
    HudCanvas m_canvas;
    std::unordered_map<std::string, BlockLayout> m_layout;
    std::unordered_map<std::string, irr::core::recti> m_block_bounds; // natural, from the last frame
    std::string m_block_id;
    size_t m_block_clicks = 0, m_block_blockers = 0;
    int m_saved_mouse_x = 0, m_saved_mouse_y = 0;
    bool m_layout_edit = false;
    bool m_in_button = false;
    float m_bg_opacity = 1.0f, m_button_opacity = 1.0f;
    std::string m_edit_block;
    bool m_edit_resize = false;
    int m_edit_mouse_x = 0, m_edit_mouse_y = 0;
    BlockLayout m_edit_start;
    void begin_block(const std::string& id);
    void end_block();
    irr::core::recti placed_block(const std::string& id) const;
    irr::core::position2di block_point(const std::string& id, int x, int y) const; // screen -> natural
    void render_layout_editor(int sw, int sh);
    struct Xform { float sx = 1.0f, sy = 1.0f, tx = 0.0f, ty = 0.0f; };
    Xform own_transform(const std::string& id) const;   // block's own move and stretch
    Xform block_transform(const std::string& id) const; // including the window it belongs to
    static std::string parent_block(const std::string& id);
    bool editable_now(const std::string& id) const;
    std::unordered_map<std::string, bool> m_hidden;
    bool m_edit_inventory = false;
    bool m_editor_bar_bottom = false;
    bool m_shift_down = false;
    std::unordered_map<std::string, bool> m_deleted;
    std::unordered_map<std::string, float> m_alpha;
    bool m_block_tooltip = false;
    std::unordered_map<std::string, irr::u32> m_text_color;
    std::unordered_map<std::string, std::string> m_text_name, m_default_label;
    std::string m_text_block, m_text_buffer;
    bool m_text_editing = false;
    std::string m_edit_prefix = "inv";
    static const char* window_prefix(HudModal modal);
    static bool is_protected(const std::string& id);
    void edit_next_window();
    void edit_open(HudModal window);
    bool in_reset_scope(const std::string& id) const;
    struct WindowButton { std::string block; irr::core::recti rect; std::function<void()> action; };
    std::vector<WindowButton> m_window_buttons;
    std::function<void()> m_click_action;
    std::unordered_map<std::string, std::pair<int, int>> m_notes;
    std::unordered_map<std::string, int> m_text_size, m_text_style;
    irr::gui::IGUIFont* m_font_24 = nullptr;
    irr::gui::IGUIFont* m_font_32 = nullptr;
    void draw_notes(const std::string& scope);
    void add_note();
    void draw_styled_text(irr::gui::IGUIFont* font, const irr::core::stringw& text, const irr::core::recti& at,
                          irr::video::SColor col, bool hcenter, bool vcenter, const irr::core::recti* clip, int style);
    bool m_key_repeat = false;
    static bool can_rename(const std::string& id);
    std::string label_text(const std::string& original);
    void commit_caption();
    void type_caption(const irr::SEvent& event);
    bool is_off(const std::string& id) const;
    int m_nudge_step = 1;
    void nudge_selected(int dx, int dy);
    void export_ui_setup();
    void import_ui_setup();
    std::string m_selected_block;
    void press_layout_editor(int x, int y);
    void drag_layout_editor(int x, int y);
    void load_layout_settings();
    void save_layout_settings() const;
    irr::video::ITexture* get_theme_preview_texture(const std::string& id);
    void load_theme_settings();
    void save_theme_settings() const;
    void invalidate_theme_texture(const std::string& id);
    void rebuild_world_map_atlas(int resolution);
    void import_theme_file(const std::string& id);
    void export_theme_file(const std::string& id);
    void draw_nine_slice(irr::video::ITexture* tex, const irr::core::recti& r, int slice, irr::u32 alpha);
    void draw_window(const irr::core::recti& r, irr::u32 alpha);
    void draw_title_banner(const irr::core::recti& win, const std::string& title, bool split = false);
    void draw_panel(const irr::core::recti& r, irr::video::SColor bg, irr::video::SColor border, int border_w = 2, bool keep_colors = false);
    void draw_bar(const irr::core::recti& r, float frac, irr::video::SColor fill, irr::video::SColor bg, irr::video::SColor border,
                  const std::string& label, irr::gui::IGUIFont* font);
    void draw_slider(const irr::core::recti& r, float frac, irr::video::SColor fill);
    void draw_text(irr::gui::IGUIFont* font, const std::string& utf8, const irr::core::recti& r, irr::video::SColor col,
                   bool hcenter = false, bool vcenter = false, bool shadow = true, const irr::core::recti* clip = nullptr);
    void draw_circle_filled(int cx, int cy, int rad, irr::video::SColor col, const irr::core::recti* clip = nullptr);
    void draw_circle_outline(int cx, int cy, int rad, irr::video::SColor col, int segments = 32);
    void draw_icon(irr::video::ITexture* tex, const irr::core::recti& dest, irr::video::SColor tint = irr::video::SColor(255, 255, 255, 255),
                   const irr::core::recti* clip = nullptr, bool use_alpha = true);
    bool make_button(const irr::core::recti& r, const std::string& text, irr::video::SColor accent,
                     std::function<void()> on_click, irr::gui::IGUIFont* font = nullptr, bool disabled = false,
                     irr::video::SColor bg_override = irr::video::SColor(0, 0, 0, 0));

    // Render sections (also register ClickZones for the current frame)
    void render_world_nameplates(int sw, int sh);
    void render_player_and_target_frames(int sw, int sh);
    void render_minimap(int sw, int sh);
    void render_minion_command_panel(int sw, int sh);
    void render_quest_tracker(int sw, int sh);
    void render_buff_bar(int sw);
    void render_radar_contents(const irr::core::recti& box, bool is_world_map, float zoom_factor);
    void render_chat_log(int sw, int sh);
    void render_action_bar(int sw, int sh);
    void render_micro_menu(int sw, int sh);
    void render_toast(int sw, int sh);

    void render_modal_inventory(int sw, int sh);
    void render_modal_talents(int sw, int sh);
    void render_modal_spellbook(int sw, int sh);
    void render_modal_quest_log(int sw, int sh);
    void render_modal_quest_giver(int sw, int sh);
    void render_modal_world_map(int sw, int sh);
    void render_modal_shop(int sw, int sh);
    void render_modal_fishing_trainer(int sw, int sh);
    void render_modal_stable_master(int sw, int sh);
    void render_modal_settings(int sw, int sh);
    void render_tooltip(int sw, int sh);
    void render_drag_preview();

    void set_item_tooltip(const Item& item, const std::string& source_kind);
    void set_talent_tooltip(const TalentDef& td, int cur_rank, bool can_learn, const std::unordered_map<std::string, TalentDef>& by_id);
    void set_ability_tooltip(const ActionAbilityDef& def);

    void toggle_modal(HudModal target);
    void release_mouse_look();
    void start_mouse_look();
    void start_orbit_look();

    bool handle_mouse_press(int x, int y, bool is_rmb);
    bool handle_mouse_release(int x, int y, bool is_rmb);
    void handle_mouse_move(int x, int y);
    bool handle_key_press(irr::EKEY_CODE kc);

    static std::string key_name(irr::EKEY_CODE kc);
    static std::string key_short(irr::EKEY_CODE kc);
    static const std::unordered_map<std::string, ActionAbilityDef>& action_defs();
    static const std::vector<std::string>& spellbook_order();

    irr::IrrlichtDevice* m_device = nullptr;
    irr::video::IVideoDriver* m_driver = nullptr;
    irr::scene::ISceneManager* m_smgr = nullptr;
    GameWorld* m_world = nullptr;
    AudioSystem* m_audio = nullptr;

    irr::gui::IGUIFont* m_font_11 = nullptr;
    irr::gui::IGUIFont* m_font_14 = nullptr;
    irr::gui::IGUIFont* m_font_18 = nullptr;

    std::unordered_map<std::string, irr::video::ITexture*> m_tex_cache;
    irr::video::ITexture* m_circle_tex = nullptr;
    irr::video::ITexture* m_ring_tex = nullptr;
    irr::video::ITexture* m_mini_rot_tex = nullptr;
    float m_mini_rot_yaw = 999.0f;
    float m_mini_rot_px = 0.0f;
    float m_mini_rot_pz = 0.0f;
    float m_mini_rot_view_r = 0.0f;
    int m_mini_rot_patch_serial = -1;
    int m_mini_rot_atlas_serial = -1;

    irr::core::recti get_action_slot_rect(int slot_idx, int sw, int sh) const;
    irr::core::recti get_minion_command_rect(int slot_idx, int sw, int sh) const;

    KeyBindings m_keybinds;
    std::array<bool, irr::KEY_KEY_CODES_COUNT> m_key_down{};
    static constexpr int ACTION_BAR_COLS = 11;
    static constexpr int ACTION_BAR_ROWS = 2;
    static constexpr int ACTION_BAR_SLOTS = ACTION_BAR_COLS * ACTION_BAR_ROWS;
    std::array<std::string, ACTION_BAR_SLOTS> m_slot_abilities;
    std::array<int, 5> m_minion_command_order{1, 2, 0, 3, 4};

    HudModal m_modal = HudModal::None;
    HudModal m_sound_modal = HudModal::None;
    std::string m_rebinding_action;

    // Input & drag state
    int m_mouse_x = 0;
    int m_mouse_y = 0;
    int m_last_mouse_x = 0;
    int m_last_mouse_y = 0;
    bool m_lmb_down = false;
    bool m_rmb_down = false;
    bool m_left_drag_pending = false;
    bool m_left_drag_look = false;
    int m_left_press_x = 0;
    int m_left_press_y = 0;
    bool m_ignore_next_warp = false;
    int m_warp_x = 0;
    int m_warp_y = 0;
    int m_warp_screen_x = 0;
    int m_warp_screen_y = 0;

    int m_drag_slot = -1;
    std::string m_drag_ability;
    int m_drag_start_x = 0;
    int m_drag_start_y = 0;
    bool m_drag_active = false;
    int m_drag_minion_command_slot = -1;
    int m_minion_command_drag_start_x = 0;
    int m_minion_command_drag_start_y = 0;
    bool m_drag_minion_command_active = false;
    std::string m_drag_item_source;
    int m_drag_item_index = -1;
    std::string m_drag_item_slot;
    Item m_drag_item_preview;
    bool m_drag_item_pending = false;
    bool m_drag_item_active = false;

    bool m_paperdoll_dragging = false;
    float m_paperdoll_spin_deg = 0.0f;
    irr::core::recti m_paperdoll_vp_rect;
    // Progressive map atlas (256 preview -> 1024 crisp) and detail patches for minimap/zoom
    struct MapPatch {
        irr::video::ITexture* tex = nullptr;
        std::vector<irr::u32> pixels;
        std::vector<irr::u32> pending_pixels;
        float cx = 0.0f, cz = 0.0f, half = 0.0f;
        float next_cx = 0.0f, next_cz = 0.0f, next_half = 0.0f;
        int size = 0;
        int next_size = 0;
        int row = 0;
        int serial = 0;
    };
    MapPatch m_world_atlas_lo;
    MapPatch m_world_atlas_hi;
    MapPatch m_mini_patch;
    MapPatch m_zoom_patch;
    void bake_world_atlas_sync(MapPatch& p, const char* name, float half, int size, bool borders);
    void update_map_patch(MapPatch& p, const char* name, float cx, float cz, float half, int size, bool borders, double budget_ms);
    irr::core::recti m_world_map_rect;
    irr::core::recti m_minimap_radar_rect;
    bool m_world_map_dragging = false;
    bool m_world_map_drag_moved = false;
    irr::core::position2di m_world_map_press_pos{0, 0};
    irr::core::position2di m_world_map_drag_last{0, 0};
    float m_world_map_zoom = 1.0f;
    float m_world_map_zoom_max = 64.0f;
    int m_world_map_resolution = 1024;
    std::unordered_map<std::string, std::string> m_theme_files;
    int m_theme_selected_index = 0;
    int m_theme_scroll_row = 0;
    int m_theme_entry_count = 0;
    irr::core::recti m_theme_list_rect;
    irr::core::position2df m_world_map_pan{0.0f, 0.0f};

    // Scroll & tab states
    int m_inv_scroll_row = 0;
    int m_shop_scroll_row = 0;
    irr::core::recti m_inv_scroll_rect;
    irr::core::recti m_shop_scroll_rect;

    int m_talent_tab = 0; // 0=army, 1=magic, 2=blood
    int m_spellbook_category = 0; // 0=necromancer, 1=minions, 2=fishing, 3=mounts
    int m_spellbook_scroll_row = 0;
    irr::core::recti m_spellbook_scroll_rect;
    int m_shop_tab = 0;   // 0=buy, 1=upgrade, 2=sell
    int m_settings_tab = 0; // 0=gfx, 1=audio, 2=keys, 3=3D models, 4=admin, 5=movement, 6=admin sound, 7=theme
    int m_model_setting_index = 0;
    int m_model_scroll_row = 0;
    int m_model_entry_count = 33;
    int m_model_settings_subtab = 0;
    std::string m_model_animation_dropdown_action;
    int m_model_animation_dropdown_scroll_row = 0;
    int m_model_animation_dropdown_option_count = 0;
    irr::core::recti m_model_animation_dropdown_rect;
    int m_model_animation_actions_scroll_row = 0;
    int m_model_animation_actions_count = 0;
    int m_model_animation_actions_visible = 10;
    irr::core::recti m_model_animation_actions_rect;
    int m_quest_log_index = 0;
    int m_quest_giver_index = 0;
    int m_quest_list_scroll_row = 0;
    irr::core::recti m_quest_list_rect;
    irr::core::recti m_model_list_rect;
    int m_admin_sound_index = 0;
    int m_admin_sound_scroll_row = 0;
    irr::core::recti m_admin_sound_list_rect;
    std::string m_selected_talent_id = "minion_ranks";

    // Selection in inventory/character window
    std::string m_selected_source; // "inv", "equip", "bag"
    int m_selected_inv_idx = -1;
    std::string m_selected_slot_id;
    int m_selected_bag_idx = -1;

    // Chat, minimap, toast, graphics/audio mirrors
    std::string m_chat_filter = "all"; // "all", "combat"
    float m_minimap_zoom = 2.2f;
    std::string m_toast_text;
    float m_toast_timer = 0.0f;
    float m_autosave_timer = 0.0f;
    float m_ui_time = 0.0f;
    float m_frame_delta = 0.016f;

    std::string m_gfx_preset = "medium";
    float m_render_dist = 68.0f;
    bool m_shadows_on = false;
    int m_fps_limit = 60;
    float m_music_vol = 0.45f;
    float m_sfx_vol = 0.70f;
    bool m_muted = false;
    int m_resolution_width = 1280;
    int m_resolution_height = 720;
    bool m_fullscreen = false;
    bool m_dragging_dist_slider = false;
    bool m_dragging_music_slider = false;
    bool m_dragging_sfx_slider = false;
    bool m_dragging_sfx_item_slider = false;
    int m_sfx_category = -1; // -1=все, 0=бой, 1=окружение, 2=движение, 3=рыбалка, 4=интерфейс
    int m_sfx_selected_index = 0; // индекс в AudioSystem (0..68)
    int m_sfx_scroll_row = 0;
    int m_sfx_filtered_count = 0;
    irr::core::recti m_sfx_list_rect;
    irr::core::recti m_sfx_item_slider_rect;
    irr::core::recti m_dist_slider_rect;
    irr::core::recti m_music_slider_rect;
    irr::core::recti m_sfx_slider_rect;
    irr::core::recti m_xp_slider_rect;
    bool m_dragging_xp_slider = false;
    std::array<irr::core::recti, 6> m_admin_slider_rects{};
    int m_dragging_admin_slider = -1;

    std::vector<ClickZone> m_click_zones;
    std::vector<irr::core::recti> m_blocking_rects;
    TooltipData m_tooltip;
};

} // namespace necro
