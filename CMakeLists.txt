cmake_minimum_required(VERSION 3.25)
project(faceid VERSION 0.1.0 DESCRIPTION "Face authentication for Linux" LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # for clangd / clang-tidy

option(FACEID_WERROR      "Treat warnings as errors"                 ON)
option(FACEID_SANITIZERS  "Build with AddressSanitizer + UBSan"      OFF)
option(FACEID_BUILD_TESTS "Build unit tests (needs GoogleTest)"      ON)

include(GNUInstallDirs)

# ---- Shared compiler settings: link these into every target ----------------
add_library(faceid_warnings INTERFACE)
target_compile_options(faceid_warnings INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
  -Wformat=2 -Wnull-dereference -Wdouble-promotion
  $<$<COMPILE_LANGUAGE:CXX>:-Wnon-virtual-dtor -Wold-style-cast -Woverloaded-virtual>
  $<$<BOOL:${FACEID_WERROR}>:-Werror>)

add_library(faceid_hardening INTERFACE)
target_compile_options(faceid_hardening INTERFACE
  -fstack-protector-strong -fstack-clash-protection
  $<$<NOT:$<CONFIG:Debug>>:-D_FORTIFY_SOURCE=3>)
target_link_options(faceid_hardening INTERFACE -Wl,-z,relro,-z,now)

add_library(faceid_sanitizers INTERFACE)
if(FACEID_SANITIZERS)
  target_compile_options(faceid_sanitizers INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(faceid_sanitizers INTERFACE -fsanitize=address,undefined)
endif()

add_library(faceid_settings INTERFACE)
target_link_libraries(faceid_settings INTERFACE faceid_warnings faceid_hardening faceid_sanitizers)

# ---- Components --------------------------------------------------------------
add_subdirectory(src/libfaceid)   # shared library code (static lib)
add_subdirectory(src/faceidd)     # daemon
add_subdirectory(src/cli)         # `faceid` command
add_subdirectory(pam)             # pam_faceid.so

configure_file(dist/systemd/faceidd.service dist/systemd/faceidd.service @ONLY)
install(FILES dist/config.toml DESTINATION "${CMAKE_INSTALL_SYSCONFDIR}/faceid")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/dist/systemd/faceidd.service"
  dist/systemd/faceidd.socket dist/systemd/faceidd-kde@.socket DESTINATION "${CMAKE_INSTALL_LIBDIR}/systemd/system")
install(FILES dist/kde/wake.py dist/kde/FaceidWake.qml dist/kde/plasma-6.8.1.patch dist/kde/plasma-6.8.1-down.patch
  DESTINATION "${CMAKE_INSTALL_DATADIR}/faceid/kde")
install(FILES dist/systemd/faceid-wake.service DESTINATION "${CMAKE_INSTALL_LIBDIR}/systemd/user")
install(FILES dist/pam.d/faceid-test dist/pam.d/kde-face DESTINATION "${CMAKE_INSTALL_DATADIR}/faceid/pam.d")
install(PROGRAMS models/fetch.sh DESTINATION "${CMAKE_INSTALL_DATADIR}/faceid/models")
install(FILES models/checksums.sha256 DESTINATION "${CMAKE_INSTALL_DATADIR}/faceid/models")
install(FILES dist/man/faceid.1 DESTINATION "${CMAKE_INSTALL_MANDIR}/man1")
install(FILES dist/man/faceidd.8 DESTINATION "${CMAKE_INSTALL_MANDIR}/man8")

if(FACEID_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests/unit)
endif()
