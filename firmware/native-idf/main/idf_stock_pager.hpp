#pragma once
// Stock LILYGO T-LoRa Pager commissioning: charger policy and fuel-gauge
// capacity, owned by the single board task.
//
// Charging is ENABLED with the bounded Meshable policy (charge_policy.hpp).
// The policy is verified every 250 ms. If a charger reset or foreign write is
// observed, the known-good policy is re-applied; repeated failures are shown
// on screen. Neither case stops the UI: a dark screen gives no electrical
// protection, it only hides the problem from the user.
//
// The BQ27220 is provisioned once per gauge power-up for the 1500 mAh cell
// (gauge_capacity.hpp). Failure is non-fatal; the UI then shows a
// voltage-based estimate marked with "~".
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "idf_pager_session.hpp"
#include "power/charge_policy.hpp"
#include "power/gauge_capacity.hpp"
#include "power/ship.hpp"

namespace meshable::native_pager {

class StockPagerCommissioning final : public BoardCommissioning, private pager_power::RegisterIo {
public:
    enum class State { available, configuring, observed, fault };
    enum class Health { ok, reapplied, degraded };
    // Consecutive failed checks (250 ms apart) before the warning is shown.
    static constexpr unsigned degraded_after = 4;

    State state() const noexcept { return state_; }
    Health health() const noexcept { return health_; }
    pager_power::PolicyResult result() const noexcept { return result_; }
    pager_gauge::CapacityResult gauge_result() const noexcept { return gauge_result_; }
    unsigned reapplications() const noexcept { return reapplications_; }

    std::optional<std::uint64_t> prepared_epoch() noexcept override {
        return state_ != State::fault ? std::optional<std::uint64_t>{1} : std::nullopt;
    }
    bool charge_inhibited(std::uint64_t) noexcept override { return false; }
    bool bus_permitted(std::uint64_t e) noexcept override {
        return e == 1 && state_ != State::fault;
    }

    // Boot: an unidentified or unreachable charger is a board fault. Nothing
    // else on the bus is driven until the policy is applied and read back.
    bool prepare_charger(i2c_master_dev_handle_t h, std::uint64_t e) noexcept override {
        if (state_ != State::available || e != 1 || !h) return false;
        charger_ = h;
        state_ = State::configuring;
        result_ = policy_.apply(*this);
        if (result_ != pager_power::PolicyResult::applied) {
            bus_fault();
            return false;
        }
        const auto now = esp_timer_get_time();
        if (now < 0) {
            bus_fault();
            return false;
        }
        last_check_ = last_sample_ = now;
        state_ = State::observed;
        return true;
    }

    bool prepare_gauge(i2c_master_dev_handle_t h, std::uint64_t e) noexcept override {
        if (state_ != State::observed || e != 1 || !h) return false;
        GaugePort port(h);
        gauge_result_ = pager_gauge::CapacityProvisioner(port).run();
        return true;  // never fatal; the UI falls back to a voltage estimate
    }

    bool software_power_ready(std::uint64_t e) noexcept override {
        return e == 1 && state_ == State::observed;
    }
    bool service_software_power(std::uint64_t e) noexcept override { return observe(e, false); }
    bool verify_software_power_now(std::uint64_t e) noexcept override { return observe(e, true); }
    const char* power_policy_note(std::uint64_t e) noexcept override {
        if (!software_power_ready(e)) return "CHARGER ?";
        return health_ == Health::degraded ? "CHARGER CHECK FAILED" : nullptr;
    }

