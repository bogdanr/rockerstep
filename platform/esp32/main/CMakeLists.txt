set(DOB_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)
get_filename_component(DOB_ROOT ${DOB_ROOT} ABSOLUTE)

set(srcs main.cpp esp_hal.cpp usb_serial.cpp)
set(gen_dir ${CMAKE_CURRENT_BINARY_DIR}/assets)
set(gen_srcs ${gen_dir}/assets_data.S ${gen_dir}/assets_table.cpp)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
  include(${DOB_ROOT}/core/sources.cmake)
  if(CONFIG_DOB_QEMU)
    list(APPEND srcs board_sim.cpp net_eth.cpp eth_qemu.c
         ${DOB_ROOT}/platform/sim/sim_world.cpp
         ${DOB_ROOT}/platform/sim/sim_hal.cpp
         ${DOB_ROOT}/platform/sim/sim_rpc.cpp)
  else()
    list(APPEND srcs board_e4.cpp net_wifi.cpp)
  endif()
endif()

idf_component_register(
  SRCS ${srcs} ${DOB_CORE_SOURCES} ${gen_srcs}
  INCLUDE_DIRS . ${DOB_ROOT}/core ${DOB_ROOT}/platform/sim
  REQUIRES esp_driver_gpio esp_driver_gptimer esp_driver_rmt esp_driver_spi esp_driver_uart esp_driver_ledc
           esp_adc esp_wifi esp_netif esp_event esp_eth esp_timer nvs_flash app_update esp_app_format lwip)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-unused-parameter -Werror)
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wshadow>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE DOB_ESP32=1)

# Embedded web interface and catalogues (tools/gen_assets.py; gzip, ETags, .incbin).
idf_build_get_property(python PYTHON)
file(GLOB_RECURSE web_files CONFIGURE_DEPENDS ${DOB_ROOT}/web/dist/*)
file(GLOB cat_files CONFIGURE_DEPENDS ${DOB_ROOT}/data/catalog/*.json)
add_custom_command(
  OUTPUT ${gen_srcs}
  COMMAND ${python} ${DOB_ROOT}/tools/gen_assets.py --web ${DOB_ROOT}/web/dist --catalog ${DOB_ROOT}/data/catalog
          --out ${gen_dir}
  DEPENDS ${DOB_ROOT}/tools/gen_assets.py ${web_files} ${cat_files}
  COMMENT "Embedding the web interface and catalogues"
  VERBATIM)
add_custom_target(dob_assets DEPENDS ${gen_srcs})
add_dependencies(${COMPONENT_LIB} dob_assets)
set_property(DIRECTORY "${COMPONENT_DIR}" APPEND PROPERTY ADDITIONAL_CLEAN_FILES ${gen_dir})
