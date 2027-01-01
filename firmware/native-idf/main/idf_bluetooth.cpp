// NimBLE implementation of the contacts Bluetooth link. See idf_bluetooth.hpp.
#include "meshable/base/bytes.hpp"
#include "idf_bluetooth.hpp"

#include <atomic>
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "idf_random.hpp"
#include "meshable/map/ring.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_l2cap.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

extern "C" void ble_store_config_init(void);

namespace meshable::native_bt {
namespace {
using namespace meshable::contacts;
constexpr const char* tag = "meshable_bt";

// 128-bit UUIDs, little-endian as NimBLE stores them. Generated for Meshable.
// service ebd96e0e-b872-4e4a-80be-35d8cdd11ebf, pairing marker
// 247a6b8e-00c7-4929-9c00-9d537a7069b7, card 3a89ee58-2861-4d56-a25f-25da525d66c8,
// hello d20a2421-98ae-43b0-b605-a7ab213e8b5a, inbox 73c6fd87-0a29-4f3f-a9e1-681c6203f8e7.
constexpr std::uint8_t service_bytes[16] = {0xbf, 0x1e, 0xd1, 0xcd, 0xd8, 0x35, 0xbe, 0x80,
                                            0x4a, 0x4e, 0x72, 0xb8, 0x0e, 0x6e, 0xd9, 0xeb};
constexpr std::uint8_t pairing_bytes[16] = {0xb7, 0x69, 0x70, 0x7a, 0x53, 0x9d, 0x00, 0x9c,
                                            0x29, 0x49, 0xc7, 0x00, 0x8e, 0x6b, 0x7a, 0x24};
constexpr std::uint8_t card_bytes[16] = {0xc8, 0x66, 0x5d, 0x52, 0xda, 0x25, 0x5f, 0xa2,
                                         0x56, 0x4d, 0x61, 0x28, 0x58, 0xee, 0x89, 0x3a};
constexpr std::uint8_t hello_bytes[16] = {0x5a, 0x8b, 0x3e, 0x21, 0xab, 0xa7, 0x05, 0xb6,
                                          0xb0, 0x43, 0xae, 0x98, 0x21, 0x24, 0x0a, 0xd2};
constexpr std::uint8_t inbox_bytes[16] = {0xe7, 0xf8, 0x03, 0x62, 0x1c, 0x68, 0xe1, 0xa9,
                                          0x3f, 0x4f, 0x29, 0x0a, 0x87, 0xfd, 0xc6, 0x73};

ble_uuid128_t uuid(const std::uint8_t (&v)[16]) noexcept {
    ble_uuid128_t u{};
    u.u.type = BLE_UUID_TYPE_128;
    std::memcpy(u.value, v, 16);
    return u;
}
ble_uuid128_t service_uuid = uuid(service_bytes), pairing_uuid = uuid(pairing_bytes),
              card_uuid = uuid(card_bytes), hello_uuid = uuid(hello_bytes),
              inbox_uuid = uuid(inbox_bytes);

Address from(const ble_addr_t& a) noexcept {
    Address out{};
    out.type = a.type;
    std::memcpy(out.bytes.data(), a.val, 6);
    return out;
}
ble_addr_t to(const Address& a) noexcept {
    ble_addr_t out{};
    out.type = a.type;
    std::memcpy(out.val, a.bytes.data(), 6);
    return out;
}

enum class State : std::uint8_t { off, starting, on, stopping };
std::atomic<State> state{State::off};

// ---- queues between the UI task and the host task -------------------------
enum class Op : std::uint8_t {
    publish,
    trust,
    discover,
    pair,
    confirm,
    send,
    forget,
    stream,
    seek
};
struct Command {
    Op op{};
    bool flag{};
    std::uint8_t count{};
    std::uint16_t size{};
    std::uint32_t token{};
    Address peer{};
    std::array<Address, ContactBook::capacity> list{};
    Name name{};
    std::uint8_t data[frame_max + 16]{};
};
constexpr unsigned command_depth = 6, event_depth = 8;
StaticQueue_t command_queue_storage, event_queue_storage;
std::uint8_t command_buffer[command_depth * sizeof(Command)];
std::uint8_t event_buffer[event_depth * sizeof(Event)];
QueueHandle_t commands{}, events{};

// ---- host-task state (touched only on the NimBLE host task) ------------------
enum class Kind : std::uint8_t { free, pair_out, pair_in, send_out, incoming, stream_out };
enum class Step : std::uint8_t {
    idle,
    securing,
    mtu,
    service,
    chars,
    read_card,
    write_hello,
    write_inbox
};

struct Conn {
    std::uint16_t handle{BLE_HS_CONN_HANDLE_NONE};
    Kind kind{Kind::free};
    Step step{Step::idle};
    Address peer{};
    bool ours{}, code_pending{}, done{}, timed_out{}, sending{};
    bool compared{};        // our user accepted the six-digit code on this connection
    bool paired{};          // cards exchanged: the bond belongs to a contact now
    bool secured{};         // encrypted and authenticated
    std::uint32_t since{};  // ticks when it opened, or when its code appeared
    std::uint16_t mtu{23}, start{}, end{}, card_handle{}, hello_handle{}, inbox_handle{};
    std::uint32_t token{};
    std::uint16_t size{}, card_size{};
    std::uint8_t data[frame_max + 16]{};
    std::uint8_t card[card_max]{};
};
constexpr unsigned max_conns = 3;
Conn conns[max_conns];
Conn* outgoing{};  // the one connection we are opening or using as a client

std::uint8_t own_type{};
Address own{};
std::uint8_t self_card[card_max]{};
std::uint16_t self_card_size{};
Name self_name{};
std::array<Address, ContactBook::capacity> trusted{};
std::size_t trusted_count{};
bool pairing{};
// One contact that its owner is looking for (v0.1.265): how strongly it is heard,
// and when that was: 24 bits of time in steps of 16 ms, and 8 of dBm.
Address sought{};
std::atomic<std::uint32_t> heard{};
std::uint32_t steps() noexcept {
    return ble_npl_time_ticks_to_ms32(ble_npl_time_get()) >> 4;
}
constexpr std::uint32_t heard_for_ms = 4000, asked_for_ms = 3000;
struct Seen {
    Address address{};
    bool named{};
};
std::array<Seen, 8> seen{};
std::size_t seen_count{};
Event scratch{};
ble_npl_event command_event{};
ble_npl_callout guard{}, sweep{};
bool npl_ready{};

constexpr std::uint32_t pair_guard_ms = 40000, send_guard_ms = 20000;
constexpr std::int32_t connect_ms = 8000;
// How long someone who connected to us may take to get to a useful state
// (longer than NimBLE's 30 s pairing limit), and how often that is checked.
constexpr std::uint32_t inbound_ms = 45000, sweep_ms = 5000;

// Service table, filled at start (no C designated initializers in C++17).
ble_gatt_chr_def characteristics[4]{};
ble_gatt_svc_def services[2]{};
std::uint16_t card_value{}, hello_value{}, inbox_value{};

// ---- helpers -----------------------------------------------------------------
bool emit(const Event& e) noexcept {
    if (!events || xQueueSend(events, &e, 0) != pdTRUE) {
        ESP_LOGW(tag, "event queue full; dropped event %u", static_cast<unsigned>(e.kind));
        return false;
    }
    return true;
}
bool room() noexcept {
    return events && uxQueueSpacesAvailable(events) > 0;
}

bool is_trusted(const Address& a) noexcept {
    for (std::size_t i = 0; i < trusted_count; ++i)
        if (trusted[i] == a) return true;
    return false;
}
Conn* find(std::uint16_t handle) noexcept {
    for (auto& c : conns)
        if (c.kind != Kind::free && c.handle == handle) return &c;
    return nullptr;
}
// The connection a client callback belongs to, unless its work already ended
// (finished, given up, timed out or handed over to a new pairing): late
// answers must not act on it.
Conn* active(std::uint16_t handle) noexcept {
    Conn* c = find(handle);
    return c && c == outgoing && !c->done && !c->timed_out ? c : nullptr;
}
Conn* find(const Address& a) noexcept {
    for (auto& c : conns)
        if (c.kind != Kind::free && c.handle != BLE_HS_CONN_HANDLE_NONE && c.peer == a) return &c;
    return nullptr;
}
Conn* reserve(Kind kind) noexcept {
    for (auto& c : conns)
        if (c.kind == Kind::free) {
            c = Conn{};
            c.kind = kind;
            return &c;
        }
    return nullptr;
}
unsigned open_count() noexcept {
    unsigned n = 0;
    for (const auto& c : conns)
        n += c.kind != Kind::free && c.handle != BLE_HS_CONN_HANDLE_NONE;
    return n;
}

void pair_failed(const Address& peer, Failure why) noexcept {
    scratch = Event{};
    scratch.kind = EventKind::pair_failed;
    scratch.peer = peer;
    scratch.failure = why;
    emit(scratch);
}
void send_result(std::uint32_t token, bool ok, Failure why) noexcept {
    scratch = Event{};
    scratch.kind = ok ? EventKind::delivered : EventKind::not_delivered;
    scratch.value = token;
    scratch.failure = ok ? Failure::none : why;
    emit(scratch);
}

void arm(std::uint32_t ms) noexcept {
    if (npl_ready) ble_npl_callout_reset(&guard, ble_npl_time_ms_to_ticks32(ms));
}
void disarm() noexcept {
    if (npl_ready) ble_npl_callout_stop(&guard);
}

// Who has only so much time: anyone connected to us without being secured, and our
// connection for files once its channel is gone (v0.1.266: a fast one that nobody
// closed cost both sides their batteries).
bool limited(const Conn& c) noexcept;
// Runs the sweep while there is one.
void watch_inbound() noexcept {
    if (!npl_ready || ble_npl_callout_is_active(&sweep)) return;
    for (const auto& c : conns)
        if (limited(c)) {
            ble_npl_callout_reset(&sweep, ble_npl_time_ms_to_ticks32(sweep_ms));
            return;
        }
}

int gap_event(ble_gap_event* event, void* arg);
void stream_unreachable() noexcept;  // the connection a stream needs is not there
void stream_goes_on() noexcept;      // it may have waited for a connection to close

void advertise() noexcept {
    if (state.load() != State::on) return;
    if (ble_gap_adv_active()) ble_gap_adv_stop();
    if (open_count() >= max_conns) return;
    ble_hs_adv_fields fields{};
    fields.flags =
        static_cast<std::uint8_t>(BLE_HS_ADV_F_BREDR_UNSUP | (pairing ? BLE_HS_ADV_F_DISC_GEN : 0));
    if (pairing) {
        fields.uuids128 = &pairing_uuid;
        fields.num_uuids128 = 1;
        fields.uuids128_is_complete = 1;
    }
    if (ble_gap_adv_set_fields(&fields) != 0) return;
    ble_hs_adv_fields response{};
    if (pairing && !self_name.empty()) {
        response.name = reinterpret_cast<const std::uint8_t*>(self_name.chars.data());
        response.name_len = static_cast<std::uint8_t>(self_name.size());
        response.name_is_complete = 1;
    }
    if (ble_gap_adv_rsp_set_fields(&response) != 0) return;
    ble_gap_adv_params params{};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = pairing ? BLE_GAP_DISC_MODE_GEN : BLE_GAP_DISC_MODE_NON;
    params.itvl_min = pairing ? BLE_GAP_ADV_FAST_INTERVAL1_MIN : BLE_GAP_ADV_ITVL_MS(900);
    params.itvl_max = pairing ? BLE_GAP_ADV_FAST_INTERVAL1_MAX : BLE_GAP_ADV_ITVL_MS(1100);
    const int rc =
        ble_gap_adv_start(own_type, nullptr, BLE_HS_FOREVER, &params, gap_event, nullptr);
    if (rc != 0) ESP_LOGW(tag, "advertising failed: %d", rc);
}

void scan() noexcept {
    if ((!pairing && sought.empty()) || outgoing || ble_gap_disc_active() ||
        state.load() != State::on)
        return;
    ble_gap_disc_params params{};
    params.itvl = 160;   // 100 ms
    params.window = 80;  // 50 ms
    params.passive = 0;  // scan responses carry the device name
    // The controller would tell of each address once, by its first report. Somebody
    // who was there before they opened for pairing would never be found (v0.1.264).
    params.filter_duplicates = 0;
    const int rc = ble_gap_disc(own_type, BLE_HS_FOREVER, &params, gap_event, nullptr);
    if (rc != 0) ESP_LOGW(tag, "scan failed: %d", rc);
}

void release(Conn& c) noexcept {
    if (&c == outgoing) {
        outgoing = nullptr;
        disarm();
    }
    c = Conn{};
}

// The connection closed or never opened: report anything unfinished.
void closed(Conn& c, bool was_open) noexcept {
    const Failure why = c.timed_out ? Failure::timeout
                        : was_open  ? Failure::link_lost
                                    : Failure::out_of_range;
    if (c.sending && !c.done) send_result(c.token, false, why);
    if ((c.kind == Kind::pair_out || c.kind == Kind::pair_in) && !c.done) {
        pair_failed(c.peer, c.code_pending ? Failure::link_lost : why);
    }
    // A bond may exist without a completed card exchange; drop it, however the
    // pairing ended (v0.1.243: also after abort()). A contact keeps theirs.
    if ((c.kind == Kind::pair_out || c.kind == Kind::pair_in) && !c.paired && was_open &&
        !is_trusted(c.peer)) {
        const auto a = to(c.peer);
        ble_store_util_delete_peer(&a);
    }
    const bool stream = c.kind == Kind::stream_out;
    release(c);
    if (stream) stream_unreachable();
    stream_goes_on();
}

void finish(Conn& c) noexcept {
    c.done = true;
    if (c.ours && c.kind != Kind::stream_out)  // that one stays for the stream
        ble_gap_terminate(c.handle, BLE_ERR_REM_USER_CONN_TERM);
    else {
        c.sending = false;
        c.step = Step::idle;
        if (&c == outgoing) {
            outgoing = nullptr;
            disarm();
        }
    }
}
void abort(Conn& c, Failure why) noexcept {
    if (c.sending && !c.done) {
        send_result(c.token, false, why);
        c.done = true;
    }
    if ((c.kind == Kind::pair_out || c.kind == Kind::pair_in) && !c.done) {
        pair_failed(c.peer, why);
        c.done = true;
    }
    ble_gap_terminate(c.handle, BLE_ERR_REM_USER_CONN_TERM);
}

Failure att_failure(std::uint16_t status) noexcept {
    if (status < BLE_HS_ERR_ATT_BASE) return Failure::link_lost;
    switch (status - BLE_HS_ERR_ATT_BASE) {
        case BLE_ATT_ERR_INSUFFICIENT_AUTHOR:
            return Failure::rejected;
        case BLE_ATT_ERR_INSUFFICIENT_RES:
            return Failure::busy;
        case BLE_ATT_ERR_INSUFFICIENT_AUTHEN:
        case BLE_ATT_ERR_INSUFFICIENT_ENC:
            return Failure::security;
        default:
            return Failure::invalid;
    }
}

// ---- GATT client chain: MTU -> service -> characteristics -> read/write ------
int on_written(std::uint16_t handle, const ble_gatt_error* error, ble_gatt_attr*, void*) {
    // Not active(): a write that got through just after the time limit on our
    // own connection still counts; `done` means its result was reported.
    Conn* c = find(handle);
    if (!c || c != outgoing || c->done ||
        (c->step != Step::write_hello && c->step != Step::write_inbox))
        return 0;
    if (error->status != 0) {
        abort(*c, att_failure(error->status));
        return 0;
    }
    if (c->step == Step::write_hello) {
        scratch = Event{};
        scratch.kind = EventKind::paired;
        scratch.peer = c->peer;
        const auto card = decode_card(c->card, c->card_size);
        if (!card) {
            abort(*c, Failure::invalid);
            return 0;
        }
        scratch.card = *card;
        c->paired = true;
        emit(scratch);
        ESP_LOGI(tag, "paired (we connected)");
    } else {
        send_result(c->token, true, Failure::none);
    }
    finish(*c);
    return 0;
}

void write(Conn& c, const std::uint8_t* data, std::uint16_t size) noexcept {
    int rc;
    if (size + 3u <= c.mtu) {
        rc = ble_gattc_write_flat(c.handle,
                                  c.step == Step::write_hello ? c.hello_handle : c.inbox_handle,
                                  data, size, on_written, nullptr);
    } else {
        os_mbuf* om = ble_hs_mbuf_from_flat(data, size);
        rc = om ? ble_gattc_write_long(
                      c.handle, c.step == Step::write_hello ? c.hello_handle : c.inbox_handle, 0,
                      om, on_written, nullptr)
                : BLE_HS_ENOMEM;
    }
    if (rc != 0) abort(c, Failure::busy);
}

int on_card(std::uint16_t handle, const ble_gatt_error* error, ble_gatt_attr* attr, void*) {
    Conn* c = active(handle);
    if (!c) return 0;
    if (error->status == 0 && attr) {
        const auto len = OS_MBUF_PKTLEN(attr->om);
        if (c->card_size + len > card_max) {
            abort(*c, Failure::invalid);
            return BLE_HS_EDONE;
        }
        ble_hs_mbuf_to_flat(attr->om, c->card + c->card_size, static_cast<std::uint16_t>(len),
                            nullptr);
        c->card_size = static_cast<std::uint16_t>(c->card_size + len);
        return 0;
    }
    if (error->status != BLE_HS_EDONE) {
        abort(*c, att_failure(error->status));
        return 0;
    }
    if (!decode_card(c->card, c->card_size) || !self_card_size) {
        abort(*c, Failure::invalid);
        return 0;
    }
    c->step = Step::write_hello;
    write(*c, self_card, self_card_size);
    return 0;
}

int on_chr(std::uint16_t handle, const ble_gatt_error* error, const ble_gatt_chr* chr, void*) {
    Conn* c = active(handle);
    if (!c) return 0;
    if (error->status == 0 && chr) {
        if (ble_uuid_cmp(&chr->uuid.u, &card_uuid.u) == 0)
            c->card_handle = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &hello_uuid.u) == 0)
            c->hello_handle = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &inbox_uuid.u) == 0)
            c->inbox_handle = chr->val_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE) {
        abort(*c, att_failure(error->status));
        return 0;
    }
    if (c->sending) {
        if (!c->inbox_handle) {
            abort(*c, Failure::invalid);
            return 0;
        }
        c->step = Step::write_inbox;
        write(*c, c->data, c->size);
    } else {
        if (!c->card_handle || !c->hello_handle) {
            abort(*c, Failure::invalid);
            return 0;
        }
        c->step = Step::read_card;
        if (ble_gattc_read_long(c->handle, c->card_handle, 0, on_card, nullptr) != 0)
            abort(*c, Failure::busy);
    }
    return 0;
}

