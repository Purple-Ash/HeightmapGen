cmake_minimum_required(VERSION 2.8...4.0)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
project(HeightmapGen)

set(CMAKE_CXX_STANDARD 20)

find_package(Threads REQUIRED)

include(FetchContent)

# ------------------------------------------------------------
# Shared graph preset reader (header-only).
# ------------------------------------------------------------
FetchContent_Declare(nlohmann_json
    URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
    URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
)
FetchContent_MakeAvailable(nlohmann_json)

# ------------------------------------------------------------
# GoogleTest
# ------------------------------------------------------------

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.zip
)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# ------------------------------------------------------------
# ONNX Runtime
# ------------------------------------------------------------

include(cmake/OnnxRuntime.cmake)

# ------------------------------------------------------------
# HeightmapGen
# ------------------------------------------------------------

file(GLOB_RECURSE  LIBRARY_SOURCES library/*.cpp)

add_library(HeightmapGen SHARED
    ${LIBRARY_SOURCES}
        library/core/Helpers.h
        library/core/PerlinGenerator.cpp
)

target_link_libraries(HeightmapGen PRIVATE
	Threads::Threads
)

target_include_directories(HeightmapGen
    PUBLIC ${CMAKE_SOURCE_DIR}/library/api
    PRIVATE ${CMAKE_SOURCE_DIR}/library/core
)

target_link_libraries(HeightmapGen
    PRIVATE nlohmann_json::nlohmann_json
    PUBLIC onnxruntime::onnxruntime
)
copy_onnxruntime(HeightmapGen)
if(UNIX)
    set_target_properties(HeightmapGen PROPERTIES BUILD_RPATH "$ORIGIN")
endif()

# ------------------------------------------------------------
# Viewer
# ------------------------------------------------------------

if (HEIGHTMAP_BUILD_VIEWER)
	add_executable(view
			view/view.cpp
	)

	FetchContent_Declare(
			winx
			GIT_REPOSITORY https://github.com/dark-tree/winx
			GIT_TAG        2c4100f986ae3876425e43f1fcfd6fc3eebe0a9d
	)

	FetchContent_Declare(
			glad
			GIT_REPOSITORY https://github.com/Dav1dde/glad
			GIT_TAG        v0.1.36
	)

	set(GLAD_PROFILE "core" CACHE STRING "OpenGL profile")
	set(GLAD_GENERATOR "c" CACHE STRING "Language to generate the binding for")

	FetchContent_MakeAvailable(winx glad)

	target_link_libraries(view PRIVATE
			HeightmapGen
			winx
			glad
	)

	target_include_directories(view PRIVATE
			${winx_SOURCE_DIR}
			${GLAD_INCLUDE_DIRS}
	)
    copy_onnxruntime(view)
endif()

# ------------------------------------------------------------
# Tests
# ------------------------------------------------------------

file(GLOB_RECURSE TEST_SOURCES tests/*.cpp)
add_executable(Tests ${TEST_SOURCES})

target_link_libraries(Tests PRIVATE
    HeightmapGen
    GTest::gtest_main
    nlohmann_json::nlohmann_json
    Threads::Threads
)
copy_onnxruntime(Tests)

configure_file(tests/models/identity.onnx "identity.onnx" COPYONLY)
