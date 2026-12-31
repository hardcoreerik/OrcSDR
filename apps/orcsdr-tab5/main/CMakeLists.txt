include("${CMAKE_CURRENT_LIST_DIR}/map_catalog_config.cmake")

# Board selection (tools/build-tab5-idf.ps1 -Board, always passed so a cached
# value cannot leak between boards). Compile-time only: Tab5 geometry and its
# hardware hazards must not exist in the CoreP4X image, and vice versa.
set(ORCSDR_BOARD "tab5" CACHE STRING "Target board: tab5, corep4x, ws4b, guition10, guition7 or crowpanel9")
if(NOT ORCSDR_BOARD MATCHES "^(tab5|corep4x|ws4b|guition10|guition7|crowpanel9)$")
    message(FATAL_ERROR "ORCSDR_BOARD must be tab5, corep4x, ws4b, guition10, guition7 or crowpanel9, got: ${ORCSDR_BOARD}")
endif()
# corep4x (480x480) and ws4b (720x720, the same screens drawn at 1.5x) share the square UI.
# guition10 (1280x800) shows the Tab5's 1280x720 screens; guition7 and crowpanel9 (1024x600) show them at 0.8x.
set(ORCSDR_COMPACT_UI 0)
if(ORCSDR_BOARD MATCHES "^(corep4x|ws4b)$")
    set(ORCSDR_COMPACT_UI 1)
endif()
# No I/O expander or clock chip OrcSDR can use. The serial port is UART0, except on guition7 (console_port.hpp). The Guitions
# have a battery divider: battery_gauge.cpp, battery_guition7.cpp.
set(ORCSDR_PLAIN_BOARD 0)
if(ORCSDR_BOARD MATCHES "^(ws4b|guition10|guition7|crowpanel9)$")
    set(ORCSDR_PLAIN_BOARD 1)
endif()
if(ORCSDR_COMPACT_UI)
    set(ORCSDR_HOME_SRC "../ui/compact_home.cpp")
    set(ORCSDR_FM_DASH_SRC "../ui/fm_dashboard_compact.cpp" "../ui/compact_ui.cpp")
    set(ORCSDR_FT8_DASH_SRC "../ui/ft8_dashboard_compact.cpp")
    set(ORCSDR_SETTINGS_SRC "../ui/settings_app_compact.cpp")
    set(ORCSDR_RF_LAB_SRC "../ui/rf_lab_compact.cpp")
    set(ORCSDR_VISUALIZER_SRC "../ui/rf_visualizer_compact.cpp")
    set(ORCSDR_RF24_SRC "../ui/rf24_dashboard_compact.cpp")
    set(ORCSDR_DEAD_AIR_DASH_SRC "../ui/dead_air_dashboard_compact.cpp")
    set(ORCSDR_SSTV_DASH_SRC "../ui/sstv_dashboard_compact.cpp")
    if(ORCSDR_BOARD STREQUAL "corep4x")
        set(ORCSDR_BOARD_SRCS "../ui/board_corep4x.cpp" "../ui/esp_eth_phy_ip101_compat.c")
    else()
        set(ORCSDR_BOARD_SRCS "../ui/board_ws4b.cpp")
    endif()
    list(APPEND ORCSDR_BOARD_SRCS "../ui/ais_compact.cpp" "../ui/acars_compact.cpp" "../ui/digital_voice_compact.cpp" "../ui/auto_rotate_device.cpp")
    set(ORCSDR_SPLASH_EMBED "orc_badge_384.rgb565")
else()
    set(ORCSDR_HOME_SRC "../ui/home_dashboard.cpp")
    set(ORCSDR_FM_DASH_SRC "../ui/fm_dashboard.cpp")
    set(ORCSDR_FT8_DASH_SRC "../ui/ft8_dashboard.cpp")
    set(ORCSDR_SETTINGS_SRC "../ui/settings_app.cpp")
    set(ORCSDR_RF_LAB_SRC "../ui/rf_lab.cpp")
    set(ORCSDR_VISUALIZER_SRC "../ui/rf_visualizer.cpp")
    set(ORCSDR_RF24_SRC "../ui/rf24_dashboard.cpp")
    set(ORCSDR_DEAD_AIR_DASH_SRC "../ui/dead_air_dashboard.cpp")
    set(ORCSDR_SSTV_DASH_SRC "../ui/sstv_dashboard.cpp")
    if(ORCSDR_BOARD STREQUAL "guition10")
        set(ORCSDR_BOARD_SRCS "../ui/board_guition10.cpp" "../ui/touch_gsl3680.cpp")
    elseif(ORCSDR_BOARD STREQUAL "guition7")
        set(ORCSDR_BOARD_SRCS "../ui/board_guition7.cpp" "../ui/battery_guition7.cpp")
    elseif(ORCSDR_BOARD STREQUAL "crowpanel9")
        set(ORCSDR_BOARD_SRCS "../ui/board_crowpanel9.cpp")
    else()
        set(ORCSDR_BOARD_SRCS "../ui/tab5_keyboard.cpp")
    endif()
    set(ORCSDR_SPLASH_EMBED "orcsdr_splash_1280x720.jpg")
