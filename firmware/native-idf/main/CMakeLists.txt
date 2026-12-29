set(FW "${CMAKE_CURRENT_LIST_DIR}/../..")
idf_component_register(SRCS "main.cpp" "idf_sealed_probe.cpp" "idf_bluetooth.cpp" "idf_maps.cpp" "${FW}/boards/lilygo/tlora-pager-lr1121/storage/sealed_workspace.cpp" "${FW}/core/src/messaging.cpp" "${FW}/core/src/inbox.cpp" "${FW}/core/src/wire_frame.cpp"
    INCLUDE_DIRS "${FW}/core/include" "${FW}/boards/lilygo/tlora-pager-lr1121"
    REQUIRES freertos log esp_timer esp_common esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_spi esp_driver_ledc esp_driver_sdspi esp_driver_uart hal sdmmc fatfs mbedtls nvs_flash esp_hw_support bootloader_support app_update esp_app_format esp_partition bt esp_wifi esp_netif esp_event esp-tls lwip)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror -Werror=date-time -fstack-usage)
# The chip reaches constants up to 256 KB back. One object with the whole app is
# larger than that (v0.1.258), so each function has its constants beside it.
target_compile_options(${COMPONENT_LIB} PRIVATE -mtext-section-literals)
# Drawing streets and unpacking their data (v0.1.259): faster by a third.
set_source_files_properties("idf_maps.cpp" PROPERTIES COMPILE_OPTIONS "-O2")
# Native target now selects the real stock Pager UI application. The host
# diagnostic entry remains separately tested and cannot identify as a runtime.
if(CONFIG_SPIRAM_MODE_OCT)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MESHABLE_NATIVE_TDECK_PLUS=1)
else()
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MESHABLE_NATIVE_CRYPTO_PROBE=1 MESHABLE_NATIVE_STOCK_PAGER=1)
endif()
