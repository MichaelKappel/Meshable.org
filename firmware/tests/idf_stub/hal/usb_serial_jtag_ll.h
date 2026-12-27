#pragma once
// Host stand-in for the USB port's receive buffer: what a computer sent.
#include <cstdint>
#include <string>
namespace usb_stub {
inline std::string sent;
}
inline std::uint32_t usb_serial_jtag_ll_read_rxfifo(std::uint8_t* out, std::uint32_t size) {
    std::uint32_t n = 0;
    while (n < size && n < usb_stub::sent.size())
        out[n] = static_cast<std::uint8_t>(usb_stub::sent[n]), ++n;
    usb_stub::sent.erase(0, n);
    return n;
}
