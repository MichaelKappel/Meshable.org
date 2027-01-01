// The first instructions after the bootloader, and the table of interrupts.
#include "nrf.h"
#include <cstdint>
#include <cstring>

extern "C" {
extern std::uint32_t stack_top, data_from[], data_start[], data_end[], bss_start[], bss_end[];
extern void (*init_start[])(), (*init_end[])();
int main();
void SVC_Handler();
void PendSV_Handler();
void HardFault_Handler();
void UARTE0_UART0_IRQHandler();
void RTC1_IRQHandler();
void USBD_IRQHandler();
// NimBLE's: the radio, its clock and the random numbers.
void RADIO_IRQHandler();
void RTC0_IRQHandler();
void RNG_IRQHandler();
void device_failed(const char* file, int at);

void Reset_Handler() {
    std::memcpy(data_start, data_from, static_cast<std::size_t>(data_end - data_start) * 4);
    std::memset(bss_start, 0, static_cast<std::size_t>(bss_end - bss_start) * 4);
    SystemInit();
    for (auto* f = init_start; f != init_end; ++f)
        (*f)();
    (void)main();
}
void nobody() {
    device_failed("interrupt", static_cast<int>(SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk) - 16);
}
using Handler = void (*)();
struct Table {
    void* stack;
    Handler handlers[63];
};
constexpr Table table() {
    Table t{&stack_top, {}};
    for (auto& h : t.handlers)
        h = nobody;
    t.handlers[0] = Reset_Handler;
    t.handlers[2] = HardFault_Handler;
    t.handlers[10] = SVC_Handler;
    t.handlers[13] = PendSV_Handler;
    t.handlers[15 + UARTE0_UART0_IRQn] = UARTE0_UART0_IRQHandler;
    t.handlers[15 + RTC1_IRQn] = RTC1_IRQHandler;
    t.handlers[15 + USBD_IRQn] = USBD_IRQHandler;
    t.handlers[15 + RADIO_IRQn] = RADIO_IRQHandler;
    t.handlers[15 + RTC0_IRQn] = RTC0_IRQHandler;
    t.handlers[15 + RNG_IRQn] = RNG_IRQHandler;
    return t;
}
__attribute__((section(".vectors"), used)) extern constexpr Table vectors = table();
}

namespace meshable::chip {
void use_vectors() {
    SCB->VTOR = reinterpret_cast<std::uint32_t>(&vectors);
    __DSB();
}
}  // namespace meshable::chip
