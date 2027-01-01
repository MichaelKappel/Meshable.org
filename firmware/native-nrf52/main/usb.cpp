// See usb.hpp.
#include "usb.hpp"
#include "chip.hpp"
#include "log.hpp"
#include "mcu/nrf52_clock.h"
#include "meshable/tracker/check.hpp"
#include "meshable/tracker/drive.hpp"
#include "nrf.h"
#include "tusb.h"
#include <cstdio>
#include <cstring>

extern "C" {
void tusb_hal_nrf_power_event(uint32_t event);
void dcd_int_handler(uint8_t rhport);
void USBD_IRQHandler(void) {
    dcd_int_handler(0);
}
}

namespace meshable::usb {
namespace {

const tracker::PlaceLog* kept;
tracker::RouteDrive drive;
bool plugged, ready, wants_drive, changed, wants_check;

// pid.codes gives this number to programs that are being tried.
const tusb_desc_device_t device = {.bLength = sizeof(tusb_desc_device_t),
                                   .bDescriptorType = TUSB_DESC_DEVICE,
                                   .bcdUSB = 0x0200,
                                   .bDeviceClass = TUSB_CLASS_MISC,
                                   .bDeviceSubClass = MISC_SUBCLASS_COMMON,
                                   .bDeviceProtocol = MISC_PROTOCOL_IAD,
                                   .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
                                   .idVendor = 0x1209,
                                   .idProduct = 0x0001,
                                   .bcdDevice = 0x0100,
                                   .iManufacturer = 1,
                                   .iProduct = 2,
                                   .iSerialNumber = 3,
                                   .bNumConfigurations = 1};
constexpr int all = TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_MSC_DESC_LEN;
const std::uint8_t configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 3, 0, all, 0, 100),
    TUD_CDC_DESCRIPTOR(0, 0, 0x81, 8, 0x02, 0x82, 64),
    TUD_MSC_DESCRIPTOR(2, 0, 0x03, 0x83, 64),
};

}  // namespace

void begin(const tracker::PlaceLog& places) {
    kept = &places;
    const tusb_rhport_init_t how = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    NVIC_SetPriority(USBD_IRQn, 6);
    (void)tusb_init(0, &how);
}
void service() {
    const auto status = NRF_POWER->USBREGSTATUS;
    const bool now = status & POWER_USBREGSTATUS_VBUSDETECT_Msk;
    if (now && !plugged) {
        plugged = true;
        (void)nrf52_clock_hfxo_request();
        tusb_hal_nrf_power_event(0);
    }
    if (plugged && !ready && (status & POWER_USBREGSTATUS_OUTPUTRDY_Msk) &&
        (NRF_CLOCK->HFCLKSTAT & CLOCK_HFCLKSTAT_SRC_Msk)) {
        ready = true;
        tusb_hal_nrf_power_event(2);
    }
    if (!now && plugged) {
        tusb_hal_nrf_power_event(1);
        (void)nrf52_clock_hfxo_release();
        plugged = ready = false;
    }
    if (!plugged) return;
    tud_task_ext(0, false);
    if (tud_cdc_connected() && tud_cdc_write_available() >= 64) {
        char part[64];
        if (const auto n = device_log_lines::read(part, sizeof part)) {
            (void)tud_cdc_write(part, static_cast<std::uint32_t>(n));
            (void)tud_cdc_write_flush();
        }
    }
    // The one question there is, a line of text.
    static std::size_t right;
    for (int c; tud_cdc_available() && (c = tud_cdc_read_char()) >= 0;) {
        if (c == '\n' && !tracker::check_request[right]) wants_check = true;
        right = tracker::check_request[right] && c == tracker::check_request[right] ? right + 1 : 0;
    }
}
bool asked() {
    const bool yes = wants_check;
    wants_check = false;
    return yes;
}
bool in_use() {
    return plugged && tud_mounted();
}
bool drive_wanted() {
    return wants_drive;
}

}  // namespace meshable::usb

using namespace meshable::usb;

extern "C" {

const uint8_t* tud_descriptor_device_cb(void) {
    return reinterpret_cast<const uint8_t*>(&device);
}
const uint8_t* tud_descriptor_configuration_cb(uint8_t) {
    return configuration;
}
const uint16_t* tud_descriptor_string_cb(uint8_t index, uint16_t) {
    static uint16_t out[32];
    char text[31] = "";
    if (index == 1)
        std::strcpy(text, "Meshable");
    else if (index == 2)
        std::strcpy(text, "Meshable tracker");
    else if (index == 3)
        (void)std::snprintf(text, sizeof text, "%08lX%08lX",
                            static_cast<unsigned long>(NRF_FICR->DEVICEID[1]),
                            static_cast<unsigned long>(NRF_FICR->DEVICEID[0]));
    else if (index)
        return nullptr;
    std::size_t n = 0;
    if (!index)
        out[++n] = 0x0409;
    else
        for (; text[n]; ++n)
            out[n + 1] = static_cast<uint8_t>(text[n]);
    out[0] = static_cast<uint16_t>(TUSB_DESC_STRING << 8 | (2 * n + 2));
    return out;
}

// ---- the drive -----------------------------------------------------------------------
void tud_mount_cb(void) {
    drive.open(*kept);
}
void tud_cdc_line_coding_cb(uint8_t, const cdc_line_coding_t* line) {
    if (line->bit_rate == 1200) wants_drive = true;
}
uint32_t tud_msc_inquiry2_cb(uint8_t, scsi_inquiry_resp_t* out, uint32_t) {
    std::memcpy(out->vendor_id, "Meshable", 8);
    std::memcpy(out->product_id, "Tracker routes  ", 16);
    std::memcpy(out->product_rev, "1.0 ", 4);
    return sizeof *out;
}
bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    if (drive.stale()) {
        drive.open(*kept);
        changed = true;
    }
    if (!changed) return true;
    changed = false;
    (void)tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28, 0);
    return false;
}
void tud_msc_capacity_cb(uint8_t, uint32_t* count, uint16_t* size) {
    *count = meshable::tracker::RouteDrive::sectors;
    *size = 512;
}
bool tud_msc_is_writable_cb(uint8_t) {
    return false;
}
int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void* buffer, uint32_t size) {
    if (drive.stale()) {
        changed = true;
        drive.open(*kept);
        (void)tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28, 0);
        return -1;
    }
    std::uint32_t done = 0;
    while (done < size) {
        std::uint8_t one[512];
        const auto at = offset + done, from = at % 512;
        const auto n = 512 - from < size - done ? 512 - from : size - done;
        drive.read(lba + at / 512, one);
        std::memcpy(static_cast<std::uint8_t*>(buffer) + done, one + from, n);
        done += n;
    }
    return static_cast<int32_t>(size);
}
int32_t tud_msc_write10_cb(uint8_t, uint32_t, uint32_t, uint8_t*, uint32_t) {
    return -1;
}
int32_t tud_msc_scsi_cb(uint8_t lun, const uint8_t*, void*, uint16_t) {
    (void)tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0);
    return -1;
}

}  // extern "C"
