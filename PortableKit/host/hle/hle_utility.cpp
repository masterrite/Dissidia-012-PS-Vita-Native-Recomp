// sceUtility dialogs: the on-screen keyboard and the message dialog. The
// save-data dialog is in hle_savedata.cpp. Both open the port's own
// (host/ui/text_input.hpp, host/ui/message_dialog.hpp) and wait for the
// player's answer.
#include "../profile.hpp"
#include "hle_common.hpp"
#include "state/save_state.hpp"
#include "utility_dialog.hpp"
#if defined(__vita__)
#include "platform/vita_platform.hpp"
#endif

#include "settings/settings.hpp"


#include "psprecomp/common.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace portablekit {
namespace {

// The on-screen keyboard's parameters, as the game's requests show them
// (<prefix>_TRACE_OSK): the common dialog header, then at 0x30 the number of
// fields, at 0x34 the address of the first, and at 0x38 a state word the
// keyboard keeps. Each field describes one text box.
namespace osk {
constexpr std::uint32_t kFieldCount = 0x30u;
constexpr std::uint32_t kFields = 0x34u;
constexpr std::uint32_t kState = 0x38u;
// Field offsets. Monster Hunter Portable 3rd, for one, asks for a name with
// input type 0xDF0F, one line, an empty description, a 13-unit output buffer
// and no limit.
constexpr std::uint32_t kInputType = 0x10u;
constexpr std::uint32_t kLines = 0x14u;
constexpr std::uint32_t kDescription = 0x1Cu;
constexpr std::uint32_t kInitialText = 0x20u;
constexpr std::uint32_t kOutputLength = 0x24u;  // UTF-16 units, the terminator included
constexpr std::uint32_t kOutputText = 0x28u;
constexpr std::uint32_t kResult = 0x2Cu;
constexpr std::uint32_t kOutputLimit = 0x30u;   // characters; 0: the buffer decides

constexpr std::uint32_t kResultCancelled = 1u;
constexpr std::uint32_t kResultChanged = 2u;
// The common header's result after a cancel.
constexpr std::uint32_t kDialogCancelled = 1u;
} // namespace osk

// Where the keyboard is in its life cycle (see utility_dialog.hpp):
//
//   InitStart -> INIT -> VISIBLE ... answer ... QUIT -> ShutdownStart -> FINISHED -> NONE
//
// The game polls GetStatus, and calls Update while the status is VISIBLE.
// Each poll moves INIT and FINISHED one step on; VISIBLE lasts until the
// answer is there: at once for a fixed name, when the player closes the
// keyboard otherwise.
struct OskAnswer {
    bool cancelled{};
    std::string text;  // UTF-8
};

struct OskState {
    std::uint32_t params{};
    std::uint32_t status{dialog_status::kNone};
    std::optional<OskAnswer> answer;
};

OskState &osk_state() {
    static OskState state;
    return state;
}

// <prefix>_TRACE_OSK: every call of the keyboard utility, with the words of
// its parameter block and of the first field, so their layout is read off the
// game rather than recalled.
bool trace_osk() {
    static const bool trace = portablekit::env("TRACE_OSK") != nullptr;
    return trace;
}

void dump_words(const psprecomp::GuestMemory &memory, const char *what, std::uint32_t address, std::uint32_t bytes) {
    if (address == 0u) return;
    for (std::uint32_t offset = 0; offset < bytes; offset += 16u) {
        std::cout << "[osk-trace]   " << what << " +" << std::hex << offset << ":";
        for (std::uint32_t i = offset; i < std::min(bytes, offset + 16u); i += 4u)
            std::cout << " " << psprecomp::hex32(memory.load32(address + i));
        std::cout << std::dec << "\n";
    }
}

void dump_utf16(const psprecomp::GuestMemory &memory, const char *what, std::uint32_t address) {
    if (address == 0u) return;
    std::cout << "[osk-trace]   " << what << " @" << psprecomp::hex32(address) << ":";
    for (std::uint32_t i = 0; i < 40u; ++i) {
        const std::uint16_t unit = memory.load16(address + i * 2u);
        std::cout << " " << std::hex << unit << std::dec;
        if (unit == 0u) break;
    }
    std::cout << "\n";
}

void trace_block(const psprecomp::GuestMemory &memory, std::uint32_t params) {
    if (params == 0u) return;
    const std::uint32_t size = std::min<std::uint32_t>(memory.load32(params), 0x100u);
    dump_words(memory, "params", params, size);
    const std::uint32_t count = memory.load32(params + osk::kFieldCount);
    const std::uint32_t field = memory.load32(params + osk::kFields);
    if (count == 0u || field == 0u) return;
    dump_words(memory, "field", field, 0x40u);
    for (std::uint32_t offset = 0; offset < 0x40u; offset += 4u) {
        const std::uint32_t word = memory.load32(field + offset);
        if ((word & 0x0F000000u) != 0x08000000u) continue;
        const std::string label = "field+" + std::to_string(offset) + " ->";
        dump_utf16(memory, label.c_str(), word);
    }
}

std::string read_utf16(const psprecomp::GuestMemory &memory, std::uint32_t address, std::size_t max_units = 512u) {
    std::string text;
    if (address == 0u) return text;
    for (std::size_t i = 0; i < max_units; ++i) {
        char32_t c = memory.load16(address + static_cast<std::uint32_t>(i) * 2u);
        if (c == 0u) break;
        if (c >= 0xD800u && c < 0xDC00u && i + 1u < max_units) {
            const char32_t low = memory.load16(address + static_cast<std::uint32_t>(i + 1u) * 2u);
            if (low >= 0xDC00u && low < 0xE000u) {
                c = 0x10000u + ((c - 0xD800u) << 10u) + (low - 0xDC00u);
                ++i;
            }
        }
        if (c < 0x80u) {
            text.push_back(static_cast<char>(c));
        } else if (c < 0x800u) {
            text.push_back(static_cast<char>(0xC0u | (c >> 6u)));
            text.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
        } else if (c < 0x10000u) {
            text.push_back(static_cast<char>(0xE0u | (c >> 12u)));
            text.push_back(static_cast<char>(0x80u | ((c >> 6u) & 0x3Fu)));
            text.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
        } else {
            text.push_back(static_cast<char>(0xF0u | (c >> 18u)));
            text.push_back(static_cast<char>(0x80u | ((c >> 12u) & 0x3Fu)));
            text.push_back(static_cast<char>(0x80u | ((c >> 6u) & 0x3Fu)));
            text.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
        }
    }
    return text;
}

// Writes UTF-8 text as UTF-16 with a terminator, in at most `capacity`
// units; characters that do not fit are dropped.
void write_utf16(psprecomp::GuestMemory &memory, std::uint32_t address, const std::string &text,
                 std::uint32_t capacity) {
    if (address == 0u || capacity == 0u) return;
    std::vector<std::uint16_t> units;
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        int extra = byte >= 0xF0u ? 3 : byte >= 0xE0u ? 2 : byte >= 0xC0u ? 1 : 0;
        char32_t c = extra == 3 ? byte & 0x07u : extra == 2 ? byte & 0x0Fu : extra == 1 ? byte & 0x1Fu : byte;
        ++i;
        for (; extra > 0 && i < text.size(); --extra, ++i) c = (c << 6u) | (static_cast<unsigned char>(text[i]) & 0x3Fu);
        const std::size_t needed = c >= 0x10000u ? 2u : 1u;
        if (units.size() + needed > capacity - 1u) break;
        if (c >= 0x10000u) {
            units.push_back(static_cast<std::uint16_t>(0xD800u + ((c - 0x10000u) >> 10u)));
            units.push_back(static_cast<std::uint16_t>(0xDC00u + ((c - 0x10000u) & 0x3FFu)));
        } else {
            units.push_back(static_cast<std::uint16_t>(c));
        }
    }
    units.push_back(0u);
    for (std::size_t i = 0; i < units.size(); ++i)
        memory.store16(address + static_cast<std::uint32_t>(i) * 2u, units[i]);
}

