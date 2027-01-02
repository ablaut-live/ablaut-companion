cmake_minimum_required(VERSION 3.25)
project(AblautCompanion VERSION 0.5.0 LANGUAGES C CXX)

# What the app shows and compares with the latest release. A release build gets
# its tag's version from the build workflow; any other build is a test build.
if(NOT DEFINED COMPANION_VERSION)
  set(COMPANION_VERSION "${PROJECT_VERSION}-dev")
endif()

if(NOT WIN32)
  message(FATAL_ERROR "Ablaut Companion is a Windows app.")
endif()

# The engine (ablaut client, LiveKit bridge, plugin window) comes from the
# ablaut-VST3 repository, as a submodule. Only what the app needs is built.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine/CMakeLists.txt")
  message(FATAL_ERROR "engine/ is empty: run  git submodule update --init")
endif()
add_subdirectory(engine EXCLUDE_FROM_ALL)

set(ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/companion.rc")
file(WRITE "${ICON_RC}" "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/engine/resources/ablaut.ico\"\n")

add_executable(AblautCompanion WIN32
    src/Main.cpp src/MainComponent.cpp src/MainComponent.h src/Engine.cpp src/Engine.h
    src/Wasapi.cpp src/Wasapi.h src/Video.cpp src/Video.h src/Theme.h
    src/Updater.cpp src/Updater.h "${ICON_RC}")
set_target_properties(AblautCompanion PROPERTIES
    OUTPUT_NAME "Ablaut Companion"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/out/$<CONFIG>")
target_link_libraries(AblautCompanion PRIVATE Ablaut AblautAssets ole32 bcrypt)
target_include_directories(AblautCompanion PRIVATE
    engine/plugin
    engine/bridge
    $<TARGET_PROPERTY:Ablaut,INCLUDE_DIRECTORIES>)
target_compile_definitions(AblautCompanion PRIVATE $<TARGET_PROPERTY:Ablaut,COMPILE_DEFINITIONS>)
target_compile_definitions(AblautCompanion PRIVATE "COMPANION_VERSION=\"${COMPANION_VERSION}\"")
add_dependencies(AblautCompanion ablaut_bridge)

# The bridge and LiveKit DLLs sit next to the exe.
add_custom_command(TARGET AblautCompanion POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ABLAUT_RUNTIME_DLLS} "$<TARGET_FILE_DIR:AblautCompanion>"
    VERBATIM)

# So does the Visual C++ runtime: a PC that never had it can't start the app.
# The installer and the zip both take everything in this folder.
set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
include(InstallRequiredSystemLibraries)
if(NOT CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
  message(FATAL_ERROR "The Visual C++ runtime DLLs were not found in this Visual Studio.")
endif()
add_custom_command(TARGET AblautCompanion POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} "$<TARGET_FILE_DIR:AblautCompanion>"
    VERBATIM)
