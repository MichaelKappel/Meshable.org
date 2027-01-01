// See chip.hpp.
#include "chip.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "mcu/nrf52_clock.h"
#include "meshable/tracker/records.hpp"
#include "nrf.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "pins.hpp"
#include <FreeRTOS.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <task.h>

extern "C" {
int ble_ll_rand_data_get(std::uint8_t* to, std::uint8_t n);
}

namespace meshable::chip {
void use_vectors();  // start.cpp
namespace {

// What is kept over a restart but not over an empty battery.
struct Kept {
    std::uint32_t mark, line;
    char file[24];
};
__attribute__((section(".noinit"))) Kept kept;
constexpr std::uint32_t kept_mark = 0x4d455348;
constexpr std::uint8_t drive_wanted = 0x57;  // the bootloader's word for it
std::uint32_t reason_bits;
const char* failed_at;

NRF_GPIO_Type* port(int pin) {
    return pin < 32 ? NRF_P0 : NRF_P1;
}
std::uint32_t mask(int pin) {
    return 1u << (pin & 31);
}

void wait_flash() {
    while (!NRF_NVMC->READY) {
    }
}
bool scheduler_runs() {
    return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
}

}  // namespace

// ---- start ------------------------------------------------------------------------------
void begin() {
    use_vectors();
    reason_bits = NRF_POWER->RESETREAS;
    NRF_POWER->RESETREAS = 0xffffffffu;
    if (kept.mark == kept_mark) {
        kept.file[sizeof kept.file - 1] = 0;
        static char words[sizeof kept.file + 12];
        (void)std::snprintf(words, sizeof words, "%s:%lu", kept.file,
                            static_cast<unsigned long>(kept.line));
        failed_at = words;
    }
    kept.mark = 0;
    // Four starts in a row that ended early: something is wrong with this program
    // or what it has kept. The drive of the bootloader is the way out.
    const auto bad = NRF_POWER->GPREGRET2;
    if (bad >= 4) {
        NRF_POWER->GPREGRET2 = 0;
        NRF_POWER->GPREGRET = drive_wanted;
        NVIC_SystemReset();
    }
    NRF_POWER->GPREGRET2 = bad + 1;
    NRF_POWER->DCDCEN = 1;  // the board has the coil for it
    // The slow clock from its crystal; it takes a quarter of a second, and
    // Bluetooth must not begin before.
    NRF_CLOCK->LFCLKSRC = CLOCK_LFCLKSRC_SRC_Xtal;
    NRF_CLOCK->EVENTS_LFCLKSTARTED = 0;
    NRF_CLOCK->TASKS_LFCLKSTART = 1;
    while (!NRF_CLOCK->EVENTS_LFCLKSTARTED) {
    }
}
unsigned bad_starts() {
    const auto n = NRF_POWER->GPREGRET2;
    return n ? n - 1 : 0;
}
void ran_well() {
    NRF_POWER->GPREGRET2 = 0;
}
const char* start_reason() {
    if (failed_at) return failed_at;
    if (reason_bits & POWER_RESETREAS_DOG_Msk) return "the watchdog";
    if (reason_bits & POWER_RESETREAS_LOCKUP_Msk) return "a program fault";
    if (reason_bits & POWER_RESETREAS_SREQ_Msk) return "a restart";
    if (reason_bits & POWER_RESETREAS_OFF_Msk) return "the button";
    if (reason_bits & POWER_RESETREAS_VBUS_Msk) return "the cable";
    return "power on";
}
bool gave_up() {
    return failed_at || (reason_bits & (POWER_RESETREAS_DOG_Msk | POWER_RESETREAS_LOCKUP_Msk));
}
bool started_by_cable() {
    return usb_power() && !(reason_bits & (POWER_RESETREAS_OFF_Msk | POWER_RESETREAS_SREQ_Msk |
                                           POWER_RESETREAS_DOG_Msk | POWER_RESETREAS_LOCKUP_Msk));
}
void sleep_until(int p) {
    __disable_irq();
    port(p)->PIN_CNF[p & 31] = GPIO_PIN_CNF_PULL_Pulldown << GPIO_PIN_CNF_PULL_Pos |
                               GPIO_PIN_CNF_SENSE_High << GPIO_PIN_CNF_SENSE_Pos;
    NRF_POWER->SYSTEMOFF = 1;
    __DSB();
    for (;;) {
    }
}
void restart() {
    NVIC_SystemReset();
}
void open_drive() {
    NRF_POWER->GPREGRET2 = 0;
    NRF_POWER->GPREGRET = drive_wanted;
    // The watchdog, once it runs, goes on through a restart by the program and
    // would end the bootloader. Its own restart ends it.
    __disable_irq();
    set(t1000e::light, true);
    if (!NRF_WDT->RUNSTATUS) NVIC_SystemReset();
    for (;;) {
    }
}
void watch() {
    NRF_WDT->CONFIG = WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos;
    NRF_WDT->CRV = 8 * 32768;
    NRF_WDT->RREN = 1;
    NRF_WDT->TASKS_START = 1;
}
void feed() {
    NRF_WDT->RR[0] = 0x6E524635;
}

// ---- time ----------------------------------------------------------------------------------
std::uint64_t now_ms() {
    static std::uint32_t last, high;
    taskENTER_CRITICAL();
    const auto t = xTaskGetTickCount();
    if (t < last) ++high;
    last = t;
    const auto all = std::uint64_t{high} << 32 | t;
    taskEXIT_CRITICAL();
    return all * 1000 / configTICK_RATE_HZ;
}

// ---- pins ------------------------------------------------------------------------------------
void pin_out(int pin, bool high) {
    set(pin, high);
    port(pin)->PIN_CNF[pin & 31] = GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos |
                                   GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos;
}
void pin_in(int pin, int pull) {
    port(pin)->PIN_CNF[pin & 31] =
        static_cast<std::uint32_t>(pull > 0   ? GPIO_PIN_CNF_PULL_Pullup
                                   : pull < 0 ? GPIO_PIN_CNF_PULL_Pulldown
                                              : GPIO_PIN_CNF_PULL_Disabled)
        << GPIO_PIN_CNF_PULL_Pos;
}
bool pin(int p) {
    return port(p)->IN & mask(p);
}
void set(int pin, bool high) {
    if (high)
        port(pin)->OUTSET = mask(pin);
    else
        port(pin)->OUTCLR = mask(pin);
}

// ---- flash -------------------------------------------------------------------------------------
bool Flash::erase(std::size_t index) noexcept {
    if (index >= pages_) return false;
    const auto at = from_ + index * page;
    const auto* words = reinterpret_cast<const std::uint32_t*>(at);
    bool empty = true;
    for (std::size_t i = 0; i < page / 4 && empty; ++i)
        empty = words[i] == 0xffffffffu;
    if (empty) return true;
    // 85 ms are needed; 5 ms at a time, with room between for everything else.
    NRF_NVMC->ERASEPAGEPARTIALCFG = 5;
    for (int part = 0; part < 18; ++part) {
        taskENTER_CRITICAL();
        NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
        wait_flash();
        NRF_NVMC->ERASEPAGEPARTIAL = at;
        wait_flash();
        NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
        wait_flash();
        taskEXIT_CRITICAL();
        if (scheduler_runs()) vTaskDelay(4);
        feed();
    }
    for (std::size_t i = 0; i < page / 4; ++i)
        if (words[i] != 0xffffffffu) return false;
    return true;
}
bool Flash::write(std::size_t at, const void* data, std::size_t n) noexcept {
    if (at % 4 || n % 4 || at + n > pages_ * page) return false;
    const auto* from = static_cast<const std::uint8_t*>(data);
    auto* to = reinterpret_cast<volatile std::uint32_t*>(from_ + at);
    for (std::size_t i = 0; i < n; i += 4) {
        std::uint32_t word;
        std::memcpy(&word, from + i, 4);
        taskENTER_CRITICAL();
        NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
        wait_flash();
        to[i / 4] = word;
        wait_flash();
        NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
        wait_flash();
        taskEXIT_CRITICAL();
    }
    return true;
}

// ---- battery, cable, sound
// -------------------------------------------------------------------------
namespace {
// One of the chip's inputs AIN0 to AIN7, in millivolts at the pin; 0: no answer.
int millivolts(unsigned input) {
    // 0.6 V inside and a fifth of what comes in: up
    // to 3 V in 4096 steps.
    static volatile std::int16_t result;
    NRF_SAADC->ENABLE = 1;
    NRF_SAADC->RESOLUTION = SAADC_RESOLUTION_VAL_12bit;
    NRF_SAADC->OVERSAMPLE = SAADC_OVERSAMPLE_OVERSAMPLE_Over8x;
    NRF_SAADC->CH[0].PSELP = SAADC_CH_PSELP_PSELP_AnalogInput0 + input;
    NRF_SAADC->CH[0].PSELN = SAADC_CH_PSELN_PSELN_NC;
    NRF_SAADC->CH[0].CONFIG = SAADC_CH_CONFIG_GAIN_Gain1_5 << SAADC_CH_CONFIG_GAIN_Pos |
                              SAADC_CH_CONFIG_TACQ_40us << SAADC_CH_CONFIG_TACQ_Pos |
                              SAADC_CH_CONFIG_BURST_Enabled << SAADC_CH_CONFIG_BURST_Pos;
    NRF_SAADC->RESULT.PTR = reinterpret_cast<std::uint32_t>(&result);
    NRF_SAADC->RESULT.MAXCNT = 1;
    const auto step = [](volatile std::uint32_t& task, volatile std::uint32_t& event) {
        event = 0;
        task = 1;
        for (int i = 0; i < 100000 && !event; ++i) {
        }
        return event != 0;
    };
    const bool ok = step(NRF_SAADC->TASKS_START, NRF_SAADC->EVENTS_STARTED) &&
                    step(NRF_SAADC->TASKS_SAMPLE, NRF_SAADC->EVENTS_END);
    (void)step(NRF_SAADC->TASKS_STOP, NRF_SAADC->EVENTS_STOPPED);
    NRF_SAADC->ENABLE = 0;
    return ok && result > 0 ? result * 3000 / 4096 : 0;
}
}  // namespace
Supply supply() {
    set(t1000e::sensor_power, true);
    set(t1000e::sensors_on, true);
    vTaskDelay(10);
    Supply s{};
    s.battery_mv = 2 * millivolts(0);  // half of it comes in
    s.warmth_mv = millivolts(7);
    set(t1000e::sensors_on, false);
    set(t1000e::sensor_power, false);
    return s;
}
bool usb_power() {
    return NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk;
}
void tone(unsigned hz) {
    static std::uint16_t half;
    NRF_PWM0->TASKS_STOP = 1;
    if (!hz) {
        NRF_PWM0->ENABLE = 0;
        set(t1000e::buzzer, false);
        set(t1000e::buzzer_power, false);
        return;
    }
    set(t1000e::buzzer_power, true);
    const auto top = 1000000 / hz;
    half = static_cast<std::uint16_t>(top / 2);
    NRF_PWM0->PSEL.OUT[0] = t1000e::buzzer;
    NRF_PWM0->ENABLE = 1;
    NRF_PWM0->MODE = PWM_MODE_UPDOWN_Up;
    NRF_PWM0->PRESCALER = PWM_PRESCALER_PRESCALER_DIV_16;
    NRF_PWM0->COUNTERTOP = top;
    NRF_PWM0->LOOP = 0;
    NRF_PWM0->DECODER = PWM_DECODER_LOAD_Common;
    NRF_PWM0->SEQ[0].PTR = reinterpret_cast<std::uint32_t>(&half);
    NRF_PWM0->SEQ[0].CNT = 1;
    NRF_PWM0->SEQ[0].REFRESH = 0;
    NRF_PWM0->SEQ[0].ENDDELAY = 0;
    NRF_PWM0->TASKS_SEQSTART[0] = 1;
}

// ---- the motion sensor's bus
// ------------------------------------------------------------------------
namespace {
bool bus(unsigned address, const std::uint8_t* out, std::size_t n, std::uint8_t* in,
         std::size_t m) {
    static std::uint8_t tx[4], rx[8];
    if (n > sizeof tx || m > sizeof rx) return false;
    std::memcpy(tx, out, n);
    for (const int p : {t1000e::sda, t1000e::scl})
        NRF_P0->PIN_CNF[p] = GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos |
                             GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos;
    NRF_TWIM0->PSEL.SCL = t1000e::scl;
    NRF_TWIM0->PSEL.SDA = t1000e::sda;
    NRF_TWIM0->FREQUENCY = TWIM_FREQUENCY_FREQUENCY_K100;
    NRF_TWIM0->ENABLE = TWIM_ENABLE_ENABLE_Enabled;
    NRF_TWIM0->ADDRESS = address;
    NRF_TWIM0->TXD.PTR = reinterpret_cast<std::uint32_t>(tx);
    NRF_TWIM0->TXD.MAXCNT = n;
    NRF_TWIM0->RXD.PTR = reinterpret_cast<std::uint32_t>(rx);
    NRF_TWIM0->RXD.MAXCNT = m;
    NRF_TWIM0->SHORTS = m ? TWIM_SHORTS_LASTTX_STARTRX_Msk | TWIM_SHORTS_LASTRX_STOP_Msk
                          : TWIM_SHORTS_LASTTX_STOP_Msk;
    NRF_TWIM0->EVENTS_STOPPED = NRF_TWIM0->EVENTS_ERROR = 0;
    NRF_TWIM0->TASKS_STARTTX = 1;
    bool ok = false;
    for (int i = 0; i < 20 && !ok; ++i) {
        vTaskDelay(1);
        if (NRF_TWIM0->EVENTS_ERROR) break;
        ok = NRF_TWIM0->EVENTS_STOPPED;
    }
    if (!ok) {
        NRF_TWIM0->TASKS_RESUME = 1;
        NRF_TWIM0->TASKS_STOP = 1;
        vTaskDelay(2);
    }
    ok = ok && !NRF_TWIM0->ERRORSRC;
    NRF_TWIM0->ERRORSRC = 7;
    NRF_TWIM0->ENABLE = 0;
    if (ok && m) std::memcpy(in, rx, m);
    return ok;
}
}  // namespace
bool bus_write(unsigned address, std::uint8_t reg, std::uint8_t value) {
    const std::uint8_t b[2] = {reg, value};
    return bus(address, b, 2, nullptr, 0);
}
bool bus_read(unsigned address, std::uint8_t reg, std::uint8_t* out, std::size_t n) {
    return bus(address, &reg, 1, out, n);
}

// ---- the receiver's line
// -------------------------------------------------------------------------------
namespace {
constexpr std::size_t line_room = 1024;
char line[line_room];
std::atomic<std::size_t> line_in{0}, line_out{0};
}  // namespace
extern "C" void UARTE0_UART0_IRQHandler(void) {
    while (NRF_UART0->EVENTS_RXDRDY) {
        NRF_UART0->EVENTS_RXDRDY = 0;
        const auto c = static_cast<char>(NRF_UART0->RXD);
        const auto in = line_in.load(std::memory_order_relaxed);
        const auto next = (in + 1) % line_room;
        if (next == line_out.load(std::memory_order_acquire)) continue;  // nobody reads
        line[in] = c;
        line_in.store(next, std::memory_order_release);
    }
    if (NRF_UART0->EVENTS_ERROR) {
        NRF_UART0->EVENTS_ERROR = 0;
        NRF_UART0->ERRORSRC = NRF_UART0->ERRORSRC;
    }
}
void line_begin(int rx, int tx, unsigned baud) {
    pin_out(tx, true);
    pin_in(rx, 1);
    line_out = line_in.load();
    NRF_UART0->PSEL.TXD = static_cast<std::uint32_t>(tx);
    NRF_UART0->PSEL.RXD = static_cast<std::uint32_t>(rx);
    NRF_UART0->PSEL.RTS = NRF_UART0->PSEL.CTS = 0xffffffffu;
    NRF_UART0->BAUDRATE =
        baud == 115200 ? UART_BAUDRATE_BAUDRATE_Baud115200 : UART_BAUDRATE_BAUDRATE_Baud9600;
    NRF_UART0->CONFIG = 0;
    NRF_UART0->ENABLE = UART_ENABLE_ENABLE_Enabled;
    NRF_UART0->EVENTS_RXDRDY = NRF_UART0->EVENTS_TXDRDY = NRF_UART0->EVENTS_ERROR = 0;
    NRF_UART0->INTENSET = UART_INTENSET_RXDRDY_Msk | UART_INTENSET_ERROR_Msk;
    NVIC_SetPriority(UARTE0_UART0_IRQn, 6);
    NVIC_EnableIRQ(UARTE0_UART0_IRQn);
    NRF_UART0->TASKS_STARTRX = 1;
    NRF_UART0->TASKS_STARTTX = 1;
}
void line_end() {
    NVIC_DisableIRQ(UARTE0_UART0_IRQn);
    NRF_UART0->INTENCLR = 0xffffffffu;
    NRF_UART0->TASKS_STOPRX = NRF_UART0->TASKS_STOPTX = 1;
    NRF_UART0->ENABLE = 0;
}
int line_read() {
    const auto out = line_out.load(std::memory_order_relaxed);
    if (out == line_in.load(std::memory_order_acquire)) return -1;
    const char c = line[out];
    line_out.store((out + 1) % line_room, std::memory_order_release);
    return static_cast<unsigned char>(c);
}
void line_write(const char* text) {
    for (; *text; ++text) {
        NRF_UART0->EVENTS_TXDRDY = 0;
        NRF_UART0->TXD = static_cast<std::uint8_t>(*text);
        for (int i = 0; i < 20000 && !NRF_UART0->EVENTS_TXDRDY; ++i) {
        }
    }
}

// ---- records under the names of ESP-IDF
// ---------------------------------------------------------------------
namespace {
// Eight pages below those that the makers' firmware uses for its settings, which
// stay as they are: 0xED000 to 0xF4000.
Flash records_flash{0xE4000, 8};
tracker::FlashRecords records;
bool records_open;
const char* spaces[] = {"", "meshable", "bonds"};
bool full_name(nvs_handle_t h, const char* key, char (&out)[25]) {
    if (!h || h >= std::size(spaces) || std::strlen(key) > 20) return false;
    (void)std::snprintf(out, sizeof out, "%c/%s", *spaces[h], key);
    return true;
}
}  // namespace

}  // namespace meshable::chip

