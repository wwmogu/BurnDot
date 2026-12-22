cmake_minimum_required(VERSION 3.20)
project(burndot VERSION 0.9.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

option(BURNDOT_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(BURNDOT_SANITIZE)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
     AND CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang)$"
     AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
    add_link_options(-fsanitize=address,undefined)
  else()
    message(STATUS "BURNDOT_SANITIZE=ON is unsupported: use GCC or Clang on Linux; ignoring.")
  endif()
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Sources are UTF-8 without a BOM (src/i18n.cpp holds Chinese literals). Without /utf-8 MSVC
# decodes them with the system code page. Not passed to the resource compiler.
if(MSVC)
  add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/utf-8>)
endif()

# Vendored zstd, trimmed to common/, compress/ and decompress/. The programs only decompress
# (.jsonl.zst Codex logs); the compressor is built for the tests alone.
set(ZSTD_LIB ${CMAKE_CURRENT_SOURCE_DIR}/third_party/zstd/lib)
set(ZSTD_DEFINITIONS ZSTD_LEGACY_SUPPORT=0 ZSTD_DISABLE_ASM=1 XXH_NAMESPACE=ZSTD_)
add_library(burndot_zstd STATIC
  ${ZSTD_LIB}/common/debug.c
  ${ZSTD_LIB}/common/entropy_common.c
  ${ZSTD_LIB}/common/error_private.c
  ${ZSTD_LIB}/common/fse_decompress.c
  ${ZSTD_LIB}/common/xxhash.c
  ${ZSTD_LIB}/common/zstd_common.c
  ${ZSTD_LIB}/decompress/huf_decompress.c
  ${ZSTD_LIB}/decompress/zstd_ddict.c
  ${ZSTD_LIB}/decompress/zstd_decompress_block.c
  ${ZSTD_LIB}/decompress/zstd_decompress.c
)
target_include_directories(burndot_zstd PUBLIC ${ZSTD_LIB})
target_compile_definitions(burndot_zstd PRIVATE ${ZSTD_DEFINITIONS})
add_library(burndot_zstd_compress STATIC EXCLUDE_FROM_ALL
  ${ZSTD_LIB}/compress/fse_compress.c
  ${ZSTD_LIB}/compress/hist.c
  ${ZSTD_LIB}/compress/huf_compress.c
  ${ZSTD_LIB}/compress/zstd_compress.c
  ${ZSTD_LIB}/compress/zstd_compress_literals.c
  ${ZSTD_LIB}/compress/zstd_compress_sequences.c
  ${ZSTD_LIB}/compress/zstd_compress_superblock.c
  ${ZSTD_LIB}/compress/zstd_double_fast.c
  ${ZSTD_LIB}/compress/zstd_fast.c
  ${ZSTD_LIB}/compress/zstd_lazy.c
  ${ZSTD_LIB}/compress/zstd_ldm.c
  ${ZSTD_LIB}/compress/zstd_opt.c
)
target_compile_definitions(burndot_zstd_compress PRIVATE ${ZSTD_DEFINITIONS})
target_link_libraries(burndot_zstd_compress PUBLIC burndot_zstd)
if(MSVC)
  target_compile_options(burndot_zstd PRIVATE /W0)
  target_compile_options(burndot_zstd_compress PRIVATE /W0)
else()
  target_compile_options(burndot_zstd PRIVATE -w)
  target_compile_options(burndot_zstd_compress PRIVATE -w)
endif()

# Vendored SQLite amalgamation, used only to read other programs' databases read-only
# (src/sqlite_read.cpp). No extensions, temp tables in memory, no shared cache.
add_library(burndot_sqlite STATIC third_party/sqlite/sqlite3.c)
target_include_directories(burndot_sqlite PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite)
target_compile_definitions(burndot_sqlite PRIVATE
  SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_OMIT_SHARED_CACHE SQLITE_OMIT_DEPRECATED
  SQLITE_DQS=0 SQLITE_DEFAULT_MEMSTATUS=0 SQLITE_TEMP_STORE=3)
if(MSVC)
  target_compile_options(burndot_sqlite PRIVATE /W0)
else()
  target_compile_options(burndot_sqlite PRIVATE -w)
  find_package(Threads REQUIRED)
  target_link_libraries(burndot_sqlite PUBLIC Threads::Threads)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(EMBEDDED_PRICES_INC ${CMAKE_CURRENT_BINARY_DIR}/embedded_prices.inc)
