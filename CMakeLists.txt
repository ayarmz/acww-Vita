cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "VitaSDK toolchain")
  else()
    message(FATAL_ERROR "Please define the VITASDK environment variable")
  endif()
endif()

project(acww_vita C CXX ASM)

set(VITA_APP_NAME "Animal Crossing: Wild World")
set(VITA_TITLEID  "ACWW00001")
set(VITA_DATA_DIR "acww")
set(VITA_VERSION  "00.90")

if(DEFINED ENV{VITASDK})
  set(_vitasdk_dir "$ENV{VITASDK}")
else()
  get_filename_component(_vitasdk_share "${CMAKE_TOOLCHAIN_FILE}" DIRECTORY)
  set(_vitasdk_dir "${_vitasdk_share}/..")
endif()
include("${_vitasdk_dir}/share/vita.cmake" REQUIRED)

# Phase 2 preparation: check whether vitaGL is available in this VitaSDK toolchain.
find_path(VITAGL_INCLUDE_DIR vitaGL.h
  HINTS "${_vitasdk_dir}/arm-vita-eabi/include"
)
find_library(VITAGL_LIBRARY NAMES vitaGL
  HINTS "${_vitasdk_dir}/arm-vita-eabi/lib"
)
if(VITAGL_INCLUDE_DIR AND VITAGL_LIBRARY)
  message(STATUS "vitaGL found: header=${VITAGL_INCLUDE_DIR}, lib=${VITAGL_LIBRARY}")
  set(ACWW_HAVE_VITAGL TRUE)