int on_service(std::uint16_t handle, const ble_gatt_error* error, const ble_gatt_svc* svc, void*) {
    Conn* c = active(handle);
    if (!c) return 0;
    if (error->status == 0 && svc) {
        c->start = svc->start_handle;
        c->end = svc->end_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !c->start) {
        abort(*c, Failure::invalid);
        return 0;
    }
    c->step = Step::chars;
    if (ble_gattc_disc_all_chrs(c->handle, c->start, c->end, on_chr, nullptr) != 0)
        abort(*c, Failure::busy);
    return 0;
}

int on_mtu(std::uint16_t handle, const ble_gatt_error* error, std::uint16_t mtu, void*) {
    Conn* c = active(handle);
    if (!c) return 0;
    if (error->status == 0) c->mtu = mtu;
    c->step = Step::service;
    if (ble_gattc_disc_svc_by_uuid(c->handle, &service_uuid.u, on_service, nullptr) != 0)
        abort(*c, Failure::busy);
    return 0;
}

void begin_client(Conn& c) noexcept {
    c.start = c.end = c.card_handle = c.hello_handle = c.inbox_handle = 0;
    c.step = Step::mtu;
    if (ble_gattc_exchange_mtu(c.handle, on_mtu, nullptr) != 0) {
        // MTU already exchanged on a reused connection: go straight on.
        c.step = Step::service;
        if (ble_gattc_disc_svc_by_uuid(c.handle, &service_uuid.u, on_service, nullptr) != 0)
            abort(c, Failure::busy);
    }
}

