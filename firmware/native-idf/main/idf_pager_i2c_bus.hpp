#pragma once
#include "idf_charger_inhibit.hpp"
#include "bus/pager_pins.hpp"
#include <array>
#include <utility>

namespace meshable::native_pager {
// Authority belongs to the board's independent pre-host electrical safety
// implementation. Neither a detected I2C chip nor a software flag proves CE.
class I2cAuthority {
public:
    virtual ~I2cAuthority() = default;
    virtual std::optional<std::uint64_t> prepared_epoch() noexcept = 0;
    virtual bool charge_inhibited(std::uint64_t epoch) noexcept = 0;
    // Stock-board subclass can own a bus before PMIC registers are set.
    // This is software custody only, NOT independent charge inhibition.
    virtual bool bus_permitted(std::uint64_t epoch) noexcept { return charge_inhibited(epoch); }
    virtual bool prepare_charger(i2c_master_dev_handle_t, std::uint64_t epoch) noexcept {
        return charge_inhibited(epoch);
    }
    // Optional one-time gauge setup after the charger is accepted; failure to
    // provision must be reported by the authority, not by failing the bus.
    virtual bool prepare_gauge(i2c_master_dev_handle_t, std::uint64_t) noexcept { return true; }
    virtual void bus_fault() noexcept = 0;
};

struct I2cHandles {
    i2c_master_dev_handle_t charger{}, gauge{}, keyboard{}, expander{};
    // Sound chip, vibration motor and clock chip; the Pager works without them.
    i2c_master_dev_handle_t codec{}, motor{}, clock{};
    bool complete() const noexcept {
        return charger && gauge && keyboard && charger != gauge && charger != keyboard &&
               gauge != keyboard && expander && expander != charger && expander != gauge &&
               expander != keyboard;
    }
};

inline constexpr std::uint16_t pager_charger_address = 0x6b;
inline i2c_master_bus_config_t pager_bus_config() noexcept {
    i2c_master_bus_config_t config{};
    config.i2c_port = I2C_NUM_0;
    config.sda_io_num = static_cast<gpio_num_t>(pager_board::sda);
    config.scl_io_num = static_cast<gpio_num_t>(pager_board::scl);
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = false;  // board has externally reviewed pullups
    return config;
}
inline i2c_device_config_t pager_chip_config(std::uint16_t address) noexcept {
    i2c_device_config_t config{};
    config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    config.device_address = address;
    config.scl_speed_hz = 100000;
    return config;
}

// Concrete ESP-IDF bus/device allocation for the documented Pager wiring.
// It does not probe unknown addresses, manipulate XL9555 rails, or infer
// charger inhibition. A synchronous single owner must retire consumers BEFORE
// calling close(). Failed/ambiguous SDK operations are terminal; no replay.
class IdfPagerI2cBus final : public pager_bus::InhibitOwner {
public:
    enum class State { detached, opening, ready, fault, retired };
    explicit IdfPagerI2cBus(I2cAuthority& authority) noexcept : authority_(authority) {}
    IdfPagerI2cBus(const IdfPagerI2cBus&) = delete;
    IdfPagerI2cBus& operator=(const IdfPagerI2cBus&) = delete;
    State state() const noexcept { return state_; }
    bool open() noexcept {
        if (state_ != State::detached) return false;
        const auto e = authority_.prepared_epoch();
        if (!e || !*e || !authority_.bus_permitted(*e)) return false;
        epoch_ = *e;
        state_ = State::opening;
        const auto config = pager_bus_config();
        if (!current() || i2c_new_master_bus(&config, &bus_) != ESP_OK || !bus_ || !current())
            return fail();
        // Allocate exact known target handles, charger first. No physical scan
        // or register accesses by this constructor.
        if (!add(pager_charger_address, handles_.charger) ||
            !authority_.prepare_charger(handles_.charger, epoch_) || !current() ||
            !add(0x55, handles_.gauge) || !authority_.prepare_gauge(handles_.gauge, epoch_) ||
            !current() || !add(0x34, handles_.keyboard) || !add(0x20, handles_.expander) ||
            !handles_.complete() || !current())
            return fail();
        for (const auto& [address, handle] :
             {std::pair{0x18, &handles_.codec}, std::pair{0x5a, &handles_.motor},
              std::pair{0x51, &handles_.clock}})
            if (!add(static_cast<std::uint16_t>(address), *handle)) {
                if (!current()) return fail();
                *handle = nullptr;
            }
        state_ = State::ready;
        return true;
    }
    I2cHandles handles() noexcept {
        if (state_ != State::ready) return {};
        if (!current()) {
            fail();
            return {};
        }
        return handles_;
    }
    std::optional<std::uint64_t> continuity_epoch(i2c_master_dev_handle_t h) noexcept override {
        if (state_ != State::ready || !h || !defined(h)) return {};
        if (!current()) {
            fail();
            return {};
        }
        return epoch_;
    }
    bool externally_inhibited(i2c_master_dev_handle_t h, std::uint64_t e) noexcept override {
        return h == handles_.charger && e == epoch_ && continuity_epoch(h) == e &&
               authority_.charge_inhibited(e);
    }
    void latch_recovery() noexcept override { (void)fail(); }
    bool close(bool consumers_retired) noexcept {
        if (state_ == State::retired) return true;
        if (!consumers_retired || state_ != State::ready) return false;
        if (!current()) return fail();
        // Remove only our own handles, in reverse allocation order. No calls
        // on uncertainty, no automatic retry or SDK reset.
        for (auto* h : {&handles_.clock, &handles_.motor, &handles_.codec, &handles_.expander,
                        &handles_.keyboard, &handles_.gauge, &handles_.charger}) {
            if ((h == &handles_.clock || h == &handles_.motor || h == &handles_.codec) && !*h)
                continue;
            if (!current() || i2c_master_bus_rm_device(*h) != ESP_OK) return fail();
            *h = nullptr;
            if (!current()) return fail();
        }
        if (i2c_del_master_bus(bus_) != ESP_OK) return fail();
        bus_ = nullptr;
        if (!current()) return fail();
        state_ = State::retired;
        return true;
    }

private:
    bool current() noexcept {
        return authority_.prepared_epoch() == epoch_ && authority_.bus_permitted(epoch_);
    }
    bool defined(i2c_master_dev_handle_t h) const noexcept {
        return h == handles_.charger || h == handles_.gauge || h == handles_.keyboard ||
               h == handles_.expander || h == handles_.codec || h == handles_.motor ||
               h == handles_.clock;
    }
    bool add(std::uint16_t address, i2c_master_dev_handle_t& result) noexcept {
        const auto config = pager_chip_config(address);
        return current() && i2c_master_bus_add_device(bus_, &config, &result) == ESP_OK && result &&
               current();
    }
    bool fail() noexcept {
        if (state_ != State::fault && state_ != State::retired) {
            state_ = State::fault;
            authority_.bus_fault();
        }
        return false;
    }
    I2cAuthority& authority_;
    std::uint64_t epoch_{};
    State state_{State::detached};
    i2c_master_bus_handle_t bus_{};
    I2cHandles handles_{};
};
}  // namespace meshable::native_pager
