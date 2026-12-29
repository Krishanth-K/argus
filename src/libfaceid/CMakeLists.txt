find_package(OpenCV REQUIRED COMPONENTS core imgproc objdetect dnn)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)

add_library(libfaceid STATIC
  protocol.cpp
  ipc.cpp
  embedding.cpp
  v4l2_ir_camera.cpp
  opencv_pipeline.cpp
  template_store.cpp
  decision/decision.cpp
)
set_target_properties(libfaceid PROPERTIES OUTPUT_NAME faceid POSITION_INDEPENDENT_CODE ON)
target_include_directories(libfaceid PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(libfaceid PRIVATE faceid_settings ${OpenCV_LIBS} PkgConfig::SODIUM)
