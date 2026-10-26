cmake_minimum_required(VERSION 3.16)
set(IDF_TARGET esp32p4)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lyrics_p4)

# 按板级 origin/main 显式启动 Hosted，防止构造函数提前占用 SDMMC。
idf_component_get_property(hosted_lib espressif__esp_hosted COMPONENT_LIB)
get_target_property(hosted_sources ${hosted_lib} SOURCES)
list(FILTER hosted_sources EXCLUDE REGEX "port_esp_hosted_host_init\\.c$")
set_property(TARGET ${hosted_lib} PROPERTY SOURCES "${hosted_sources}")
