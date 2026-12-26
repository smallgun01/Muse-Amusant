# Amusant v2 (Jellii Unleashed) overlay component. Materialized into the
# pinned SDK at esp32/components/amusant by scripts/v2/Build-AmusantV2.ps1.
#
# Feature off (every CONFIG_AMUSANT_* unset): no sources, so only the include
# directory is exported and nothing is compiled or linked. ESP-IDF resolves
# requirements before Kconfig values exist, so the requirements below are only
# the ones every configuration needs. The IR-only drivers (esp_driver_rmt, esp_driver_gpio)
# are linked after registration, where CONFIG_AMUSANT_IR is known: a build
# with the feature off adds no dependency edge to them (both are part of the
# upstream build; no RMT code is linked unless CONFIG_AMUSANT_IR references it).
set(amusant_srcs "")
if(CONFIG_AMUSANT_DIAG)
    list(APPEND amusant_srcs "amusant_diag_format.c" "amusant_diag.c")
endif()
if(CONFIG_AMUSANT_IR)
    list(APPEND amusant_srcs "amusant_nec.c" "amusant_lease.c" "amusant_records.c" "amusant_ir.c" "amusant_broker.c" "amusant_ir_esp.c")
endif()
if(CONFIG_AMUSANT_IR_STORE)
    list(APPEND amusant_srcs "amusant_store.c" "amusant_store_esp.c")
endif()
if(CONFIG_AMUSANT_TOOLS)
    list(APPEND amusant_srcs "amusant_tools.c" "amusant_tools_menu.c")
endif()
if(CONFIG_AMUSANT_IR_PRESETS)
    list(APPEND amusant_srcs "amusant_ir_presets.c" "amusant_ir_long.c")
endif()
if(CONFIG_AMUSANT_IR_LEARN_LONG)
    list(APPEND amusant_srcs "amusant_ir_learn_long.c")
    if(NOT CONFIG_AMUSANT_IR_PRESETS)
        list(APPEND amusant_srcs "amusant_ir_long.c")
    endif()
endif()
if(CONFIG_AMUSANT_IR_RAW_DUMP)
    list(APPEND amusant_srcs "amusant_ir_dump.c")
endif()
if(CONFIG_AMUSANT_IR_EXT_RX)
    list(APPEND amusant_srcs "amusant_ir_ext_rx.c")
endif()
if(CONFIG_AMUSANT_IR_EXT_TX)
    list(APPEND amusant_srcs "amusant_ir_ext_tx.c" "amusant_ir_ext_tx_esp.c")
    if(CONFIG_AMUSANT_IR_EXT_RX)
        list(APPEND amusant_srcs "amusant_ir_sendcap.c")   # the send-and-capture comparator: both Grove gates
    endif()
endif()
if(CONFIG_AMUSANT_IR_MUSE)
    list(APPEND amusant_srcs "amusant_muse.c" "amusant_muse_json.c" "amusant_muse_esp.c")
endif()
if(CONFIG_AMUSANT_IR_BENCH)
    list(APPEND amusant_srcs "amusant_ir_console.c")
    if(NOT CONFIG_AMUSANT_DIAG)
        list(APPEND amusant_srcs "amusant_diag_format.c")   # amusant_diag_wired_source()
    endif()
endif()

idf_component_register(
    SRCS ${amusant_srcs}
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_timer app_update bootloader_support esp_partition
)
if(CONFIG_AMUSANT_IR)
    idf_component_get_property(amusant_rmt_lib esp_driver_rmt COMPONENT_LIB)
    idf_component_get_property(amusant_gpio_lib esp_driver_gpio COMPONENT_LIB)
    target_link_libraries(${COMPONENT_LIB} PRIVATE ${amusant_rmt_lib} ${amusant_gpio_lib})
endif()
# The store's NVS and the Muse commands' cJSON, linked after registration like the IR drivers: a dependency edge
# only when their feature is on. cJSON is a managed component of the upstream app (main/idf_component.yml), so its
# build name is espressif__cjson; the short alias 'cjson' resolves only inside REQUIRES lists.
if(CONFIG_AMUSANT_IR_STORE)
    idf_component_get_property(amusant_nvs_lib nvs_flash COMPONENT_LIB)
    target_link_libraries(${COMPONENT_LIB} PRIVATE ${amusant_nvs_lib})
endif()
if(CONFIG_AMUSANT_IR_MUSE)
    idf_component_get_property(amusant_cjson_lib espressif__cjson COMPONENT_LIB)
    target_link_libraries(${COMPONENT_LIB} PRIVATE ${amusant_cjson_lib})
endif()
