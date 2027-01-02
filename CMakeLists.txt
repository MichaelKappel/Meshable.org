cmake_minimum_required(VERSION 3.20)
project(Meshable VERSION 0.1.269 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(MESHABLE_TEST_REAL_MBEDTLS "Opt-in real host Mbed TLS 3.6+ provider integration (not target proof)" OFF)
if(MESHABLE_TEST_REAL_MBEDTLS AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "Real host Mbed TLS integration requires Linux")
endif()
# Explicit host test profiles; never applied to separate embedded projects.
set(MESHABLE_TEST_PROFILE "release" CACHE STRING "Host test profile")
set_property(CACHE MESHABLE_TEST_PROFILE PROPERTY STRINGS release ubsan asan coverage)
if(NOT MESHABLE_TEST_PROFILE MATCHES "^(release|ubsan|asan|coverage)$")
  message(FATAL_ERROR "Unknown MESHABLE_TEST_PROFILE")
endif()
if(NOT MESHABLE_TEST_PROFILE STREQUAL "release")
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    message(FATAL_ERROR "Instrumented profiles require Linux GCC or Clang")
  endif()
  # v0.1.243: library assertions too (empty optionals, array and string_view
  # bounds), which neither sanitizer sees inside one object.
  if(MESHABLE_TEST_PROFILE MATCHES "^(ubsan|asan)$")
    add_compile_definitions(_GLIBCXX_ASSERTIONS)
    # Checked code at -O3 took twice as long to compile and found nothing more;
    # the release and clang profiles run the same tests at -O3.
    add_compile_options(-O1)
  endif()
  if(MESHABLE_TEST_PROFILE STREQUAL "ubsan")
    add_compile_options(-fsanitize=undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=undefined -fno-sanitize-recover=all)
  elseif(MESHABLE_TEST_PROFILE STREQUAL "asan")
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -fno-pie)
    add_link_options(-fsanitize=address -no-pie)
    # GCC 13 at -O3 calls an inline function here that it then does not emit
    # (undefined reference to CoreNode::KxJob::run at link time, v0.1.246).
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      add_compile_options(-fno-devirtualize-speculatively)
    endif()
  elseif(MESHABLE_TEST_PROFILE STREQUAL "coverage")
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      message(FATAL_ERROR "Coverage profile requires GCC and matching gcov")
    endif()
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
  endif()
endif()
# One warning policy for every host target. Per-target flags below are kept
# for history but are now redundant; new targets need nothing extra.
if(MSVC)
  add_compile_options(/W4 /WX)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()
