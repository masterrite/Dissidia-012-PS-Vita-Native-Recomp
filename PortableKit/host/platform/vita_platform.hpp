// PS Vita platform layer (vita_platform.cpp): the program's entry point, the
// controls, and a status screen that shares the display with the renderer
// (gpu/gxm_renderer.cpp). Only built for the Vita (__vita__).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace portablekit::vita {

struct Pad {
    std::uint32_t buttons{};  // PSP button bits (the Vita's are the same for these)
    std::uint8_t lx{0x80}, ly{0x80}, rx{0x80}, ry{0x80};
};

// The controls as they are now.
[[nodiscard]] Pad read_pad();

// The guest flipped its framebuffer (sceDisplaySetFrameBuf): one game frame.
void note_flip();

// Whether the game's picture has the screen (else the status screen has).
[[nodiscard]] bool game_picture_shown();
// A dialog (a message, a question, a list, the keyboard) covers the whole
// screen with its dimmed snapshot of the game: the renderer skips drawing.
[[nodiscard]] bool dialog_covers_game();
void show_game_picture(bool shown);

// The game's message dialog (sceUtilityMsgDialog): shown in place of the
// picture until cross or circle answers it. take_dialog_answer() gives 0 for
// yes or OK, 1 for no, 2 for back, and -1 while there is no answer.
void open_dialog(const std::string &text, bool question, bool allow_back);
// A list to choose from (the save-data screens), shown the same way: up and
// down move, cross takes a selectable row, circle goes back.
// take_dialog_answer() then gives the row, -2 for back, -1 while unanswered.
struct ListRow {
    std::string title, detail;
    bool selectable{true};
    // A save's own picture (ICON0.PNG as it is on the card) and the lines
    // under its title; with either, the list is drawn as the PSP's save screen.
    std::vector<std::uint8_t> icon_png;
    // Or the picture's file: read and decoded on the list's own thread when the
    // row is first shown, so opening a list of many saves costs the game
    // nothing for them.
    std::string icon_path;
    std::vector<std::string> lines;
    // (open_list decodes icon_png into these.)
    std::vector<std::uint32_t> icon_big, icon_small;
    int icon_w{}, icon_h{};
};
// Whether a dialog, list or keyboard is on the screen.
[[nodiscard]] bool dialog_is_open();
// How many times a dialog has been drawn since the program started.
[[nodiscard]] unsigned dialog_draws();
void open_list(const std::string &title, std::vector<ListRow> rows, int cursor);
// The PSP's on-screen keyboard (name entry). take_keyboard_answer() gives 0
// with the text once it is confirmed, 1 when cancelled, -1 until then.
void open_keyboard(const std::string &title, const std::string &initial, std::size_t max_length);
[[nodiscard]] int take_keyboard_answer(std::string &entered);
[[nodiscard]] int take_dialog_answer();
void close_dialog();

// A short line the status screen shows under its numbers (the current state).
void set_status(const std::string &text);

// The game's thread (the program's main thread, where all the game's code
// runs): how long it has run on its core and how often something took that
// core from it, totals since it started. False when they cannot be read
// (before main has recorded the thread, or the system refused).
struct ThreadTimes {
    std::uint64_t run_us{};
    std::uint32_t interrupt_preempts{}, thread_preempts{};
};
[[nodiscard]] bool game_thread_times(ThreadTimes &out);

} // namespace portablekit::vita