std::uint32_t field_address(const psprecomp::GuestMemory &memory, std::uint32_t params) {
    if (params == 0u || memory.load32(params + osk::kFieldCount) == 0u) return 0u;
    return memory.load32(params + osk::kFields);
}

// The most characters the field takes: its limit, or what its buffer holds
// besides the terminator.
std::size_t field_max_length(const psprecomp::GuestMemory &memory, std::uint32_t field) {
    const std::uint32_t capacity = memory.load32(field + osk::kOutputLength);
    const std::uint32_t limit = memory.load32(field + osk::kOutputLimit);
    const std::uint32_t room = capacity > 0u ? capacity - 1u : 0u;
    return limit != 0u ? std::min(limit, room) : room;
}

void set_status(psprecomp::GuestMemory &memory, std::uint32_t status) {
    osk_state().status = status;
    if (osk_state().params != 0u) memory.store32(osk_state().params + osk::kState, status);
}

// Hands the answer to the game: the text in the field's buffer and the
// field's result, then QUIT.
void deliver(psprecomp::GuestMemory &memory) {
    OskState &state = osk_state();
    const OskAnswer answer = std::move(*state.answer);
    state.answer.reset();
    const std::uint32_t field = field_address(memory, state.params);
    if (field != 0u) {
        if (!answer.cancelled) {
            const auto units = static_cast<std::uint32_t>(field_max_length(memory, field) + 1u);
            write_utf16(memory, memory.load32(field + osk::kOutputText), answer.text, units);
        }
        memory.store32(field + osk::kResult, answer.cancelled ? osk::kResultCancelled : osk::kResultChanged);
    }
    memory.store32(state.params + dialog_common::kResultOffset, answer.cancelled ? osk::kDialogCancelled : 0u);
    set_status(memory, dialog_status::kQuit);
    std::cout << "[osk] " << (answer.cancelled ? "cancelled" : "entered \"" + answer.text + "\"") << std::endl;
}