# GCC's UBSan adds null checks before calls, and with optimization this warning
# then reports the null branch it added itself ("null destination pointer").
# The release and asan profiles still enforce it on the same code.
if(MESHABLE_TEST_PROFILE STREQUAL "ubsan" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options(-Wno-format-truncation)
endif()
add_library(dualmesh_core firmware/core/src/messaging.cpp firmware/core/src/inbox.cpp firmware/core/src/wire_frame.cpp)
target_include_directories(dualmesh_core PUBLIC firmware/core/include)
add_executable(dualmesh_simulator simulator/main.cpp)
target_link_libraries(dualmesh_simulator PRIVATE dualmesh_core)
add_executable(meshable_pager_simulator simulator/pager.cpp)
target_include_directories(meshable_pager_simulator PRIVATE firmware/boards/lilygo/tlora-pager-lr1121)
find_package(Threads REQUIRED)
target_link_libraries(meshable_pager_simulator PRIVATE dualmesh_core Threads::Threads)
# One host test (v0.1.238): an executable from SOURCES and a CTest case named
# NAME that runs it. INCLUDES, LIBS and DEFINITIONS are private to the test;
# WARNINGS adds warnings beyond the project policy above (GCC and Clang only).
# A test that needs arguments, properties or more cases adds them after.
function(meshable_add_test name target)
  cmake_parse_arguments(T "" "" "SOURCES;INCLUDES;LIBS;DEFINITIONS;WARNINGS" ${ARGN})
  add_executable(${target} ${T_SOURCES})
  target_include_directories(${target} PRIVATE firmware/core/include)
  if(T_INCLUDES)
    target_include_directories(${target} PRIVATE ${T_INCLUDES})
  endif()
  if(T_LIBS)
    target_link_libraries(${target} PRIVATE ${T_LIBS})
  endif()
  if(T_DEFINITIONS)
    target_compile_definitions(${target} PRIVATE ${T_DEFINITIONS})
  endif()
  if(T_WARNINGS AND NOT MSVC)
    target_compile_options(${target} PRIVATE ${T_WARNINGS})
  endif()
  add_test(NAME ${name} COMMAND ${target})
endfunction()
include(CTest)
if(MESHABLE_TEST_REAL_MBEDTLS AND NOT BUILD_TESTING)
  message(FATAL_ERROR "Real host Mbed TLS integration requires BUILD_TESTING")
endif()
if(BUILD_TESTING)
  meshable_add_test(archive_browser_contract test_archive_browser
    SOURCES firmware/tests/test_archive_browser.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  meshable_add_test(storage_worker_integration test_storage_worker
    SOURCES firmware/tests/test_storage_worker.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  meshable_add_test(storage_revalidation_integration test_storage_revalidation
    SOURCES firmware/tests/test_storage_revalidation.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    meshable_add_test(archive_task_integration test_archive_task
      SOURCES firmware/tests/test_archive_task.cpp
      INCLUDES simulator firmware/boards/lilygo/tlora-pager-lr1121
      LIBS dualmesh_core Threads::Threads)
    add_test(NAME archive_seal_task_integration COMMAND test_archive_task --seal)
    set_tests_properties(archive_task_integration archive_seal_task_integration PROPERTIES TIMEOUT 20)
    meshable_add_test(archive_shelf_integration test_archive_shelf
      SOURCES firmware/tests/test_archive_shelf.cpp
      INCLUDES simulator firmware/boards/lilygo/tlora-pager-lr1121
      LIBS dualmesh_core)
    meshable_add_test(storage_task_handoff_integration test_storage_task
      SOURCES firmware/tests/test_storage_task.cpp
      INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
      LIBS dualmesh_core Threads::Threads)
    set_tests_properties(storage_task_handoff_integration PROPERTIES TIMEOUT 20)
    # Threads and sockets of this computer instead of the SDK's (v0.1.258).
    meshable_add_test(idf_wifi_threads test_idf_wifi
      SOURCES firmware/tests/test_idf_wifi.cpp
      INCLUDES firmware/tests/wifi_stub  firmware/tests
      LIBS Threads::Threads)
    set_tests_properties(idf_wifi_threads PROPERTIES TIMEOUT 120)
    add_executable(test_continent firmware/tests/test_continent.cpp)
    target_include_directories(test_continent PRIVATE firmware/core/include firmware/tests)
    target_compile_options(test_continent PRIVATE -Wall -Wextra -Wpedantic -Werror -Wshadow)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
      add_test(NAME maps_from_the_website COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_maps_site.py
               --fetch $<TARGET_FILE:test_idf_wifi> --view $<TARGET_FILE:test_continent>)
      set_tests_properties(maps_from_the_website PROPERTIES TIMEOUT 300)
    endif()
  endif()
  meshable_add_test(messaging_contract test_messaging
    SOURCES firmware/tests/test_messaging.cpp
    LIBS dualmesh_core)
  meshable_add_test(inbox_contract test_inbox SOURCES firmware/tests/test_inbox.cpp LIBS dualmesh_core)
  meshable_add_test(bringup_host_contract test_bringup
    SOURCES firmware/tests/test_bringup.cpp
    INCLUDES firmware/tests/arduino_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core
    DEFINITIONS MESHABLE_EXPECTED_VERSION="${PROJECT_VERSION}" CONFIG_IDF_TARGET_ESP32S3=1 ARDUINO_USB_CDC_ON_BOOT=1 ARDUINO_T_LORA_PAGER=1 ARDUINO_LILYGO_LORA_LR1121=1)
  meshable_add_test(charger_probe_host_contract test_charger_probe
    SOURCES firmware/tests/test_charger_probe.cpp)
  meshable_add_test(fuel_gauge_host_contract test_fuel_gauge SOURCES firmware/tests/test_fuel_gauge.cpp)
  meshable_add_test(power_policy_contract test_power_policy
    SOURCES firmware/tests/test_power_policy.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121 firmware/tests
    WARNINGS -Wshadow -Wconversion)
  # Contacts: card/message/storage codecs, radio settings, chat log, two
  # simulated devices over Bluetooth, the Meshtastic core (AES, frequencies,
  # frames, simulated LoRa nodes) and join links/NFC tags end to end.
  foreach(contacts_test test_base test_contacts test_contacts_app test_ui test_meshtastic test_contacts_join test_pki_crypto test_meshcore test_sound test_invitations test_mesh_relay test_core_relay test_passing_on test_qr test_trace test_show_way
                      test_private_channels test_radio_trouble test_one_person test_kept_chats test_clock test_message_times test_device_check test_places test_meeting test_map test_streets test_street_loader test_share test_mover test_missing_maps test_way test_way_file test_way_home test_paths test_tracker test_tracker_owed test_ask_for_map test_upgrade test_long_run)
    add_executable(${contacts_test} firmware/tests/${contacts_test}.cpp)
    target_include_directories(${contacts_test} PRIVATE firmware/core/include firmware/tests)
    target_compile_definitions(${contacts_test} PRIVATE MESHABLE_PROJECT_VERSION="${PROJECT_VERSION}")
    if(MSVC)
      target_compile_options(${contacts_test} PRIVATE /W4 /WX)
    else()
      target_compile_options(${contacts_test} PRIVATE -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion)
    endif()
  endforeach()
  target_compile_definitions(test_tracker PRIVATE MESHABLE_ONE_LANE=1)  # as in tools/build_tracker.py
  target_compile_definitions(test_tracker_owed PRIVATE MESHABLE_ONE_LANE=1)
  add_test(NAME contacts_contract COMMAND test_contacts)
  add_test(NAME contacts_app_two_device COMMAND test_contacts_app)
  add_test(NAME meshtastic_core COMMAND test_meshtastic)
  add_test(NAME contacts_join_lora COMMAND test_contacts_join)
  # SHA-256, X25519 and AES-CCM for Meshtastic PKI direct messages (v0.1.231).
  add_test(NAME pki_crypto COMMAND test_pki_crypto)
  # MeshCore (v0.1.232): Ed25519 against RFC 8032 and MeshCore's own orlp
  # library, golden packets, and simulated companions through a repeater.
  add_test(NAME meshcore_core COMMAND test_meshcore)
  # Sounds (v0.1.246): chimes, player and sound chip steps.
  add_test(NAME sound_contract COMMAND test_sound)
  # Private networks, invitations and proven deliveries (v0.1.247).
  add_test(NAME invitation_contract COMMAND test_invitations)
  # Passing messages on, on a channel with airtime and collisions (v0.1.248).
  add_test(NAME base_contract COMMAND test_base)
  add_test(NAME mesh_relay_contract COMMAND test_mesh_relay)
  add_test(NAME core_relay_contract COMMAND test_core_relay)
  add_test(NAME passing_on_devices COMMAND test_passing_on)
  add_test(NAME qr_codes COMMAND test_qr)
  add_test(NAME trace_route COMMAND test_trace)
  add_test(NAME show_way COMMAND test_show_way)
  add_test(NAME private_channels COMMAND test_private_channels)
  add_test(NAME radio_trouble COMMAND test_radio_trouble)
  # v0.1.251: doubles in the list, updates from older versions, hours of use.
  add_test(NAME one_person COMMAND test_one_person)
  add_test(NAME kept_chats COMMAND test_kept_chats)
  # The clock and message times (v0.1.253); the zones against the public
  # time zone database, where this machine has one.
  add_test(NAME clock_contract COMMAND test_clock)
  add_test(NAME message_times COMMAND test_message_times)
  # What works on a device, for its owner and for whoever helps (v0.1.254).
  add_test(NAME device_check COMMAND test_device_check)
  add_test(NAME places_and_sharing COMMAND test_places)
  add_test(NAME meeting_points_and_home COMMAND test_meeting)
  add_test(NAME maps_from_the_card COMMAND test_map)
  add_test(NAME streets_drawn_here COMMAND test_streets)
  add_test(NAME streets_fetched COMMAND test_street_loader)
  add_test(NAME maps_passed_on COMMAND test_share)
  add_test(NAME maps_on_their_way COMMAND test_mover)
  add_test(NAME missing_maps COMMAND test_missing_maps)
  add_test(NAME way_back COMMAND test_way)
  add_test(NAME way_on_card COMMAND test_way_file)
  add_test(NAME way_home COMMAND test_way_home)
  add_test(NAME shared_paths COMMAND test_paths)
  add_test(NAME tracker COMMAND test_tracker)
  add_test(NAME tracker_owed COMMAND test_tracker_owed)
  add_test(NAME ask_for_map COMMAND test_ask_for_map)
  add_test(NAME update_from_older COMMAND test_upgrade)
  add_test(NAME long_run COMMAND test_long_run)
  # Shared UI foundation: fonts, theme, renderer, layout, screenshot goldens.
  add_test(NAME ui_foundation COMMAND test_ui)
  # Screen gallery (v0.1.231): real app screens painted to PNG for both
  # devices with the shipped renderer; a design-review tool and a smoke test
  # that every scripted screen renders.
  add_executable(meshable_ui_gallery tools/ui_gallery/ui_gallery.cpp)
  target_link_libraries(meshable_ui_gallery PRIVATE dualmesh_core)
  target_compile_definitions(meshable_ui_gallery PRIVATE
    MESHABLE_CONTINENT="${CMAKE_CURRENT_SOURCE_DIR}/backend/continents/north-america.pmtiles")
  target_include_directories(meshable_ui_gallery PRIVATE firmware/core/include firmware/tests
                             firmware/boards/lilygo/tlora-pager-lr1121 tools/ui_gallery)
  if(MSVC)
    target_compile_options(meshable_ui_gallery PRIVATE /W4 /WX)
  else()
    target_compile_options(meshable_ui_gallery PRIVATE -Wall -Wextra -Wpedantic -Werror -Wshadow)
  endif()
  add_test(NAME ui_gallery_smoke COMMAND meshable_ui_gallery ${CMAKE_CURRENT_BINARY_DIR}/ui_gallery 1)
  # The bad-input search is built with every change, not only when it runs.
  if(NOT MSVC)
    add_executable(meshable_bad_input tools/fuzz/engine.cpp tools/fuzz/targets.cpp)
    target_include_directories(meshable_bad_input PRIVATE firmware/core/include firmware/tests)
    target_compile_options(meshable_bad_input PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME bad_input_builds COMMAND meshable_bad_input)
    set_tests_properties(bad_input_builds PROPERTIES PASS_REGULAR_EXPRESSION "meshcore-device")
  endif()
  # The website's device screenshots must match what the renderer draws.
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME ui_screens_published COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/ui_screens.py
             --gallery $<TARGET_FILE:meshable_ui_gallery> --check)
    add_test(NAME time_zones COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_zones.py
             $<TARGET_FILE:test_clock>)
  endif()
  meshable_add_test(power_monitor_host_contract test_power_monitor
    SOURCES firmware/tests/test_power_monitor.cpp)
  meshable_add_test(wire_power_host_contract test_wire_power
    SOURCES firmware/tests/test_wire_power.cpp
    INCLUDES firmware/tests/arduino_stub)
  meshable_add_test(pager_shell_host_contract test_pager_shell
    SOURCES firmware/tests/test_pager_shell.cpp
    LIBS dualmesh_core)
  meshable_add_test(energy_runtime_host_contract test_energy_runtime
    SOURCES firmware/tests/test_energy_runtime.cpp
    LIBS dualmesh_core)
  meshable_add_test(button_debounce_host_contract test_button_debounce
    SOURCES firmware/tests/test_button_debounce.cpp)
  meshable_add_test(quadrature_host_contract test_quadrature SOURCES firmware/tests/test_quadrature.cpp)
  meshable_add_test(pager_io_host_contract test_pager_io
    SOURCES firmware/tests/test_pager_io.cpp
    LIBS dualmesh_core)
  meshable_add_test(sd_settings_host_contract test_sd_settings
    SOURCES firmware/tests/test_sd_settings.cpp
    INCLUDES firmware/tests/arduino_stub
    LIBS dualmesh_core)
  meshable_add_test(workspace_host_contract test_workspace
    SOURCES firmware/tests/test_workspace.cpp
    INCLUDES firmware/tests/arduino_stub
    LIBS dualmesh_core)
  meshable_add_test(sd_initialize_host_contract test_sd_initialize
    SOURCES firmware/tests/test_sd_initialize.cpp)
  foreach(target test_sd_initialize test_workspace test_sd_settings test_wire_power test_pager_shell test_bringup test_energy_runtime test_pager_io test_quadrature test_button_debounce)
  endforeach()
endif()
if(BUILD_TESTING AND UNIX)
  meshable_add_test(native_idf_portable_contract test_native_probe
    SOURCES firmware/tests/test_native_probe.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  # Compile the exact native entry TU, with only SDK API-shape doubles.
  meshable_add_test(native_entry_stub_contract test_native_entry
    SOURCES firmware/tests/test_native_entry.cpp firmware/native-idf/main/main.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  add_test(NAME native_entry_invalid_clock_stub_contract COMMAND test_native_entry invalid-clock)
  add_test(NAME native_config_negative_stub_contract COMMAND ${CMAKE_COMMAND}
    -DCOMPILER=${CMAKE_CXX_COMPILER} -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/firmware/tests/check_native_config.cmake)
endif()
if(BUILD_TESTING)
  meshable_add_test(native_bus_media_host_contract test_native_bus_media
    SOURCES firmware/tests/test_native_bus_media.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_clock_stub_contract test_idf_clock
    SOURCES firmware/tests/test_idf_clock.cpp
    INCLUDES firmware/tests/idf_stub)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_board_review_stub_integration test_idf_board_review
    SOURCES firmware/tests/test_idf_board_review.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
  meshable_add_test(idf_power_stub_contract test_idf_power
    SOURCES firmware/tests/test_idf_power.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_spi_stub_contract test_idf_spi
    SOURCES firmware/tests/test_idf_spi.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_raw_sd_stub_contract test_idf_raw_sd
    SOURCES firmware/tests/test_idf_raw_sd.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_sd_session_stub_contract test_idf_sd_session
    SOURCES firmware/tests/test_idf_sd_session.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_offline_sd_board_stub_contract test_idf_offline_sd_board
    SOURCES firmware/tests/test_idf_offline_sd_board.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING)
  meshable_add_test(idf_sd_detect_stub_contract test_idf_sd_detect
    SOURCES firmware/tests/test_idf_sd_detect.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING)
  meshable_add_test(native_idf_prepared_sd_platform_stub_contract test_idf_prepared_sd_platform
    SOURCES firmware/tests/test_idf_prepared_sd_platform.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
endif()
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(test_idf_mounted_fat firmware/tests/test_idf_mounted_fat.cpp)
  target_include_directories(test_idf_mounted_fat PRIVATE firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
  target_link_libraries(test_idf_mounted_fat PRIVATE dualmesh_core Threads::Threads)
  target_link_options(test_idf_mounted_fat PRIVATE -Wl,--wrap=write -Wl,--wrap=fsync)
  add_test(NAME native_mounted_fat_stub_integration COMMAND test_idf_mounted_fat)
endif()
# GNU-compatible linker wrapping is host-only; no fault injector in target code.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_executable(test_vfs_faults firmware/tests/test_vfs_faults.cpp)
  target_include_directories(test_vfs_faults PRIVATE firmware/boards/lilygo/tlora-pager-lr1121)
  target_link_libraries(test_vfs_faults PRIVATE dualmesh_core)
  target_link_options(test_vfs_faults PRIVATE -Wl,--wrap=read -Wl,--wrap=write -Wl,--wrap=fsync -Wl,--wrap=close)
  add_test(NAME mounted_vfs_fault_injection COMMAND test_vfs_faults)
endif()
if(BUILD_TESTING AND UNIX)
  meshable_add_test(idf_keyboard_stub_contract test_idf_keyboard
    SOURCES firmware/tests/test_idf_keyboard.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)

  # v0.1.241: radio drivers against simulated chips.
  meshable_add_test(idf_sx1262_simulated_chip test_idf_sx1262
    SOURCES firmware/tests/test_idf_sx1262.cpp
    INCLUDES firmware/tests/idf_stub  firmware/boards/lilygo/tlora-pager-lr1121)
  # v0.1.241: random input through the whole contacts app on three devices.
  meshable_add_test(app_monkey test_app_monkey
    SOURCES firmware/tests/test_app_monkey.cpp
    INCLUDES firmware/tests
    DEFINITIONS MESHABLE_PROJECT_VERSION="${PROJECT_VERSION}")
  # v0.1.243: random input through every screen and review of the Pager shell.
  meshable_add_test(pager_monkey test_pager_monkey
    SOURCES firmware/tests/test_pager_monkey.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core Threads::Threads)
  # v0.1.241: deterministic mutation fuzzing of every decoder of untrusted bytes.
  meshable_add_test(decoder_fuzz test_decoder_fuzz
    SOURCES firmware/tests/test_decoder_fuzz.cpp
    INCLUDES firmware/tests)
  meshable_add_test(idf_lr1121_simulated_chip test_idf_lr1121
    SOURCES firmware/tests/test_idf_lr1121.cpp
    INCLUDES firmware/tests/idf_stub  firmware/boards/lilygo/tlora-pager-lr1121)
  # v0.1.242: the NFC reader against a simulated chip and tag.
  meshable_add_test(idf_st25r3916_simulated_chip test_idf_st25r3916
    SOURCES firmware/tests/test_idf_st25r3916.cpp
    INCLUDES firmware/tests/idf_stub  firmware/boards/lilygo/tlora-pager-lr1121)
  meshable_add_test(bq25896_decode test_bq25896
    SOURCES firmware/tests/test_bq25896.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121 firmware/tests)
  # v0.1.243: the real NimBLE adapter against a NimBLE stand-in.
  meshable_add_test(idf_bluetooth_link test_idf_bluetooth
    SOURCES firmware/tests/test_idf_bluetooth.cpp
    INCLUDES firmware/tests/idf_stub
    LIBS Threads::Threads)
  meshable_add_test(idf_worker_threads test_idf_worker
    SOURCES firmware/tests/test_idf_worker.cpp
    INCLUDES firmware/tests/idf_stub
    LIBS Threads::Threads)
  meshable_add_test(idf_contact_store_nvs test_idf_contact_store
    SOURCES firmware/tests/test_idf_contact_store.cpp
    INCLUDES firmware/tests/idf_stub
      firmware/boards/lilygo/tlora-pager-lr1121)
  meshable_add_test(idf_pager_radio_selector test_idf_pager_radio
    SOURCES firmware/tests/test_idf_pager_radio.cpp
    INCLUDES firmware/tests/idf_stub  firmware/boards/lilygo/tlora-pager-lr1121)

  meshable_add_test(idf_boot_log test_idf_boot
    SOURCES firmware/tests/test_idf_boot.cpp
    INCLUDES firmware/tests/idf_stub  firmware/tests
      firmware/boards/lilygo/tlora-pager-lr1121)
  meshable_add_test(turning_off test_off
    SOURCES firmware/tests/test_off.cpp
    INCLUDES firmware/tests/idf_stub  firmware/tests
      firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  meshable_add_test(idf_time_contract test_idf_time
    SOURCES firmware/tests/test_idf_time.cpp
    INCLUDES firmware/tests/idf_stub  firmware/tests
      firmware/boards/lilygo/tlora-pager-lr1121)
  meshable_add_test(startup_contract test_startup
    SOURCES firmware/tests/test_startup.cpp
    INCLUDES firmware/tests/idf_stub  firmware/tests
      firmware/boards/lilygo/tlora-pager-lr1121)
  meshable_add_test(portable_profile_stub_contract test_portable_profile
    SOURCES firmware/tests/test_portable_profile.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  meshable_add_test(identity_store_contract test_identity_store
    SOURCES firmware/tests/test_identity_store.cpp
    INCLUDES firmware/tests)
  meshable_add_test(codec_limits test_codec_limits
    SOURCES firmware/tests/test_codec_limits.cpp
    INCLUDES firmware/tests)
  # v0.1.243: SD card identities on real files, with failures and power cuts.
  if(UNIX)
    meshable_add_test(identity_files_faults test_identity_files
      SOURCES firmware/tests/test_identity_files.cpp
      INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
      LIBS dualmesh_core Threads::Threads)
  endif()
  meshable_add_test(tdeck_plus_stub_contract test_tdeck_plus
    SOURCES firmware/tests/test_tdeck_plus.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  meshable_add_test(tdeck_contacts_stub_integration test_tdeck_contacts
    SOURCES firmware/tests/test_tdeck_contacts.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121 firmware/tests
    LIBS dualmesh_core)

  meshable_add_test(stock_pager_power_stub_contract test_stock_pager_power
    SOURCES firmware/tests/test_stock_pager_power.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)

  meshable_add_test(stock_pager_entry_stub_integration test_stock_pager_entry
    SOURCES firmware/tests/test_idf_pager_board.cpp firmware/native-idf/main/main.cpp firmware/tests/idf_bluetooth_host.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core
    DEFINITIONS MESHABLE_NATIVE_STOCK_PAGER=1)

  meshable_add_test(idf_pager_board_stub_integration test_idf_pager_board
    SOURCES firmware/tests/test_idf_pager_board.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)

  meshable_add_test(pager_panel_startup_stub_contract test_pager_panel_startup
    SOURCES firmware/tests/test_pager_panel_startup.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)

  # ALT chords on the Pager key map (v0.1.231).
  add_executable(test_pager_chords firmware/tests/test_pager_chords.cpp)
  target_include_directories(test_pager_chords PRIVATE firmware/tests firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121)
  target_link_libraries(test_pager_chords PRIVATE dualmesh_core)
  target_compile_options(test_pager_chords PRIVATE -Wall -Wextra -Wpedantic -Werror -Wshadow)
  add_test(NAME pager_chords COMMAND test_pager_chords)

  meshable_add_test(idf_pager_runtime_stub_integration test_idf_pager_runtime
    SOURCES firmware/tests/test_idf_pager_runtime.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  # Device tools screens on the Pager legible tier, with reviewed goldens.
  meshable_add_test(pager_tools_pages test_pager_tools_pages
    SOURCES firmware/tests/test_pager_tools_pages.cpp
    INCLUDES firmware/tests firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core
    WARNINGS -Wshadow)
  meshable_add_test(idf_pager_i2c_bus_stub_contract test_idf_pager_i2c_bus
    SOURCES firmware/tests/test_idf_pager_i2c_bus.cpp
    INCLUDES firmware/tests/idf_stub firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)

endif()
if(BUILD_TESTING)
  meshable_add_test(regional_admission_synthetic_contract test_regional_admission
    SOURCES firmware/tests/test_regional_admission.cpp
    LIBS dualmesh_core)
endif()

# Host-only model checks: always-on CHECK rather than assert (Release-safe).
if(BUILD_TESTING)
  add_executable(test_model_properties firmware/tests/test_model_properties.cpp)
  target_include_directories(test_model_properties PRIVATE firmware/boards/lilygo/tlora-pager-lr1121)
  target_link_libraries(test_model_properties PRIVATE dualmesh_core)
  foreach(domain inbox countdown airtime)
    add_test(NAME model_${domain}_properties COMMAND test_model_properties ${domain})
    set_tests_properties(model_${domain}_properties PROPERTIES TIMEOUT 60 LABELS "model;host")
  endforeach()
endif()

# Synthetic parser mutations run in every host profile. Optional Clang libFuzzer
# uses the same harness, with separate ASan/UBSan and bounded invocation in CI.
if(BUILD_TESTING)
  meshable_add_test(storage_record_mutation_contract test_record_mutations
    SOURCES firmware/tests/test_record_mutations.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  set_tests_properties(storage_record_mutation_contract PROPERTIES TIMEOUT 120 LABELS "mutation;host")
endif()
option(MESHABLE_FUZZ_STORAGE "Build host-only Clang storage fuzzer" OFF)
if(MESHABLE_FUZZ_STORAGE)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR NOT MESHABLE_TEST_PROFILE STREQUAL "release")
    message(FATAL_ERROR "Storage fuzzing requires Linux Clang with release profile")
  endif()
  add_executable(fuzz_storage_records firmware/tests/test_record_mutations.cpp)
  target_include_directories(fuzz_storage_records PRIVATE firmware/boards/lilygo/tlora-pager-lr1121 firmware/core/include)
  target_compile_definitions(fuzz_storage_records PRIVATE MESHABLE_LIBFUZZER=1)
  target_compile_options(fuzz_storage_records PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  target_link_options(fuzz_storage_records PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
endif()

# End-to-end workspace lifecycle, controller, runtime and journal contract.
if(BUILD_TESTING)
  meshable_add_test(workspace_lifecycle_integration test_workspace_lifecycle
    SOURCES firmware/tests/test_workspace_lifecycle.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
endif()

# Independent value model for workspace edits and canonical persistence.
if(BUILD_TESTING)
  meshable_add_test(model_workspace_properties test_workspace_model
    SOURCES firmware/tests/test_workspace_model.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
  set_tests_properties(model_workspace_properties PROPERTIES TIMEOUT 60 LABELS "model;host")
endif()

if(BUILD_TESTING)
  meshable_add_test(network_controls_integration test_network_controls
    SOURCES firmware/tests/test_network_controls.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
endif()

if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  meshable_add_test(mounted_directory_integration test_mounted_directory
    SOURCES firmware/tests/test_mounted_directory.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
endif()

add_executable(meshable_frame_inspector simulator/frame_inspector.cpp)
target_link_libraries(meshable_frame_inspector PRIVATE dualmesh_core)
if(BUILD_TESTING)
  meshable_add_test(wire_frame_contract test_wire_frame
    SOURCES firmware/tests/test_wire_frame.cpp
    LIBS dualmesh_core)
  set_tests_properties(wire_frame_contract PROPERTIES TIMEOUT 60)
  meshable_add_test(mt_plaintext_data_contract test_mt_data
    SOURCES firmware/tests/test_mt_data.cpp
    LIBS dualmesh_core)
  set_tests_properties(mt_plaintext_data_contract PROPERTIES TIMEOUT 60)
endif()
option(MESHABLE_FUZZ_WIRE "Build host-only Clang wire envelope fuzzer" OFF)
if(MESHABLE_FUZZ_WIRE)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR NOT MESHABLE_TEST_PROFILE STREQUAL "release")
    message(FATAL_ERROR "Wire fuzzing requires Linux Clang release profile")
  endif()
  add_executable(fuzz_wire_frame firmware/tests/test_wire_frame.cpp firmware/core/src/wire_frame.cpp)
  target_include_directories(fuzz_wire_frame PRIVATE firmware/core/include)
  target_compile_definitions(fuzz_wire_frame PRIVATE MESHABLE_WIRE_FUZZ=1)
  target_compile_options(fuzz_wire_frame PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  target_link_options(fuzz_wire_frame PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
endif()

# Linux simulator-only crypto provider; never linked into firmware/native targets.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
  add_library(meshable_host_pki_fixture simulator/mt_pki_fixture.cpp simulator/fixture_vault.cpp simulator/mc_group_fixture.cpp)
  target_include_directories(meshable_host_pki_fixture PUBLIC simulator)
  target_link_libraries(meshable_host_pki_fixture PUBLIC dualmesh_core PRIVATE OpenSSL::Crypto)
  target_link_libraries(meshable_pager_simulator PRIVATE meshable_host_pki_fixture)
  target_compile_definitions(meshable_pager_simulator PRIVATE MESHABLE_HOST_PKI_FIXTURE=1)
  if(BUILD_TESTING)
    meshable_add_test(mt_pki_fixture_contract test_mt_pki_fixture
      SOURCES firmware/tests/test_mt_pki_fixture.cpp
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(pki_replay_file_integration test_pki_replay_file
      SOURCES firmware/tests/test_pki_replay_file.cpp
      INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(fixture_vault_integration test_fixture_vault
      SOURCES firmware/tests/test_fixture_vault.cpp
      INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(mc_group_fixture_contract test_mc_group_fixture
      SOURCES firmware/tests/test_mc_group_fixture.cpp
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(fixture_scheduler_integration test_fixture_scheduler
      SOURCES firmware/tests/test_fixture_scheduler.cpp
      LIBS meshable_host_pki_fixture)
    meshable_add_test(direct_fixture_session_integration test_direct_fixture_session
      SOURCES firmware/tests/test_direct_fixture_session.cpp
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(fixture_dispatch_outcome_integration test_fixture_dispatch
      SOURCES firmware/tests/test_fixture_dispatch.cpp
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(outgoing_id_file_integration test_outgoing_id_file
      SOURCES firmware/tests/test_outgoing_id_file.cpp
      INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    meshable_add_test(fixture_vault_codec_contract test_fixture_vault_codec
      SOURCES firmware/tests/test_fixture_vault_codec.cpp
      LIBS meshable_host_pki_fixture OpenSSL::Crypto)
    # Host research only; not linked to the simulator executable or target.
    add_library(meshable_host_sealed_workspace simulator/sealed_workspace.cpp simulator/posix_checkpoint.cpp firmware/boards/lilygo/tlora-pager-lr1121/storage/sealed_workspace.cpp)
    target_include_directories(meshable_host_sealed_workspace PUBLIC simulator firmware/boards/lilygo/tlora-pager-lr1121)
    target_link_libraries(meshable_host_sealed_workspace PUBLIC dualmesh_core PRIVATE OpenSSL::Crypto)
    meshable_add_test(sealed_workspace_integration test_sealed_workspace
      SOURCES firmware/tests/test_sealed_workspace.cpp
      LIBS meshable_host_sealed_workspace OpenSSL::Crypto)
    # Compile the exact native provider and public vector probe against an
    # explicitly non-ABI-compatible API double. Real SDK acceptance is separate.
    add_library(meshable_native_crypto_stub firmware/tests/idf_crypto_stub/crypto.cpp firmware/native-idf/main/idf_sealed_probe.cpp)
    target_include_directories(meshable_native_crypto_stub PUBLIC firmware/tests/idf_crypto_stub firmware/native-idf/main)
    target_link_libraries(meshable_native_crypto_stub PUBLIC meshable_host_sealed_workspace)
    meshable_add_test(native_sealed_workspace_stub_integration test_native_sealed_workspace
      SOURCES firmware/tests/test_sealed_workspace.cpp
      LIBS meshable_native_crypto_stub
      DEFINITIONS MESHABLE_TEST_MBEDTLS=1)
    meshable_add_test(native_nvs_checkpoint_stub_contract test_idf_nvs_checkpoint
      SOURCES firmware/tests/test_idf_nvs_checkpoint.cpp
      INCLUDES firmware/tests/idf_stub
      LIBS meshable_native_crypto_stub)
    meshable_add_test(native_qualified_entropy_stub_contract test_idf_qualified_entropy
      SOURCES firmware/tests/test_idf_qualified_entropy.cpp
      INCLUDES firmware/tests/idf_stub
      LIBS meshable_native_crypto_stub)
    meshable_add_test(native_hmac_vault_stub_integration test_idf_hmac_vault
      SOURCES firmware/tests/test_idf_hmac_vault.cpp
      INCLUDES firmware/tests/idf_stub
      LIBS meshable_native_crypto_stub OpenSSL::Crypto)
    # An explicit real-library route: never substitute the API double when the
    # actual development package is unavailable. The host test still uses the
    # existing OpenSSL RNG for synthetic entropy, not target entropy.
    if(MESHABLE_TEST_REAL_MBEDTLS)
      find_package(MbedTLS 3.6 CONFIG REQUIRED)
      if(NOT TARGET MbedTLS::mbedcrypto)
        message(FATAL_ERROR "A reviewed MbedTLS::mbedcrypto development target is required")
      endif()
      meshable_add_test(real_host_mbedtls_workspace_integration test_real_mbedtls_workspace
        SOURCES firmware/tests/test_sealed_workspace.cpp firmware/native-idf/main/idf_sealed_probe.cpp
        INCLUDES firmware/native-idf/main
        LIBS meshable_host_sealed_workspace MbedTLS::mbedcrypto
        DEFINITIONS MESHABLE_TEST_MBEDTLS=1 MESHABLE_TEST_REAL_MBEDTLS=1)
    endif()

    target_compile_definitions(test_native_entry PRIVATE MESHABLE_NATIVE_CRYPTO_PROBE=1)
    target_link_libraries(test_native_entry PRIVATE meshable_native_crypto_stub)

  endif()
endif()

if(BUILD_TESTING)
  meshable_add_test(ingress_provenance_integration test_ingress_provenance
    SOURCES firmware/tests/test_ingress_provenance.cpp
    INCLUDES firmware/boards/lilygo/tlora-pager-lr1121
    LIBS dualmesh_core)
endif()
