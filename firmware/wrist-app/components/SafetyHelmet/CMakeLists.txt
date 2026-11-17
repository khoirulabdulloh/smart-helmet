set(PROJ_SRC ${CMAKE_CURRENT_LIST_DIR})

file(GLOB_RECURSE PROJ_SRCS_C ${PROJ_SRC}/*.c)
file(GLOB_RECURSE PROJ_SRCS_CPP ${PROJ_SRC}/*.cpp)

idf_component_register(
    SRCS ${PROJ_SRCS_C} ${PROJ_SRCS_CPP}
    INCLUDE_DIRS ${PROJ_SRC}
    REQUIRES brookesia_core esp32_s3_touch_amoled_1_8 bsp_extra esp_driver_i2c esp_driver_gpio esp_wifi esp_timer
             nvs_flash system_status json esp_driver_usb_serial_jtag
    WHOLE_ARCHIVE
)

# Screen sleep: route every bsp_display_brightness_set() call through our wrapper
# (ssh_screen.cpp) so the brightness chosen in Settings can be restored on wake.
idf_build_set_property(LINK_OPTIONS "-Wl,--wrap=bsp_display_brightness_set" APPEND)

set_source_files_properties(
    ${PROJ_SRCS_CPP}
    PROPERTIES COMPILE_FLAGS "-Wno-missing-field-initializers"
)
