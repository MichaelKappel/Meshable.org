#pragma once
#include "idf_prepared_i2c.hpp"
#include "power/power_monitor.hpp"
#include "power/bq25896.hpp"
#include "bus/pager_pins.hpp"
namespace meshable::pager_bus {
// Native SDK read-only telemetry transport for the BQ25896 and BQ27220.
// Externally owned device handles and an exclusive bus session are required.
// No bus allocation, pin writes or charger/gauge writes. Failed reads are
// reported as missing samples; losing bus custody ends the session.
class IdfPower final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    IdfPower() = default;
    IdfPower(const IdfPower&) = delete;
    IdfPower& operator=(const IdfPower&) = delete;
    bool attach(PreparedI2cOwner& owner, i2c_master_dev_handle_t charger,
                i2c_master_dev_handle_t gauge) noexcept {
        if (!gauge || !session_.bind(owner, charger, gauge)) return false;
        charger_ = charger;
        gauge_ = gauge;
        return true;
    }
    // Terminal for this graph; cached observations must not survive retirement.
    void detach() noexcept {
        session_.retire();
        charger_ = nullptr;
        gauge_ = nullptr;
    }
    bool observation_current() noexcept override { return session_.current(); }
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        // Read-only telemetry registers only; policy registers belong to the
        // commissioning owner and are never written through this transport.
        if (reg != pager_power::identity_register && reg != pager_power::control_register &&
            reg != pager_power::current_register && reg != pager_power::status_register &&
            reg != pager_power::fault_register)
            return false;
        std::uint8_t b{};
        if (!transfer(charger_, reg, &b, 1)) return false;
        value = b;
        return true;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t cmd, std::uint8_t& low, std::uint8_t& high) noexcept override {
        using namespace pager_gauge;
        switch (cmd) {
            case battery_status:
            case operation_status:
            case voltage:
            case current:
            case temperature:
            case remaining:
            case full:
            case time_empty:
            case time_full:
            case soc:
            case design_capacity:
                break;
            default:
                return false;
        }
        std::uint8_t b[2]{};
        if (!transfer(gauge_, cmd, b, 2)) return false;
        low = b[0];
        high = b[1];
        return true;
    }

private:
    // A missed battery/charger sample is shown as unknown; it must not stop the
    // shared bus or the UI. Custody loss is still detected by the session.
    bool transfer(i2c_master_dev_handle_t dev, std::uint8_t reg, std::uint8_t* out,
                  std::size_t count) noexcept {
        return session_.read_transient(dev, reg, out, count);
    }
    PreparedI2cSession session_;
    i2c_master_dev_handle_t charger_{}, gauge_{};
};
}  // namespace meshable::pager_bus