add_custom_command(
  OUTPUT ${EMBEDDED_PRICES_INC}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_prices.py
          ${CMAKE_CURRENT_SOURCE_DIR}/data/model_prices.json ${EMBEDDED_PRICES_INC}
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data/model_prices.json ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_prices.py
  VERBATIM
)

set(EMBEDDED_TZ_INC ${CMAKE_CURRENT_BINARY_DIR}/embedded_tz.inc)
add_custom_command(
  OUTPUT ${EMBEDDED_TZ_INC}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_blob.py
          ${CMAKE_CURRENT_SOURCE_DIR}/data/tzdata.bin ${EMBEDDED_TZ_INC} kEmbeddedTz
  DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data/tzdata.bin ${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_blob.py
  VERBATIM
)

# The price client is the only network code. OFF builds burndot_core, burndot_platform and the tests
# that do not call it, with no libcurl and no WinHTTP.
option(BURNDOT_WITH_NET "Build the price-update client (burndot_net)" ON)

# Pure logic: text and data in, data out. No OS headers, no file system walking, no threads.
# scripts/check_layers.py reads this list.
set(CORE_SOURCES
  src/names.cpp
  src/time.cpp
  src/claude.cpp
  src/codex.cpp
  src/grok.cpp
  src/pi.cpp
  src/dsh.cpp
  src/antigravity.cpp
  src/gemini.cpp
  src/copilot.cpp
  src/hermes.cpp
  src/qwen.cpp
  src/kimi.cpp
  src/amp.cpp
  src/droid.cpp
  src/codebuff.cpp
  src/cline.cpp
  src/goose.cpp
  src/opencode.cpp
  src/zcode.cpp
  src/openclaw.cpp
  src/omp.cpp
  src/devin.cpp
  src/mux.cpp
  src/zed.cpp
  src/forge.cpp
  src/vibe.cpp
  src/minimax.cpp
  src/pricing.cpp
  src/report_aggregation.cpp
  src/analysis.cpp
  src/report_output.cpp
  src/report_diagnose.cpp
  src/panel_model.cpp
  src/pace.cpp
  src/refresh_state.cpp
  src/ball_state.cpp
  src/pixel_font.cpp
  src/pixel_text.cpp
  src/pixel_icons.cpp
  src/pixel_shapes.cpp
  src/control_kit.cpp
  src/scan_plan.cpp
  src/account_limits.cpp
  src/agy_usage.cpp
  src/codex_rpc.cpp
  src/claude_usage.cpp
  src/skin_file.cpp
  src/i18n.cpp
  third_party/yyjson/yyjson.c
)
add_library(burndot_core STATIC ${CORE_SOURCES})
add_dependencies(burndot_core embed_prices embed_tz)
target_include_directories(burndot_core
  PUBLIC include
  PRIVATE src third_party/yyjson ${CMAKE_CURRENT_BINARY_DIR}
)
add_custom_target(embed_prices DEPENDS ${EMBEDDED_PRICES_INC})
add_custom_target(embed_tz DEPENDS ${EMBEDDED_TZ_INC})
set_source_files_properties(src/pricing.cpp PROPERTIES OBJECT_DEPENDS ${EMBEDDED_PRICES_INC})
set_source_files_properties(src/time.cpp PROPERTIES OBJECT_DEPENDS ${EMBEDDED_TZ_INC})
target_link_libraries(burndot_core PUBLIC burndot_zstd)
# The public headers need C++20 (std::span), also in a parent project that set no standard.
target_compile_features(burndot_core PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(burndot_core PRIVATE /W4)
else()
  target_compile_options(burndot_core PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_source_files_properties(third_party/yyjson/yyjson.c PROPERTIES COMPILE_OPTIONS "-w")
if(MSVC)
  set_source_files_properties(third_party/yyjson/yyjson.c PROPERTIES COMPILE_OPTIONS "/W0")
endif()

# Every public header compiles on its own: one translation unit per header, built with the core.
file(GLOB BURNDOT_PUBLIC_HEADERS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/burndot/*.hpp)
set(BURNDOT_HEADER_CHECKS)
foreach(header ${BURNDOT_PUBLIC_HEADERS})
  get_filename_component(header_name ${header} NAME)
  set(header_check ${CMAKE_CURRENT_BINARY_DIR}/header_check/${header_name}.cpp)
  file(CONFIGURE OUTPUT ${header_check} CONTENT "#include \"burndot/${header_name}\"\n")
  list(APPEND BURNDOT_HEADER_CHECKS ${header_check})
endforeach()
add_library(burndot_header_check OBJECT ${BURNDOT_HEADER_CHECKS})
target_include_directories(burndot_header_check PRIVATE include)
if(MSVC)
  target_compile_options(burndot_header_check PRIVATE /W4)
else()
  target_compile_options(burndot_header_check PRIVATE -Wall -Wextra -Wpedantic)
endif()

# File IO on top of the core: log discovery and reading, paths and settings files, the usage
# cache and the scan driver with its thread pool. Depends on burndot_core, never the reverse.
add_library(burndot_platform STATIC
  src/files.cpp
  src/roaming.cpp
  src/paths.cpp
  src/load.cpp
  src/skin_store.cpp
  src/account_limits_file.cpp
  src/sqlite_read.cpp
)
target_link_libraries(burndot_platform PUBLIC burndot_core)
target_link_libraries(burndot_platform PRIVATE burndot_sqlite)
target_include_directories(burndot_platform PRIVATE src third_party/yyjson)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(burndot_platform PUBLIC Threads::Threads)
endif()
if(MSVC)
  target_compile_options(burndot_platform PRIVATE /W4)
else()
  target_compile_options(burndot_platform PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Depends on burndot_platform. Neither the core nor the platform library depends on this one.
# WinHTTP and libcurl are linked here and nowhere else.
if(BURNDOT_WITH_NET)
  add_library(burndot_net STATIC src/price_update.cpp)
  target_link_libraries(burndot_net PUBLIC burndot_platform)
  target_include_directories(burndot_net PRIVATE src third_party/yyjson)
  if(MSVC)
    target_compile_options(burndot_net PRIVATE /W4)
  else()
    target_compile_options(burndot_net PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(WIN32)
    target_link_libraries(burndot_net PRIVATE winhttp)
  else()
    find_package(CURL QUIET)
    if(NOT CURL_FOUND)
      message(FATAL_ERROR
        "libcurl was not found, so burndot_net cannot be built. "
        "Install the development package (Debian/Ubuntu: libcurl4-openssl-dev) "
        "or reconfigure with -DBURNDOT_WITH_NET=OFF to build burndot_core and the "
        "tests that do not update prices.")
    endif()
    target_link_libraries(burndot_net PRIVATE CURL::libcurl)
  endif()
else()
  message(STATUS "BURNDOT_WITH_NET is OFF: not building burndot_net, the programs, the price-update tests, or the CLI golden test")
endif()

# Two Windows programs. burndot.exe is the GUI subsystem floating ball and does
# not run commands. burndot-cli.exe is the console subsystem and owns stdout.
# A console subsystem is what makes `> file` and pipes work. No handle rebinding.
# Both call update_prices, so neither exists without burndot_net.
if(BURNDOT_WITH_NET AND WIN32)
  # The manifest version is filled in from the project version.
  set(BURNDOT_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/app.manifest")
  configure_file(ui/app.manifest.in ${BURNDOT_MANIFEST} @ONLY)
  string(REPLACE "." "," BURNDOT_VERSION_CSV "${PROJECT_VERSION}")
  # The copyright line in the file properties comes from LICENSE, so the owner is named in one place.
  file(STRINGS LICENSE BURNDOT_COPYRIGHT REGEX "^Copyright \\(c\\)" LIMIT_COUNT 1)
  set(BURNDOT_ICON "${CMAKE_CURRENT_SOURCE_DIR}/ui/burndot.ico")
  configure_file(ui/app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/burndot.rc @ONLY)
  configure_file(ui/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/burndot_version.rc @ONLY)
  add_executable(burndot WIN32
    ui/win_app.cpp ui/app_ball.cpp ui/app_card.cpp ui/app_dialogs.cpp ui/app_fonts.cpp ui/app_refresh.cpp
    ui/app_setup.cpp ui/app_tray.cpp ui/ball_window.cpp ui/panel_window.cpp
    ui/settings_window.cpp ui/settings_pages.cpp ui/details_window.cpp ui/details_view.cpp ui/report_window.cpp
    ui/dialog_paint.cpp ui/action_strip.cpp
    ui/dpi.cpp ui/surface.cpp ui/panel_paint.cpp ui/source_row.cpp ui/access.cpp ui/pixel_text.cpp
    ui/control_kit.cpp ui/agy_probe.cpp ui/hidden_process.cpp ui/codex_probe.cpp ui/claude_probe.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/burndot.rc
    ${CMAKE_CURRENT_BINARY_DIR}/burndot_version.rc)
  add_executable(burndot-cli cli/cli.cpp cli/win_main.cpp ${CMAKE_CURRENT_BINARY_DIR}/burndot_version.rc)
elseif(BURNDOT_WITH_NET)
  add_executable(burndot cli/cli.cpp cli/posix_main.cpp)
endif()
if(BURNDOT_WITH_NET)
  target_link_libraries(burndot PRIVATE burndot_platform burndot_net)
  target_include_directories(burndot PRIVATE src third_party/yyjson)
  if(WIN32)
    target_compile_definitions(burndot PRIVATE
      NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _WIN32_WINNT=0x0A00
    )
    target_link_libraries(burndot PRIVATE d2d1 dwrite windowscodecs ole32 oleaut32 uuid shell32 comctl32 gdi32 user32 uxtheme dwmapi)
    target_link_libraries(burndot-cli PRIVATE burndot_platform burndot_net shell32)
    target_include_directories(burndot-cli PRIVATE src third_party/yyjson)
    target_compile_definitions(burndot-cli PRIVATE
      NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _WIN32_WINNT=0x0A00
    )
    if(MINGW)
      target_link_options(burndot PRIVATE -static-libgcc -static-libstdc++ -mwindows)
      target_link_options(burndot-cli PRIVATE -static-libgcc -static-libstdc++ -mconsole)
      target_compile_options(burndot PRIVATE -Wall -Wextra -Wpedantic)
      target_compile_options(burndot-cli PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    # The resource script already embeds the DPI manifest. MSVC would add a second one.
    # The console program has no resource script, so it keeps the linker's default manifest.
    if(MSVC)
      target_link_options(burndot PRIVATE "/MANIFEST:NO")
      # 0x800 = LOAD_LIBRARY_SEARCH_SYSTEM32: the loader resolves the programs' DLL imports from
      # System32 only, so a DLL planted next to an extracted zip (e.g. in Downloads) is never loaded.
      target_link_options(burndot PRIVATE "/DEPENDENTLOADFLAG:0x800")
      target_link_options(burndot-cli PRIVATE "/DEPENDENTLOADFLAG:0x800")
      target_compile_options(burndot PRIVATE /W4)
      target_compile_options(burndot-cli PRIVATE /W4)
    endif()
  else()
    target_compile_options(burndot PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endif()

# Tests cover the core library on every platform. burndot_tests does not link
# burndot_net. tests/test_price_update.cpp is the only test target that does.
# tests/test_cli.cpp runs the command-line program through a POSIX shell, so it
# is left out on Windows and when the programs are not built.
#
# Another project that adds this directory (add_subdirectory or FetchContent) wants the libraries
# only, so the tests are on by default only when BurnDot is the top-level project.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  option(BURNDOT_BUILD_TESTS "Build the tests and register them with CTest" ON)
else()
  option(BURNDOT_BUILD_TESTS "Build the tests and register them with CTest" OFF)
endif()
if(NOT BURNDOT_BUILD_TESTS)
  return()
endif()
enable_testing()
set(TEST_SOURCES
  tests/test_main.cpp
  tests/test_claude.cpp
  tests/test_gemini.cpp
  tests/test_copilot.cpp
  tests/test_hermes.cpp
  tests/test_qwen.cpp
  tests/test_kimi.cpp
  tests/test_amp.cpp
  tests/test_droid.cpp
  tests/test_codebuff.cpp
  tests/test_cline.cpp
  tests/test_goose.cpp
  tests/test_opencode.cpp
  tests/test_kilo.cpp
  tests/test_zcode.cpp
  tests/test_openclaw.cpp
  tests/test_omp.cpp
  tests/test_devin.cpp
  tests/test_mux.cpp
  tests/test_zed.cpp
  tests/test_forge.cpp
  tests/test_vibe.cpp
  tests/test_minimax.cpp
  tests/test_codex_grok.cpp
  tests/test_codex_stream.cpp
  tests/test_codex_limit.cpp
  tests/test_account_limits.cpp
  tests/test_agy_usage.cpp
  tests/test_codex_rpc.cpp
  tests/test_claude_usage.cpp
  tests/test_report.cpp
  tests/test_scrub_canary.cpp
  tests/test_geometry.cpp
  tests/test_sources.cpp
  tests/test_sqlite_read.cpp
  tests/test_fixes.cpp
  tests/test_panel_model.cpp
  tests/test_pace.cpp
  tests/test_analysis.cpp
  tests/test_refresh_state.cpp
  tests/test_ball_state.cpp
  tests/test_skin.cpp
  tests/test_skin_file.cpp
  tests/test_skin_store.cpp
  tests/test_pixel.cpp
  tests/test_pixel_text.cpp
  tests/test_control_kit.cpp
  tests/test_source_health.cpp
)
if(NOT WIN32)
  list(APPEND TEST_SOURCES tests/test_privacy.cpp)
  if(BURNDOT_WITH_NET)
    list(APPEND TEST_SOURCES tests/test_cli.cpp)
  endif()
endif()
add_executable(burndot_tests ${TEST_SOURCES})
target_link_libraries(burndot_tests PRIVATE burndot_platform burndot_zstd_compress burndot_sqlite)
target_include_directories(burndot_tests PRIVATE ${CMAKE_CURRENT_BINARY_DIR} tests)
target_compile_definitions(burndot_tests PRIVATE BURNDOT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
  target_compile_options(burndot_tests PRIVATE /W4)
  target_compile_definitions(burndot_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  target_compile_options(burndot_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()
if(BURNDOT_WITH_NET AND NOT WIN32)
  file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/cli_path.h
       CONTENT "#define BURNDOT_CLI R\"($<TARGET_FILE:burndot>)\"\n")
  add_dependencies(burndot_tests burndot)
endif()
add_test(NAME unit COMMAND burndot_tests)
if(BURNDOT_WITH_NET)
  add_executable(burndot_net_tests tests/test_main.cpp tests/test_price_update.cpp)
  target_link_libraries(burndot_net_tests PRIVATE burndot_net)
  target_include_directories(burndot_net_tests PRIVATE tests)
  if(MSVC)
    target_compile_options(burndot_net_tests PRIVATE /W4)
    target_compile_definitions(burndot_net_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  else()
    target_compile_options(burndot_net_tests PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME price_update COMMAND burndot_net_tests)
  # cli/cli.cpp calls update_prices, so the golden CLI links burndot_net and is
  # omitted with the price client.
  add_executable(burndot_golden_cli tests/golden_fixture.cpp cli/cli.cpp)
  target_include_directories(burndot_golden_cli PRIVATE cli)
  target_link_libraries(burndot_golden_cli PRIVATE burndot_platform burndot_net burndot_zstd_compress burndot_sqlite)
  if(MSVC)
    target_compile_options(burndot_golden_cli PRIVATE /W4)
  else()
    target_compile_options(burndot_golden_cli PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME cli_golden COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cli_golden.py
           $<TARGET_FILE:burndot_golden_cli>)
endif()
# The privacy gate (network isolation and personal data) also runs with the tests.
add_test(NAME privacy COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_privacy.py)
add_test(NAME privacy_account_names COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_personal_data.py)
add_test(NAME privacy_commit_emails COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_commit_emails.py)
add_test(NAME layers COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_layers.py)
add_test(NAME check_scripts COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_check_scripts.py)
add_test(NAME repo_consistency COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_repo.py)
add_test(NAME repo_consistency_examples COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_check_repo.py)
add_test(NAME ui_colours COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_colors.py)
add_test(NAME ui_colours_examples COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_check_colors.py)

# Windows only: renders the card and the ball off-screen to PNG files from fixed synthetic inputs,
# through the same painters as burndot.exe. The pictures are review material for ui/ changes; the
# test only checks that every picture could be drawn and written. Output: <build>/card-shots/.
if(WIN32)
  add_executable(burndot_card_shots
    ui/card_shots.cpp ui/ball_window.cpp ui/panel_window.cpp ui/panel_paint.cpp ui/source_row.cpp
    ui/access.cpp ui/dpi.cpp ui/pixel_text.cpp ui/control_kit.cpp ui/settings_pages.cpp ui/details_view.cpp)
  target_link_libraries(burndot_card_shots PRIVATE burndot_platform
    d2d1 dwrite windowscodecs ole32 oleaut32 uuid gdi32 user32)
  target_compile_definitions(burndot_card_shots PRIVATE
    NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _WIN32_WINNT=0x0A00
    BURNDOT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  if(MSVC)
    target_compile_options(burndot_card_shots PRIVATE /W4)
  else()
    target_compile_options(burndot_card_shots PRIVATE -Wall -Wextra -Wpedantic)
    target_link_options(burndot_card_shots PRIVATE -municode)
  endif()
  add_test(NAME card_shots COMMAND burndot_card_shots ${CMAKE_CURRENT_BINARY_DIR}/card-shots)
endif()
