// How NimBLE is built for the tracker (v0.1.264), before its own defaults. What
// counts for others is as on the Pager (native-idf/sdkconfig.defaults): paired
// with a compared code and new keys only, one stream for files.
#pragma once
#define MYNEWT_VAL_BLE_MAX_CONNECTIONS 2
#define MYNEWT_VAL_BLE_STORE_MAX_BONDS 6
#define MYNEWT_VAL_BLE_STORE_MAX_CCCDS 4
#define MYNEWT_VAL_BLE_SM_SC 1
#define MYNEWT_VAL_BLE_SM_LEGACY 0
#define MYNEWT_VAL_BLE_ATT_PREFERRED_MTU 247
#define MYNEWT_VAL_BLE_EXT_ADV 0
#define MYNEWT_VAL_BLE_L2CAP_COC_MAX_NUM 1
#define MYNEWT_VAL_BLE_STORE_CONFIG_PERSIST 1
#define MYNEWT_VAL_BLE_LL_CFG_FEAT_LE_CODED_PHY 0
#define MYNEWT_VAL_BLE_LL_TX_PWR_DBM 4
#define MYNEWT_VAL_BLE_LL_MAX_PKT_SIZE 251
// One piece of a file fits one buffer with all its heads, also one of the 248 bytes
// that the Pager and the T-Deck take: otherwise a packet of 2 KB used them all up.
#define MYNEWT_VAL_MSYS_1_BLOCK_COUNT 20
#define MYNEWT_VAL_MSYS_1_BLOCK_SIZE 320
#define MYNEWT_VAL_BLE_L2CAP_COC_MPS 240
#define MYNEWT_VAL_NIMBLE_HOST_TASK_STACK_SIZE 5120
#define MYNEWT_VAL_NIMBLE_CONTROLLER_TASK_STACK_SIZE 2400
#define MYNEWT_VAL_BLE_HS_LOG_LVL 3
#define MYNEWT_VAL_BLE_TRANSPORT_EVT_COUNT 16
#define MYNEWT_VAL_BLE_TRANSPORT_EVT_DISCARDABLE_COUNT 8
// Its address is the one the chip was made with, not a new one at each start.
#define MYNEWT_VAL_BLE_HCI_VS 1
#define MYNEWT_VAL_BLE_LL_HCI_VS 1
