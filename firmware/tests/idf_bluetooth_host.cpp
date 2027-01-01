// Host stand-in for the NimBLE adapter: there is no radio on the host, so the
// link never starts. Lets the device entry points link in host tests.
#include "../native-idf/main/idf_bluetooth.hpp"

namespace meshable::native_bt {
using namespace meshable::contacts;
IdfBluetooth::IdfBluetooth() noexcept = default;
bool IdfBluetooth::start() noexcept {
    return false;
}
void IdfBluetooth::stop() noexcept {}
bool IdfBluetooth::publish(const Card&) noexcept {
    return false;
}
bool IdfBluetooth::trust(const Address*, std::size_t) noexcept {
    return false;
}
bool IdfBluetooth::discover(bool) noexcept {
    return false;
}
bool IdfBluetooth::pair(const Address&) noexcept {
    return false;
}
bool IdfBluetooth::confirm(const Address&, bool) noexcept {
    return false;
}
bool IdfBluetooth::send(const Address&, const Frame&, std::uint32_t) noexcept {
    return false;
}
bool IdfBluetooth::forget(const Address&) noexcept {
    return false;
}
map::Lanes* IdfBluetooth::lanes(const contacts::Address&, bool) noexcept {
    return nullptr;
}
void IdfBluetooth::end_lanes() noexcept {}
int IdfBluetooth::nearness(const Address&) noexcept {
    return 0;
}
bool IdfBluetooth::poll(Event&) noexcept {
    return false;
}
bool IdfBluetooth::random(std::uint8_t*, std::size_t) noexcept {
    return false;
}
}  // namespace meshable::native_bt
