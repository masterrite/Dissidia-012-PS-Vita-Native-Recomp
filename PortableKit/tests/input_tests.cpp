// Keyboard and mouse bindings, and the stick's mapping to the PSP nub,
// without SDL or game data.
#include "input/bindings.hpp"
#include "input/stick.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <cstdint>
#include <iostream>
#include <array>
#include <set>

namespace {
using namespace portablekit::input;
int failures{};

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

Slots slots_of(const Bindings &b, Action action) { return b[static_cast<std::size_t>(action)]; }

void test_names() {
    check(name(key(26)) == "W" && from_name("w") == key(26), "letters round-trip, ignoring case");
    check(name(key(225)) == "Left Shift" && from_name("left shift") == key(225), "modifiers have their names");
    check(name(key(40)) == "Enter" && from_name("Return") == key(40), "Enter also answers to SDL's Return");
    check(name(mouse_button(1)) == "Mouse Left" && from_name("Mouse Right") == mouse_button(3),
          "mouse buttons are named by their place");
    check(name(key(300)) == "Key 300" && from_name("Key 300") == key(300), "unnamed positions keep their number");
    check(from_name("Nonsense") == kNone && from_name("") == kNone, "unknown names are refused");
    for (std::uint16_t position = 1; position < kKeyPositions; ++position)
        if (from_name(name(key(position))) != key(position)) {
            check(false, "every key position round-trips through its name");
            break;
        }
}

void test_settings_spelling() {
    Slots slots{};
    check(parse("Mouse Right / F", slots) && slots[0] == mouse_button(3) && slots[1] == key(9),
          "two bindings separated by a slash");
    check(format(slots) == "Mouse Right / F", "and written back the same way");
    check(parse("/ / F", slots) && slots[0] == key(56) && slots[1] == key(9), "the slash key itself is a name");
    check(parse("F / /", slots) && slots[1] == key(56), "also as the second binding");
    check(parse("", slots) && slots[0] == kNone && slots[1] == kNone, "empty means unbound");
    check(format(slots).empty(), "and unbound is written empty");
    slots = {key(4), kNone};
    check(!parse("A / B / C", slots) && slots[0] == key(4), "three bindings are refused, leaving the old ones");
    check(!parse("Q / Nonsense", slots) && slots[0] == key(4), "an unknown name refuses the whole value");
    const Bindings &defaults = default_bindings();
    for (std::size_t i = 0; i < kActions; ++i) {
        Slots back{};
        check(parse(format(defaults[i]), back) && back == defaults[i], "every default round-trips");
    }
}

void test_layouts() {
    for (const Bindings *layout : {&default_bindings(), &classic_bindings()}) {
        std::set<Binding> seen;
        bool unique = true;
        for (const Slots &slots : *layout)
            for (const Binding binding : slots)
                if (binding != kNone && !seen.insert(binding).second) unique = false;
        check(unique, "no key does two things in a shipped layout");
    }
    const Bindings &d = default_bindings();
    check(slots_of(d, Action::StickUp)[0] == from_name("W") && slots_of(d, Action::StickLeft)[0] == from_name("A") &&
              slots_of(d, Action::StickDown)[0] == from_name("S") && slots_of(d, Action::StickRight)[0] == from_name("D"),
          "the default moves on W A S D");
    check(slots_of(d, Action::Triangle)[0] == mouse_button(1), "the left mouse button attacks");
    const Bindings &c = classic_bindings();
    check(slots_of(c, Action::StickUp)[0] == from_name("I") && slots_of(c, Action::Circle)[0] == from_name("X") &&
              slots_of(c, Action::Cross)[0] == from_name("Z") && slots_of(c, Action::R)[0] == from_name("W") &&
              slots_of(c, Action::Select)[0] == from_name("Right Shift") &&
              slots_of(c, Action::Select)[1] == from_name("Backspace"),
          "the classic layout is the one earlier versions had");
}

void test_assign() {
    Bindings b = default_bindings();
    assign(b, Action::Cross, key(9));  // F, which ○ has
    check(slots_of(b, Action::Cross)[0] == key(44) && slots_of(b, Action::Cross)[1] == key(9),
          "a new key fills the free slot");
    check(slots_of(b, Action::Circle)[0] == mouse_button(3) && slots_of(b, Action::Circle)[1] == kNone,
          "and leaves the control that had it");
    assign(b, Action::Cross, key(10));
    check(slots_of(b, Action::Cross)[0] == key(44) && slots_of(b, Action::Cross)[1] == key(10),
          "with both slots full the second is replaced");
    assign(b, Action::Cross, key(44));
    check(slots_of(b, Action::Cross)[0] == key(10) && slots_of(b, Action::Cross)[1] == kNone,
          "pressing a key the control has removes it");
    assign(b, Action::Cross, kNone);
    check(slots_of(b, Action::Cross)[0] == key(10), "nothing pressed changes nothing");
}

void test_read() {
    const Bindings &d = default_bindings();
    std::set<Binding> held;
    const auto read_held = [&] { return read(d, [&](Binding b) { return held.count(b) != 0u; }); };
    check(read_held().buttons == 0u && read_held().stick_x == 0 && read_held().camera_x == 0, "nothing held, nothing pressed");
    held = {from_name("W"), from_name("D")};
    PadInput pad = read_held();
    check(pad.stick_x == 127 && pad.stick_y == -127, "W and D push the stick up and right");
    held = {from_name("A"), from_name("D")};
    check(read_held().stick_x == 0, "opposite keys cancel");
    held = {mouse_button(1), mouse_button(3), from_name("Left Shift"), from_name("Q")};
    check(read_held().buttons == (0x1000u | 0x2000u | 0x0200u | 0x0100u), "mouse buttons and keys press their buttons");
    held = {from_name("F")};
    check(read_held().buttons == 0x2000u, "either binding of a control presses it");
    held = {from_name("J"), from_name("K")};
    pad = read_held();
    check(pad.camera_x == -127 && pad.camera_y == 127 && pad.buttons == 0u, "camera keys push the second stick");
    held = {from_name("Up"), from_name("Right"), from_name("Enter"), from_name("Backspace")};
    check(read_held().buttons == (0x0010u | 0x0020u | 0x0008u | 0x0001u), "D-pad, START and SELECT");
    check(d[static_cast<std::size_t>(Action::Jump)][0] == kNone, "Jump is unbound by default");
    Bindings with_jump = d;
    with_jump[static_cast<std::size_t>(Action::Jump)] = {from_name("V"), kNone};
    pad = read(with_jump, [&](Binding b) { return b == from_name("V"); });
    check(pad.jump && pad.buttons == 0u, "Jump is reported as itself, the tilt buttons are the renderer's to add");
    held = {from_name("1"), from_name("3")};
    pad = read_held();
    check(pad.extra == (kExtraL2 | kExtraR2) && pad.buttons == 0u,
          "1 and 3 press the extra buttons L2 and R2, and nothing the PSP has");
    check(d[static_cast<std::size_t>(Action::L3)][0] == kNone && d[static_cast<std::size_t>(Action::R3)][0] == kNone,
          "L3 and R3 are unbound on the keyboard by default");
    check(extra_bit(Action::L2) == kExtraL2 && extra_bit(Action::R3) == kExtraR3 && extra_bit(Action::Cross) == 0u &&
              extra_bit(Action::Jump) == 0u,
          "only the extra buttons' actions press extra bits");
    held = {from_name("Space"), from_name("1")};
    pad = read_held();
    check(pad.buttons == 0x4000u && pad.extra == kExtraL2, "PSP and extra buttons together");
}

void test_mouse_turn() {
    MouseTurn t = mouse_turn(10.0f, -20.0f, 0.1f, false, false, 1.0f);
    check(std::fabs(t.yaw - 1.0f) < 1e-5f && std::fabs(t.pitch + 2.0f) < 1e-5f,
          "right turns right and forward looks up, by the sensitivity");
    t = mouse_turn(10.0f, -20.0f, 0.1f, true, true, 0.5f);
    check(std::fabs(t.yaw + 0.5f) < 1e-5f && std::fabs(t.pitch - 1.0f) < 1e-5f, "inversion and the aim's share apply");
}

// The stick at `degrees` (counterclockwise from right, up being negative Y as
// on a gamepad) and `length`, as the nub's bytes.
stick::Nub nub_at(float degrees, float length, bool square = true) {
    const float r = degrees * 3.14159265f / 180.0f;
    return stick::to_nub(length * std::cos(r), -length * std::sin(r), {0.15f, stick::kFullDeflection, square});
}

bool is(stick::Nub n, int x, int y) { return n.x == x && n.y == y; }

void test_stick() {
    check(stick::nub_offset(-1.0f) == -128 && stick::nub_offset(1.0f) == 127 && stick::nub_offset(0.0f) == 0,
          "each end of an axis reaches the end of the byte: 0 and 255 about 0x80");
    check(stick::nub_offset(-3.0f) == -128 && stick::nub_offset(3.0f) == 127 && stick::nub_offset(std::numeric_limits<float>::quiet_NaN()) == 0,
          "out of range is clamped, NaN is the centre");
    check(stick::nub_offset(0.5f) == 64 && stick::nub_offset(-0.5f) == -64, "rounded to the nearest step");

    // Full tilt: every direction reaches the edge of the square, a diagonal
    // its corner; the direction is kept.
    check(is(nub_at(0.0f, 1.0f), 255, 128), "full right is 255");
    check(is(nub_at(90.0f, 1.0f), 128, 0), "full up is 0");
    check(is(nub_at(180.0f, 1.0f), 0, 128), "full left is 0, not 1");
    check(is(nub_at(270.0f, 1.0f), 128, 255), "full down is 255");
    check(is(nub_at(45.0f, 1.0f), 255, 0) && is(nub_at(135.0f, 1.0f), 0, 0) && is(nub_at(225.0f, 1.0f), 0, 255) &&
              is(nub_at(315.0f, 1.0f), 255, 255),
          "a full diagonal is the nub's corner");
    // tan 22.5 = 0.4142: 53 steps from the centre on the short axis.
    check(is(nub_at(22.5f, 1.0f), 255, 75), "22.5 degrees: the long axis full, the short one at tan 22.5");
    check(is(nub_at(67.5f, 1.0f), 181, 0), "67.5 degrees: the same, the other way round");

    // Without the square, the circle is passed on as it is (cos 45 = 0.7071).
    check(is(nub_at(45.0f, 1.0f, false), 218, 37), "the switch off: a full diagonal is about 0.71 on each axis");
    check(is(nub_at(0.0f, 1.0f, false), 255, 128), "and a straight push is unchanged");

    // The dead zone is on the length, so a diagonal is never cut where a
    // straight push of the same length is not.
    check(is(nub_at(45.0f, 0.14f), 128, 128) && is(nub_at(0.0f, 0.14f), 128, 128), "inside the dead zone: the centre");
    const stick::Nub small = nub_at(45.0f, 0.2f);
    check(small.x > 128 && small.y < 128 && small.x - 128 == 128 - small.y,
          "just past the dead zone a diagonal moves both axes equally (a per-axis dead zone would cut both)");
    // Half tilt: (0.5 - 0.15) / (0.95 - 0.15) = 0.4375 of the way, on each axis
    // at a diagonal once squared.
    check(is(nub_at(45.0f, 0.5f), 184, 72) && is(nub_at(0.0f, 0.5f), 184, 128), "half tilt: the same reach any way");
    check(is(nub_at(0.0f, 0.96f), 255, 128) && is(nub_at(45.0f, 0.96f), 255, 0),
          "a stick stopping a little short of its edge still reaches full");
    check(is(nub_at(45.0f, 1.3f), 255, 0), "beyond the circle (a squarish gate) stays at the corner");

    // Over every angle and length: the square keeps the direction, makes the
    // longer axis the length, and never moves backwards as the push grows.
    bool direction = true;
    bool longer_is_length = true;
    bool monotonic = true;
    for (int degrees = 0; degrees < 360; degrees += 3) {
        const float r = static_cast<float>(degrees) * 3.14159265f / 180.0f;
        int last_reach = 0;
        for (int step = 0; step <= 20; ++step) {
            const float length = static_cast<float>(step) / 20.0f;
            const stick::Vector v = stick::deflection(length * std::cos(r), length * std::sin(r), 0.15f);
            const stick::Vector q = stick::to_square(v);
            const float v_length = std::hypot(v.x, v.y);
            if (v_length > 1e-3f) {
                direction = direction && std::fabs(std::atan2(q.y, q.x) - std::atan2(v.y, v.x)) < 1e-4f;
                longer_is_length =
                    longer_is_length && std::fabs(std::max(std::fabs(q.x), std::fabs(q.y)) - v_length) < 1e-4f;
            }
            const stick::Nub n = nub_at(static_cast<float>(degrees), length);
            const int reach = std::max(std::abs(n.x - 128), std::abs(n.y - 128));
            monotonic = monotonic && reach >= last_reach;
            last_reach = reach;
        }
    }
    check(direction, "the square keeps the stick's direction");
    check(longer_is_length, "the square's longer axis is the stick's length");
    check(monotonic, "a bigger push never reaches less far");

    const stick::Vector at_once = stick::deflection(0.96f, 0.0f, 0.95f, 0.95f);
    check(at_once.x == 1.0f && at_once.y == 0.0f, "a dead zone at the full point: full at once past it");
}

} // namespace