else()
  message(STATUS "vitaGL NOT found in VitaSDK (header=${VITAGL_INCLUDE_DIR}, lib=${VITAGL_LIBRARY})")
  set(ACWW_HAVE_VITAGL FALSE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ATTRIBUTE2=12 requests extra physical main RAM mode on PS Vita.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")

# Common Vita ARMv7-A / NEON compile flags & definitions.
add_compile_definitions(
  __vita__=1
  HOST=1
  HOST_MEM_RUNTIME_ALIGN=1
  VITA_TITLEID_STR=\"${VITA_TITLEID}\"
  VITA_DATA_DIR_STR=\"${VITA_DATA_DIR}\"
  VITA_APP_NAME_STR=\"${VITA_APP_NAME}\"
  # async snd7 thread
  VITA_SND7_THREAD=1
)

option(ACWW_VITA_PERF_LOG "Enable Vita performance logger (ux0:data/acww/perf.log)" OFF)
option(ACWW_VITA_BOOT_LOG "Enable Vita boot logger (ux0:data/acww/boot.log)" ON)
if(ACWW_VITA_PERF_LOG)
  add_compile_definitions(ACWW_VITA_PERF_LOG=1)
endif()
if(NOT ACWW_VITA_BOOT_LOG)
  add_compile_definitions(ACWW_VITA_NO_BOOT_LOG=1)
endif()

add_compile_options(
  -mcpu=cortex-a9
  -mfpu=neon
  -mfloat-abi=hard
  -ffp-contract=off
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
)

add_library(acww_plat_vita STATIC
  modern/host/plat_vita.c
  modern/host/frontend_vita.c
  modern/host/vita_port.c
  modern/host/vita_config.c
  modern/host/vita_menu.c
  modern/host/vita_perf.c
)
target_compile_options(acww_plat_vita PRIVATE -O3)

# Optional: render 3D through vitaGL instead of the CPU framebuffer path (needs vitaGL)
option(ACWW_VITAGL_RENDER "Use vitaGL 3D backend" OFF)
if(ACWW_VITAGL_RENDER AND ACWW_HAVE_VITAGL)
  target_compile_definitions(acww_plat_vita PRIVATE ACWW_VITAGL_RENDER=1)
  target_include_directories(acww_plat_vita PRIVATE ${VITAGL_INCLUDE_DIR})
endif()
target_include_directories(acww_plat_vita PRIVATE
  modern/host
  include
)

set(ACWW_HOST_SOURCES
  modern/host/card.c
  modern/host/coro.c
  modern/host/coro_switch.S
  modern/host/frontend.c
  modern/host/frontend_ui.c
  modern/host/gaps_code.c
  modern/host/guards.c
  modern/host/hw.c
  modern/host/main.c
  modern/host/melon_none.c
  modern/host/mem.c
  modern/host/newdelete.cpp
  modern/host/os.c
  modern/host/overlay.c
  modern/host/plat_common.c
  modern/host/port_lang.c
  modern/host/ptr32.c
  modern/host/pxi7.c
  modern/host/render.c
  modern/host/sdk.c
  modern/host/vram.c
  modern/host/wm7.c
  modern/host/gpu2d/gpu2d.c
  modern/host/gpu2d/gpu2d_bg.c
  modern/host/gpu2d/gpu2d_obj.c
  modern/host/gpu3d/gpu3d_geom.c
  modern/host/gpu3d/gpu3d_raster.c
  modern/host/snd7/channel.c
  modern/host/snd7/driver.c
  modern/host/snd7/exchannel.c
  modern/host/snd7/output.c
  modern/host/snd7/seq.c
  modern/host/snd7/spu.c
  modern/gen/gaps.c
  modern/gen/overlay_table.c
)

if(ACWW_HAVE_VITAGL)
  list(APPEND ACWW_HOST_SOURCES modern/host/gpu3d/gpu3d_vitagl.c)
endif()

option(ACWW_PROF "Sampling profiler (instruments game code)" OFF)
if(ACWW_PROF)
  list(APPEND ACWW_HOST_SOURCES modern/host/prof_vita.c)
endif()
add_library(acww_host OBJECT ${ACWW_HOST_SOURCES})
if(ACWW_HAVE_VITAGL)
  target_compile_definitions(acww_host PRIVATE ACWW_HAVE_VITAGL=1)
  if(ACWW_VITAGL_RENDER)
    target_compile_definitions(acww_host PRIVATE ACWW_VITAGL_RENDER=1)
  endif()
  target_include_directories(acww_host PRIVATE ${VITAGL_INCLUDE_DIR})
endif()
target_compile_options(acww_host PRIVATE -O3)
set_source_files_properties(
  modern/host/render.c
  modern/host/gpu2d/gpu2d.c
  modern/host/gpu2d/gpu2d_bg.c
  modern/host/gpu2d/gpu2d_obj.c
  modern/host/gpu3d/gpu3d_geom.c
  modern/host/gpu3d/gpu3d_raster.c
  modern/host/gpu3d/gpu3d_vitagl.c
  modern/host/snd7/channel.c
  modern/host/snd7/driver.c
  modern/host/snd7/exchannel.c
  modern/host/snd7/output.c
  modern/host/snd7/seq.c
  modern/host/snd7/spu.c
  PROPERTIES COMPILE_OPTIONS "-O3"
)
target_include_directories(acww_host PRIVATE
  modern/host
  modern/host/gpu2d
  modern/host/gpu3d
  modern/host/snd7
  include
)

file(GLOB_RECURSE ACWW_GAME_SOURCES
  "src/*.c"
  "src/*.cpp"
)

add_library(acww_game OBJECT
  modern/link/game_begin.c
  ${ACWW_GAME_SOURCES}
  modern/ds/overlays.c
  modern/ds/runtime.c
  modern/gen/shared_calls.c
  modern/gen/shared_table.c
  modern/link/game_end.c
)
if(VITA)
  target_sources(acww_game PRIVATE modern/host/vita_outdoor_ftr.cpp)
endif()
target_compile_definitions(acww_game PRIVATE
  MODERN=1
  GAME_VERSION_USA=1
)
if(ACWW_PROF)
  target_compile_options(acww_game PRIVATE -finstrument-functions)
endif()
target_compile_options(acww_game PRIVATE
  -O3
  -fno-builtin
  -fno-short-enums
  -fsigned-char
  -fshort-wchar
  -ffreestanding
  -fno-strict-aliasing
  -falign-functions=4
  -w
  "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/include/host_libc_rename.h\""
  $<$<COMPILE_LANGUAGE:C>:-std=gnu11>
  $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++14>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-use-cxa-atexit>
  $<$<COMPILE_LANGUAGE:CXX>:-fno-sized-deallocation>
  $<$<COMPILE_LANGUAGE:CXX>:-fcheck-new>
)
set_source_files_properties(
  src/autoload_2/unk_02133ad0.cpp
  src/autoload_2/unk_02133b68.cpp
  src/autoload_2/unk_02133d04.cpp
  src/autoload_2/unk_02134d70.cpp
  src/autoload_2/unk_0213510c.cpp
  PROPERTIES COMPILE_OPTIONS "-funsigned-char"
)
# Compile hot 3D/math/drawing units at -O3 for 60 FPS outdoor town performance on Vita
file(GLOB ACWW_ITCM_HOT_SOURCES "src/itcm/*.c" "src/itcm/*.cpp")
set_source_files_properties(
  ${ACWW_ITCM_HOT_SOURCES}
  src/autoload_2/unk_020ed4bc.cpp
  src/main/unk_02004558.cpp
  src/main/unk_02004558_extra.cpp
  src/main/unk_020119cc.cpp
  src/main/unk_0203a0cc.cpp
  src/main/unk_0203ecec.cpp
  src/main/unk_02053848.cpp
  src/main/unk_02055200.cpp
  src/ov003/unk_ov003_022192b4.cpp
  PROPERTIES COMPILE_OPTIONS "-O3"
)
target_include_directories(acww_game PRIVATE
  include
  src
)

add_executable(${PROJECT_NAME}
  $<TARGET_OBJECTS:acww_game>
  $<TARGET_OBJECTS:acww_host>
)

target_link_options(${PROJECT_NAME} PRIVATE
  "LINKER:--defsym=__sce_headroom=0x10000"
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  acww_plat_vita
  SceLibKernel_stub
  SceSysmem_stub
  SceDisplay_stub
  SceCtrl_stub
  SceTouch_stub
  SceAudio_stub
  ScePower_stub
  SceIofilemgr_stub
  SceAppUtil_stub
  SceCommonDialog_stub
  m
)

if(ACWW_HAVE_VITAGL)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    ${VITAGL_LIBRARY}
    mathneon
    vitashark
    SceShaccCg_stub
    SceShaccCgExt
    taihen_stub
    SceGxm_stub
    SceAppMgr_stub
    SceAppUtil_stub
    SceCommonDialog_stub
    SceSysmodule_stub
    SceKernelDmacMgr_stub
    SceDisplay_stub
    SceCtrl_stub
    SceLibKernel_stub
    SceSysmem_stub
    m
  )
endif()

vita_create_self(eboot.bin ${PROJECT_NAME} UNSAFE)
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/pic0.png sce_sys/pic0.png
  FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE sce_sys/livearea/contents/frame1.png sce_sys/livearea/contents/frame1.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
)
