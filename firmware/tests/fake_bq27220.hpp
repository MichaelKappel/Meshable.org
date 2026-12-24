#pragma once
// Test model of the BQ27220 configuration interface (TI SLUUBD4A): security
// keys, CFGUPDATE entry/exit with latency, and MAC data-memory writes that
// commit only with a valid checksum while in CFGUPDATE. Only the two
// capacity words that Meshable provisions are stored. Standard-command reads
// come from `words` (OperationStatus and DesignCapacity are kept in sync).
#include <array>
#include <cstddef>
#include <cstdint>

struct FakeBq27220 {
    std::array<std::uint16_t, 256> words{};
    unsigned security{3};  // 1 full access, 2 unsealed, 3 sealed
    bool cfg_update{}, pending_unseal{}, pending_full{};
    unsigned enter_delay{}, exit_delay{}, enter_wait{}, exit_wait{};
    bool refuse_full_access{}, never_enter{}, never_exit{}, corrupt_checksum{};
    std::uint16_t design{3000}, full_charge{3000}, mac_address{};
    std::uint8_t mac_sum{};
    std::array<std::uint8_t, 2> mac_data{};
    unsigned commits{}, subcommands{}, seals{}, writes{};

    FakeBq27220() noexcept {
        words[0x0a] = 0x0008;  // BATTPRES
        words[0x3a] = 0x0020;  // INITCOMP
        sync();
    }
    void sync() noexcept {
        words[0x3c] = design;
        words[0x12] = full_charge;
        words[0x3a] = static_cast<std::uint16_t>((words[0x3a] & ~0x0406U) | (security << 1U) |
                                                 (cfg_update ? 0x0400U : 0U));
    }
    // Called for every OperationStatus() read: models entry/exit latency.
    void poll() noexcept {
        if (enter_wait && !never_enter && --enter_wait == 0) cfg_update = true;
        if (exit_wait && !never_exit && --exit_wait == 0) cfg_update = false;
        sync();
    }
    std::uint16_t read(std::uint8_t command) noexcept {
        if (command == 0x3a) poll();
        return words[command];
    }
    // `tx` is a whole I2C write: register followed by data bytes.
    bool write(const std::uint8_t* tx, std::size_t size) noexcept {
        ++writes;
        if (tx[0] == 0x00 && size == 3) {
            subcommand(static_cast<std::uint16_t>(tx[1] | (tx[2] << 8U)));
            return true;
        }
        if (tx[0] == 0x40 && size == 3) {
            mac_data = {tx[1], tx[2]};
            return true;
        }
        if (size != 2) return false;
        switch (tx[0]) {
            case 0x3e:
                mac_address = static_cast<std::uint16_t>((mac_address & 0xff00U) | tx[1]);
                return true;
            case 0x3f:
                mac_address =
                    static_cast<std::uint16_t>((mac_address & 0x00ffU) | (unsigned{tx[1]} << 8U));
                return true;
            case 0x60:
                mac_sum = tx[1];
                return true;
            case 0x61:
                commit(tx[1]);
                return true;
            default:
                return false;
        }
    }

private:
    void subcommand(std::uint16_t sub) noexcept {
        ++subcommands;
        if (sub == 0x0414 && security == 3) {
            pending_unseal = true;
        } else if (sub == 0x3672 && pending_unseal) {
            pending_unseal = false;
            security = 2;
        } else if (sub == 0xffff && security == 2 && !refuse_full_access) {
            if (pending_full) {
                pending_full = false;
                security = 1;
            } else {
                pending_full = true;
            }
        } else if (sub == 0x0090 && security == 1) {
            if (enter_delay)
                enter_wait = enter_delay;
            else if (!never_enter)
                cfg_update = true;
        } else if (sub == 0x0091 && cfg_update) {
            if (exit_delay)
                exit_wait = exit_delay;
            else if (!never_exit)
                cfg_update = false;
        } else if (sub == 0x0030) {
            security = 3;
            ++seals;
        }
        sync();
    }
    void commit(std::uint8_t length) noexcept {
        const unsigned sum =
            (mac_address & 0xffU) + (mac_address >> 8U) + mac_data[0] + mac_data[1];
        const auto expected = static_cast<std::uint8_t>(0xffU - (sum & 0xffU));
        // The gauge silently ignores a bad block; firmware must read back.
        if (length != 6 || !cfg_update || mac_sum != expected || corrupt_checksum) return;
        const auto value = static_cast<std::uint16_t>((mac_data[0] << 8U) | mac_data[1]);
        if (mac_address == 0x929f) {
            design = value;
            ++commits;
        } else if (mac_address == 0x929d) {
            full_charge = value;
            ++commits;
        }
        sync();
    }
};
