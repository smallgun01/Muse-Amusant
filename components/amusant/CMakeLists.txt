# Amusant v2 (Jellii Unleashed) overlay component. Materialized into the
# pinned SDK at esp32/components/amusant by scripts/v2/Build-AmusantV2.ps1.
#
# Feature off (every CONFIG_AMUSANT_* unset): no sources, so only the include
# directory is exported and nothing is compiled or linked. The requirements
# below are unconditional because ESP-IDF resolves requirements before
# Kconfig values exist; esp_driver_rmt is already part of the upstream build
# (no RMT code is linked unless CONFIG_AMUSANT_IR references it).
set(amusant_srcs "")
if(CONFIG_AMUSANT_DIAG)
    list(APPEND amusant_srcs "amusant_diag_format.c" "amusant_diag.c")
endif()
if(CONFIG_AMUSANT_IR)
    list(APPEND amusant_srcs "amusant_nec.c" "amusant_lease.c" "amusant_ir.c" "amusant_broker.c" "amusant_ir_esp.c")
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
    PRIV_REQUIRES esp_timer app_update bootloader_support esp_partition esp_driver_rmt esp_driver_gpio
)