endif()

set(ORCSDR_EMBED_FILES
    "orc_badge_104.png"
    "orc_badge_104.rgb565"
    ${ORCSDR_SPLASH_EMBED}
    "../ui/web_console.html"
    "../ui/web_audio.js"
    "orcsdr_us_fcc.ordb.z")
# The Guition's touch controller program cannot be distributed: it is read from the owner's board
# (tools/extract-gsl3680-firmware.py). Without it the build works but touch is off.
set(ORCSDR_GSL3680_FIRMWARE 0)
if(ORCSDR_BOARD STREQUAL "guition10")
    set(_gsl3680_fw "${CMAKE_CURRENT_LIST_DIR}/../local/gsl3680_fw.bin")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_gsl3680_fw}")
    if(EXISTS "${_gsl3680_fw}")
        set(ORCSDR_GSL3680_FIRMWARE 1)
        list(APPEND ORCSDR_EMBED_FILES "${_gsl3680_fw}")
    elseif(NOT CMAKE_BUILD_EARLY_EXPANSION)
        message(WARNING "local/gsl3680_fw.bin is missing: this build has no touch (docs/GUITION_JC8012P4A1.md)")
    endif()
endif()
idf_build_get_property(_orcsdr_chip IDF_TARGET)
set(ORCSDR_LDFRAGMENTS)
if(NOT _orcsdr_chip STREQUAL "esp32p4")
    list(APPEND ORCSDR_LDFRAGMENTS "linker_native_wifi.lf")
endif()
if(C6_FIRMWARE_BIN)
    # The one image there is was built for the Tab5's C6 wiring; other boards' Settings must never be able to write it.
    if(NOT ORCSDR_BOARD STREQUAL "tab5" AND NOT CMAKE_BUILD_EARLY_EXPANSION)
        message(FATAL_ERROR "C6_FIRMWARE_BIN is for the Tab5 only, not ${ORCSDR_BOARD}.")
    endif()
    get_filename_component(C6_FIRMWARE_BIN "${C6_FIRMWARE_BIN}" ABSOLUTE)
    if(NOT EXISTS "${C6_FIRMWARE_BIN}")
        message(FATAL_ERROR "C6_FIRMWARE_BIN does not exist: ${C6_FIRMWARE_BIN}")
    endif()
    get_filename_component(C6_FIRMWARE_NAME "${C6_FIRMWARE_BIN}" NAME)
    if(NOT C6_FIRMWARE_NAME STREQUAL "esp_hosted_tab5_c6.bin")
        message(FATAL_ERROR "C6_FIRMWARE_BIN must be named esp_hosted_tab5_c6.bin for stable embedded symbols.")
    endif()
    # The C6 image is stored zlib-compressed (about half the size) and unpacked to PSRAM only while updating the C6.
    set(ORCSDR_C6_PACKED "${CMAKE_BINARY_DIR}/esp_hosted_tab5_c6.bin.z")
    if(NOT CMAKE_BUILD_EARLY_EXPANSION)
        idf_build_get_property(ORCSDR_PYTHON PYTHON)
        execute_process(
            COMMAND "${ORCSDR_PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/../tools/pack_c6_firmware.py"
                    "${C6_FIRMWARE_BIN}" "${ORCSDR_C6_PACKED}"
            OUTPUT_VARIABLE ORCSDR_C6_INFO OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE ORCSDR_C6_PACK_RESULT)
        if(NOT ORCSDR_C6_PACK_RESULT EQUAL 0)
            message(FATAL_ERROR "Could not compress ${C6_FIRMWARE_BIN}")
        endif()
        list(GET ORCSDR_C6_INFO 0 ORCSDR_C6_RAW_BYTES)
        list(GET ORCSDR_C6_INFO 1 ORCSDR_C6_CRC32)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${C6_FIRMWARE_BIN}")
    endif()
    list(APPEND ORCSDR_EMBED_FILES "${ORCSDR_C6_PACKED}")
    list(APPEND ORCSDR_LDFRAGMENTS "linker.lf")
endif()

