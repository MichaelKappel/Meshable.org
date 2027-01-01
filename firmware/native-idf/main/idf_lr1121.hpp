#pragma once
// The LR1121 as the stock T-LoRa Pager has it (v0.1.215; chip selection with the
// SX1262 driver in idf_pager_radio.hpp from v0.1.217): TCXO at 3.0 V, and an RF
// switch on DIO5 and DIO6, as in the Meshtastic tlora-pager variant: RX is DIO6,
// TX and TX_HP are DIO5.
#include "bus/pager_pins.hpp"
#include "idf_lr11xx.hpp"

namespace meshable::native_radio {

inline constexpr Lr11xxBoard pager_lr1121{
    {pager_board::radio_reset, pager_board::radio_busy, pager_board::radio_irq},
    0x03,
    0x06,
    {0x03, 0x00, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00},
    true};

class IdfLr1121 final : public IdfLr11xx {
public:
    explicit IdfLr1121(RadioBoard& board) noexcept : IdfLr11xx(board, pager_lr1121) {}
};

}  // namespace meshable::native_radio
