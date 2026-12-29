# pam_faceid.so: I write this myself, in C. See pam/README.md.
# This target builds only once pam_faceid.c exists.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/pam_faceid.c)
  add_library(pam_faceid MODULE pam_faceid.c)
  set_target_properties(pam_faceid PROPERTIES PREFIX "")   # pam_faceid.so, not libpam_faceid.so
  target_include_directories(pam_faceid PRIVATE ${PROJECT_SOURCE_DIR}/include)
  target_link_libraries(pam_faceid PRIVATE pam faceid_warnings faceid_hardening)
  install(TARGETS pam_faceid LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/security)
else()
  message(STATUS "pam/pam_faceid.c not written yet: skipping the PAM module")
endif()
