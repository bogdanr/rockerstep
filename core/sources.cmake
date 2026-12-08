# Portable core sources, shared by the host build and the ESP-IDF component.
set(DOB_CORE_DIR ${CMAKE_CURRENT_LIST_DIR})
file(GLOB DOB_CORE_SOURCES CONFIGURE_DEPENDS
  ${DOB_CORE_DIR}/util/*.cpp
  ${DOB_CORE_DIR}/astro/*.cpp
  ${DOB_CORE_DIR}/model/*.cpp
  ${DOB_CORE_DIR}/motion/*.cpp
  ${DOB_CORE_DIR}/hw/*.cpp
  ${DOB_CORE_DIR}/net/*.cpp
  ${DOB_CORE_DIR}/proto/*.cpp
  ${DOB_CORE_DIR}/app/*.cpp
)
