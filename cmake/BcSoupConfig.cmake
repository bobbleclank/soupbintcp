list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}")

include(CMakeFindDependencyMacro)
find_dependency(Asio)

include(${CMAKE_CURRENT_LIST_DIR}/BcSoupTargets.cmake)