# Screen-copy benchmark behind the RTL_DISPLAY_BENCH serial command: measurement builds only.
set(ORCSDR_DISPLAY_BENCH 0 CACHE STRING "1 = build the RTL_DISPLAY_BENCH screen-copy benchmark")

# Stage-2 frontend benchmark lab (test builds only; see dsp/frontend_lab.hpp).
set(ORCSDR_DSP_LAB 0 CACHE STRING "1 = Stage-2 multirate frontend benchmark lab (test builds only)")
set(ORCSDR_LAB_SRCS)
if(ORCSDR_DSP_LAB)
    list(APPEND ORCSDR_LAB_SRCS "../dsp/multirate.cpp" "../dsp/frontend_lab.cpp")
endif()

# The ESP32-P4 has no radio: Wi-Fi is an ESP32-C6 behind ESP-Hosted. The ESP32-S31 (guition7) has its own. This tests the
# chip, not the board: ORCSDR_BOARD is not known when ESP-IDF first collects REQUIRES.
set(ORCSDR_CHIP_REQUIRES)
if(_orcsdr_chip STREQUAL "esp32p4")
    set(ORCSDR_CHIP_REQUIRES esp_hosted)
else()
    set(ORCSDR_CHIP_REQUIRES esp_lcd)
endif()

