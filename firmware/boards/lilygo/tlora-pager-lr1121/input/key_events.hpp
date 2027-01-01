#pragma once
#include "../app/controller.hpp"
#include "quadrature.hpp"
#include "button_debounce.hpp"
#include <array>
namespace meshable::pager_input {
// TCA8418 keyboard event byte: bit 7 press/release, bits 0..6 event code.
// Matrix dimensions, actual positions and modifiers are intentionally NOT guessed.
// `modifier` marks a key that is also held for chords (ALT on the Pager,
// v0.1.221): tapped alone it performs `action` when it is released; held, a
// second key performs that key's `chord` instead (`chorded` set) or nothing.
//
// Typing (v0.1.246). While the screen takes text, a letter key also gives the
// `symbol` printed on it, with ALT held or, as in LilyGO's own firmware, with
// the space bar held; and the `capital` key gives capitals: held with a letter,
// tapped for the next letter, tapped twice until it is tapped again.
struct Binding {
    bool mapped{};
    pager_app::Action action{};
    char character{};
    bool modifier{};
    bool chorded{};
    pager_app::Action chord{};
    char symbol{};
    bool capital{};
};
using KeyMap = std::array<Binding, 60>;
class Events final {
public:
    Events(pager_app::Controller& controller, const KeyMap& verified_map) noexcept
        : controller_(controller), map_(verified_map) {}
    // What was felt since the start, for the device check.
    struct Felt {
        unsigned keys{}, steps{}, presses{};
    };
    const Felt& felt() const noexcept { return felt_; }
    pager_app::ActionResult keyboard(std::uint8_t raw) noexcept {
        using namespace pager_app;
        if (fault_) return ActionResult::consumed;
        const unsigned code = raw & 0x7fu;
        const bool press = (raw & 0x80u) != 0;
        if (raw == 0) return ActionResult::consumed;  // empty FIFO sentinel, not a key
        // Only the possible 6x10 event range; all other events require recovery.
        if (code == 0 || code > map_.size()) {
            invalidate();
            return ActionResult::rejected;
        }
        felt_.keys += press;
        const auto& b = map_[code - 1];
        if (b.mapped && b.modifier) return modifier_key(code - 1, press, b);
        const bool typing = controller_.typing();
        if (!typing) set_capitals(Capitals::off);
        if (modifier_down_ && press) {  // a chord: the second key never acts alone
            modifier_used_ = true;
            if (b.mapped && b.symbol && typing)
                return controller_.key(code - 1, true, Action::character, b.symbol);
            if (b.mapped && b.chorded) return controller_.key(code - 1, true, b.chord, 0);
            (void)controller_.modifier(code - 1, true);
            return ActionResult::consumed;
        }
        if (b.mapped && b.capital && (press ? typing : capital_down_))
            return capital_key(code - 1, press);
        if (b.mapped && b.character == ' ' && (press ? typing : space_down_))
            return space_key(code - 1, press);
        if (press && space_down_ && space_symbol(b))
            return controller_.key(code - 1, true, Action::character, b.symbol);
        if (!b.mapped) {  // unassigned keys still take part in held-key/wake protection
            controller_.key(code - 1, press, Action::character, 0);
            return ActionResult::consumed;
        }
        return controller_.key(code - 1, press, b.action,
                               press && typing ? letter(b.character) : b.character);
    }
    // The time of the keys that follow; only the space bar needs it.
    void time(std::uint64_t now_ms) noexcept { now_ = now_ms; }
    pager_app::ActionResult encoder_button(bool pressed) noexcept {
        if (fault_) return pager_app::ActionResult::consumed;
        if (button_.attached()) return pager_app::ActionResult::rejected;
        legacy_button_held_ = pressed;
        return controller_.key(60, pressed, wheel_action(pressed));
    }
    bool attach_button(std::uint64_t now, std::uint32_t stable_ms, std::uint32_t max_gap_ms,
                       bool verified_released) noexcept {
        return !fault_ && !legacy_button_held_ &&
               button_.attach(now, revision(), stable_ms, max_gap_ms, verified_released);
    }
    pager_app::ActionResult button_sample(bool pressed, std::optional<std::uint64_t> now) noexcept {
        using namespace pager_app;
        if (fault_) return ActionResult::consumed;
        const auto edge = button_.sample(pressed, now, revision());
        if (edge == ButtonDebounce::Edge::fault) {
            invalidate();
            return ActionResult::rejected;
        }
        if (edge == ButtonDebounce::Edge::none) return ActionResult::consumed;
        const bool press = edge == ButtonDebounce::Edge::press;
        felt_.presses += press;
        const auto result = controller_.key(60, press, wheel_action(press));
        button_.dispatched(revision());
        return result;
    }
    // Legacy detents are synthetic-only once raw capture is attached.
    pager_app::ActionResult detent(bool forward) noexcept {
        if (fault_) return pager_app::ActionResult::consumed;
        if (encoder_.attached()) return pager_app::ActionResult::rejected;
        if (modifier_down_) modifier_used_ = true;
        return controller_.rotate(forward);
    }
    // Caller verifies detent phase, direction, sample clock and continuity.
    bool attach_encoder(std::uint8_t phase, bool increasing_forward, std::uint64_t now,
                        std::uint32_t max_gap_ms, bool verified) noexcept {
        if (fault_ || !max_gap_ms ||
            !encoder_.attach(phase, increasing_forward, revision(), verified))
            return false;
        encoder_last_ = now;
        encoder_gap_ = max_gap_ms;
        return true;
    }
    pager_app::ActionResult encoder_sample(std::uint8_t phase,
                                           std::optional<std::uint64_t> now) noexcept {
        using namespace pager_app;
        if (fault_ || !encoder_.attached()) return ActionResult::consumed;
        if (!now || *now < encoder_last_ || *now - encoder_last_ > encoder_gap_) {
            invalidate();
            return ActionResult::rejected;
        }
        encoder_last_ = *now;
        const auto step = encoder_.sample(phase, revision());
        if (step == Quadrature::Step::fault) {
            invalidate();
            return ActionResult::rejected;
        }
        if (step == Quadrature::Step::none) return ActionResult::consumed;
        ++felt_.steps;
        if (modifier_down_) modifier_used_ = true;
        const auto result = controller_.rotate(step == Quadrature::Step::forward);
        // Rebase at the just-observed anchor without treating it as new input.
        (void)encoder_.sample(phase, revision());
        return result;
    }
    void invalidate() noexcept {
        encoder_.invalidate();
        button_.invalidate();
        legacy_button_held_ = false;
        fault_ = true;
        release_modifier();
        release_typing();
        controller_.input_fault();
    }
    bool recover(bool verified_all_released) noexcept {
        if (!controller_.recover_input(verified_all_released)) return false;
        encoder_.invalidate();
        button_.invalidate();
        legacy_button_held_ = false;
        fault_ = false;
        release_modifier();
        release_typing();
        return true;
    }
    bool fault() const noexcept { return fault_; }
    bool modifier_held() const noexcept { return modifier_down_; }
    std::uint64_t revision() const noexcept { return controller_.input_revision(); }

private:
    // ALT tapped alone is Back on release; ALT held makes the next key a chord.
    pager_app::ActionResult modifier_key(unsigned id, bool press, const Binding& b) noexcept {
        using pager_app::ActionResult;
        if (press) {
            if (modifier_down_) return ActionResult::consumed;  // repeated press event
            modifier_down_ = true;
            modifier_used_ = false;
            modifier_live_ = controller_.modifier(id, true);
            return ActionResult::consumed;
        }
        (void)controller_.modifier(id, false);
        const bool tap = modifier_down_ && modifier_live_ && !modifier_used_;
        release_modifier();
        if (!tap) return ActionResult::consumed;
        const auto result = controller_.key(id, true, b.action, b.character);
        (void)controller_.key(id, false, b.action, b.character);
        return result;
    }
    using Capitals = contacts::Capitals;
    // Shorter than this, the space bar and the next letter just overlapped.
    static constexpr std::uint64_t space_hold_ms = 250;

