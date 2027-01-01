#pragma once
// Bluetooth LE link to nearby Meshable devices, on the ESP32-S3's own radio
// (NimBLE host from ESP-IDF 5.5.6). The LoRa radio is not touched.
//
// Security: LE Secure Connections with numeric comparison, so both users
// confirm the same six-digit code; bonds are kept in NVS. Cards and messages
// travel only over encrypted, authenticated links. Outside pairing mode only
// trusted (paired) devices may connect, and the device does not advertise
// itself as discoverable or show its name.
//
// Threading: every NimBLE call runs on the NimBLE host task. Methods here are
// called from the one UI task; they enqueue commands and return at once.
// Results come back through poll(). One instance per program.
#include "meshable/contacts/link.hpp"

namespace meshable::native_bt {

class IdfBluetooth final : public contacts::Link {
public:
    IdfBluetooth() noexcept;
    IdfBluetooth(const IdfBluetooth&) = delete;
    IdfBluetooth& operator=(const IdfBluetooth&) = delete;

    bool start() noexcept override;
    void stop() noexcept override;
    bool publish(const contacts::Card& self) noexcept override;
    bool trust(const contacts::Address* peers, std::size_t count) noexcept override;
    bool discover(bool on) noexcept override;
    bool pair(const contacts::Address& peer) noexcept override;
    bool confirm(const contacts::Address& peer, bool accept) noexcept override;
    bool send(const contacts::Address& peer, const contacts::Frame& frame,
              std::uint32_t token) noexcept override;
    bool forget(const contacts::Address& peer) noexcept override;
    bool poll(contacts::Event& out) noexcept override;
    bool has_lanes() const noexcept override { return true; }
    map::Lanes* lanes(const contacts::Address& peer, bool give) noexcept override;
    void end_lanes() noexcept override;
    bool random(std::uint8_t* out, std::size_t size) noexcept override;
    int nearness(const contacts::Address& peer) noexcept override;

private:
    bool seek(const contacts::Address& peer) noexcept;
    contacts::Address seeking_{};
    std::uint32_t seeking_at_{};
};

}  // namespace meshable::native_bt
