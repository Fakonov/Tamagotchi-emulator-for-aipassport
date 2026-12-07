cmake_minimum_required(VERSION 3.16)

# 版本号唯一来源：version.txt。
# ESP-IDF 默认用 `git describe` 填 esp_app_desc 的版本串，不提交就永远是
# "v1.1.0-1-gxxxx-dirty"，和交付文件名对不上。这里显式读 version.txt，
# 让镜像内部版本、dist 文件名、里程碑目录三者一致。
file(READ "${CMAKE_CURRENT_LIST_DIR}/version.txt" TAMA_VER)
string(STRIP "${TAMA_VER}" TAMA_VER)
set(PROJECT_VER "${TAMA_VER}")
# CMake only re-reads this file when it decides to configure again.  Without
# the dependency below, bumping version.txt alone leaves esp_app_desc on the
# previous string: V1.2.2's image still reported 1.2.0 at offset 0x30 because
# nothing in the build graph had changed.  Pin the file as a configure
# dependency so the version really has one source.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/version.txt")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(FoloToy-AI-Passport)

# The settings panel prints "SETTINGS V<x.y.z>" and the boot log prints the
# same string.  Both used a hand-written literal in digimon_app.c that stopped
# at V1.1.4 while version.txt / esp_app_desc kept moving -- the panel showed
# V1.1.4 on a V1.2.4 image.  Pass the one source through as a macro so the
# third copy disappears.
add_compile_definitions(TAMA_VER_STR="${TAMA_VER}")
