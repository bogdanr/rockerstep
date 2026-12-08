# rockerstep-sim: the firmware core on Linux with the simulated telescope, in real time, with the network
# stack. The web interface (web/dist, if built) and the catalogues are embedded like on the board.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_package(Threads REQUIRED)

set(DOB_WEB_DIST ${CMAKE_SOURCE_DIR}/web/dist)
set(DOB_CATALOG_DIR ${CMAKE_SOURCE_DIR}/data/catalog)
set(DOB_ASSETS_OUT ${CMAKE_CURRENT_BINARY_DIR}/assets)
# Re-globbed at build time, so building the web interface later re-embeds it.
file(GLOB_RECURSE DOB_ASSET_INPUTS CONFIGURE_DEPENDS ${DOB_WEB_DIST}/* ${DOB_CATALOG_DIR}/*.json)

add_custom_command(
  OUTPUT ${DOB_ASSETS_OUT}/assets_data.S ${DOB_ASSETS_OUT}/assets_table.cpp
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/gen_assets.py
          --web ${DOB_WEB_DIST} --catalog ${DOB_CATALOG_DIR} --out ${DOB_ASSETS_OUT}
  DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_assets.py ${DOB_ASSET_INPUTS}
  COMMENT "Embedding the web interface and the catalogues"
  VERBATIM)

add_executable(rockerstep-sim main.cpp ${DOB_ASSETS_OUT}/assets_data.S ${DOB_ASSETS_OUT}/assets_table.cpp)
target_link_libraries(rockerstep-sim PRIVATE dobsimworld dobcore Threads::Threads)
target_compile_options(rockerstep-sim PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${DOB_WARN}>)