void test_keep_saved() {
    // A file from before Jump existed: it holds Space on ×, and Jump's new
    // default of Space must not press both.
    Bindings b = default_bindings();
    b[static_cast<std::size_t>(Action::Jump)] = {from_name("Space"), from_name("V")};
    b[static_cast<std::size_t>(Action::Cross)] = {from_name("Space"), kNone};
    std::array<bool, kActions> saved{};
    saved.fill(true);
    saved[static_cast<std::size_t>(Action::Jump)] = false;
    keep_saved(b, saved);
    check(b[static_cast<std::size_t>(Action::Cross)][0] == from_name("Space"), "the saved binding stays");
    check(b[static_cast<std::size_t>(Action::Jump)][0] == from_name("V") &&
              b[static_cast<std::size_t>(Action::Jump)][1] == kNone,
          "a default another control holds is dropped, and the rest moves up");
    Bindings untouched = default_bindings();
    std::array<bool, kActions> none{};
    keep_saved(untouched, none);
    check(untouched == default_bindings(), "nothing saved, nothing changes");
    const char *names[] = {"Left", "Right", "A", "D", "Space", "Left Shift", "Right Shift", "Enter", "Z", "C",
                           "X", "Tab", "P", "Backspace", "Up", "Down", "W", "S", "Q", "E"};
    bool all = true;
    for (const char *name : names) all = all && from_name(name) != kNone;
    check(all, "every key a game's keyboard defaults name by name is known");
}

int main() {
    test_keep_saved();
    test_names();
    test_settings_spelling();
    test_layouts();
    test_assign();
    test_read();
    test_mouse_turn();
    test_stick();
    std::cout << (failures ? "FAIL" : "PASS") << ": input bindings (" << failures << " failures)\n";
    return failures ? 1 : 0;
}
