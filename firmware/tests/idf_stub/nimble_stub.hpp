#pragma once
// API-shape double of the NimBLE host calls idf_bluetooth.cpp makes (v0.1.243).
// Names, constants and callback order follow ESP-IDF 5.5.6's NimBLE; there is
// no radio, no ATT and no security manager. `ble_stub::world` records what the
// adapter asked for, and the test plays the controller and the other device:
// it opens and closes connections, answers GATT procedures and fires timers.
// One rule of the real host is kept because the adapter depends on it: when a
// connection ends, its unfinished GATT procedures fail before the DISCONNECT
// event. The ESP-IDF builds check the real API's types.
#include "driver/spi_master.h"  // esp_err_t
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

struct ble_addr_t {
    std::uint8_t type;
    std::uint8_t val[6];
};
struct ble_uuid_t {
    std::uint8_t type;
};
struct ble_uuid128_t {
    ble_uuid_t u;
    std::uint8_t value[16];
};
struct ble_uuid_any_t {
    union {
        ble_uuid_t u;
        ble_uuid128_t u128;
    };
};
struct os_mempool {
    unsigned blocks;
    std::uint32_t size;
};
struct os_mbuf_pool {
    unsigned free, all;
    std::uint16_t size;
};
struct os_mbuf_pkthdr {
    std::uint32_t any[2];
};
struct os_mbuf {
    std::vector<std::uint8_t> bytes;
    os_mbuf_pool* pool{};
};
#define OS_MEMPOOL_BYTES(n, size) ((n) * (((size) + 3) / 4 * 4))
#define OS_MBUF_PKTLEN(om) ((om)->bytes.size())

inline constexpr int BLE_UUID_TYPE_128 = 128, BLE_HS_FOREVER = 0x7fffffff, BLE_HS_ENOMEM = 6,
                     BLE_HS_ENOTCONN = 7, BLE_HS_EDONE = 14, BLE_HS_EBUSY = 15,
                     BLE_HS_ETIMEOUT = 13, BLE_HS_EALREADY = 2, BLE_HS_ERR_ATT_BASE = 0x100,
                     BLE_HS_EBADDATA = 10, BLE_HS_ESTALLED = 32, BLE_HS_EAUTHOR = 25,
                     BLE_ERR_REM_USER_CONN_TERM = 0x13;
inline constexpr std::uint16_t BLE_HS_CONN_HANDLE_NONE = 0xffff;
inline constexpr int BLE_ATT_ERR_INSUFFICIENT_AUTHEN = 5, BLE_ATT_ERR_INSUFFICIENT_AUTHOR = 8,
                     BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN = 0x0d, BLE_ATT_ERR_UNLIKELY = 0x0e,
                     BLE_ATT_ERR_INSUFFICIENT_ENC = 0x0f, BLE_ATT_ERR_INSUFFICIENT_RES = 0x11;
inline constexpr int BLE_GAP_EVENT_CONNECT = 0, BLE_GAP_EVENT_DISCONNECT = 1,
                     BLE_GAP_EVENT_DISC = 7, BLE_GAP_EVENT_DISC_COMPLETE = 8,
                     BLE_GAP_EVENT_ADV_COMPLETE = 9, BLE_GAP_EVENT_ENC_CHANGE = 10,
                     BLE_GAP_EVENT_PASSKEY_ACTION = 11, BLE_GAP_EVENT_MTU = 15,
                     BLE_GAP_EVENT_REPEAT_PAIRING = 17;
inline constexpr int BLE_GAP_REPEAT_PAIRING_RETRY = 1, BLE_GAP_REPEAT_PAIRING_IGNORE = 2;
inline constexpr int BLE_GAP_ROLE_MASTER = 0, BLE_GAP_ROLE_SLAVE = 1;
inline constexpr int BLE_GAP_CONN_MODE_UND = 2, BLE_GAP_DISC_MODE_NON = 0,
                     BLE_GAP_DISC_MODE_GEN = 2, BLE_GAP_ADV_FAST_INTERVAL1_MIN = 48,
                     BLE_GAP_ADV_FAST_INTERVAL1_MAX = 96;