// ---- GATT server -------------------------------------------------------------
int access(std::uint16_t handle, std::uint16_t, ble_gatt_access_ctxt* ctxt, void* arg) {
    Conn* c = find(handle);
    const auto which = reinterpret_cast<std::uintptr_t>(arg);
    if (!c) return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    if (which == 0) {  // card: read by the device pairing with us
        if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR || c->kind != Kind::pair_in || !self_card_size)
            return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        return os_mbuf_append(ctxt->om, self_card, self_card_size) == 0
                   ? 0
                   : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    std::uint8_t buffer[frame_max + 64];
    std::uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, buffer, sizeof buffer, &len) != 0)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (which == 1) {  // hello: the pairing device's card
        if (c->kind != Kind::pair_in || c->done || !c->compared)
            return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        const auto card = decode_card(buffer, len);
        if (!card) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        if (!room()) return BLE_ATT_ERR_INSUFFICIENT_RES;
        scratch = Event{};
        scratch.kind = EventKind::paired;
        scratch.peer = c->peer;
        scratch.card = *card;
        emit(scratch);
        c->done = c->paired = true;
        ESP_LOGI(tag, "paired (they connected)");
        return 0;
    }
    // inbox: a message from a trusted contact
    if (c->kind != Kind::incoming &&
        !((c->kind == Kind::send_out || c->kind == Kind::stream_out) && is_trusted(c->peer)))
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    if (!is_trusted(c->peer)) return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    const auto frame = decode_frame(buffer, len);
    if (!frame) return BLE_ATT_ERR_UNLIKELY;
    if (!room())
        return BLE_ATT_ERR_INSUFFICIENT_RES;  // sender retries; never ack a dropped message
    scratch = Event{};
    scratch.kind = EventKind::received;
    scratch.peer = c->peer;
    scratch.frame = *frame;
    emit(scratch);
    return 0;
}

