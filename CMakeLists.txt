cmake_minimum_required(VERSION 3.23)

cmake_policy(SET CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)

set(PRODUCT_NAME "ExteriorSoundBridge")
project(${PRODUCT_NAME} VERSION 0.6.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED COMMONLIB_SSE_FOLDER)
    if(DEFINED ENV{COMMONLIB_SSE_FOLDER})
        set(COMMONLIB_SSE_FOLDER "$ENV{COMMONLIB_SSE_FOLDER}")
    else()
        set(COMMONLIB_SSE_FOLDER "${CMAKE_CURRENT_SOURCE_DIR}/../donors/CommonLibSSE-NG-alandtse")
    endif()
endif()

set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "Disable Xbyak" FORCE)
set(SKSE_SUPPORT_PATCH_SAFETY OFF CACHE BOOL "Disable FetchContent minhook check" FORCE)
set(COMMONLIB_ENABLE_IPO OFF CACHE BOOL "Disable LTCG for fast Release builds" FORCE)
set(ENABLE_SKYRIM_SE ON CACHE BOOL "Enable Skyrim SE (1.5.97)" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "Enable Skyrim AE" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "Enable Skyrim VR" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "Disable tests" FORCE)

find_package(spdlog CONFIG REQUIRED)

add_subdirectory("${COMMONLIB_SSE_FOLDER}" ${CMAKE_CURRENT_BINARY_DIR}/_deps/clib-build)
get_target_property(COMMONLIB_SRC_DIR CommonLibSSE SOURCE_DIR)
include(${COMMONLIB_SRC_DIR}/cmake/CommonLibSSE.cmake)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "src/*.cpp")
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "include/*.h")

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/ExteriorSoundBridgeVersion.h @ONLY)

add_commonlibsse_plugin(
    ${PROJECT_NAME}
    NAME "ExteriorSoundBridge"
    AUTHOR "Alhimik"
    VERSION ${PROJECT_VERSION}
    MINIMUM_SKSE_VERSION 0.0.0.0
    USE_ADDRESS_LIBRARY
    SOURCES ${SOURCES} ${HEADERS} ${CMAKE_CURRENT_BINARY_DIR}/version.rc
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_precompile_headers(${PROJECT_NAME} PRIVATE include/PCH.h)
target_compile_definitions(${PROJECT_NAME} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /W4)
endif()
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/extern/SKSEMenuFramework
    ${CMAKE_CURRENT_BINARY_DIR}/generated
)
target_link_libraries(${PROJECT_NAME} PRIVATE spdlog::spdlog)

# The mod's meta.ini carries the build's own version: generated, so the two can't drift apart.
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/config/meta.ini.in" "${CMAKE_CURRENT_BINARY_DIR}/generated/meta.ini" @ONLY)

# Deployment: ESB_DEPLOY_DIR (SE) and ESB_DEPLOY_DIR_AE = the MO2 mod's folders (empty = no deploy).
# The INI is overwritten with every build: the plugin only reads it, and what the menu changes goes
# to ExteriorSoundBridge.user.ini beside it. A meta.ini already there is MO2's own and is kept.
set(ESB_DEPLOY_DIR "" CACHE PATH "MO2 mod folder to deploy into (SE)")
set(ESB_DEPLOY_DIR_AE "" CACHE PATH "MO2 mod folder to deploy into (AE)")
foreach(_deploy_dir IN ITEMS ${ESB_DEPLOY_DIR} ${ESB_DEPLOY_DIR_AE})
    set(_plugins "${_deploy_dir}/SKSE/Plugins")
    add_custom_command(
        TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_plugins}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${_plugins}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/config/ExteriorSoundBridge.ini" "${_plugins}/ExteriorSoundBridge.ini"
        COMMAND ${CMAKE_COMMAND} "-DSRC=${CMAKE_CURRENT_BINARY_DIR}/generated/meta.ini" "-DDST=${_deploy_dir}/meta.ini" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyIfMissing.cmake"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${_deploy_dir}/LICENSE"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_LICENSES.md" "${_deploy_dir}/THIRD_PARTY_LICENSES.md"
        COMMENT "Deploying ExteriorSoundBridge ${PROJECT_VERSION} to ${_deploy_dir}"
        VERBATIM
    )
endforeach()