#define BLE_GAP_ADV_ITVL_MS(t) ((t) * 1000 / 625)
inline constexpr int BLE_HS_ADV_F_DISC_GEN = 2, BLE_HS_ADV_F_BREDR_UNSUP = 4;
inline constexpr int BLE_GATT_ACCESS_OP_READ_CHR = 0, BLE_GATT_ACCESS_OP_WRITE_CHR = 1,
                     BLE_GATT_SVC_TYPE_PRIMARY = 1;
using ble_gatt_chr_flags = std::uint32_t;
inline constexpr ble_gatt_chr_flags BLE_GATT_CHR_F_READ = 0x2, BLE_GATT_CHR_F_WRITE = 0x8,
                                    BLE_GATT_CHR_F_READ_ENC = 0x200,
                                    BLE_GATT_CHR_F_READ_AUTHEN = 0x400,
                                    BLE_GATT_CHR_F_WRITE_ENC = 0x1000,
                                    BLE_GATT_CHR_F_WRITE_AUTHEN = 0x2000;
inline constexpr int BLE_SM_IOACT_NUMCMP = 4, BLE_SM_IO_CAP_DISP_YES_NO = 1,
                     BLE_SM_PAIR_KEY_DIST_ENC = 1, BLE_SM_PAIR_KEY_DIST_ID = 2;

struct ble_sm_io {
    std::uint8_t action;
    std::uint8_t numcmp_accept;
};
struct ble_gap_conn_desc {
    struct {
        unsigned encrypted : 1, authenticated : 1, bonded : 1;
    } sec_state;
    ble_addr_t peer_id_addr;
    std::uint16_t conn_handle;
    std::uint8_t role;
};
struct ble_gap_disc_desc {
    ble_addr_t addr;
    const std::uint8_t* data;
    std::uint8_t length_data;
    std::int8_t rssi;
};
struct ble_gap_event {
    int type;
    struct {
        int status;
        std::uint16_t conn_handle;
    } connect;
    struct {
        int reason;
        ble_gap_conn_desc conn;
    } disconnect;
    struct {
        int status;
        std::uint16_t conn_handle;
    } enc_change;
    struct {
        struct {
            std::uint8_t action;
            std::uint32_t numcmp;
        } params;
        std::uint16_t conn_handle;
    } passkey;
    struct {
        std::uint16_t conn_handle;
    } repeat_pairing;
    struct {
        std::uint16_t conn_handle, value;
    } mtu;
    ble_gap_disc_desc disc;
};
using ble_gap_event_fn = int(ble_gap_event*, void*);
struct ble_gap_adv_params {
    std::uint8_t conn_mode, disc_mode;
    std::uint16_t itvl_min, itvl_max;
};
struct ble_gap_disc_params {
    std::uint16_t itvl, window;
    std::uint8_t passive, filter_duplicates;
};
struct ble_hs_adv_fields {
    std::uint8_t flags;
    const ble_uuid128_t* uuids128;
    std::uint8_t num_uuids128;
    unsigned uuids128_is_complete;
    const std::uint8_t* name;
    std::uint8_t name_len;
    unsigned name_is_complete;
};
struct ble_gatt_error {
    std::uint16_t status, att_handle;
};
struct ble_gatt_attr {
    std::uint16_t handle, offset;
    os_mbuf* om;
};
struct ble_gatt_svc {
    std::uint16_t start_handle, end_handle;
};
struct ble_gatt_chr {
    std::uint16_t def_handle, val_handle;
    std::uint8_t properties;
    ble_uuid_any_t uuid;
};
struct ble_gatt_access_ctxt {
    std::uint8_t op;
    os_mbuf* om;
};
using ble_gatt_access_fn = int(std::uint16_t, std::uint16_t, ble_gatt_access_ctxt*, void*);
using ble_gatt_mtu_fn = int(std::uint16_t, const ble_gatt_error*, std::uint16_t, void*);
using ble_gatt_disc_svc_fn = int(std::uint16_t, const ble_gatt_error*, const ble_gatt_svc*, void*);
using ble_gatt_chr_fn = int(std::uint16_t, const ble_gatt_error*, const ble_gatt_chr*, void*);
using ble_gatt_attr_fn = int(std::uint16_t, const ble_gatt_error*, ble_gatt_attr*, void*);
struct ble_gatt_chr_def {
    const ble_uuid_t* uuid;
    ble_gatt_access_fn* access_cb;
    void* arg;
    ble_gatt_chr_flags flags;
    std::uint8_t min_key_size;
    std::uint16_t* val_handle;
};
struct ble_gatt_svc_def {
    std::uint8_t type;
    const ble_uuid_t* uuid;
    const ble_gatt_chr_def* characteristics;
};
struct ble_store_status_event {};
struct ble_hs_cfg_t {
    void (*sync_cb)();
    void (*reset_cb)(int);
    int (*store_status_cb)(ble_store_status_event*, void*);
    std::uint8_t sm_io_cap, sm_our_key_dist, sm_their_key_dist;
    unsigned sm_bonding, sm_mitm, sm_sc;
};
inline ble_hs_cfg_t ble_hs_cfg{};

