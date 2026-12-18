cmake_minimum_required(VERSION 3.23)

project(bc_soup
  VERSION 0.1
)

configure_file(
  "${PROJECT_NAME}_config.h.in"
  "${PROJECT_NAME}_config.h"
)

option(BCSOUP_BUILD_TESTS "Build the unit tests" ${PROJECT_IS_TOP_LEVEL})
option(BCSOUP_BUILD_EXAMPLES "Build the examples" ${PROJECT_IS_TOP_LEVEL})

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
find_package(Asio REQUIRED)

include(FetchContent)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.18.0
)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

include(cmake/CompilerWarnings.cmake)

add_subdirectory(src)
add_subdirectory(include)

if(BCSOUP_BUILD_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()

if(BCSOUP_BUILD_EXAMPLES)
  add_subdirectory(example)
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
install(
  TARGETS
    bcsoup
    bcsoup_warnings
  EXPORT BcSoupTargets
  FILE_SET HEADERS
)
add_library(BcSoup::bcsoup ALIAS bcsoup)
add_library(BcSoup::bcsoup_warnings ALIAS bcsoup_warnings)
install(
  EXPORT BcSoupTargets
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BcSoup
  NAMESPACE BcSoup::
)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/BcSoupConfigVersion.cmake
  COMPATIBILITY ExactVersion
)
install(
  FILES
    cmake/BcSoupConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/BcSoupConfigVersion.cmake
    cmake/FindAsio.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BcSoup
)
