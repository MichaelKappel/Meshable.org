#pragma once
// Pager LoRa radio selector (v0.1.217): one firmware for the LR1121 and the
// SX1262 Pager editions. Both chips use the same pins and expander rail.
//
// On the first configure the LR1121 driver starts as before (GetVersion type
// 0x03); if another chip answered, the SX1262 driver tries (version register
// "SX126"). The result is kept for this boot. If neither identifies, the
// LR1121 driver's fault is reported and the screen shows LORA ERROR; the next
// configure (settings change, LoRa off and on) probes again. Other Pager
// radio modules (SX1280, CC1101, SI4432) are never driven beyond these two
// identity reads.
#include "esp_log.h"
#include "idf_lr1121.hpp"
#include "idf_sx1262.hpp"

namespace meshable::native_radio {

class IdfPagerRadio final : public mesh::LoRaRadio {
public:
    enum class Kind : std::uint8_t { unknown, lr1121, sx1262 };

    explicit IdfPagerRadio(RadioBoard& board) noexcept : lr_(board), sx_(board, pager_sx1262) {}

    bool configure(const mesh::meshtastic::LoRaParams& p) noexcept override {
        switch (kind_) {
            case Kind::lr1121:
                return lr_.configure(p);
            case Kind::sx1262:
                return sx_.configure(p);
            case Kind::unknown:
                break;
        }
        if (lr_.configure(p)) {
            identified(Kind::lr1121);
            return true;
        }
        if (!lr_.wrong_chip())
            return false;   // an LR1121 that failed, or no answer: LR1121 fault stands
        lr_.clear_fault();  // not an LR1121: nothing to report from that driver
        if (sx_.configure(p)) {
            identified(Kind::sx1262);
            return true;
        }
        if (!sx_.absent()) {
            identified(Kind::sx1262);  // an SX126x answered, then failed: its fault stands
            return false;
        }
        ESP_LOGI("meshable", "LoRa radio: %s",
                 "neither LR1121 nor SX1262 answered; LoRa stays off");
        unsupported_ = true;
        return false;
    }
    bool transmit(const std::uint8_t* data, std::size_t size) noexcept override {
        return kind_ == Kind::sx1262 ? sx_.transmit(data, size) : lr_.transmit(data, size);
    }
    bool channel_busy() noexcept override {
        return kind_ == Kind::sx1262 ? sx_.channel_busy() : lr_.channel_busy();
    }
    Event poll(Frame& out) noexcept override {
        if (unsupported_) {
            unsupported_ = false;
            return Event::fault;  // shows LORA ERROR once for an unsupported module
        }
        return kind_ == Kind::sx1262 ? sx_.poll(out) : lr_.poll(out);
    }
    void sleep() noexcept override {
        if (kind_ != Kind::sx1262) lr_.sleep();
        if (kind_ != Kind::lr1121) sx_.sleep();
    }
    std::int8_t max_power_dbm(bool wide) const noexcept override {
        return kind_ == Kind::sx1262 ? sx_.max_power_dbm(wide) : lr_.max_power_dbm(wide);
    }
    // Before the first start either chip may be fitted.
    bool can(const mesh::meshtastic::LoRaParams& p) const noexcept override {
        return (kind_ != Kind::sx1262 && lr_.can(p)) || (kind_ != Kind::lr1121 && sx_.can(p));
    }
    Kind kind() const noexcept { return kind_; }

private:
    void identified(Kind k) noexcept {
        kind_ = k;
        ESP_LOGI("meshable", "LoRa radio: %s", k == Kind::lr1121 ? "LR1121" : "SX1262");
    }

    IdfLr1121 lr_;
    IdfSx1262 sx_;
    Kind kind_{Kind::unknown};
    bool unsupported_{};
};

}  // namespace meshable::native_radio
