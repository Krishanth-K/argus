find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(TOML REQUIRED IMPORTED_TARGET tomlplusplus)
find_package(Threads REQUIRED)

add_library(faceid_config STATIC config.cpp)
target_include_directories(faceid_config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/libfaceid)
target_compile_definitions(faceid_config PUBLIC
  FACEID_DEFAULT_MODEL_DIR="${CMAKE_INSTALL_FULL_DATADIR}/faceid/models"
  FACEID_DEFAULT_KEY_PATH="${CMAKE_INSTALL_FULL_SYSCONFDIR}/faceid/key"
  FACEID_DEFAULT_CONFIG_PATH="${CMAKE_INSTALL_FULL_SYSCONFDIR}/faceid/config.toml")
target_link_libraries(faceid_config PUBLIC libfaceid PkgConfig::TOML PRIVATE faceid_settings)

add_executable(faceidd main.cpp session.cpp sleep_guard.cpp)
target_link_libraries(faceidd PRIVATE
  faceid_config faceid_settings PkgConfig::SYSTEMD Threads::Threads)
install(TARGETS faceidd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