struct ble_npl_event;
using ble_npl_event_fn = void(ble_npl_event*);
struct ble_npl_event {
    ble_npl_event_fn* fn;
    bool queued;
};
struct ble_npl_eventq {};
struct ble_npl_callout {
    ble_npl_event ev;
    bool ready, armed;
    std::uint32_t due;
};

struct ble_gap_upd_params {
    std::uint16_t itvl_min, itvl_max, latency, supervision_timeout, min_ce_len, max_ce_len;
};
inline constexpr std::uint8_t BLE_GAP_LE_PHY_2M_MASK = 2;
inline int ble_gap_set_prefered_le_phy(std::uint16_t, std::uint8_t, std::uint8_t, std::uint16_t) {
    return 0;
}
inline int ble_gap_set_data_len(std::uint16_t, std::uint16_t, std::uint16_t) {
    return 0;
}
inline int ble_gap_update_params(std::uint16_t, const ble_gap_upd_params*) {
    return 0;
}

namespace ble_stub {
enum class Proc { mtu, service, chars, read, write };
struct Pending {  // a GATT client procedure the other device has not answered yet
    Proc kind{};
    std::uint16_t conn{}, attr{};
    std::vector<std::uint8_t> bytes;
    void* fn{};
    bool long_write{};
};
struct Link {
    ble_gap_conn_desc desc{};
    bool terminating{};
};
struct World {
    // Radio and host state.
    bool once_each{};     // the controller tells of an address once only
    std::uint32_t now{};  // ticks = milliseconds
    bool adv{}, scan{}, connecting{};
    ble_addr_t target{};
    std::uint8_t adv_flags{};
    bool adv_marker{};
    std::string adv_name;
    std::map<std::uint16_t, Link> links;
    std::deque<Pending> pending;
    std::vector<ble_npl_event*> events;
    std::vector<ble_npl_callout*> callouts;
    std::set<std::string> bonds;
    std::vector<std::uint16_t> terminated, secured;
    std::vector<std::pair<std::uint16_t, bool>> answers;  // numeric comparison
    const ble_gatt_svc_def* services{};
    ble_gap_event_fn* gap{};
    unsigned inits{}, deinits{};
    // Failures the test can ask for.
    int init_rc{}, stop_rc{}, svcs_rc{}, connect_rc{}, security_rc{}, gattc_rc{}, addr_rc{};
    bool no_mbuf{}, mtu_already{};
};
inline World world;
inline std::string key(const ble_addr_t& a) {
    return std::string(1, static_cast<char>(a.type)) +
           std::string(reinterpret_cast<const char*>(a.val), 6);
}
}  // namespace ble_stub

