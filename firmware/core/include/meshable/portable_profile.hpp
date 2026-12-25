#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Opt-in, readable offline notebook. Never a credential or radio identity.
namespace meshable::portable {
using Text = std::array<char, 321>;
struct Profile {
    std::array<char, 21> name{};
    Text draft{}, note{};
    bool reading{};
};
using Record = std::array<std::uint8_t, 704>;
enum class Read { missing, ok, torn, error, short_header };
using ProfileId = std::array<std::uint8_t, 16>;
struct Media {
    virtual ProfileId new_id() = 0;
    virtual Read read(unsigned slot, Record& out) = 0;
    virtual bool write(unsigned slot, const Record& data, bool create) = 0;
    virtual bool same() = 0;
    virtual bool eject() = 0;

protected:
    ~Media() = default;
};

inline std::uint32_t checksum(const Record& r) {
    std::uint32_t v = ~0u;
    for (unsigned i = 0; i < 700; ++i) {
        v ^= r[i];
        for (int b = 0; b < 8; ++b)
            v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0u);
    }
    return ~v;
}
inline void put32(Record& r, unsigned pos, std::uint32_t n) {
    for (unsigned i = 0; i < 4; ++i)
        r[pos + i] = static_cast<std::uint8_t>(n >> (8 * i));
}
inline std::uint32_t get32(const Record& r, unsigned pos) {
    std::uint32_t n = 0;
    for (unsigned i = 0; i < 4; ++i)
        n |= std::uint32_t(r[pos + i]) << (8 * i);
    return n;
}
template <std::size_t N>
bool valid_text(const Record& r, unsigned pos) {
    bool end = false;
    for (unsigned i = 0; i < N; ++i) {
        const auto c = r[pos + i];
        if (!c)
            end = true;
        else if (end || c < 32 || c > 126)
            return false;
    }
    return end;
}
class Journal {
    Media& media_;
    Record slots_[2]{}, scratch_{}, check_{};
    Read status_[2]{};
    int current_ = -1;
    bool ready_{}, recovered_{}, read_only_{};
    static bool v2(const Record& r) { return r[7] == '2'; }
    static bool valid(const Record& r) {
        if (get32(r, 700) != checksum(r) || !get32(r, 8) || r[12] > 1 || r[13] <= 32 ||
            !valid_text<21>(r, 13) || !valid_text<321>(r, 34) || !valid_text<321>(r, 355))
            return false;
        bool tagged = false;
        for (unsigned i = 676; i < 692; ++i)
            tagged |= r[i] != 0;
        if (tagged != v2(r)) return false;
        for (unsigned i = 692; i < 700; ++i)
            if (r[i]) return false;
        return true;
    }

public:
    explicit Journal(Media& m) : media_(m) {}
    bool recovered() const { return recovered_; }
    bool read_only() const { return read_only_; }
    static bool representable(const Profile& p) {
        auto valid_text_field = [](const auto& field) {
            bool end = false;
            for (unsigned char c : field) {
                if (!c)
                    end = true;
                else if (end || c < 32 || c > 126)
                    return false;
            }
            return end;
        };
        return p.name[0] > 32 && valid_text_field(p.name) && valid_text_field(p.draft) &&
               valid_text_field(p.note);
    }
    void clear() {
        slots_[0].fill(0);
        slots_[1].fill(0);
        scratch_.fill(0);
        check_.fill(0);
        current_ = -1;
        ready_ = false;
    }
    Read load(Profile& out) {
        out = {};
        recovered_ = read_only_ = false;
        ready_ = false;
        current_ = -1;
        if (!media_.same()) return Read::error;
        for (unsigned i = 0; i < 2; ++i) {
            auto& r = slots_[i];
            const auto result = media_.read(i, r);
            if (result == Read::error) return Read::error;
            status_[i] = result;
            if (result == Read::missing) continue;
            // A new file can be interrupted even before its header exists.
            // Retain a readable peer but never overwrite an unidentified file.
            if (result == Read::short_header) {
                recovered_ = read_only_ = true;
                continue;
            }
            if (std::memcmp(r.data(), "MSHNOTE", 7) != 0 || (!v2(r) && r[7] != '1'))
                return Read::error;
            if (result == Read::torn || get32(r, 700) != checksum(r)) {
                recovered_ = true;
                continue;
            }
            // A checksum-valid unknown layout is never a repair target.
            if (!valid(r)) return Read::error;
            if (current_ >= 0) {
                const auto& prev = slots_[current_];
                const auto a = get32(prev, 8), b = get32(r, 8);
                if ((a > b ? a - b : b - a) != 1 || prev[7] != r[7] ||
                    std::memcmp(prev.data() + 676, r.data() + 676, 16) != 0 ||
                    std::memcmp(prev.data() + 13, r.data() + 13, 21) != 0)
                    return Read::error;
                if (get32(prev, 8) > get32(r, 8)) continue;
            }
            current_ = int(i);
        }
        if (!media_.same()) return Read::error;
        if (current_ < 0 && (status_[0] != Read::missing || status_[1] != Read::missing))
            return Read::error;
        ready_ = true;
        if (current_ < 0) return Read::missing;
        if (get32(slots_[current_], 8) == UINT32_MAX) read_only_ = true;
        const auto& r = slots_[current_];
        out.reading = r[12] != 0;
        std::memcpy(out.name.data(), r.data() + 13, 21);
        std::memcpy(out.draft.data(), r.data() + 34, 321);
        std::memcpy(out.note.data(), r.data() + 355, 321);
        return Read::ok;
    }
    bool save(const Profile& p, const ProfileId* prepared = nullptr) {
        if (!ready_ || read_only_ || !representable(p)) return false;
        if (current_ >= 0 && std::memcmp(slots_[current_].data() + 13, p.name.data(), 21) != 0)
            return false;
        ready_ = false;
        const bool creating = current_ < 0;
        if (!unchanged() || !commit(p, prepared)) return false;
        // The first safe-to-eject state must already have a verified peer.
        if (creating && (!unchanged() || !commit(p, nullptr))) return false;
        if (!unchanged()) return false;
        ready_ = true;
        recovered_ = false;
        return true;
    }

private:
    bool unchanged() {
        for (unsigned i = 0; i < 2; ++i) {
            if (!media_.same()) return false;
            const auto result = media_.read(i, check_);
            if (result != status_[i] || (result != Read::missing && check_ != slots_[i]))
                return false;
        }
        return media_.same();
    }
    bool commit(const Profile& p, const ProfileId* prepared) {
        const unsigned dest = current_ == 0 ? 1 : 0;
        auto& r = scratch_;
        r.fill(0);
        if (current_ < 0) {
            const auto id = prepared ? *prepared : media_.new_id();
            std::memcpy(r.data(), "MSHNOTE2", 8);
            std::memcpy(r.data() + 676, id.data(), id.size());
        } else {
            std::memcpy(r.data(), slots_[current_].data(), 8);
            std::memcpy(r.data() + 676, slots_[current_].data() + 676, 16);
        }
        put32(r, 8, current_ < 0 ? 1 : get32(slots_[current_], 8) + 1);
        r[12] = p.reading;
        std::memcpy(r.data() + 13, p.name.data(), 21);
        std::memcpy(r.data() + 34, p.draft.data(), 321);
        std::memcpy(r.data() + 355, p.note.data(), 321);
        put32(r, 700, checksum(r));
        if (!valid(r) || !media_.same() || !media_.write(dest, r, status_[dest] == Read::missing) ||
            !media_.same() || media_.read(dest, check_) != Read::ok || check_ != r ||
            !media_.same())
            return false;
        current_ = int(dest);
        slots_[dest] = r;
        status_[dest] = Read::ok;
        return true;
    }
};