// One poll: returns the status to report and moves the life cycle on.
std::uint32_t poll(psprecomp::GuestMemory &memory) {
    OskState &state = osk_state();
    const std::uint32_t reported = state.status;
    switch (state.status) {
    case dialog_status::kInit: set_status(memory, dialog_status::kVisible); break;
    case dialog_status::kVisible:
#if defined(__vita__)
        if (!state.answer) {
            std::string entered;
            if (const int answer = vita::take_keyboard_answer(entered); answer >= 0)
                state.answer = OskAnswer{answer != 0, entered};
        }
#endif
        if (state.answer) deliver(memory);
        break;
    case dialog_status::kFinished:
        set_status(memory, dialog_status::kNone);
        state.params = 0u;
        break;
    default: break;
    }
    return reported;
}

// Opens the port's keyboard for the request, or answers at once with the
// fixed name when that is chosen or there is no window to type in.
void answer_request(psprecomp::GuestMemory &memory, std::uint32_t field) {
    OskState &state = osk_state();
    const settings::Settings &s = settings::current();
    const std::string initial = field != 0u ? read_utf16(memory, memory.load32(field + osk::kInitialText)) : "";
    const std::size_t max_length = field != 0u ? field_max_length(memory, field) : 0u;
#if defined(__vita__)
    if (field != 0u && max_length > 0u) {
        const std::string prompt = read_utf16(memory, memory.load32(field + osk::kDescription));
        vita::open_keyboard(prompt.empty() ? "Enter a name" : prompt, initial, max_length);
        std::cout << "[osk] on-screen keyboard open, up to " << max_length << " characters" << std::endl;
        return;
    }
#endif
    state.answer = OskAnswer{false, initial.empty() ? s.name : initial};
}

void register_osk(HleRegistrar &hle) {
    hle.add("sceUtility", "sceUtilityOskInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        OskState &state = osk_state();
        const std::uint32_t params = arg(ctx, 0);
        if (trace_osk()) {
            std::cout << "[osk-trace] InitStart " << psprecomp::hex32(params) << ", status " << state.status << "\n";
            trace_block(memory, params);
        }
        if (state.status != dialog_status::kNone) {
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        state.params = params;
        state.answer.reset();
        set_status(memory, dialog_status::kInit);
        answer_request(memory, field_address(memory, params));
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityOskUpdate", [](Runtime &rt, AllegrexContext &ctx) {
        if (trace_osk()) std::cout << "[osk-trace] Update(" << arg(ctx, 0) << "), status " << osk_state().status << "\n";
        if (osk_state().status == dialog_status::kVisible && osk_state().answer) deliver(rt.memory());
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityOskGetStatus", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t status = poll(rt.memory());
        if (trace_osk()) std::cout << "[osk-trace] GetStatus -> " << status << "\n";
        kernel().finish(ctx, status);
    });

    hle.add("sceUtility", "sceUtilityOskShutdownStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        OskState &state = osk_state();
        if (trace_osk()) {
            std::cout << "[osk-trace] ShutdownStart, status " << state.status << "\n";
            trace_block(memory, state.params);
        }
        if (state.status != dialog_status::kQuit) {
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        set_status(memory, dialog_status::kFinished);
        kernel().finish(ctx, 0u);
    });
}