// ---- port and timers ----------------------------------------------------------
inline int nimble_port_init() {
    ++ble_stub::world.inits;
    return ble_stub::world.init_rc;
}
inline int nimble_port_deinit() {
    ++ble_stub::world.deinits;
    return 0;
}
inline int nimble_port_stop() {
    return ble_stub::world.stop_rc;
}
inline void nimble_port_run() {}
inline void nimble_port_freertos_init(void (*)(void*)) {}
inline void nimble_port_freertos_deinit() {}
inline ble_npl_eventq* nimble_port_get_dflt_eventq() {
    static ble_npl_eventq q;
    return &q;
}
inline void ble_npl_event_init(ble_npl_event* e, ble_npl_event_fn* fn, void*) {
    *e = {fn, false};
}
inline void ble_npl_event_deinit(ble_npl_event* e) {
    auto& v = ble_stub::world.events;
    v.erase(std::remove(v.begin(), v.end(), e), v.end());
    *e = {};
}
inline void ble_npl_eventq_put(ble_npl_eventq*, ble_npl_event* e) {
    if (e->queued) return;
    e->queued = true;
    ble_stub::world.events.push_back(e);
}
inline int ble_npl_callout_init(ble_npl_callout* c, ble_npl_eventq*, ble_npl_event_fn* fn, void*) {
    *c = {{fn, false}, true, false, 0};
    ble_stub::world.callouts.push_back(c);
    return 0;
}
inline void ble_npl_callout_deinit(ble_npl_callout* c) {
    auto& v = ble_stub::world.callouts;
    v.erase(std::remove(v.begin(), v.end(), c), v.end());
    *c = {};
}
inline int ble_npl_callout_reset(ble_npl_callout* c, std::uint32_t ticks) {
    c->armed = true;
    c->due = ble_stub::world.now + ticks;
    return 0;
}
inline void ble_npl_callout_stop(ble_npl_callout* c) {
    c->armed = false;
}
inline bool ble_npl_callout_is_active(ble_npl_callout* c) {
    return c->armed;
}
inline std::uint32_t ble_npl_time_ticks_to_ms32(std::uint32_t ticks) {
    return ticks;
}
inline std::uint32_t ble_npl_time_get() {
    return ble_stub::world.now;
}
inline std::uint32_t ble_npl_time_ms_to_ticks32(std::uint32_t ms) {
    return ms;
}

// ---- GAP ------------------------------------------------------------------------
inline int ble_gap_adv_active() {
    return ble_stub::world.adv;
}
inline int ble_gap_adv_stop() {
    ble_stub::world.adv = false;
    return 0;
}
inline int ble_gap_adv_set_fields(const ble_hs_adv_fields* f) {
    ble_stub::world.adv_flags = f->flags;
    ble_stub::world.adv_marker = f->num_uuids128 == 1;
    return 0;
}
inline int ble_gap_adv_rsp_set_fields(const ble_hs_adv_fields* f) {
    ble_stub::world.adv_name.assign(reinterpret_cast<const char*>(f->name), f->name_len);
    return 0;
}
inline int ble_gap_adv_start(std::uint8_t, const ble_addr_t*, std::int32_t,
                             const ble_gap_adv_params*, ble_gap_event_fn* fn, void*) {
    ble_stub::world.adv = true;
    ble_stub::world.gap = fn;
    return 0;
}
inline int ble_gap_disc_active() {
    return ble_stub::world.scan;
}
inline int ble_gap_disc(std::uint8_t, std::int32_t, const ble_gap_disc_params* how,
                        ble_gap_event_fn* fn, void*) {
    ble_stub::world.scan = true;
    ble_stub::world.once_each = how->filter_duplicates;
    ble_stub::world.gap = fn;
    return 0;
}
inline int ble_gap_disc_cancel() {
    ble_stub::world.scan = false;
    return 0;
}
inline int ble_gap_connect(std::uint8_t, const ble_addr_t* peer, std::int32_t, const void*,
                           ble_gap_event_fn* fn, void*) {
    auto& w = ble_stub::world;
    if (w.connect_rc) return w.connect_rc;
    if (w.connecting) return BLE_HS_EALREADY;
    w.connecting = true;
    w.target = *peer;
    w.gap = fn;
    return 0;
}
inline int ble_gap_conn_cancel() {
    return ble_stub::world.connecting ? 0 : BLE_HS_EALREADY;
}
inline int ble_gap_conn_find(std::uint16_t h, ble_gap_conn_desc* out) {
    const auto it = ble_stub::world.links.find(h);
    if (it == ble_stub::world.links.end()) return BLE_HS_ENOTCONN;
    if (out) *out = it->second.desc;
    return 0;
}
inline int ble_gap_security_initiate(std::uint16_t h) {
    ble_stub::world.secured.push_back(h);
    return ble_stub::world.security_rc;
}
inline int ble_gap_terminate(std::uint16_t h, std::uint8_t) {
    const auto it = ble_stub::world.links.find(h);
    if (it == ble_stub::world.links.end()) return BLE_HS_ENOTCONN;
    ble_stub::world.terminated.push_back(h);
    it->second.terminating = true;
    return 0;
}
inline int ble_store_util_delete_peer(const ble_addr_t* a) {
    ble_stub::world.bonds.erase(ble_stub::key(*a));
    return 0;
}
inline int ble_gap_unpair(const ble_addr_t* a) {
    return ble_store_util_delete_peer(a);
}
inline int ble_store_util_status_rr(ble_store_status_event*, void*) {
    return 0;
}
inline int ble_sm_inject_io(std::uint16_t h, ble_sm_io* io) {
    ble_stub::world.answers.emplace_back(h, io->numcmp_accept != 0);
    return 0;
}