using namespace meshable::chip;

extern "C" {

esp_err_t nvs_flash_init(void) {
    records_open = records_open || records.open(records_flash);
    return records_open ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_flash_erase(void) {
    return records.clear() ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_open(const char* space, nvs_open_mode_t, nvs_handle_t* out) {
    if (nvs_flash_init() != ESP_OK) return ESP_FAIL;
    for (nvs_handle_t i = 1; i < std::size(spaces); ++i)
        if (std::strcmp(spaces[i], space) == 0) {
            *out = i;
            return ESP_OK;
        }
    return ESP_ERR_NVS_NOT_FOUND;
}
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_commit(nvs_handle_t) {
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char* key, void* out, size_t* size) {
    char name[25];
    if (!full_name(h, key, name)) return ESP_FAIL;
    const auto n = records.size(name);
    if (!n) return ESP_ERR_NVS_NOT_FOUND;
    if (n > *size) return ESP_ERR_NVS_INVALID_LENGTH;
    return records.get(name, out, *size) ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char* key, const void* data, size_t size) {
    char name[25];
    return full_name(h, key, name) && records.set(name, data, size) ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char* key) {
    char name[25];
    if (!full_name(h, key, name)) return ESP_FAIL;
    if (!records.size(name)) return ESP_ERR_NVS_NOT_FOUND;
    return records.erase(name) ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_erase_all(nvs_handle_t) {
    return nvs_flash_erase();
}

// ---- what our drivers know from ESP-IDF
// -------------------------------------------------------------------------
int64_t esp_timer_get_time(void) {
    return static_cast<int64_t>(now_ms()) * 1000;
}

esp_err_t gpio_config(const gpio_config_t* c) {
    for (int p = 0; p < 48; ++p)
        if (c->pin_bit_mask >> p & 1) {
            if (c->mode == GPIO_MODE_OUTPUT)
                pin_out(p, pin(p));
            else
                pin_in(p, c->pull == GPIO_PULL_UP ? 1 : c->pull == GPIO_PULL_DOWN ? -1 : 0);
        }
    return ESP_OK;
}
int gpio_get_level(gpio_num_t p) {
    return pin(p);
}
esp_err_t gpio_set_level(gpio_num_t p, uint32_t level) {
    set(p, level != 0);
    return ESP_OK;
}
// The radio is the only one on its bus.
esp_err_t spi_device_polling_transmit(spi_device_handle_t, spi_transaction_t* t) {
    using namespace meshable::t1000e;
    const auto n = t->length / 8;
    NRF_SPIM2->PSEL.SCK = radio_clock;
    NRF_SPIM2->PSEL.MOSI = radio_mosi;
    NRF_SPIM2->PSEL.MISO = radio_miso;
    NRF_SPIM2->FREQUENCY = SPIM_FREQUENCY_FREQUENCY_M4;
    NRF_SPIM2->CONFIG = 0;
    NRF_SPIM2->ENABLE = SPIM_ENABLE_ENABLE_Enabled;
    NRF_SPIM2->TXD.PTR = reinterpret_cast<std::uint32_t>(t->tx_buffer);
    NRF_SPIM2->TXD.MAXCNT = n;
    NRF_SPIM2->RXD.PTR = reinterpret_cast<std::uint32_t>(t->rx_buffer);
    NRF_SPIM2->RXD.MAXCNT = n;
    NRF_SPIM2->EVENTS_END = 0;
    set(radio_select, false);
    NRF_SPIM2->TASKS_START = 1;
    bool ok = false;
    for (int i = 0; i < 200000 && !ok; ++i)
        ok = NRF_SPIM2->EVENTS_END;
    set(radio_select, true);
    NRF_SPIM2->ENABLE = 0;
    return ok ? ESP_OK : ESP_FAIL;
}
void esp_fill_random(void* out, size_t n) {
    // While Bluetooth runs, its controller owns the generator.
    if (NRF_RNG->INTENSET & RNG_INTENSET_VALRDY_Msk) {
        auto* b = static_cast<uint8_t*>(out);
        while (n) {
            const auto part = static_cast<uint8_t>(n > 32 ? 32 : n);
            (void)ble_ll_rand_data_get(b, part);
            b += part;
            n -= part;
        }
        return;
    }
    NRF_RNG->CONFIG = RNG_CONFIG_DERCEN_Enabled;
    NRF_RNG->TASKS_START = 1;
    for (size_t i = 0; i < n; ++i) {
        NRF_RNG->EVENTS_VALRDY = 0;
        while (!NRF_RNG->EVENTS_VALRDY) {
        }
        static_cast<uint8_t*>(out)[i] = static_cast<uint8_t>(NRF_RNG->VALUE);
    }
    NRF_RNG->TASKS_STOP = 1;
}

// The fast crystal is on while at least one needs it.
static int crystal_users;
int nrf52_clock_hfxo_request(void) {
    const auto was = __get_PRIMASK();
    __disable_irq();
    if (!crystal_users++) NRF_CLOCK->TASKS_HFCLKSTART = 1;
    if (!was) __enable_irq();
    return 1;
}
int nrf52_clock_hfxo_release(void) {
    const auto was = __get_PRIMASK();
    __disable_irq();
    if (crystal_users && !--crystal_users) NRF_CLOCK->TASKS_HFCLKSTOP = 1;
    if (!was) __enable_irq();
    return 1;
}

// ---- FreeRTOS
// -------------------------------------------------------------------------------------------------------
void vPortSetupTimerInterrupt(void) {
    NRF_RTC1->PRESCALER = 32768 / configTICK_RATE_HZ - 1;
    NRF_RTC1->INTENSET = RTC_INTENSET_TICK_Msk;
    NRF_RTC1->EVTENSET = RTC_EVTENSET_TICK_Msk;
    NRF_RTC1->TASKS_CLEAR = 1;
    NRF_RTC1->TASKS_START = 1;
    NVIC_SetPriority(RTC1_IRQn, configLIBRARY_LOWEST_INTERRUPT_PRIORITY);
    NVIC_EnableIRQ(RTC1_IRQn);
}
void RTC1_IRQHandler(void) {
    NRF_RTC1->EVENTS_TICK = 0;
    (void)NRF_RTC1->EVENTS_TICK;
    const auto was = portSET_INTERRUPT_MASK_FROM_ISR();
    if (xTaskIncrementTick() != pdFALSE) SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
    portCLEAR_INTERRUPT_MASK_FROM_ISR(was);
}
void vApplicationIdleHook(void) {
    __WFI();
}
void vApplicationStackOverflowHook(TaskHandle_t, char* name) {
    device_failed(name, 0);
}
void vApplicationGetIdleTaskMemory(StaticTask_t** t, StackType_t** s, configSTACK_DEPTH_TYPE* n) {
    static StaticTask_t task;
    static StackType_t stack[configMINIMAL_STACK_SIZE];
    *t = &task;
    *s = stack;
    *n = configMINIMAL_STACK_SIZE;
}
void vApplicationGetTimerTaskMemory(StaticTask_t** t, StackType_t** s, configSTACK_DEPTH_TYPE* n) {
    static StaticTask_t task;
    static StackType_t stack[configTIMER_TASK_STACK_DEPTH];
    *t = &task;
    *s = stack;
    *n = configTIMER_TASK_STACK_DEPTH;
}
// Notes where, and starts again.
void device_failed(const char* file, int at) {
    __disable_irq();
    const char* slash = std::strrchr(file, '/');
    std::strncpy(kept.file, slash ? slash + 1 : file, sizeof kept.file - 1);
    kept.line = static_cast<std::uint32_t>(at);
    kept.mark = kept_mark;
    NVIC_SystemReset();
}
void HardFault_Handler(void) {
    device_failed("fault", static_cast<int>(SCB->CFSR));
}
void __assert_func(const char* file, int at, const char*, const char*) {
    device_failed(file, at);
    for (;;) {
    }
}
// Memory from the one heap, whichever library asks.
void* __wrap_malloc(size_t n) {
    return pvPortMalloc(n);
}
void __wrap_free(void* p) {
    vPortFree(p);
}
void* __wrap__malloc_r(struct _reent*, size_t n) {
    return pvPortMalloc(n);
}
void __wrap__free_r(struct _reent*, void* p) {
    vPortFree(p);
}
void* __wrap__realloc_r(struct _reent*, void* old, size_t n) {
    void* p = pvPortMalloc(n);
    if (!p || !old) return p;
    // heap_4 has the size of a block, with its own head and a mark, in front of it.
    const auto had = (static_cast<const size_t*>(old)[-1] & 0x7fffffffu) - 8;
    std::memcpy(p, old, had < n ? had : n);
    vPortFree(old);
    return p;
}

}  // extern "C"