// ---- GAP events ----------------------------------------------------------------
void on_disc(const ble_gap_disc_desc& d) noexcept {
    ble_hs_adv_fields f{};
    const Address a = from(d.addr);
    if (!sought.empty() && a == sought && d.rssi < 0)
        heard = steps() << 8 | static_cast<std::uint8_t>(d.rssi);
    if (!pairing || ble_hs_adv_parse_fields(&f, d.data, d.length_data) != 0) return;
    if (a == own) return;
    Seen* s = nullptr;
    for (std::size_t i = 0; i < seen_count; ++i)
        if (seen[i].address == a) s = &seen[i];
    bool marked = false;
    for (unsigned i = 0; i < f.num_uuids128; ++i)
        marked |= ble_uuid_cmp(&f.uuids128[i].u, &pairing_uuid.u) == 0;
    if (!s && marked && seen_count < seen.size()) {
        seen[seen_count] = Seen{a, false};
        s = &seen[seen_count++];
    }
    if (!s || s->named || !f.name || !f.name_len || f.name_len > name_max) return;
    Name name{};
    if (!name.assign(std::string_view(reinterpret_cast<const char*>(f.name), f.name_len))) return;
    s->named = true;
    scratch = Event{};
    scratch.kind = EventKind::found;
    scratch.peer = a;
    scratch.name = name;
    emit(scratch);
}

// ---- a stream for maps (v0.1.258) -------------------------------------------------
// An L2CAP channel with credits to one contact, over a connection that is
// encrypted and authenticated like that of a message. The card's task puts and
// takes bytes in two rings; everything of NimBLE happens here, on the host task.
//
// Every packet has the full size, with the number of bytes that count in front.
// NimBLE ends a channel whose other side begins a packet while no buffer waits
// for it, and only a full packet uses up all credits: this way nothing can be
// begun before this side says so again.
constexpr std::uint16_t stream_psm = 0x00c5, stream_packet = 2048, stream_head = 2;
constexpr std::uint16_t stream_load = stream_packet - stream_head;
#ifdef NRF52840_XXAA
constexpr std::uint32_t stream_room = 8 * 1024;  // the T1000-E has no outer memory
#else
constexpr std::uint32_t stream_room = 16 * 1024;
#endif
constexpr unsigned stream_buffers = 3;  // one coming, one going, one between
enum class Flow : std::uint8_t {
    closed,
    waiting,  // for the contact to come
    wanted,   // to them, as soon as the host task gets to it
    dialing,
    open,
    leaving,  // what was written still goes out
    gone      // the other side
};
struct Stream {
    std::atomic<Flow> flow{Flow::closed};
    map::Ring in, out;
    Address peer{};
    // The host task's.
    bool give{}, stalled{}, owed{};  // owed: a buffer, once there is room
    ble_l2cap_chan* channel{};
    os_mempool blocks{};
    os_mbuf_pool buffers{};
    std::uint8_t packet[stream_packet]{};
};
Stream stream;
std::uint8_t* stream_memory{};
SemaphoreHandle_t stream_gate{};  // the card's task and stop() do not meet
ble_npl_event stream_event{};