idf_component_register(
    SRCS
        ${ORCSDR_LAB_SRCS}
        "../ui/main.cpp"
        "../ui/orcsdr_splash.cpp"
        "../ui/rtl_tcp_protocol.cpp"
        "../ui/rtl_tcp_session.cpp"
        "../ui/rtl_tcp_server_session.cpp"
        "../ui/rtl_tcp_server.cpp"
        "../ui/rtl_source_routing.cpp"
        "../ui/settings_remote_source.cpp"
        "../ui/rtl_tcp_source.cpp"
        "../ui/receiver_source_policy.cpp"
        "../ui/source_capabilities.cpp"
        "../ui/orcsdr_restart.cpp"
        "../ui/orcsdr_storage.cpp"
        "../ui/am_dashboard.cpp"
        "../ui/ft8_model.cpp"
        "../ui/ft8_conditions.cpp"
        "../ui/ft8_adif.cpp"
        "../ui/ft8_mode.cpp"
        "../ui/ft8_sync.cpp"
        "../ui/ft8_demod.cpp"
        "../ui/ft8_spectral_fft.cpp"
        "../ui/ft8_pipeline.cpp"
        "../ui/ft8_snr.cpp"
        "../ui/js8_mode.cpp"
        "../ui/js8_frame.cpp"
        "../ui/js8_sync.cpp"
        "../ui/js8_spectral.cpp"
        "../ui/js8_demod.cpp"
        "../ui/js8_frontend.cpp"
        "../ui/js8_fec.cpp"
        "../ui/js8_codec.cpp"
        "../ui/js8_message.cpp"
        "../ui/js8_osd.cpp"
        "../ui/js8_decoder.cpp"
        "../ui/js8_snr.cpp"
        "../ui/js8_native_backend.cpp"
        "../ui/ft8_message.cpp"
        "../ui/ft8_codec.cpp"
        "../ui/ft8_ldpc.cpp"
        "../ui/ft8_ldpc_decode.cpp"
        "../ui/ft8_audio_tap.cpp"
        "../ui/ft8_native_backend.cpp"
        "../ui/ft8_runtime.cpp"
        "../ui/ft8_clock_estimator.cpp"
        "../ui/wwv_tick.cpp"
        "../ui/memory_reclaim.cpp"
        "../ui/memory_ledger.cpp"
        "../ui/sd_writer.cpp"
        "../ui/sd_writer_device.cpp"
        "../ui/pager_sd_task.cpp"
        "../ui/rds_capture.cpp"
        "../ui/audio_rec.cpp"
        "../ui/serial_display_bench.cpp"
        "../ui/serial_rec.cpp"
        "../ui/serial_ui_debug.cpp"
        "../ui/serial_lab_vis.cpp"
        "../ui/serial_iq.cpp"
        "../ui/serial_iq_transfer.cpp"
        "../ui/serial_ui_action.cpp"
        "../ui/serial_radio.cpp"
        "../ui/serial_digimodes.cpp"
        "../ui/serial_splash.cpp"
        "../ui/serial_session.cpp"
        "../ui/serial_auth.cpp"
        "../ui/serial_sd.cpp"
        "../ui/sd_pack_loader.cpp"
        "../ui/sd_layout.cpp"
        "../ui/sd_layout_task.cpp"
        "../ui/serial_reset.cpp"
        "../ui/serial_ui_doc.cpp"
        "../ui/sd_paths.cpp"
        "../ui/hex_codec.cpp"
        "../ui/session_journal.cpp"
        "../ui/session_identity.cpp"
        "../ui/serial_ft8.cpp"
        "../ui/serial_ft8_io.cpp"
        "../ui/serial_ft8_query.cpp"
        "../ui/serial_ft8_data.cpp"
        "../ui/serial_ft8_wwv.cpp"
        "../ui/serial_ft8_control.cpp"
        "../ui/action_io.cpp"
        "../ui/shortwave_actions.cpp"
        "../ui/shortwave_library_actions.cpp"
        "../ui/spectrum_compute.cpp"
        "../ui/rtl_autostart.cpp"
        "../ui/wifi_supervisor.cpp"
        "../ui/c6_tx_policy.cpp"
        "../ui/sd_transfer.cpp"
        "../ui/iq_transfer_engine.cpp"
        "../ui/display_bench.cpp"
        "../ui/screen_blit.cpp"
        "../ui/serial_help.cpp"
        "../ui/serial_adsb.cpp"
        "../ui/serial_location.cpp"
        "../ui/serial_catalog.cpp"
        "../ui/serial_lora_status.cpp"
        "../ui/serial_lora.cpp"
        "../ui/serial_audio.cpp"
        "../ui/serial_audio_test.cpp"
        "../ui/serial_web.cpp"
        "../ui/serial_memory.cpp"
        "../ui/serial_dsp.cpp"
        "../ui/serial_driver.cpp"
        "../ui/serial_gain.cpp"
        "../ui/serial_pocsag.cpp"
        "../ui/serial_tune.cpp"
        "../ui/serial_signal.cpp"
        "../ui/serial_preset.cpp"
        "../ui/serial_keyboard.cpp"
        "../ui/serial_decoder_diag.cpp"
        "../ui/serial_rds.cpp"
        "../ui/serial_dead_air.cpp"
        "../ui/serial_ui_status.cpp"
        "../ui/serial_ui_nav.cpp"
        "../ui/serial_p25.cpp"
        "../ui/serial_rtc.cpp"
        "../ui/serial_wifi.cpp"
        "../ui/serial_support.cpp"
        "../ui/serial_health.cpp"
        "../ui/serial_verbosity.cpp"
        "../ui/serial_scope.cpp"
        "../ui/serial_status.cpp"
        "../ui/serial_bench.cpp"
        "../ui/ft8_hunter.cpp"
        ${ORCSDR_FT8_DASH_SRC}
        "../ui/ft8_map_source.cpp"
        "../ui/sstv_receiver.cpp"
        "../ui/sstv_modes.cpp"
        "../ui/sstv_auto_detect.cpp"
        "../ui/sstv_archive.cpp"
        "../ui/sstv_status.cpp"
        "../ui/sstv_tune.cpp"
        "../ui/sstv_audio_scope.cpp"
        "../ui/sstv_capture.cpp"
        "../ui/sstv_export.cpp"
        "../ui/sstv_settings.cpp"
        "../ui/sstv_app.cpp"
        "../ui/sstv_diag.cpp"
        ${ORCSDR_SSTV_DASH_SRC}
        "../ui/ft8_tuning.cpp"
        "../ui/ft8_info_text.cpp"
        "../ui/ft8_heard_db.cpp"
        "../ui/am_finder.cpp"
        "../ui/shortwave_model.cpp"
        "../ui/shortwave_audio_dsp.cpp"
        "../ui/shortwave_library.cpp"
        "../ui/shortwave_library_io.cpp"
        "../ui/shortwave_hunt.cpp"
        "../ui/shortwave_dashboard.cpp"
        "../ui/shortwave_dashboard_state.cpp"
        "../ui/shortwave_ssb.cpp"
        "../ui/receiver_tuning_controls.cpp"
        "../ui/adsb_dashboard.cpp"
        "../ui/adsb_decoder.cpp"
        "../ui/atc_presets.cpp"
        "../ui/airband_scanner.cpp"
        "../ui/airband_catalog.cpp"
        "../ui/airband_catalog_storage.cpp"
        "../ui/airband_dashboard.cpp"
        "../ui/airband_runtime.cpp"
        "../ui/catalog_sync.cpp"
        "../ui/map_catalog.cpp"
        "../ui/map_transfer.cpp"
        "../ui/map_activation.cpp"
        "../ui/map_delivery_state.cpp"
        "../ui/map_delivery_nvs.cpp"
        "../ui/map_catalog_session.cpp"
        "../ui/map_install.cpp"
        "../ui/map_downloads.cpp"
        "../ui/map_catalog_fetch.cpp"
        "../ui/map_http_stream.cpp"
        "../ui/cb_dashboard.cpp"
        "../ui/cb_scanner.cpp"
        "../ui/bias_confirm.cpp"
        "../ui/battery_gauge.cpp"
        "../ui/dashboard_audio_control.cpp"
        "../ui/digital_voice_app.cpp"
        "../ui/dv_channelizer.cpp"
        "../ui/audio_rate_conv.cpp"
        "../ui/dv_discovery.cpp"
        "../ui/dv_survey.cpp"
        "../ui/dv_capture.cpp"
        "../ui/dv_radio.cpp"
        "../ui/rtl_acq_link.cpp"
        "../ui/dv_p25.cpp"
        "../ui/dv_p25p2.cpp"
        "../ui/dv_dstar.cpp"
        "../ui/dv_ysf.cpp"
        "../ui/dv_names.cpp"
        "../ui/dv_radio_task.cpp"
        "../ui/dv_spectrum.cpp"
        "../ui/dv_voice_audio.cpp"
        "../ui/dv_event_log.cpp"
        "../ui/dv_speech_rec.cpp"
        "../ui/dv_iq_rec.cpp"
        "../ui/dv_voice_service.cpp"
        "../ui/dv_voice_service_task.cpp"
        "../ui/dv_scanner.cpp"
        "../../../components/orcsdr_dmr/src/d0.cpp"
        "../../../components/orcsdr_dmr/d1_protocol/src/d1.cpp"
        "../../../components/orcsdr_dmr/d1_protocol/src/d1_call.cpp"
        "../../../components/orcsdr_dmr/d1_frontend/src/frontend.cpp"
        "../../../components/orcsdr_dmr/d1_integration/src/d1_bridge.cpp"
        "../../../components/orcsdr_nxdn/src/decoder.cpp"
        "../../../components/orcsdr_nxdn/src/frontend.cpp"
        "../../../components/orcsdr_digital_voice_rx/src/metadata.cpp"
        "../../../components/orcsdr_digital_voice_rx/src/dstar_receiver.cpp"
        "../../../components/orcsdr_digital_voice_rx/src/ysf_frontend.cpp"
        "../../../components/orcsdr_digital_voice_rx/src/ysf_payload.cpp"
        "../ui/digital_voice_dashboard.cpp"
        "../ui/digital_voice_scan_view.cpp"
        "../ui/digital_voice_dashboard_model.cpp"
        "../ui/digital_voice_dashboard_surface.cpp"
        "../ui/dashboard_registry.cpp"
        "../ui/device_status_service.cpp"
        "../ui/screen_controller.cpp"
        "../ui/scan_engine.cpp"
        ${ORCSDR_FM_DASH_SRC}
        "../ui/fm_config.cpp"
        ${ORCSDR_HOME_SRC}
        "../ui/lora_dashboard.cpp"
        "../ui/lora_packet_log.cpp"
        "../ui/lora_history.cpp"
        "../ui/lora_native_decoder.cpp"
        "../ui/lora_preamble_detector.cpp"
        "../ui/lora_diag_commands.cpp"
        "../ui/lora_gain_guard.cpp"
        "../ui/realtime_log.cpp"
        "../ui/lora_channel_control.cpp"
        "../ui/lora_channel_power.cpp"
        "../ui/location_estimate.cpp"
        "../ui/receiver_location.cpp"
        "../ui/map_pipeline.cpp"
        "../ui/map_inventory.cpp"
        "../ui/map_service.cpp"
        "../ui/map_view.cpp"
        "../ui/map_preferences.cpp"
        "../ui/map_screen.cpp"
        "../ui/map_download_notice.cpp"
        "../ui/rtl_tcp_header_tag.cpp"
        "../ui/map_serial.cpp"
        "../ui/setup_ui.cpp"
        "../ui/navigation_service.cpp"
        "../ui/nvs_store.cpp"
        "../ui/p25_config.cpp"
        "../ui/p25_decoder.cpp"
        "../ui/p25_decoder_core.cpp"
        "../ui/p25_voice.cpp"
        "../ui/acars_app.cpp"
        "../ui/acars_archive.cpp"
        "../ui/acars_archive_sd.cpp"
        "../ui/acars_core.cpp"
        "../ui/acars_dashboard.cpp"
        "../ui/ais_dashboard.cpp"
        "../ui/ais_protocol.cpp"
        "../ui/ais_station_store.cpp"
        "../ui/ais_receiver.cpp"
        "../ui/ais_receive_pipeline.cpp"
        "../ui/ais_binary_app.cpp"
        "../ui/ais_snapshot_adapter.cpp"
        "../ui/ais_radio.cpp"
        "../ui/ais_app.cpp"
        "../ui/acars_dashboard_layout.cpp"
        "../ui/acars_dirty_rects.cpp"
        "../ui/acars_dashboard_model.cpp"
        "../ui/acars_dashboard_ui.cpp"
        "../ui/acars_receiver.cpp"
        "../ui/acars_selftest.cpp"
        "../ui/acars_demo_data.cpp"
        "../ui/acars_interpret.cpp"
        "../ui/vdl2_burst.cpp"
        "../ui/vdl2_channel.cpp"
        "../ui/vdl2_frames.cpp"
        "../ui/vdl2_receiver.cpp"
        "../ui/vdl2_rs.cpp"
        "../ui/pocsag_dashboard.cpp"
        "../ui/pocsag_decoder_core.cpp"
        "../ui/flex_decoder_core.cpp"
        "../ui/pocsag_scan_list.cpp"
        "../ui/pocsag_store.cpp"
        "../ui/radio_session.cpp"
        "../ui/radio_ui_service.cpp"
        "../core/rf_database.cpp"
        "../core/rf_sd_pack.cpp"
        "../core/fcc_state_db.cpp"
        "../core/freq_match.cpp"
        "../core/picked_names.cpp"
        "../ui/freq_match_service.cpp"
        "../ui/freq_match_view.cpp"
        "../core/pocsag_verifier.cpp"
        "../core/pager_app_layer.cpp"
        "../core/pager_charset.cpp"
        "../core/pager_forecast.cpp"
        "../core/rf_autopop.cpp"
        "../ui/rf_analysis.cpp"
        ${ORCSDR_RF_LAB_SRC}
        ${ORCSDR_VISUALIZER_SRC}
        "../ui/rf_visualizer_controls.cpp"
        ${ORCSDR_SETTINGS_SRC}
        "../ui/text_editor.cpp"
        "../ui/keyboard_input.cpp"
        ${ORCSDR_BOARD_SRCS}
        "../ui/focus_nav.cpp"
        "../ui/focus_ring.cpp"
        "../ui/filter_standards.cpp"
        "../ui/band_profile.cpp"
        "../ui/home_vfo.cpp"
        "../ui/waterfall_style.cpp"
        "../ui/airband_audio_filter.cpp"
        "../ui/freq_keypad.cpp"
        "../dsp/dsp_stats.cpp"
        "../ui/time_service.cpp"
        "../ui/clock_settings.cpp"
        "../ui/ntp_sync.cpp"
        "../ui/clock_sync_status.cpp"
        "../ui/ui_capture.cpp"
        "../ui/web_console.cpp"
        "../ui/web_audio_transport.cpp"
        "../ui/dead_air_model.cpp"
        "../ui/dead_air_journal.cpp"
        "../ui/dead_air_sd_journal.cpp"
        ${ORCSDR_DEAD_AIR_DASH_SRC}
        "../ui/dead_air_app.cpp"
        "../ui/dead_air_sweep.cpp"
        "../ui/dead_air_palette.cpp"
        "../ui/dead_air_audio.cpp"
        "../ui/dead_air_clip.cpp"
        "../ui/dead_air_format.cpp"
        "../ui/dead_air_bandplan.cpp"
        "../ui/dead_air_control.cpp"
        "../ui/dead_air_fx.cpp"
        "../ui/dead_air_stats.cpp"
        "../ui/dead_air_env.cpp"
        "../ui/dead_air_env_m5.cpp"
        "../ui/dead_air_envevents.cpp"
        "../ui/dead_air_envhistory.cpp"
        "../ui/dead_air_veil26.cpp"
        "../ui/dead_air_runes.cpp"
        "../ui/dead_air_veil26_log.cpp"
        "../ui/dead_air_info.cpp"
        "../ui/dead_air_mic.cpp"
        ${ORCSDR_RF24_SRC}
        "../ui/wifi_service.cpp"
    INCLUDE_DIRS "." "../ui" "../dsp" "../core" "${CMAKE_CURRENT_BINARY_DIR}"
        "../../../components/orcsdr_dmr/include" "../../../components/orcsdr_dmr/d1_protocol/include"
        "../../../components/orcsdr_dmr/d1_frontend/include" "../../../components/orcsdr_dmr/d1_integration/include"
        "../../../components/orcsdr_nxdn/include"
        "../../../components/orcsdr_digital_voice_rx/include"
    REQUIRES
        bootloader_support
        mbedtls
        m5unified
        m5gfx
        mbelib
        orcsdr_vocoder
        nvs_flash
        esp_rtl_sdr
        orcmaps
        esp_driver_usb_serial_jtag
        esp_driver_uart
        esp_hal_wdt
        esp_driver_i2c
        esp_adc
        esp_driver_gpio
        esp_driver_jpeg
        esp_driver_ppa
        fatfs
        ${ORCSDR_CHIP_REQUIRES}
        esp_event
        esp_netif
        lwip
        esp_wifi
        esp-dsp
        esp_hw_support
        esp_psram
        esp_system
        espcoredump
        esp_app_format
        esp_partition
        esp_timer
        sdmmc
        vfs
        esp_http_client
        esp_http_server
        mdns
        esp-tls
        spi_flash
        usb
        # CoreP4X Ethernet/SD-SPI deps, unconditional: IDF early expansion
        # collects REQUIRES without the ORCSDR_BOARD cache var, so a
        # board-conditional list is silently dropped (build2 evidence).
        esp_eth
        esp_driver_sdspi
        esp_driver_spi
    EMBED_FILES ${ORCSDR_EMBED_FILES}
    LDFRAGMENTS ${ORCSDR_LDFRAGMENTS}
    EMBED_TXTFILES
        "catalog_public_key.pem"
)
# OrcDial's radio link runs in the ESP32-C6, so only the ESP32-P4 boards have it.
target_compile_definitions(${COMPONENT_LIB} PRIVATE ORCSDR_ORCDIAL=$<STREQUAL:${_orcsdr_chip},esp32p4>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE "ORCSDR_BUILD_ID=\"${ORCSDR_BUILD_ID}\"")