// The shell's game-data install dialog.
//
// On a PSP this copies data from the disc to the memory stick while showing a
// progress bar. Nothing is copied here yet: the dialog runs its life cycle and
// reports success, so a game that waits for it gets on with its start-up
// instead of polling for ever.
//
// That is a real difference from hardware, and a game that then reads what it
// believes it installed will not find it. It says so once, and
// <prefix>_TRACE_SAVEDATA dumps the parameter block, which is how the
// structure's layout should be established - by reading what the game puts
// there, not by recalling it.
DialogLifecycle &gamedata_dialog() {
    static DialogLifecycle dialog;
    return dialog;
}

void register_gamedata_install(HleRegistrar &hle) {
    hle.add("sceUtility", "sceUtilityGamedataInstallInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        const std::uint32_t params = arg(ctx, 0);
        log_once("gamedata-install",
                 "[gamedata] the game asked the shell to install its data; the dialog reports success but "
                 "nothing has been copied, so anything the game expects to find installed is not there");
        if (portablekit::env("TRACE_SAVEDATA") != nullptr && params != 0u) {
            const std::uint32_t size = memory.load32(params + dialog_common::kSizeOffset);
            std::cout << "[gamedata] InitStart params=" << psprecomp::hex32(params) << " size=" << size << "\n";
            for (std::uint32_t offset = 0u; offset < std::min<std::uint32_t>(size, 0x100u); offset += 16u) {
                std::cout << "[gamedata]   +" << psprecomp::hex32(offset) << " ";
                for (std::uint32_t i = 0u; i < 16u; ++i)
                    std::cout << psprecomp::hex32(memory.load8(params + offset + i)).substr(8u) << " ";
                std::cout << "\n";
            }
        }
        if (params != 0u) memory.store32(params + dialog_common::kResultOffset, 0u);
        gamedata_dialog().start();
        kernel().finish(ctx, 0u);
    });
    hle.add("sceUtility", "sceUtilityGamedataInstallUpdate", [](Runtime &, AllegrexContext &ctx) {
        (void)gamedata_dialog().poll();
        kernel().finish(ctx, 0u);
    });
    hle.add("sceUtility", "sceUtilityGamedataInstallGetStatus", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, gamedata_dialog().poll());
    });
    hle.add("sceUtility", "sceUtilityGamedataInstallShutdownStart", [](Runtime &, AllegrexContext &ctx) {
        if (!gamedata_dialog().active()) {
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        (void)gamedata_dialog().shutdown();
        kernel().finish(ctx, 0u);
    });
    hle.add("sceUtility", "sceUtilityGamedataInstallAbort", [](Runtime &, AllegrexContext &ctx) {
        (void)gamedata_dialog().shutdown();
        kernel().finish(ctx, 0u);
    });
}

// SceUtilityMsgDialogParams, after the common dialog header.
namespace msg {
constexpr std::uint32_t kMode = 0x34u;         // 0: error code, 1: text
constexpr std::uint32_t kErrorValue = 0x38u;
constexpr std::uint32_t kMessage = 0x3Cu;      // char[512], UTF-8
constexpr std::uint32_t kOptions = 0x23Cu;
constexpr std::uint32_t kButtonPressed = 0x240u;
constexpr std::uint32_t kMinimumSize = 0x244u;

constexpr std::uint32_t kModeError = 0u;
// Option bits. A game's notice reads 0xA3: text, no sound, an OK button and
// no cancelling.
constexpr std::uint32_t kOptionYesNo = 0x10u;
constexpr std::uint32_t kOptionNoCancel = 0x80u;
constexpr std::uint32_t kOptionDefaultNo = 0x100u;
constexpr std::uint32_t kPressedYes = 1u;  // also what a notice's OK reports
constexpr std::uint32_t kPressedNo = 2u;
constexpr std::uint32_t kPressedBack = 3u;
} // namespace msg

// The message dialog. It is drawn by the port's interface over the running
// game (host/ui/message_dialog.hpp) and stays VISIBLE until the player
// answers; the answer, OK, Yes, No or Back, is what the game reads.
//
//   <prefix>_MSGDIALOG_ANSWERS=ok,no,yes,back
//       answers the next dialogs in order, without drawing them: for tests,
//       and for runs without a window. Each dialog takes the next answer.
//   <prefix>_MSGDIALOG_INSTANT=1
//       close to the old behaviour: nothing drawn and every dialog answered
//       at once, OK to a notice but No to a question, so that nothing such
//       as a save or an overwrite is ever confirmed without a person.
//
// With no window and no scripted answer left the dialog waits, as the PSP's
// would with nobody at the controls, and says so once.
struct MsgDialogState {
    std::uint32_t params{};
    std::uint32_t status{dialog_status::kNone};
    std::optional<std::uint32_t> answer;  // the button code to deliver
    bool question{};
    unsigned serial{};
};