// ---- host helpers -----------------------------------------------------------------
inline int ble_hs_util_ensure_addr(int) {
    return ble_stub::world.addr_rc;
}
inline int ble_hs_id_infer_auto(int, std::uint8_t* type) {
    *type = 0;
    return 0;
}
inline int ble_hs_id_copy_addr(std::uint8_t, std::uint8_t* out, int*) {
    const std::uint8_t a[6] = {1, 2, 3, 4, 5, 6};
    std::memcpy(out, a, 6);
    return 0;
}
inline int ble_uuid_cmp(const ble_uuid_t* a, const ble_uuid_t* b) {
    return std::memcmp(reinterpret_cast<const ble_uuid128_t*>(a)->value,
                       reinterpret_cast<const ble_uuid128_t*>(b)->value, 16);
}
// Advertising data: length, type, value. Flags 0x01, 128-bit UUIDs 0x06/0x07,
// names 0x08/0x09. Overlong fields are refused, as in the real parser.
inline int ble_hs_adv_parse_fields(ble_hs_adv_fields* f, const std::uint8_t* d, std::uint8_t n) {
    static ble_uuid128_t uuids[2];
    *f = {};
    for (std::size_t i = 0; i < n;) {
        const std::size_t len = d[i];
        if (!len || i + 1 + len > n) return BLE_HS_ENOMEM;
        const auto type = d[i + 1];
        const auto* v = d + i + 2;
        if ((type == 0x06 || type == 0x07) && (len - 1) % 16 == 0 && len - 1 <= 32) {
            for (std::size_t k = 0; k < (len - 1) / 16; ++k)
                std::memcpy(uuids[k].value, v + 16 * k, 16);
            f->uuids128 = uuids;
            f->num_uuids128 = static_cast<std::uint8_t>((len - 1) / 16);
        } else if (type == 0x08 || type == 0x09) {
            f->name = v;
            f->name_len = static_cast<std::uint8_t>(len - 1);
        }
        i += 1 + len;
    }
    return 0;
}
inline os_mbuf* ble_hs_mbuf_from_flat(const void* d, std::uint16_t n) {
    static os_mbuf om;
    if (ble_stub::world.no_mbuf) return nullptr;
    const auto* p = static_cast<const std::uint8_t*>(d);
    om.bytes.assign(p, p + n);
    return &om;
}
inline int ble_hs_mbuf_to_flat(const os_mbuf* om, void* out, std::uint16_t cap,
                               std::uint16_t* len) {
    const auto n = std::min<std::size_t>(cap, om->bytes.size());
    if (n) std::memcpy(out, om->bytes.data(), n);
    if (len) *len = static_cast<std::uint16_t>(n);
    return om->bytes.size() > cap ? BLE_HS_ENOMEM : 0;
}
inline int os_mbuf_append(os_mbuf* om, const void* d, std::uint16_t n) {
    const auto* p = static_cast<const std::uint8_t*>(d);
    om->bytes.insert(om->bytes.end(), p, p + n);
    return 0;
}

