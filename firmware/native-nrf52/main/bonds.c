// Bluetooth pairings kept over a restart (v0.1.264), in the same records as the
// identity. NimBLE has them in tables; each table is one record.
#include <string.h>
#include "host/ble_hs.h"
#include "nvs.h"
#include "store/config/ble_store_config.h"
#include "../src/ble_store_config_priv.h"

// Without our header around NimBLE's queues its task can lock itself out for good.
_Static_assert(MESHABLE_EVENT_PLACES > NIMBLE_EVT_QUEUE_SIZE, "shim/nimble was not used");

static int keep(const char* name, const void* table, size_t n) {
    nvs_handle_t h;
    if (nvs_open("bonds", NVS_READWRITE, &h) != ESP_OK) return BLE_HS_ESTORE_FAIL;
    const int rc = n ? nvs_set_blob(h, name, table, n) : nvs_erase_key(h, name);
    nvs_close(h);
    return rc == ESP_OK || (!n && rc == ESP_ERR_NVS_NOT_FOUND) ? 0 : BLE_HS_ESTORE_FAIL;
}
// How many whole entries there are. A table of another firmware is left out.
static int known(const char* name, void* table, size_t room, size_t one) {
    nvs_handle_t h;
    size_t n = room;
    if (nvs_open("bonds", NVS_READONLY, &h) != ESP_OK) return 0;
    const int rc = nvs_get_blob(h, name, table, &n);
    nvs_close(h);
    if (rc == ESP_OK && n % one == 0) return (int)(n / one);
    memset(table, 0, room);
    return 0;
}

int ble_store_config_persist_our_secs(void) {
    return keep("ours", ble_store_config_our_secs,
                (size_t)ble_store_config_num_our_secs * sizeof ble_store_config_our_secs[0]);
}
int ble_store_config_persist_peer_secs(void) {
    return keep("theirs", ble_store_config_peer_secs,
                (size_t)ble_store_config_num_peer_secs * sizeof ble_store_config_peer_secs[0]);
}
void ble_store_config_conf_init(void) {
    ble_store_config_num_our_secs =
        known("ours", ble_store_config_our_secs, sizeof ble_store_config_our_secs,
              sizeof ble_store_config_our_secs[0]);
    ble_store_config_num_peer_secs =
        known("theirs", ble_store_config_peer_secs, sizeof ble_store_config_peer_secs,
              sizeof ble_store_config_peer_secs[0]);
}
// Nothing of ours subscribes to anything, and addresses do not change.
int ble_store_config_persist_cccds(void) { return 0; }
int ble_store_config_persist_csfcs(void) { return 0; }
int ble_store_config_persist_rpa_recs(void) { return 0; }
int ble_store_config_persist_local_irk(void) { return 0; }