MsgDialogState &msg_state() {
    static MsgDialogState state;
    return state;
}

const char *pressed_name(std::uint32_t pressed, bool question) {
    switch (pressed) {
    case msg::kPressedYes: return question ? "yes" : "ok";
    case msg::kPressedNo: return "no";
    case msg::kPressedBack: return "back";
    default: return "?";
    }
}

bool msgdialog_instant() {
    static const bool instant = [] {
        const char *text = portablekit::env("MSGDIALOG_INSTANT");
        return text != nullptr && *text != '\0' && *text != '0';
    }();
    return instant;
}

// The answers <prefix>_MSGDIALOG_ANSWERS still holds, the next one last.
std::vector<std::uint32_t> &scripted_answers() {
    static std::vector<std::uint32_t> answers = [] {
        std::vector<std::uint32_t> list;
        const char *text = portablekit::env("MSGDIALOG_ANSWERS");
        if (text == nullptr) return list;
        std::string item;
        const std::string all = std::string(text) + ",";
        for (const char c : all) {
            if (c != ',' && c != ';' && c != ' ') {
                item.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
                continue;
            }
            if (item.empty()) continue;
            if (item == "ok" || item == "yes") list.push_back(msg::kPressedYes);
            else if (item == "no") list.push_back(msg::kPressedNo);
            else if (item == "back") list.push_back(msg::kPressedBack);
            else std::cerr << "[msgdialog] MSGDIALOG_ANSWERS: \"" << item << "\" is not ok, yes, no or back\n";
            item.clear();
        }
        std::reverse(list.begin(), list.end());
        return list;
    }();
    return answers;
}

void msg_set_answer(std::uint32_t pressed, const char *by) {
    MsgDialogState &state = msg_state();
    state.answer = pressed;
    std::cerr << "[msgdialog] #" << state.serial << " -> " << pressed_name(pressed, state.question) << " (" << by
              << ")" << std::endl;
}

// Hands the answer to the game and reports QUIT.
void msg_deliver(psprecomp::GuestMemory &memory) {
    MsgDialogState &state = msg_state();
    const std::uint32_t pressed = *state.answer;
    state.answer.reset();
    if (state.params != 0u) {
        if (memory.load32(state.params + dialog_common::kSizeOffset) >= msg::kMinimumSize)
            memory.store32(state.params + msg::kButtonPressed, pressed);
        memory.store32(state.params + dialog_common::kResultOffset, 0u);
    }
    state.status = dialog_status::kQuit;
}

// One poll (GetStatus or Update): the status to report, then the next step.
std::uint32_t msg_poll(psprecomp::GuestMemory &memory) {
    MsgDialogState &state = msg_state();
    const std::uint32_t reported = state.status;
    switch (state.status) {
    case dialog_status::kInit: state.status = dialog_status::kVisible; break;
    case dialog_status::kVisible:
#if defined(__vita__)
        if (!state.answer) {
            if (const int answer = vita::take_dialog_answer(); answer >= 0)
                msg_set_answer(answer == 0 ? msg::kPressedYes : answer == 1 ? msg::kPressedNo : msg::kPressedBack,
                               "player");
        }
#endif
        if (state.answer) msg_deliver(memory);
        break;
    case dialog_status::kFinished:
        state.status = dialog_status::kNone;
        state.params = 0u;
        break;
    default: break;
    }
    return reported;
}

void msg_close_ui() {
#if defined(__vita__)
    vita::close_dialog();
#endif
}

// Where the answer comes from: the instant answer, the script, the player,
// or nobody yet.
void msg_ask(const std::string &text, bool question, bool default_no, bool allow_back) {
    MsgDialogState &state = msg_state();
    if (msgdialog_instant()) {
        msg_set_answer(question ? msg::kPressedNo : msg::kPressedYes, "MSGDIALOG_INSTANT");
        return;
    }
    if (std::vector<std::uint32_t> &script = scripted_answers(); !script.empty()) {
        const std::uint32_t pressed = script.back();
        script.pop_back();
        msg_set_answer(pressed, "MSGDIALOG_ANSWERS");
        return;
    }
#if defined(__vita__)
    (void)default_no;
    (void)state;
    vita::open_dialog(text, question, allow_back);
    return;
#else
    (void)text;
    (void)question;
    (void)default_no;
    (void)allow_back;
    (void)state;
#endif
    log_once("msgdialog-waiting",
             "[msgdialog] no window to draw the dialog in and no answer scripted; the game waits for an answer "
             "(<prefix>_MSGDIALOG_ANSWERS answers dialogs in order)");
}