// The card's task may change the flow at the same moment, so a step is only
// made from where it was looked at.
bool stream_turn(Flow from, Flow to) noexcept {
    return stream.flow.compare_exchange_strong(from, to);
}
bool limited(const Conn& c) noexcept {
    if (c.kind == Kind::stream_out) return c.secured && !stream.channel && &c != outgoing;
    return c.kind != Kind::free && !c.ours && !(c.kind == Kind::incoming && c.secured);
}
void stream_gone() noexcept {
    stream.channel = nullptr;
    for (auto& c : conns)
        if (c.kind == Kind::stream_out) c.since = ble_npl_time_get();
    watch_inbound();
    stream.stalled = stream.owed = false;
    for (;;) {
        const auto f = stream.flow.load();
        if (f == Flow::closed || f == Flow::waiting || f == Flow::gone) return;
        const auto to = f != Flow::leaving ? Flow::gone
                        : stream.give      ? Flow::waiting
                                           : Flow::closed;
        if (stream_turn(f, to)) return;
    }
}
void stream_unreachable() noexcept {
    if (!stream.channel && stream.flow.load() != Flow::wanted) stream_gone();
}
constexpr std::uint32_t stream_block = stream_packet + sizeof(os_mbuf) + sizeof(os_mbuf_pkthdr) + 8;
// Also after each start of NimBLE, which forgets its pools.
bool stream_pool() noexcept {
    return os_mempool_init(&stream.blocks, stream_buffers, stream_block,
                           stream_memory + 2 * stream_room, const_cast<char*>("maps")) == 0 &&
           os_mbuf_pool_init(&stream.buffers, &stream.blocks,
                             static_cast<std::uint16_t>(stream_block), stream_buffers) == 0;
}
os_mbuf* stream_buffer() noexcept {
    return stream_memory ? os_mbuf_get_pkthdr(&stream.buffers, 0) : nullptr;
}
// Lets the other side send one more packet.
void stream_receive() noexcept {
    stream.owed = true;
    if (!stream.channel || stream.in.room() < stream_load) return;
    os_mbuf* om = stream_buffer();
    if (!om) return;
    stream.owed = false;
    if (ble_l2cap_recv_ready(stream.channel, om) != 0) os_mbuf_free_chain(om);
}
void stream_send() noexcept {
    while (stream.channel && !stream.stalled) {
        if (!stream.out.held()) {
            if (stream.flow.load() == Flow::leaving && ble_l2cap_disconnect(stream.channel) != 0)
                stream_gone();
            return;
        }
        os_mbuf* om = stream_buffer();
        if (!om) return;  // when one comes back
        const auto n = stream.out.take(stream.packet + stream_head, stream_load);
        stream.packet[0] = static_cast<std::uint8_t>(n);
        stream.packet[1] = static_cast<std::uint8_t>(n >> 8);
        std::memset(stream.packet + stream_head + n, 0, stream_load - n);
        int rc = os_mbuf_append(om, stream.packet, stream_packet) == 0
                     ? ble_l2cap_send(stream.channel, om)
                     : BLE_HS_EBUSY;
        if (rc == BLE_HS_ESTALLED) {
            stream.stalled = true;
        } else if (rc != 0) {
            // NimBLE freed it unless it never took it. A part of a packet may be
            // on its way: only a new channel can go on.
            if (rc == BLE_HS_EBUSY || rc == BLE_HS_EBADDATA) os_mbuf_free_chain(om);
            ESP_LOGW(tag, "stream: %d", rc);
            (void)ble_l2cap_disconnect(stream.channel);
            stream.stalled = true;
        }
    }
}
int stream_happened(ble_l2cap_event* event, void*) {
    switch (event->type) {
        case BLE_L2CAP_EVENT_COC_ACCEPT: {
            Conn* c = find(event->accept.conn_handle);
            const bool theirs = c && c->secured && c->peer == stream.peer && is_trusted(c->peer);
            if (!theirs || !stream.give || stream.flow.load() != Flow::waiting ||
                event->accept.peer_sdu_size < stream_packet)
                return BLE_HS_EAUTHOR;
            os_mbuf* om = stream_buffer();
            if (!om) return BLE_HS_ENOMEM;
            if (ble_l2cap_recv_ready(event->accept.chan, om) != 0) {
                os_mbuf_free_chain(om);
                return BLE_HS_ENOMEM;
            }
            return 0;
        }
        case BLE_L2CAP_EVENT_COC_CONNECTED: {
            const auto f = stream.flow.load();
            if (event->connect.status != 0) {
                if (f == Flow::dialing || f == Flow::leaving) stream_gone();
                return 0;
            }
            stream.channel = event->connect.chan;
            stream.stalled = stream.owed = false;
            if (f == Flow::waiting || f == Flow::dialing) {  // nobody uses the rings then
                stream.in.clear();
                stream.out.clear();
            }
            if ((f != Flow::waiting && f != Flow::dialing) || !stream_turn(f, Flow::open)) {
                (void)ble_l2cap_disconnect(event->connect.chan);  // not wanted any more
                return 0;
            }
            // As fast as both sides can; each may refuse, and all goes on.
            const auto h = event->connect.conn_handle;
            (void)ble_gap_set_prefered_le_phy(h, BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK, 0);
            (void)ble_gap_set_data_len(h, 251, 2120);
            ble_gap_upd_params p{};
            p.itvl_min = 6;  // of 1.25 ms
            p.itvl_max = 12;
            p.supervision_timeout = 400;  // of 10 ms
            (void)ble_gap_update_params(h, &p);
            return 0;
        }
        case BLE_L2CAP_EVENT_COC_DATA_RECEIVED: {
            os_mbuf* om = event->receive.sdu_rx;
            const auto size = OS_MBUF_PKTLEN(om);
            std::uint8_t head[stream_head]{};
            const bool whole =
                size == stream_packet && os_mbuf_copydata(om, 0, stream_head, head) == 0;
            const std::size_t n = base::little<std::uint16_t>(head);
            const bool good =
                whole && n && n <= stream_load &&
                os_mbuf_copydata(om, stream_head, static_cast<int>(n), stream.packet) == 0;
            os_mbuf_free_chain(om);
            if (!good || event->receive.chan != stream.channel ||
                stream.in.put(stream.packet, n) != n) {
                (void)ble_l2cap_disconnect(event->receive.chan);
                return 0;
            }
            stream_receive();
            stream_send();  // a buffer came back
            return 0;
        }
        case BLE_L2CAP_EVENT_COC_TX_UNSTALLED:
            if (event->tx_unstalled.status != 0) {
                (void)ble_l2cap_disconnect(event->tx_unstalled.chan);
                return 0;
            }
            stream.stalled = false;
            // Not from in here: this can be the middle of a send.
            ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &stream_event);
            return 0;
        case BLE_L2CAP_EVENT_COC_DISCONNECTED:
            if (event->disconnect.chan == stream.channel) stream_gone();
            return 0;
        default:
            return 0;
    }
}
void open_channel(Conn& c) noexcept {
    os_mbuf* om = stream_buffer();
    const int rc =
        om ? ble_l2cap_connect(c.handle, stream_psm, stream_packet, om, stream_happened, nullptr)
           : BLE_HS_ENOMEM;
    if (rc == 0) return;
    if (om) os_mbuf_free_chain(om);
    ESP_LOGW(tag, "no channel: %d", rc);
    stream_gone();
}

void reject_io(std::uint16_t handle, std::uint8_t action) noexcept {
    if (action == BLE_SM_IOACT_NUMCMP) {
        ble_sm_io io{};
        io.action = action;
        io.numcmp_accept = 0;
        ble_sm_inject_io(handle, &io);
    }
    ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
}