option(ORCSDR_P25P2_LIVE_AUDIO "Follow P25 Phase II grants and play confirmed-clear voice" ON)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ORCSDR_P25P2_LIVE_AUDIO=$<BOOL:${ORCSDR_P25P2_LIVE_AUDIO}>)
option(ORCSDR_NXDN_BENCH_VOICE "Enable experimental clear NXDN voice on the conducted bench" OFF)
if(ORCSDR_NXDN_BENCH_VOICE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ORCSDR_NXDN_BENCH_VOICE=1)
    target_sources(${COMPONENT_LIB} PRIVATE
        "../../../components/orcsdr_nxdn_voice/src/voice_gate.cpp"
        "../../../components/orcsdr_nxdn_voice/src/facch1.cpp")
    target_include_directories(${COMPONENT_LIB} PRIVATE "../../../components/orcsdr_nxdn_voice/include")
endif()

target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
if(ORCSDR_BOARD STREQUAL "guition7")
    # Each one works around a library fault on this chip; the reasons are in board_guition7.cpp.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=i2s_channel_init_std_mode" "-Wl,--wrap=vSemaphoreDeleteWithCaps"
        "-Wl,--wrap=usb_dwc_hal_port_enable")
endif()
option(ORCSDR_MAP_STARTUP_DIAG "Measure pre-app DMA reservation; test builds only" OFF)
if(ORCSDR_MAP_STARTUP_DIAG)
    target_sources(${COMPONENT_LIB} PRIVATE "../ui/map_startup_diagnostics.cpp")
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=esp_psram_extram_reserve_dma_pool"
        "-Wl,--undefined=__wrap_esp_psram_extram_reserve_dma_pool")
