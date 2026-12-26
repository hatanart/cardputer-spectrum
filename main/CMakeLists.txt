idf_component_register(
    SRCS main.c radio.c spectrum.c view.c
         esp-sdr/rx_recalibration.c esp-sdr/rx_calibration_state.c esp-sdr/rx_gain_verify.c
    PRIV_INCLUDE_DIRS . esp-sdr
    PRIV_REQUIRES esp_wifi esp_phy esp_event esp_timer esp_hw_support
                  esp_driver_gpio esp_driver_spi esp_lcd)

# ESP-SDR's hooks into the PHY library, and a check that nothing is linked into the capture bank.
target_link_options(${COMPONENT_LIB} INTERFACE
    "-T${CMAKE_CURRENT_LIST_DIR}/sram_guard.ld"
    "-Wl,--wrap=chip_v7_set_chan_ana" "-Wl,--wrap=set_rx_gain_table")
include("esp-sdr/rx_calibration_link.cmake")