int gap_event(ble_gap_event* event, void*) {
    ble_gap_conn_desc desc{};
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT: {
            if (event->connect.status != 0) {
                if (outgoing && outgoing->handle == BLE_HS_CONN_HANDLE_NONE)
                    closed(*outgoing, false);
                advertise();
                scan();
                return 0;
            }
            if (ble_gap_conn_find(event->connect.conn_handle, &desc) != 0) return 0;
            const Address peer = from(desc.peer_id_addr);
            if (desc.role == BLE_GAP_ROLE_MASTER) {
                Conn* c = outgoing;
                if (!c || c->handle != BLE_HS_CONN_HANDLE_NONE) {
                    ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                    return 0;
                }
                c->handle = event->connect.conn_handle;
                c->peer = peer;
                c->step = Step::securing;
                if (c->timed_out) {  // opened just as the time limit cancelled it
                    abort(*c, Failure::timeout);
                    return 0;
                }
                if (ble_gap_security_initiate(c->handle) != 0) abort(*c, Failure::security);
            } else {
                // Contacts always connect as contacts, even while we pair with
                // someone else; anyone else only while pairing mode is on.
                Conn* c = is_trusted(peer) ? reserve(Kind::incoming)
                          : pairing        ? reserve(Kind::pair_in)
                                           : nullptr;
                if (!c) {
                    ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                    return 0;
                }
                c->handle = event->connect.conn_handle;
                c->peer = peer;
                c->since = ble_npl_time_get();
                watch_inbound();
            }
            advertise();
            return 0;
        }
        case BLE_GAP_EVENT_DISCONNECT: {
            if (Conn* c = find(event->disconnect.conn.conn_handle)) {
                // How a pairing ended is worth knowing: 0x208 is a lost signal.
                if (c->kind == Kind::pair_out || c->kind == Kind::pair_in)
                    ESP_LOGI(tag, "pairing over: 0x%x", event->disconnect.reason);
                closed(*c, true);
            }
            advertise();
            scan();
            return 0;
        }
        case BLE_GAP_EVENT_ENC_CHANGE: {
            Conn* c = find(event->enc_change.conn_handle);
            if (!c) return 0;
            if (event->enc_change.status != 0 || ble_gap_conn_find(c->handle, &desc) != 0) {
                ESP_LOGW(tag, "not secured: %d", event->enc_change.status);
                abort(*c, Failure::security);
                return 0;
            }
            c->peer = from(desc.peer_id_addr);  // identity address after bonding
            if (!desc.sec_state.authenticated) {
                abort(*c, Failure::security);  // numeric comparison is required
                return 0;
            }
            if (c->kind == Kind::incoming && !is_trusted(c->peer)) {
                abort(*c, Failure::rejected);
                return 0;
            }
            // Pairing always compares a code on this connection. A bond left
            // over from before is not enough to become a contact.
            if ((c->kind == Kind::pair_out || c->kind == Kind::pair_in) && !c->compared) {
                abort(*c, Failure::security);
                return 0;
            }
            c->secured = true;
            if (c == outgoing && c->step == Step::securing) {
                if (c->kind == Kind::stream_out) {
                    outgoing = nullptr;  // messages may be sent meanwhile
                    disarm();
                    c->step = Step::idle;
                    open_channel(*c);
                } else {
                    begin_client(*c);
                }
            }
            return 0;
        }
        case BLE_GAP_EVENT_PASSKEY_ACTION: {
            Conn* c = find(event->passkey.conn_handle);
            // Pairing again with a known contact is allowed only in pairing mode.
            const bool ours = c && pairing &&
                              (c->kind == Kind::pair_out || c->kind == Kind::pair_in ||
                               c->kind == Kind::incoming);
            if (!ours || event->passkey.params.action != BLE_SM_IOACT_NUMCMP) {
                reject_io(event->passkey.conn_handle, event->passkey.params.action);
                return 0;
            }
            if (c->kind == Kind::incoming) {
                // A contact pairs again on a connection that may be carrying
                // our message: that one ends here, and `done` starts afresh
                // for the pairing.
                if (c->sending && !c->done) send_result(c->token, false, Failure::busy);
                if (c == outgoing) {
                    outgoing = nullptr;
                    disarm();
                }
                c->sending = c->done = false;
                c->kind = Kind::pair_in;
            }
            c->code_pending = true;
            c->since = ble_npl_time_get();
            scratch = Event{};
            scratch.kind = EventKind::code;
            scratch.peer = c->peer;
            scratch.value = event->passkey.params.numcmp;
            emit(scratch);
            return 0;
        }
        case BLE_GAP_EVENT_REPEAT_PAIRING: {
            if (!pairing || ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) != 0)
                return BLE_GAP_REPEAT_PAIRING_IGNORE;
            ble_store_util_delete_peer(&desc.peer_id_addr);
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        case BLE_GAP_EVENT_MTU: {
            if (Conn* c = find(event->mtu.conn_handle)) c->mtu = event->mtu.value;
            return 0;
        }
        case BLE_GAP_EVENT_DISC:
            on_disc(event->disc);
            return 0;
        case BLE_GAP_EVENT_DISC_COMPLETE:
            scan();
            return 0;
        case BLE_GAP_EVENT_ADV_COMPLETE:
            advertise();
            return 0;
        default:
            return 0;
    }
}

// ---- commands from the UI task ---------------------------------------------------
Command command{};     // host-task scratch
Command ui_command{};  // UI-task scratch (one caller)
ble_gap_conn_desc desc_scratch{};

void connect(Kind kind, const Address& peer) noexcept {
    Conn* c = reserve(kind);
    if (!c) {
        if (kind == Kind::stream_out)
            stream_gone();
        else if (kind == Kind::send_out)
            send_result(command.token, false, Failure::busy);
        else
            pair_failed(peer, Failure::busy);
        return;
    }
    c->ours = true;
    c->peer = peer;
    c->sending = kind == Kind::send_out;
    if (c->sending) {
        c->token = command.token;
        c->size = command.size;
        std::memcpy(c->data, command.data, command.size);
    }
    outgoing = c;
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    if (ble_gap_adv_active()) ble_gap_adv_stop();
    const auto addr = to(peer);
    // Pair from scratch: an old bond would skip the code comparison.
    if (kind == Kind::pair_out) ble_store_util_delete_peer(&addr);
    const int rc = ble_gap_connect(own_type, &addr, connect_ms, nullptr, gap_event, nullptr);
    if (rc != 0) {
        ESP_LOGW(tag, "connect failed: %d", rc);
        closed(*c, false);
        advertise();
        scan();
        return;
    }
    arm(kind == Kind::send_out ? send_guard_ms : pair_guard_ms);
}

// Goes to the contact who gives, over a connection there is or a new one.
void stream_dial() noexcept {
    if (stream.channel) return;  // the last one is still being closed
    if (Conn* c = find(stream.peer)) {
        // Theirs is closed right after their message, and a channel with it: ours
        // comes when that one is gone, see closed() (v0.1.264).
        if (c->kind == Kind::incoming) return;
        if (c->kind != Kind::stream_out || !c->secured || !is_trusted(c->peer))
            return stream_gone();
        if (stream_turn(Flow::wanted, Flow::dialing)) open_channel(*c);
        return;
    }
    if (outgoing) return stream_gone();  // something else is being sent; soon again
    if (stream_turn(Flow::wanted, Flow::dialing)) connect(Kind::stream_out, stream.peer);
}
void stream_goes_on() noexcept {
    if (stream.flow.load() == Flow::wanted)
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &stream_event);
}
void on_stream(ble_npl_event*) {
    if (stream.flow.load() == Flow::wanted) stream_dial();
    if (!stream.channel) {
        if (stream.flow.load() == Flow::leaving) stream_gone();
        return;
    }
    if (stream.owed) stream_receive();
    stream_send();
}
// Another stream, or none any more.
void stream_begin(const Command& cmd) noexcept {
    if (stream.channel) (void)ble_l2cap_disconnect(stream.channel);
    for (auto& c : conns)
        if (c.kind == Kind::stream_out && c.handle != BLE_HS_CONN_HANDLE_NONE &&
            !(cmd.count && c.peer == cmd.peer))
            ble_gap_terminate(c.handle, BLE_ERR_REM_USER_CONN_TERM);
    stream.peer = cmd.peer;
    stream.give = cmd.count && cmd.flag;
    // The card's task may have been quicker and wants to go there already.
    if (cmd.count && !stream.give && stream.flow.load() == Flow::wanted) return;
    stream.flow = stream.give ? Flow::waiting : Flow::closed;
}

