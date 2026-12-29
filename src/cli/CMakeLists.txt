add_executable(faceid main.cpp config_command.cpp)
target_compile_definitions(faceid PRIVATE
  FACEID_MODEL_FETCH_PATH="${CMAKE_INSTALL_FULL_DATADIR}/faceid/models/fetch.sh")
target_link_libraries(faceid PRIVATE faceid_config faceid_settings)
install(TARGETS faceid RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
