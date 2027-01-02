cmake_minimum_required(VERSION 3.18)
project(apviz_models VERSION 0.2.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -ffile-prefix-map=${CMAKE_SOURCE_DIR}/=)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(X11 REQUIRED x11)
pkg_check_modules(EGL REQUIRED egl)
pkg_check_modules(GLESV2 REQUIRED glesv2)
pkg_check_modules(FREETYPE REQUIRED freetype2)
# Linked in: the car may not have them, or others.
find_library(JPEG_A NAMES libjpeg.a REQUIRED)
find_library(Z_A NAMES libz.a REQUIRED)

# Drawing, log and shell process are CarPlay's, taken as they are.
set(CARPLAY ${CMAKE_CURRENT_SOURCE_DIR}/../MCU2-CarPlay/src CACHE PATH "src folder of MCU2-CarPlay")

add_library(models_core STATIC src/util.cpp src/zip.cpp src/source.cpp src/car.cpp src/look.cpp src/manager.cpp src/picture.cpp src/page.cpp
    ${CARPLAY}/common/log.cpp ${CARPLAY}/ui/canvas.cpp)
target_include_directories(models_core PUBLIC src ${CARPLAY} ${FREETYPE_INCLUDE_DIRS})
target_link_libraries(models_core PUBLIC ${FREETYPE_LIBRARIES} ${JPEG_A} ${Z_A} Threads::Threads)

add_executable(apviz-modelsd src/main.cpp src/window.cpp ${CARPLAY}/video/gl_program.cpp)
target_link_libraries(apviz-modelsd PRIVATE models_core ${X11_LIBRARIES} ${EGL_LIBRARIES} ${GLESV2_LIBRARIES})
add_executable(apviz-models-shell ${CARPLAY}/shell/carplay_shell.cpp)
target_link_libraries(apviz-models-shell PRIVATE ${X11_LIBRARIES})

add_executable(test_models tests/test_models.cpp)
target_link_libraries(test_models PRIVATE models_core)
add_executable(test_cli tests/cli.cpp)
target_link_libraries(test_cli PRIVATE models_core)
enable_testing()
foreach(part parts zip manager page)
    add_test(NAME ${part} COMMAND test_models ${part})
endforeach()
