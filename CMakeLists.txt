cmake_minimum_required(VERSION 3.10)
project(slicer C CXX)
if(MSVC)  # static runtime, so slicer.exe runs on a PC without the C++ redistributable
  string(REPLACE "/MD" "/MT" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
  string(REPLACE "/MD" "/MT" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Threads REQUIRED)

set(C2 ${CMAKE_SOURCE_DIR}/third_party/clipper2)
add_library(clipper2 STATIC ${C2}/src/clipper.engine.cpp ${C2}/src/clipper.offset.cpp ${C2}/src/clipper.rectclip.cpp ${C2}/src/clipper.triangulation.cpp)
target_include_directories(clipper2 PUBLIC ${C2}/include)

add_library(miniz STATIC third_party/miniz/miniz.c)  # unzips 3MF files
target_include_directories(miniz PUBLIC third_party/miniz)

add_executable(embed tools/embed.cpp)
set(PAGE ${CMAKE_BINARY_DIR}/preview_html.h)
add_custom_command(OUTPUT ${PAGE} COMMAND embed ${CMAKE_SOURCE_DIR}/viewer/preview.html ${PAGE} PREVIEW_HTML
                   DEPENDS embed ${CMAKE_SOURCE_DIR}/viewer/preview.html)

set(APP ${CMAKE_BINARY_DIR}/app_html.h)
add_custom_command(OUTPUT ${APP} COMMAND embed ${CMAKE_SOURCE_DIR}/viewer/app.html ${APP} APP_HTML
                   DEPENDS embed ${CMAKE_SOURCE_DIR}/viewer/app.html)

add_library(core STATIC src/config.cpp src/geom.cpp src/mesh.cpp src/model.cpp src/threemf.cpp src/obj.cpp src/step.cpp src/paint.cpp src/thin.cpp src/infill.cpp src/toolpath.cpp src/supports.cpp src/plan.cpp src/output.cpp src/job.cpp ${PAGE})
target_include_directories(core PUBLIC src PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries(core PUBLIC clipper2 Threads::Threads PRIVATE miniz)
if(WIN32)
  enable_language(RC)
  set(ICON assets/slicer.rc)
endif()
add_executable(slicer src/main.cpp src/app.cpp ${APP} ${ICON})
target_include_directories(slicer PRIVATE ${CMAKE_BINARY_DIR})
add_executable(tests tests/tests.cpp)
target_link_libraries(tests core miniz)
target_compile_definitions(tests PRIVATE DATA="${CMAKE_SOURCE_DIR}/tests/data/" STEP_READER="${CMAKE_SOURCE_DIR}/step/stepread.exe")
target_link_libraries(slicer core)
if(MSVC)
  target_compile_options(core PRIVATE /W3)
  target_compile_definitions(core PUBLIC _CRT_SECURE_NO_WARNINGS)
  target_compile_definitions(embed PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(slicer shell32 user32 ws2_32)
endif()

# STEP files are read by a helper that needs the OpenCascade CAD kernel. Without it the slicer builds and opens everything else.
set(OCCT ${CMAKE_SOURCE_DIR}/third_party/occt)
if(WIN32 AND EXISTS ${OCCT}/inc/STEPCAFControl_Reader.hxx)
  add_executable(stepread src/stepread.cpp)
  target_include_directories(stepread PRIVATE ${OCCT}/inc)
  target_compile_options(stepread PRIVATE /MD /wd4996 /wd4267 /wd4244)  # the same C++ runtime as the OpenCascade DLLs
  foreach(lib TKernel TKMath TKBRep TKTopAlgo TKMesh TKLCAF TKCAF TKXCAF TKXSBase TKDESTEP TKG3d)
    target_link_libraries(stepread ${OCCT}/lib/${lib}.lib)
  endforeach()
endif()

enable_testing()
add_test(NAME tests COMMAND tests)