inline int os_mempool_init(os_mempool* p, std::uint16_t blocks, std::uint32_t size, void* memory,
                           char*) {
    *p = {blocks, size};
    return memory ? 0 : 1;
}
inline int os_mbuf_pool_init(os_mbuf_pool* p, os_mempool*, std::uint16_t size, std::uint16_t n) {
    *p = {n, n, size};
    return 0;
}
inline os_mbuf* os_mbuf_get_pkthdr(os_mbuf_pool* p, std::uint8_t) {
    if (!p->free || ble_stub::world.no_mbuf) return nullptr;
    --p->free;
    auto* om = new os_mbuf;
    om->pool = p;
    return om;
}
inline int os_mbuf_free_chain(os_mbuf* om) {
    if (!om || !om->pool) return 0;
    ++om->pool->free;
    delete om;
    return 0;
}
inline int os_mbuf_copydata(const os_mbuf* om, int at, int n, void* out) {
    if (at < 0 || n < 0 || static_cast<std::size_t>(at + n) > om->bytes.size()) return -1;
    std::memcpy(out, om->bytes.data() + at, static_cast<std::size_t>(n));
    return 0;
}

// ---- channels with credits (v0.1.258) ------------------------------------------------
// The rules the adapter has to live with, as in NimBLE's ble_l2cap_coc.c: one
// packet at a time each way; a packet that the other side has no buffer for is
// taken all the same and `stalled`; one that arrives here with no buffer ready
// would end the channel, so the test's other device looks at `rx` first.
struct ble_l2cap_event;
using ble_l2cap_event_fn = int(ble_l2cap_event*, void*);
struct ble_l2cap_chan {
    std::uint16_t conn{};
    ble_l2cap_event_fn* cb{};
    bool connecting{}, open{}, closing{}, stalled{};
    os_mbuf* rx{};       // waits for a packet
    os_mbuf* tx{};       // on its way while stalled
    unsigned granted{};  // packets the other side has buffers for
    std::deque<std::vector<std::uint8_t>> sent;
};
inline constexpr int BLE_L2CAP_EVENT_COC_CONNECTED = 0, BLE_L2CAP_EVENT_COC_DISCONNECTED = 1,
                     BLE_L2CAP_EVENT_COC_ACCEPT = 2, BLE_L2CAP_EVENT_COC_DATA_RECEIVED = 3,
                     BLE_L2CAP_EVENT_COC_TX_UNSTALLED = 4;
struct ble_l2cap_event {
    int type;
    struct {
        int status;
        std::uint16_t conn_handle;
        ble_l2cap_chan* chan;
    } connect;
    struct {
        std::uint16_t conn_handle;
        ble_l2cap_chan* chan;
    } disconnect;
    struct {
        std::uint16_t conn_handle, peer_sdu_size;
        ble_l2cap_chan* chan;
    } accept;
    struct {
        std::uint16_t conn_handle;
        ble_l2cap_chan* chan;
        os_mbuf* sdu_rx;
    } receive;
    struct {
        std::uint16_t conn_handle;
        ble_l2cap_chan* chan;
        int status;
    } tx_unstalled;
};
namespace ble_stub {
inline ble_l2cap_chan channel;  // there is one at most
inline ble_l2cap_event_fn* server{};
inline int send_rc{}, channel_rc{};
}  // namespace ble_stub
inline int ble_l2cap_create_server(std::uint16_t, std::uint16_t, ble_l2cap_event_fn* cb, void*) {
    ble_stub::server = cb;
    return 0;
}
inline int ble_l2cap_connect(std::uint16_t h, std::uint16_t, std::uint16_t, os_mbuf* rx,
                             ble_l2cap_event_fn* cb, void*) {
    auto& c = ble_stub::channel;
    if (ble_stub::channel_rc) return ble_stub::channel_rc;
    if (!ble_stub::world.links.count(h)) return BLE_HS_ENOTCONN;
    if (c.open || c.connecting) return BLE_HS_ENOMEM;
    c = {};
    c.conn = h;
    c.cb = cb;
    c.connecting = true;
    c.rx = rx;
    return 0;
}
inline int ble_l2cap_recv_ready(ble_l2cap_chan* c, os_mbuf* rx) {
    if (c->rx) return BLE_HS_EBUSY;
    c->rx = rx;
    return 0;
}
inline int ble_l2cap_disconnect(ble_l2cap_chan* c) {
    if (!c->open) return BLE_HS_ENOTCONN;
    c->closing = true;
    return 0;
}
inline int ble_l2cap_send(ble_l2cap_chan* c, os_mbuf* om) {
    if (ble_stub::send_rc) {
        const int rc = ble_stub::send_rc;
        ble_stub::send_rc = 0;
        if (rc != BLE_HS_EBUSY && rc != BLE_HS_EBADDATA) os_mbuf_free_chain(om);
        return rc;
    }
    if (c->tx) return BLE_HS_EBUSY;
    if (!c->granted) {
        c->tx = om;
        c->stalled = true;
        return BLE_HS_ESTALLED;
    }
    --c->granted;
    c->sent.push_back(om->bytes);
    os_mbuf_free_chain(om);
    return 0;
}