// Single UI owner. The worker only receives copies of completed snapshots.
class Notebook {
    enum class Stage { menu, name, review, erase };
    Stage stage_{Stage::menu};
    unsigned matched_{};
    bool format_{};
    Profile data_{};
    bool active_{}, creating_{}, dirty_{}, saving_{}, leaving_{}, failed_{}, ejected_{};
    std::uint64_t due_{}, deadline_{};
    bool offline_{}, recovered_{}, unsaved_{}, checking_{}, read_only_{}, replace_{};
    // v0.1.236: the card holds the identity and Meshable keeps running with
    // it in. The notebook is drawn and takes input only once the user opens
    // it (show(), the Pager's P in Device tools); a card going in or out never
    // takes over the screen. Every reset below closes it.
    bool shown_{};
    std::uint64_t review_start_{};

public:
    using Rows = std::array<std::array<char, 41>, 13>;
    bool active() const { return active_; }
    // What hosts draw and route input to.
    bool visible() const { return active_ && shown_; }
    bool leaving() const { return leaving_; }
    bool saving() const { return saving_; }
    bool failed() const { return failed_; }
    bool ejected() const { return ejected_; }
    bool available() const { return !failed_ && !ejected_; }
    void open(Read result, const Profile& p, bool recovered = false, bool locked = false) {
        *this = Notebook{};
        recovered_ = recovered;
        read_only_ = locked;
        if ((result != Read::ok && result != Read::missing) ||
            (result == Read::ok && !Journal::representable(p))) {
            fail();
            return;
        }
        if (result == Read::ok) data_ = p;
        creating_ = result == Read::missing;
        active_ = true;
    }
    void fail() {
        *this = Notebook{};
        failed_ = active_ = true;
    }
    void write_failed() {
        saving_ = leaving_ = dirty_ = format_ = replace_ = false;
        unsaved_ = failed_ = active_ = true;
    }
    void offline() {
        fail();
        offline_ = true;
    }
    void check_removal() {
        fail();
        checking_ = true;
    }
    void removed() {
        *this = Notebook{};
        ejected_ = active_ = true;
    }
    void show() { active_ = shown_ = true; }
    // Back from the notebook: closes it without ejecting.
    void close() {
        replace_ = false;
        if (creating_) {
            cancel_setup();
            active_ = false;
        }
        shown_ = false;
    }
    bool menu() const { return creating_ && stage_ == Stage::menu; }
    bool formatting() const { return format_; }
    // Characters go into a name or a note now.
    bool typing() const {
        if (!visible() || !available() || leaving_ || read_only_) return false;
        return creating_ ? stage_ == Stage::name : !replace_ && !data_.reading;
    }
    bool expire(std::uint64_t now) {
        if ((replace_ || (creating_ && stage_ != Stage::menu)) && now - review_start_ >= 30000) {
            cancel_setup();
            return true;
        }
        return false;
    }
    void cancel_setup() {
        replace_ = false;
        if (creating_) {
            data_ = {};
            stage_ = Stage::menu;
            format_ = false;
            matched_ = 0;
        }
    }
    // Only a positively empty card permits returning to RAM while inserted.
    void hide() {
        if (replace_) {
            replace_ = false;
            return;
        }
        if (creating_) {
            cancel_setup();
            active_ = shown_ = false;
        } else if (available() && !format_) {
            leaving_ = true;
            due_ = 0;
        }
    }
    void input(unsigned key, bool click, std::uint64_t now, const Profile* source = nullptr) {
        if (expire(now) || !active_ || leaving_ || (format_ && !creating_)) return;
        const bool enter = key == 13 || key == 10;
        if (!available()) {
            if (unsaved_ && click) data_.reading = !data_.reading;
            return;
        }
        const auto lower = key >= 'A' && key <= 'Z' ? key + 32 : key;
        if (read_only_) {
            if (click)
                data_.reading = !data_.reading;
            else if (enter)
                leaving_ = true;
            return;
        }
        if (creating_) {
            review_start_ = now;
            if (click) {
                hide();
                return;
            }
            if (menu()) {
                if (enter) {
                    hide();
                    return;
                }
                if (lower == 'n')
                    data_ = {};
                else if ((lower == 'm' || lower == 'f') && source) {
                    data_ = *source;
                    data_.name = {};
                    format_ = lower == 'f';
                } else
                    return;
                stage_ = Stage::name;
                return;
            }
            if (stage_ == Stage::review) {
                if (lower != 'y') {
                    hide();
                    return;
                }
                if (format_) {
                    stage_ = Stage::erase;
                    return;
                }
            } else if (stage_ == Stage::erase) {
                constexpr char phrase[] = "erase sd";
                if (matched_ < sizeof(phrase) - 1) {
                    if (lower != static_cast<unsigned>(phrase[matched_])) {
                        hide();
                        return;
                    }
                    ++matched_;
                    return;
                }
                if (!enter) {
                    hide();
                    return;
                }
            } else if (enter) {
                if (!data_.name[0]) {
                    hide();
                    return;
                }
                stage_ = Stage::review;
                return;
            }
            if (stage_ == Stage::review || stage_ == Stage::erase) {
                if (!Journal::representable(data_)) {
                    fail();
                    return;
                }
                creating_ = false;
                dirty_ = true;
                due_ = now;
                return;
            }
        }
        if (replace_) {
            replace_ = false;
            if (click || lower != 'y') return;
            data_.note = data_.draft;
            data_.draft = {};
            data_.reading = true;
            dirty_ = true;
            due_ = now;
            return;
        }
        if (!creating_ && click) {
            data_.reading = !data_.reading;
        } else if (enter) {
            if (data_.reading || !data_.draft[0]) {
                leaving_ = true;
                due_ = now;
                return;
            } else if (data_.note[0] && data_.note != data_.draft) {
                replace_ = true;
                review_start_ = now;
                return;
            } else {
                data_.note = data_.draft;
                data_.draft = {};
                data_.reading = true;
            }
        } else {
            auto* text = creating_ ? data_.name.data() : data_.draft.data();
            const auto size = std::strlen(text);
            if (key == 8 || key == 127) {
                if (!size) return;
                text[size - 1] = 0;
            } else if (key >= 32 && key <= 126 && size < (creating_ ? 20u : 320u)) {
                if (creating_ && !size && key == ' ') return;
                text[size] = static_cast<char>(key);
            } else
                return;
            if (creating_) return;
            data_.reading = false;
        }
        if (!dirty_) deadline_ = now + 10000;
        const auto next = now + (enter ? 0 : 1500);
        if (!dirty_ || due_ > now) due_ = next < deadline_ ? next : deadline_;
        dirty_ = true;
    }
    bool snapshot(std::uint64_t now, Profile& p) {
        if (saving_ || !dirty_ || now < due_) return false;
        p = data_;
        dirty_ = false;
        saving_ = true;
        return true;
    }
    void saved() {
        recovered_ = false;
        saving_ = false;
        format_ = false;
    }
    void draw(Rows& rows, bool pager) const {
        rows = {};
        auto line = [&](unsigned i, const char* s) {
            std::memcpy(rows[i].data(), s, std::strlen(s) > 40 ? 40 : std::strlen(s));
        };
        line(0, "Meshable / Portable SD");
        if (offline_) {
            line(3, "SD service unavailable.");
            line(5, "Power off and remove the card.");
            line(7, "Restart to use device memory.");
            return;
        }
        if (checking_) {
            line(3, "Checking card slot...");
            return;
        }
        if ((failed_ && !unsaved_) || ejected_) {
            line(3, failed_ ? "SD unavailable. Save not confirmed." : "Safe to move the card.");
            line(5, "Remove card to return to this device.");
            line(7, "Waiting for card removal...");
            return;
        }
        if (creating_) {
            line(1, "Portable profile / microSD");
            if (menu()) {
                line(3, "Enter: keep using this device");
                line(5, "M: Move current session to SD");
                line(6, "N: Start an empty profile");
                line(7, "F: Format card and move session");
                line(9, "M and N keep other files.");
                line(10, "F erases ALL files on the card.");
                line(11, "Profiles are unencrypted.");
                return;
            }
            line(2, format_ ? "FORMAT - ALL SD FILES WILL BE LOST"
                            : "Other card files will stay in place.");
            line(3, "Anyone with the card can read it.");
            if (stage_ == Stage::name) {
                line(5, "Display name (up to 20 characters)");
                line(6, data_.name.data());
                rows[6][std::strlen(data_.name.data())] = '_';
                line(8, "Enter: review");
            } else if (stage_ == Stage::review) {
                line(5, data_.name.data());
                line(6, data_.draft[0] ? "Draft included" : "Empty draft");
                line(7, data_.note[0] ? "Saved text included" : "Empty note");
                line(8, "No keys, contacts or history.");
                line(10, format_ ? "Y: review full erase" : "Y: create unencrypted SD profile");
            } else {
                line(5, "Type ERASE SD and press Enter.");
                line(6, "Do not swap cards or power off.");
                std::memcpy(rows[8].data(), "ERASE SD", matched_);
            }
            line(12, "Click: cancel");
            return;
        }
        if (format_) {
            line(4, "Formatting and saving. Do not remove.");
            return;
        }
        line(1, data_.name.data());
        line(2, data_.reading      ? "Saved note"
                : data_.draft[319] ? "Draft full - 320 characters"
                                   : "Draft");
        const auto& text = data_.reading ? data_.note : data_.draft;
        for (unsigned i = 0; i < 320 && text[i]; ++i)
            rows[3 + i / 40][i % 40] = text[i];
        const auto n = std::strlen(text.data());
        if (!data_.reading && n < 320) rows[3 + n / 40][n % 40] = '_';
        if (replace_) {
            line(11, "Replace saved note with this draft?");
            line(12, "Y: replace   Any other key: cancel");
            return;
        }
        if (read_only_ && !leaving_) {
            line(11, "Read only - back up both files");
            line(12, "Click: switch view   Enter: eject");
            return;
        }
        if (unsaved_) {
            line(11, "SAVE FAILED - copy text before removal");
            line(12, "Click: view other text   Read only");
            return;
        }
        if (recovered_ && !dirty_ && !saving_ && !leaving_)
            line(11, "Recovered copy - check recent changes");
        else
            line(11, leaving_            ? "Ejecting - leave card inserted"
                     : saving_ || dirty_ ? "Saving - leave card inserted"
                                         : "SD saved");
        if (!leaving_)
            line(12, data_.reading || !data_.draft[0]
                         ? (pager ? "Click: switch  Enter: eject  ALT: close"
                                  : "Click: switch view   Enter: eject")
                         : (pager ? "Click: switch  Enter: save   ALT: close"
                                  : "Click: switch view   Enter: save"));
    }
};
}  // namespace meshable::portable
