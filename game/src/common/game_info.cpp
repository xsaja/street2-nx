#include "app/app.h"
#include "core/input.h"
#include "gpu/backend.h"
#include "kernel/kernel.h"
#include "menu.h"

namespace street2 {
void ScriptPad(int port, input::Pad& pad);  // pad_script.cpp
void PatchText(const std::string& name, std::vector<uint8_t>& bytes);  // text_patch.cpp

// the boot loading screen draws only the new piece of its bar each frame, over the frame before: without this the
// three flipped buffers each hold a different piece and it flickers
void Init() {
    gpu::g_swap_keeps_back_buffer = true;
    kernel::g_file_patch = PatchText;
    menu::InitSettings();
}

// unlock_tricks: the flag of the game's own cheat "All Tricks unlocked!" (0x972B0), which 0x35800 reads before a trick's
// lock and nothing saves. The cheat opens the saved locks too, so it is not called. Only what was set here is taken back.
void UnlockTricks() {
    static bool ours = false;
    const bool want = menu::g_unlock[menu::kTricks];
    if (want == ours) return;
    *static_cast<volatile uint8_t*>(kernel::HostPtr(0x340FD1)) = want;
    ours = want;
}

// after the scripted presses, so a test script can use the menu too
void Pad(int port, input::Pad& pad) {
    if (port == 0) UnlockTricks();
    ScriptPad(port, pad);
    menu::Filter(port, pad);
}
}

// what the runtime asks of the game; strings must be set, hooks may stay null
const app::GameInfo app::kGame = {
    .title = L"FIFA Street 2",               // window and splash
    .short_title = L"FIFA Street 2",              // message boxes
    .name = L"STREET2",                      // window classes, crash dumps, handover event
    .log = "street2",                        // log file prefix
    .settings = "street2-settings.toml",          // settings file beside the exe
    .splash = L"splash",                  // optional splash.png or splash.bmp beside the exe
    .missing = L"Put the game in the assets folder: its disc image (.iso), or default.xbe with its folders beside it.",
    .images = {{"default.xbe", "STREET2"}},  // each recompiled xbe and its exe, for title launches
    .options = {},                        // game settings kept in the settings file
    .load = menu::LoadSettings,           // reads more from the settings file's toml::table
    .save = menu::SaveSettings,           // writes more into it
    .init = street2::Init,                 // after the settings load, before the window and boot
    .loaded = nullptr,                    // image in memory, before its entry point runs
    .window = nullptr,                    // the game window is up
    .message = nullptr,                   // window messages first; true takes one
    .ui = menu::Draw,                     // ImGui drawing each frame
    .pad = street2::Pad,                   // the menu's buttons, and scripted test presses (pad_script.cpp) if asked for
    .rumble = nullptr,                    // changes a rumble before it is set
};