// ---- GATT -------------------------------------------------------------------------
namespace ble_stub {
inline int queue(Pending p) {
    if (world.gattc_rc) return world.gattc_rc;
    if (!world.links.count(p.conn)) return BLE_HS_ENOTCONN;
    world.pending.push_back(std::move(p));
    return 0;
}
}  // namespace ble_stub
inline int ble_gattc_exchange_mtu(std::uint16_t h, ble_gatt_mtu_fn* fn, void*) {
    if (ble_stub::world.mtu_already) return BLE_HS_EALREADY;
    return ble_stub::queue({ble_stub::Proc::mtu, h, 0, {}, reinterpret_cast<void*>(fn), false});
}
inline int ble_gattc_disc_svc_by_uuid(std::uint16_t h, const ble_uuid_t*, ble_gatt_disc_svc_fn* fn,
                                      void*) {
    return ble_stub::queue({ble_stub::Proc::service, h, 0, {}, reinterpret_cast<void*>(fn), false});
}
inline int ble_gattc_disc_all_chrs(std::uint16_t h, std::uint16_t start, std::uint16_t,
                                   ble_gatt_chr_fn* fn, void*) {
    return ble_stub::queue(
        {ble_stub::Proc::chars, h, start, {}, reinterpret_cast<void*>(fn), false});
}
inline int ble_gattc_read_long(std::uint16_t h, std::uint16_t attr, std::uint16_t,
                               ble_gatt_attr_fn* fn, void*) {
    return ble_stub::queue({ble_stub::Proc::read, h, attr, {}, reinterpret_cast<void*>(fn), false});
}
inline int ble_gattc_write_flat(std::uint16_t h, std::uint16_t attr, const void* d, std::uint16_t n,
                                ble_gatt_attr_fn* fn, void*) {
    const auto* p = static_cast<const std::uint8_t*>(d);
    return ble_stub::queue(
        {ble_stub::Proc::write, h, attr, {p, p + n}, reinterpret_cast<void*>(fn), false});
}
inline int ble_gattc_write_long(std::uint16_t h, std::uint16_t attr, std::uint16_t, os_mbuf* om,
                                ble_gatt_attr_fn* fn, void*) {
    return ble_stub::queue(
        {ble_stub::Proc::write, h, attr, om->bytes, reinterpret_cast<void*>(fn), true});
}
inline int ble_gatts_count_cfg(const ble_gatt_svc_def*) {
    return ble_stub::world.svcs_rc;
}
inline int ble_gatts_add_svcs(const ble_gatt_svc_def* s) {
    ble_stub::world.services = s;
    return ble_stub::world.svcs_rc;
}
inline int ble_att_set_preferred_mtu(std::uint16_t) {
    return 0;
}
inline void ble_svc_gap_init() {}
inline void ble_svc_gatt_init() {}
inline int ble_svc_gap_device_name_set(const char*) {
    return 0;
}