void register_msg_dialog(HleRegistrar &hle) {
    hle.add("sceUtility", "sceUtilityMsgDialogInitStart", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        MsgDialogState &state = msg_state();
        const std::uint32_t params = arg(ctx, 0);
        if (state.status != dialog_status::kNone || params == 0u) {
            std::cerr << "[msgdialog] InitStart while a dialog is active (status " << state.status << ")\n";
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        const std::uint32_t size = memory.load32(params + dialog_common::kSizeOffset);
        const std::uint32_t mode = memory.load32(params + msg::kMode);
        const std::uint32_t options = size >= msg::kMinimumSize ? memory.load32(params + msg::kOptions) : 0u;
        const bool question = (options & msg::kOptionYesNo) != 0u;
        const bool default_no = (options & msg::kOptionDefaultNo) != 0u;
        std::string text;
        if (mode == msg::kModeError) {
            const std::uint32_t code = memory.load32(params + msg::kErrorValue);
            text = "An error has occurred.\n(" + psprecomp::hex32(code) + ")";
        } else {
            text = read_cstring(memory, params + msg::kMessage, 512u);
        }
        const unsigned serial = state.serial + 1u;
        state = MsgDialogState{};
        state.params = params;
        state.status = dialog_status::kInit;
        state.question = question;
        state.serial = serial;
        std::cerr << "[msgdialog] #" << serial << " \"" << text << "\"" << (mode == msg::kModeError ? " [error]" : "")
                  << (question ? " [yes/no]" : "") << (default_no ? " [default no]" : "")
                  << ((options & msg::kOptionNoCancel) != 0u ? " [no cancel]" : "")
                  << " options=" << psprecomp::hex32(options) << "\n";
        memory.store32(params + dialog_common::kResultOffset, 0u);
        msg_ask(text, question, default_no, (options & msg::kOptionNoCancel) == 0u);
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityMsgDialogUpdate", [](Runtime &rt, AllegrexContext &ctx) {
        (void)msg_poll(rt.memory());
        kernel().finish(ctx, 0u);
    });

    hle.add("sceUtility", "sceUtilityMsgDialogGetStatus", [](Runtime &rt, AllegrexContext &ctx) {
        kernel().finish(ctx, msg_poll(rt.memory()));
    });

    hle.add("sceUtility", "sceUtilityMsgDialogShutdownStart", [](Runtime &, AllegrexContext &ctx) {
        MsgDialogState &state = msg_state();
        if (state.status == dialog_status::kNone) {
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        if (state.status != dialog_status::kQuit)
            std::cerr << "[msgdialog] #" << state.serial << " shut down before it was answered\n";
        msg_close_ui();
        state.answer.reset();
        state.status = dialog_status::kFinished;
        kernel().finish(ctx, 0u);
    });

    // The game takes the dialog down itself: it quits with no answer.
    hle.add("sceUtility", "sceUtilityMsgDialogAbort", [](Runtime &, AllegrexContext &ctx) {
        MsgDialogState &state = msg_state();
        if (state.status != dialog_status::kVisible && state.status != dialog_status::kInit) {
            kernel().finish(ctx, kErrorUtilityInvalidStatus);
            return;
        }
        std::cerr << "[msgdialog] #" << state.serial << " aborted by the game\n";
        msg_close_ui();
        state.answer.reset();
        state.status = dialog_status::kQuit;
        kernel().finish(ctx, 0u);
    });
}

} // namespace

void register_utility(HleRegistrar &hle, const std::filesystem::path &memory_stick) {
    save_state::add({"dialogs", 1u, [](save_state::Archive &) {},
                     []() -> std::string {
                         return osk_state().status != dialog_status::kNone || msg_state().status != dialog_status::kNone ||
                                        gamedata_dialog().active() || savedata_active()
                                    ? "Not while a dialog is open or the game is saving."
                                    : "";
                     }});
    register_osk(hle);
    register_msg_dialog(hle);
    register_gamedata_install(hle);
    register_savedata(hle, memory_stick);
}

} // namespace portablekit
