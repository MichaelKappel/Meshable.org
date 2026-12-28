set(FW "${CMAKE_CURRENT_LIST_DIR}/../../../firmware")
idf_component_register(SRCS "main.cpp"
    INCLUDE_DIRS "${FW}/core/include" "${FW}/native-idf/main" "${FW}/boards/lilygo/tlora-pager-lr1121" "${FW}/tests"
    REQUIRES freertos log esp_timer nvs_flash esp_hw_support esp_partition app_update esp_app_format spi_flash esp_rom esp_driver_gpio hal)
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++17 -Wall -Wextra -Werror)