void run(const Command& cmd) noexcept {
    switch (cmd.op) {
        case Op::stream:
            stream_begin(cmd);
            break;
        case Op::publish:
            std::memcpy(self_card, cmd.data, cmd.size);
            self_card_size = cmd.size;
            self_name = cmd.name;
            ble_svc_gap_device_name_set(self_name.chars.data());
            advertise();
            break;
        case Op::trust:
            trusted = cmd.list;
            trusted_count = cmd.count;
            break;
        case Op::discover:
            pairing = cmd.flag && self_card_size;
            seen_count = 0;
            if (!pairing && ble_gap_disc_active()) ble_gap_disc_cancel();
            advertise();
            scan();
            break;
        case Op::seek:
            sought = cmd.peer;
            if (!pairing && sought.empty() && ble_gap_disc_active()) ble_gap_disc_cancel();
            scan();
            break;
        case Op::pair:
            if (find(cmd.peer)) break;  // they already connected to us; the code follows
            if (outgoing) {
                pair_failed(cmd.peer, Failure::busy);
                break;
            }
            connect(Kind::pair_out, cmd.peer);
            break;
        case Op::confirm: {
            Conn* c = find(cmd.peer);
            if (!c || !c->code_pending) break;
            c->code_pending = false;
            ble_sm_io io{};
            io.action = BLE_SM_IOACT_NUMCMP;
            io.numcmp_accept = cmd.flag ? 1 : 0;
            c->compared = cmd.flag;
            ble_sm_inject_io(c->handle, &io);
            if (!cmd.flag) abort(*c, Failure::rejected);
            break;
        }
        case Op::send: {
            if (outgoing) {
                send_result(cmd.token, false, Failure::busy);
                break;
            }
            // Already connected and secured (they are talking to us): reuse the link.
            if (Conn* c = find(cmd.peer);
                c && !c->timed_out &&
                (c->kind == Kind::incoming || (c->kind == Kind::stream_out && c->secured))) {
                if (ble_gap_conn_find(c->handle, &desc_scratch) == 0 &&
                    desc_scratch.sec_state.authenticated) {
                    c->sending = true;
                    c->done = false;
                    c->token = cmd.token;
                    c->size = cmd.size;
                    std::memcpy(c->data, cmd.data, cmd.size);
                    outgoing = c;
                    arm(send_guard_ms);
                    begin_client(*c);
                    break;
                }
            }
            if (find(cmd.peer)) {
                send_result(cmd.token, false, Failure::busy);
                break;
            }
            connect(Kind::send_out, cmd.peer);
            break;
        }
        case Op::forget: {
            const auto a = to(cmd.peer);
            ble_gap_unpair(&a);
            break;
        }
    }
}

struct Gate {
    Gate() noexcept {
        if (stream_gate) xSemaphoreTake(stream_gate, portMAX_DELAY);
    }
    ~Gate() {
        if (stream_gate) xSemaphoreGive(stream_gate);
    }
    Gate(const Gate&) = delete;
    Gate& operator=(const Gate&) = delete;
};
// The card's task has done something with the rings or the flow.
void tell_host() noexcept {
    Gate gate;
    if (npl_ready) ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &stream_event);
}
struct StreamLanes final : map::Lanes {
    void attend() noexcept override {}
    bool open(unsigned lane) noexcept override {
        const auto f = stream.flow.load();
        return lane == 0 && (f == Flow::open || f == Flow::gone);
    }
    int read(unsigned, void* out, std::size_t n) noexcept override {
        const auto f = stream.flow.load();  // before the ring: what came last is not lost
        const auto got = stream.in.take(out, n);
        if (got) {
            if (f == Flow::open) tell_host();
            return static_cast<int>(got);
        }
        return f == Flow::open || !n ? 0 : -1;
    }
    int write(unsigned, const void* data, std::size_t n) noexcept override {
        if (stream.flow.load() != Flow::open) return -1;
        const auto went = stream.out.put(data, n);
        if (went) tell_host();
        return static_cast<int>(went);
    }
    void close(unsigned) noexcept override {
        for (;;) {
            const auto f = stream.flow.load();
            if (f == Flow::closed || f == Flow::waiting || f == Flow::leaving) return;
            if (stream_turn(f, Flow::leaving)) break;
        }
        tell_host();
    }
    void wait(unsigned ms) noexcept override { vTaskDelay(pdMS_TO_TICKS(ms)); }
    bool dial() noexcept override {
        const auto f = stream.flow.load();
        if (f == Flow::gone) close(0);
        if (f != Flow::closed || state.load() != State::on) return false;
        stream.in.clear();
        stream.out.clear();
        stream.flow = Flow::wanted;
        tell_host();
        return true;
    }
};
StreamLanes stream_lanes;

void on_command(ble_npl_event*) {
    while (commands && xQueueReceive(commands, &command, 0) == pdTRUE)
        run(command);
}

void on_guard(ble_npl_event*) {
    Conn* c = outgoing;
    if (!c) return;
    c->timed_out = true;
    if (c->handle == BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_conn_cancel();  // reported through the CONNECT failure event
    } else if (c->ours) {
        ble_gap_terminate(c->handle, BLE_ERR_REM_USER_CONN_TERM);
    } else {
        // A link they opened. Close it too: a late answer to this message
        // would otherwise be taken for the answer to the next one. (`done`:
        // already given up, but the connection is slow to close.)
        if (!c->done) send_result(c->token, false, Failure::timeout);
        c->done = true;
        c->sending = false;
        outgoing = nullptr;
        ble_gap_terminate(c->handle, BLE_ERR_REM_USER_CONN_TERM);
    }
}

// Someone who connected to us and never secures the link or never finishes
// pairing would hold one of the three connections for ever.
void on_sweep(ble_npl_event*) {
    const auto now = ble_npl_time_get();
    for (auto& c : conns) {
        if (!limited(c)) continue;
        if (now - c.since >= ble_npl_time_ms_to_ticks32(inbound_ms)) {
            ESP_LOGW(tag, "closing an idle connection");
            abort(c, Failure::timeout);
        }
    }
    watch_inbound();
}

void on_sync() {
    if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &own_type) != 0) {
        scratch = Event{};
        scratch.kind = EventKind::start_failed;
        emit(scratch);
        return;
    }
    std::uint8_t addr[6]{};
    ble_hs_id_copy_addr(own_type, addr, nullptr);
    own = Address{};
    own.type = own_type;
    std::memcpy(own.bytes.data(), addr, 6);
    state = State::on;
    scratch = Event{};
    scratch.kind = EventKind::started;
    scratch.peer = own;
    emit(scratch);
    ESP_LOGI(tag, "Bluetooth on");
    advertise();
    scan();
}

void on_reset(int reason) {
    ESP_LOGW(tag, "host reset: %d", reason);
}

void host_task(void*) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool post(const Command& cmd) noexcept {
    const auto s = state.load();
    if ((s != State::on && s != State::starting) || !commands || !npl_ready) return false;
    if (xQueueSend(commands, &cmd, 0) != pdTRUE) return false;
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &command_event);
    return true;
}

// NimBLE beside ESP-IDF, as on the T1000-E, always starts.
bool begin_stack() noexcept {
#ifdef NRF52840_XXAA
    nimble_port_init();
    return true;
#else
    return nimble_port_init() == ESP_OK;
#endif
}

}  // namespace

IdfBluetooth::IdfBluetooth() noexcept {
    commands =
        xQueueCreateStatic(command_depth, sizeof(Command), command_buffer, &command_queue_storage);
    events = xQueueCreateStatic(event_depth, sizeof(Event), event_buffer, &event_queue_storage);
}