    void set_capitals(Capitals c) noexcept {
        if (capitals_ == c) return;
        capitals_ = c;
        controller_.show_capitals(c);
    }
    pager_app::ActionResult capital_key(unsigned id, bool press) noexcept {
        using pager_app::ActionResult;
        if (press) {
            capital_down_ = true;
            capital_used_ = !controller_.modifier(id, true);  // the press that wakes is no wish
            return ActionResult::consumed;
        }
        capital_down_ = false;
        (void)controller_.modifier(id, false);
        if (!capital_used_)
            set_capitals(capitals_ == Capitals::off    ? Capitals::next
                         : capitals_ == Capitals::next ? Capitals::locked
                                                       : Capitals::off);
        return ActionResult::consumed;
    }
    char letter(char c) noexcept {
        if (c < 'a' || c > 'z' || (!capital_down_ && capitals_ == Capitals::off)) return c;
        if (capital_down_)
            capital_used_ = true;
        else if (capitals_ == Capitals::next)
            set_capitals(Capitals::off);
        return static_cast<char>(c - 'a' + 'A');
    }
    // A space is typed when the bar is let go, or as soon as another key
    // follows quickly; held a moment longer, that key gives its symbol.
    pager_app::ActionResult space_key(unsigned id, bool press) noexcept {
        using pager_app::ActionResult;
        if (press) {
            space_down_ = true;
            space_symbols_ = false;
            space_at_ = now_;
            space_used_ = !controller_.modifier(id, true);
            return ActionResult::consumed;
        }
        space_down_ = false;
        (void)controller_.modifier(id, false);
        return space_used_ ? ActionResult::consumed : controller_.type(' ');
    }
    // The next key while the space bar is down: true when it gives its symbol.
    bool space_symbol(const Binding& b) noexcept {
        if (!space_used_) {
            space_used_ = true;
            if (b.mapped && b.symbol && now_ - space_at_ >= space_hold_ms)
                space_symbols_ = true;
            else
                (void)controller_.type(' ');
        }
        return space_symbols_ && b.mapped && b.symbol;
    }
    // ALT with the wheel press is Confirm, as ALT+Enter.
    pager_app::Action wheel_action(bool press) noexcept {
        if (modifier_down_ && press) {
            modifier_used_ = true;
            wheel_chord_ = true;
        }
        const bool chord = wheel_chord_;
        if (!press) wheel_chord_ = false;
        return chord ? pager_app::Action::confirm : pager_app::Action::select;
    }
    void release_modifier() noexcept { modifier_down_ = modifier_used_ = modifier_live_ = false; }
    void release_typing() noexcept {
        capital_down_ = space_down_ = false;
        set_capitals(Capitals::off);
    }
    bool modifier_down_{}, modifier_used_{}, modifier_live_{}, wheel_chord_{};
    bool capital_down_{}, capital_used_{}, space_down_{}, space_used_{}, space_symbols_{};
    Capitals capitals_{};
    std::uint64_t now_{}, space_at_{};
    pager_app::Controller& controller_;
    const KeyMap map_;
    Quadrature encoder_;
    ButtonDebounce button_;
    bool legacy_button_held_{}, fault_{};
    Felt felt_{};
    std::uint64_t encoder_last_{};
    std::uint32_t encoder_gap_{};
};
}  // namespace meshable::pager_input