endif()
option(ORCSDR_WIFI_RX_DIAG "Instrument Wi-Fi receive callbacks; test builds only" OFF)
if(ORCSDR_WIFI_RX_DIAG)
    target_sources(${COMPONENT_LIB} PRIVATE "../ui/wifi_rx_diagnostics.cpp")
    target_link_libraries(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=esp_netif_receive" "-Wl,--undefined=__wrap_esp_netif_receive")
endif()
# DSP build switches (tools/build-tab5-idf.ps1 always passes all of them, so a value
# cached by an earlier build can never leak into this one).
set(ORCSDR_DSP_AB 0 CACHE STRING "1 = Stage-1 old-vs-new DSP A/B harness (test builds only)")
set(ORCSDR_DSP_STAGE_TIMING 1 CACHE STRING "1 = per-stage DSP timing in RTL_DSP STATS")
option(ORCSDR_C6_FAULT_TEST "Enable authenticated C6 power interruption diagnostics; never ship" OFF)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    ORCSDR_BOARD_COREP4X=$<STREQUAL:${ORCSDR_BOARD},corep4x>
    ORCSDR_BOARD_WS4B=$<STREQUAL:${ORCSDR_BOARD},ws4b>
    ORCSDR_TAB5_HW=$<STREQUAL:${ORCSDR_BOARD},tab5>
    ORCSDR_BOARD_GUITION10=$<STREQUAL:${ORCSDR_BOARD},guition10>
    ORCSDR_BOARD_GUITION7=$<STREQUAL:${ORCSDR_BOARD},guition7>
    ORCSDR_BOARD_CROWPANEL9=$<STREQUAL:${ORCSDR_BOARD},crowpanel9>
    ORCSDR_NATIVE_WIFI=$<NOT:$<STREQUAL:${_orcsdr_chip},esp32p4>>
    ORCSDR_PLAIN_BOARD=${ORCSDR_PLAIN_BOARD}
    ORCSDR_GSL3680_FIRMWARE=${ORCSDR_GSL3680_FIRMWARE}
    ORCSDR_COMPACT_UI=${ORCSDR_COMPACT_UI}
    ORCSDR_MONO_SPEAKER=$<NOT:$<STREQUAL:${ORCSDR_BOARD},tab5>>
    "ORCSDR_ID_PREFIX=\"$<IF:$<STREQUAL:${ORCSDR_BOARD},tab5>,m5tab5,${ORCSDR_BOARD}>\""
    ORCSDR_HAS_EMBEDDED_C6_FIRMWARE=$<BOOL:${C6_FIRMWARE_BIN}>
    ORCSDR_DSP_AB=$<BOOL:${ORCSDR_DSP_AB}>
    ORCSDR_C6_FAULT_TEST=$<BOOL:${ORCSDR_C6_FAULT_TEST}>
    ORCSDR_DSP_STAGE_TIMING=$<BOOL:${ORCSDR_DSP_STAGE_TIMING}>
    ORCSDR_DSP_LAB=$<BOOL:${ORCSDR_DSP_LAB}>
    ORCSDR_DISPLAY_BENCH=$<BOOL:${ORCSDR_DISPLAY_BENCH}>)
