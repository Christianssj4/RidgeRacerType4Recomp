cmake_minimum_required(VERSION 3.20)
project(PSXTitle C CXX)
set(RECOMP_UI_LANGUAGE "it" CACHE STRING "Launcher UI language")
set(PSXRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp" CACHE PATH "Shared engine")
include("${PSXRECOMP_ROOT}/cmake/PsxTitle.cmake")
psxrecomp_add_title()

if(WIN32)
    if(TARGET psx-runtime)
        set_target_properties(psx-runtime PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/engine"
        )
    endif()
    find_package(SDL3 REQUIRED)
    add_executable(R4_Launcher WIN32
        launcher/r4_launcher_main.cpp
        launcher/r4_launcher.rc
        psxrecomp/runtime/third_party/json11/json11.cpp
    )
    target_include_directories(R4_Launcher PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/psxrecomp/runtime/third_party/json11"
    )
    target_link_libraries(R4_Launcher PRIVATE
        SDL3::SDL3
        ole32 oleaut32 uuid shlwapi comdlg32 gdi32 user32 shell32
    )
    if(MINGW)
        target_link_options(R4_Launcher PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_custom_command(TARGET R4_Launcher POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/bin/x64/WebView2Loader.dll"
            "$<TARGET_FILE_DIR:R4_Launcher>/WebView2Loader.dll"
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:R4_Launcher>/launcher"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/launcher/r4_launcher_prototype.html"
            "$<TARGET_FILE_DIR:R4_Launcher>/launcher/r4_launcher_prototype.html"
    )
endif()
