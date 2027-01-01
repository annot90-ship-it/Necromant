#pragma once

namespace necro {
void start_windows_splash();
void stop_windows_splash();
void align_windows_splash(void* game_window); // take the exact place and size of the game window
void set_splash_progress(float value); // 0..1
} // namespace necro