if(C6_FIRMWARE_BIN AND NOT CMAKE_BUILD_EARLY_EXPANSION)
    set_property(SOURCE "../ui/wifi_service.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
        ORCSDR_C6_FIRMWARE_RAW_BYTES=${ORCSDR_C6_RAW_BYTES}u ORCSDR_C6_FIRMWARE_CRC32=${ORCSDR_C6_CRC32}u)
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:-include;orcsdr_m5_time.hpp>")

# C++ unwind tables cost about 245 KB of the app partition, and only the map code catches exceptions (bad_alloc).
# Keep them for the map_* files and everything those call into; drop them everywhere else, where nothing could catch
# anyway. A new file that uses try/catch fails to build until it is added here. The list comes from following the
# symbol references of the map_* objects; extend it when map code starts calling into another file.
set(ORCSDR_KEEP_EXCEPTIONS
    adsb_dashboard airband_catalog airband_catalog_storage airband_dashboard airband_runtime airband_scanner
    am_dashboard cb_dashboard cb_scanner clock_settings clock_sync_status dashboard_audio_control
    dashboard_registry filter_standards fm_dashboard focus_nav freq_keypad ft8_conditions ft8_dashboard ft8_dashboard_compact
    ft8_hunter ft8_info_text ft8_map_source ft8_model ft8_tuning home_dashboard keyboard_input
    compact_home compact_ui fm_dashboard_compact board_corep4x lora_channel_control lora_dashboard memory_reclaim navigation_service nvs_store orcsdr_restart
    orcsdr_storage p25_config p25_decoder_core pager_app_layer pocsag_dashboard receiver_location
    receiver_tuning_controls rf24_dashboard rf_database rtl_tcp_header_tag screen_blit screen_controller
    settings_app setup_ui board_ws4b board_guition10 board_guition7 board_crowpanel9 touch_gsl3680 sstv_archive sstv_audio_scope sstv_auto_detect sstv_dashboard sstv_modes
    sstv_receiver sstv_status sstv_tune text_editor time_service waterfall_style wifi_service)
get_target_property(_orcsdr_sources ${COMPONENT_LIB} SOURCES)
foreach(_source IN LISTS _orcsdr_sources)
    get_filename_component(_stem "${_source}" NAME_WE)
    if(_source MATCHES "[.]cpp$" AND NOT _stem MATCHES "^map_" AND NOT _stem IN_LIST ORCSDR_KEEP_EXCEPTIONS)
        set_property(SOURCE "${_source}" APPEND PROPERTY COMPILE_OPTIONS
            -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables)
    endif()
endforeach()

# The 480x480 screens cut long labels to fit their fixed boxes on purpose.
if(ORCSDR_COMPACT_UI)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=format-truncation)
endif()