bool IdfBluetooth::start() noexcept {
    if (state.load() != State::off) return state.load() != State::stopping;
    if (!commands || !events) return false;
    if (!begin_stack()) {
        ESP_LOGW(tag, "nimble_port_init failed");
        return false;
    }
    for (auto& c : conns)
        c = Conn{};
    outgoing = nullptr;
    pairing = false;
    sought = {};
    heard = 0;
    seen_count = 0;
    if (stream_memory) (void)stream_pool();

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_YES_NO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    const ble_gatt_chr_flags read =
        BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN;
    const ble_gatt_chr_flags write_flags =
        BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN;
    characteristics[0] = ble_gatt_chr_def{};
    characteristics[0].uuid = &card_uuid.u;
    characteristics[0].access_cb = access;
    characteristics[0].arg = reinterpret_cast<void*>(std::uintptr_t{0});
    characteristics[0].flags = read;
    characteristics[0].min_key_size = 16;
    characteristics[0].val_handle = &card_value;
    characteristics[1] = characteristics[0];
    characteristics[1].uuid = &hello_uuid.u;
    characteristics[1].arg = reinterpret_cast<void*>(std::uintptr_t{1});
    characteristics[1].flags = write_flags;
    characteristics[1].val_handle = &hello_value;
    characteristics[2] = characteristics[1];
    characteristics[2].uuid = &inbox_uuid.u;
    characteristics[2].arg = reinterpret_cast<void*>(std::uintptr_t{2});
    characteristics[2].val_handle = &inbox_value;
    characteristics[3] = ble_gatt_chr_def{};
    services[0] = ble_gatt_svc_def{};
    services[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
    services[0].uuid = &service_uuid.u;
    services[0].characteristics = characteristics;
    services[1] = ble_gatt_svc_def{};

    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) != 0 || ble_gatts_add_svcs(services) != 0 ||
        ble_l2cap_create_server(stream_psm, stream_packet, stream_happened, nullptr) != 0) {
        ESP_LOGW(tag, "GATT service registration failed");
        nimble_port_deinit();
        return false;
    }
    ble_att_set_preferred_mtu(247);
    ble_store_config_init();
    ble_npl_event_init(&command_event, on_command, nullptr);
    ble_npl_event_init(&stream_event, on_stream, nullptr);
    ble_npl_callout_init(&guard, nimble_port_get_dflt_eventq(), on_guard, nullptr);
    ble_npl_callout_init(&sweep, nimble_port_get_dflt_eventq(), on_sweep, nullptr);
    npl_ready = true;
    xQueueReset(commands);
    state = State::starting;
    nimble_port_freertos_init(host_task);
    return true;
}

void IdfBluetooth::stop() noexcept {
    seeking_ = {};
    const auto s = state.load();
    if (s == State::off || s == State::stopping) return;
    state = State::stopping;
    if (nimble_port_stop() != 0) {
        // The host still runs; starting a second one would corrupt it. Stay in
        // `stopping`, so start() reports failure until the device restarts.
        ESP_LOGW(tag, "nimble_port_stop failed; restart the device to use Bluetooth again");
        return;
    }
    ble_npl_callout_deinit(&guard);
    ble_npl_callout_deinit(&sweep);
    ble_npl_event_deinit(&command_event);
    {
        Gate gate;  // the card's task may be about to tell the host something
        npl_ready = false;
        ble_npl_event_deinit(&stream_event);
        stream.channel = nullptr;
        if (stream.flow.load() != Flow::closed) stream.flow = Flow::gone;
    }
    nimble_port_deinit();
    for (auto& c : conns)
        c = Conn{};
    outgoing = nullptr;
    pairing = false;
    sought = {};
    heard = 0;
    if (commands) xQueueReset(commands);
    state = State::off;
    ESP_LOGI(tag, "Bluetooth off");
}

bool IdfBluetooth::publish(const Card& self) noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::publish;
    const auto n = encode(self, cmd.data, card_max);
    if (!n) return false;
    cmd.size = static_cast<std::uint16_t>(n);
    cmd.name = self.name;
    return post(cmd);
}

bool IdfBluetooth::trust(const Address* peers, std::size_t count) noexcept {
    if (count > ContactBook::capacity) return false;
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::trust;
    for (std::size_t i = 0; i < count; ++i)
        cmd.list[i] = peers[i];
    cmd.count = static_cast<std::uint8_t>(count);
    return post(cmd);
}

bool IdfBluetooth::discover(bool on) noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::discover;
    cmd.flag = on;
    return post(cmd);
}

int IdfBluetooth::nearness(const Address& peer) noexcept {
    if (!seek(peer)) return 0;
    seeking_at_ = steps();
    const auto h = heard.load();
    const bool now = h && ((seeking_at_ - (h >> 8)) & 0xffffff) << 4 < heard_for_ms;
    return now ? static_cast<std::int8_t>(h & 0xff) : 0;
}
bool IdfBluetooth::seek(const Address& peer) noexcept {
    if (peer == seeking_) return true;
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::seek;
    cmd.peer = peer;
    if (!post(cmd)) return false;
    seeking_ = peer;
    heard = 0;
    return true;
}

bool IdfBluetooth::pair(const Address& peer) noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::pair;
    cmd.peer = peer;
    return post(cmd);
}

bool IdfBluetooth::confirm(const Address& peer, bool accept) noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::confirm;
    cmd.peer = peer;
    cmd.flag = accept;
    return post(cmd);
}

bool IdfBluetooth::send(const Address& peer, const Frame& frame, std::uint32_t token) noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::send;
    cmd.peer = peer;
    cmd.token = token;
    const auto n = encode(frame, cmd.data, sizeof cmd.data);
    if (!n) return false;
    cmd.size = static_cast<std::uint16_t>(n);
    return post(cmd);
}

bool IdfBluetooth::forget(const Address& peer) noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::forget;
    cmd.peer = peer;
    return post(cmd);
}

// The memory for it is taken with the first map and kept: it is small, and all
// of it can be in the outer memory.
map::Lanes* IdfBluetooth::lanes(const Address& peer, bool give) noexcept {
    if (state.load() != State::on || peer.empty()) return nullptr;
    if (!stream_memory) {
        const std::size_t size = 2 * stream_room + OS_MEMPOOL_BYTES(stream_buffers, stream_block);
        auto* m =
            static_cast<std::uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!stream_gate) stream_gate = xSemaphoreCreateMutex();
        if (!m || !stream_gate) {
            heap_caps_free(m);
            return nullptr;
        }
        stream.in.use(m, stream_room);
        stream.out.use(m + stream_room, stream_room);
        stream_memory = m;
        if (!stream_pool()) {
            stream_memory = nullptr;
            heap_caps_free(m);
            return nullptr;
        }
    }
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::stream;
    cmd.peer = peer;
    cmd.flag = give;
    cmd.count = 1;
    return post(cmd) ? &stream_lanes : nullptr;
}

void IdfBluetooth::end_lanes() noexcept {
    auto& cmd = ui_command;
    cmd = Command{};
    cmd.op = Op::stream;
    (void)post(cmd);
}

bool IdfBluetooth::poll(Event& out) noexcept {
    // Nobody has asked for a while: the search costs battery, so it ends.
    if (!seeking_.empty() && (steps() - seeking_at_) << 4 > asked_for_ms) (void)seek({});
    return events && xQueueReceive(events, &out, 0) == pdTRUE;
}

bool IdfBluetooth::random(std::uint8_t* out, std::size_t size) noexcept {
    return native_random::fill(out, size, state.load() == State::on);
}

}  // namespace meshable::native_bt