    void bus_fault() noexcept override { state_ = State::fault; }
    bool stock_board() const noexcept override { return true; }
    // The user turned the device off (v0.1.267). Nothing else may write that.
    pager_power::Cut cut_power() noexcept override {
        cutting_ = true;
        const auto cut = pager_power::cut_battery(*this);
        cutting_ = false;
        if (cut == pager_power::Cut::ordered) vTaskDelay(pdMS_TO_TICKS(1500));
        return cut;
    }
    // The same at a start that is none: the device sleeps on its cable, and only
    // looks whether that is still there. Touches nothing but the charger.
    pager_power::Cut cut_again() noexcept {
        i2c_master_bus_handle_t bus{};
        const auto config = pager_bus_config();
        const auto device = pager_chip_config(pager_charger_address);
        if (state_ != State::available || i2c_new_master_bus(&config, &bus) != ESP_OK ||
            i2c_master_bus_add_device(bus, &device, &charger_) != ESP_OK)
            return pager_power::Cut::no_answer;
        state_ = State::observed;
        return cut_power();
    }
    // Board owner adds physical matrix pre-scan and released center button.
    bool keys_released(std::uint64_t e) noexcept override { return software_power_ready(e); }
    bool encoder_forward() const noexcept override { return true; }

private:
    // Only the protocol-level failure to keep time is fatal here.
    bool observe(std::uint64_t e, bool force) noexcept {
        if (!software_power_ready(e)) return false;
        const auto now = esp_timer_get_time();
        if (now < last_sample_) {
            bus_fault();
            return false;
        }
        last_sample_ = now;
        if (!force && now - last_check_ < 250000) return true;
        last_check_ = now;
        result_ = policy_.verify(*this);
        if (result_ == pager_power::PolicyResult::applied) {
            failures_ = 0;
            if (health_ == Health::degraded) health_ = Health::reapplied;
            return true;
        }
        // A charger reset (POR or watchdog) or foreign write: restore the
        // known-good policy. A failed transfer is retried at the next check.
        if (pager_power::is_mismatch(result_) &&
            policy_.apply(*this) == pager_power::PolicyResult::applied) {
            ++reapplications_;
            failures_ = 0;
            health_ = Health::reapplied;
            result_ = pager_power::PolicyResult::applied;
            return true;
        }
        if (++failures_ >= degraded_after) health_ = Health::degraded;
        return true;
    }

    bool observation_current() noexcept override {
        return charger_ && (state_ == State::configuring || state_ == State::observed);
    }
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        using namespace pager_power;
        if (!observation_current()) return false;
        if (reg != identity_register && reg != control_register && reg != current_register &&
            reg != vreg_register && reg != timer_register &&
            !(cutting_ && (reg == status_register || reg == ship_register)))
            return false;
        return i2c_master_transmit_receive(charger_, &reg, 1, &value, 1, 20) == ESP_OK &&
               observation_current();
    }
    bool write(std::uint8_t reg, std::uint8_t value) noexcept override {
        if (!observation_current() || !(cutting_ ? pager_power::permitted_ship_write(reg, value)
                                                 : pager_power::permitted_policy_write(reg, value)))
            return false;
        const std::uint8_t data[]{reg, value};
        return i2c_master_transmit(charger_, data, 2, 20) == ESP_OK && observation_current();
    }

    // Gauge transport limited to the provisioning registers.
    class GaugePort final : public pager_gauge::GaugeBus {
    public:
        explicit GaugePort(i2c_master_dev_handle_t h) noexcept : h_(h) {}
        bool read_word(std::uint8_t command, std::uint16_t& out) noexcept override {
            using namespace pager_gauge;
            if (command != design_capacity && command != operation_status) return false;
            std::uint8_t b[2]{};
            if (i2c_master_transmit_receive(h_, &command, 1, b, 2, 20) != ESP_OK) return false;
            out = static_cast<std::uint16_t>(b[0] | (static_cast<unsigned>(b[1]) << 8U));
            return true;
        }
        bool write(std::uint8_t reg, const std::uint8_t* data,
                   std::size_t count) noexcept override {
            using namespace pager_gauge;
            const bool allowed = (reg == 0x00 && count == 2) ||
                                 ((reg == mac_address || reg == mac_address + 1 || reg == mac_sum ||
                                   reg == mac_len) &&
                                  count == 1) ||
                                 (reg == mac_data && count == 2);
            if (!allowed || !data) return false;
            std::uint8_t frame[3]{reg, data[0], count == 2 ? data[1] : std::uint8_t{}};
            return i2c_master_transmit(h_, frame, count + 1, 20) == ESP_OK;
        }
        void delay_ms(unsigned ms) noexcept override { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

    private:
        i2c_master_dev_handle_t h_;
    };

    State state_{State::available};
    Health health_{Health::ok};
    pager_power::ChargePolicy policy_;
    pager_power::PolicyResult result_{pager_power::PolicyResult::transport_fault};
    pager_gauge::CapacityResult gauge_result_{pager_gauge::CapacityResult::transport_fault};
    i2c_master_dev_handle_t charger_{};
    std::int64_t last_check_{}, last_sample_{};
    unsigned failures_{}, reapplications_{};
    bool cutting_{};
};

}  // namespace meshable::native_pager
