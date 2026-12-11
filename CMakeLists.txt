cmake_minimum_required(VERSION 3.20)
project(face_alert LANGUAGES CXX C)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(DLSTREAMER_SERVER "Build the DL Streamer container variant (Linux)" OFF)

if(MSVC)
    # Static CRT (/MT): the packaged app runs without the VC++ redist.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(DLSTREAMER_SERVER)
    # Server variant for the DL Streamer container: the web service supervises
    # a GStreamer pipeline worker as a child process.
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)
    find_package(CURL REQUIRED)
    find_package(OpenSSL REQUIRED)
    find_package(nlohmann_json REQUIRED)
    find_package(Threads REQUIRED)
    find_package(SQLite3 REQUIRED)

    add_executable(face-worker server/gstreamer_worker.cpp
        notifier.cpp notifier_posix.cpp)
    target_include_directories(face-worker PRIVATE src)
    target_link_libraries(face-worker PRIVATE PkgConfig::GST CURL::libcurl
        OpenSSL::Crypto nlohmann_json::nlohmann_json Threads::Threads
        SQLite::SQLite3)

    add_executable(face-web server/web_spawn_main.cpp web_service.cpp
        notifier.cpp notifier_posix.cpp)
    target_include_directories(face-web PRIVATE src third_party/httplib
        third_party/nlohmann third_party/sqlite)
    target_link_libraries(face-web PRIVATE CURL::libcurl OpenSSL::Crypto
        nlohmann_json::nlohmann_json Threads::Threads SQLite::SQLite3)
else()
    # Portable native app: OpenCV (capture/annotate/JPEG) + OpenVINO
    # (inference) + bundled sqlite; works on Windows / Linux / macOS.
    if(WIN32)
        # Debug builds reuse the Release OpenCV/OpenVINO import libs (the
        # prebuilt archives ship only Release DLLs for deployment).
        set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG Release)
        set(OPENCV_DIR "" CACHE PATH "OpenCV Windows prebuilt root")
        set(OPENVINO_DIR "" CACHE PATH "OpenVINO Windows archive runtime/cmake")
        if(NOT OPENCV_DIR AND DEFINED ENV{OPENCV_DIR})
            set(OPENCV_DIR "$ENV{OPENCV_DIR}")
        endif()
        if(NOT OPENVINO_DIR AND DEFINED ENV{OPENVINO_DIR})
            set(OPENVINO_DIR "$ENV{OPENVINO_DIR}")
        endif()
        if(NOT OPENCV_DIR)
            file(GLOB _cv "${CMAKE_CURRENT_SOURCE_DIR}/third_party/opencv/opencv/build")
            if(_cv)
                list(GET _cv 0 OPENCV_DIR)
            endif()
        endif()
        if(NOT OPENVINO_DIR)
            file(GLOB _ov
                "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openvino/openvino*/runtime/cmake")
            if(_ov)
                list(GET _ov 0 OPENVINO_DIR)
            endif()
        endif()
        if(OPENCV_DIR)
            list(APPEND CMAKE_PREFIX_PATH "${OPENCV_DIR}")
        endif()
        if(OPENVINO_DIR)
            list(APPEND CMAKE_PREFIX_PATH "${OPENVINO_DIR}")
        endif()
    endif()
    find_package(OpenCV REQUIRED)
    find_package(OpenVINO REQUIRED COMPONENTS Runtime)

    add_library(third_party_sqlite STATIC third_party/sqlite/sqlite3.c)
    target_include_directories(third_party_sqlite INTERFACE third_party/sqlite)

    if(WIN32)
        add_executable(face-alert src/main.cpp src/web_service.cpp
            src/notifier.cpp src/notifier_win.cpp third_party/sqlite/sqlite3.c
            assets/face-alert.rc)
        target_include_directories(face-alert PRIVATE src third_party
            third_party/sqlite third_party/httplib ${OpenCV_INCLUDE_DIRS})
        target_link_libraries(face-alert PRIVATE ${OpenCV_LIBS}
            openvino::runtime third_party_sqlite winhttp bcrypt crypt32
            ws2_32 shell32)
        target_compile_definitions(face-alert PRIVATE NOMINMAX
            WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        if(MSVC)
            target_compile_options(face-alert PRIVATE /utf-8 /W3
                $<$<NOT:$<CONFIG:Debug>>:/O2>)
        endif()
        # Release: windowless background process (WinMain); Debug: console.
        set_target_properties(face-alert PROPERTIES
            WIN32_EXECUTABLE $<CONFIG:Release>)
        set(OpenCV_WORLD_DLL
            "${OpenCV_DIR}/x64/vc16/bin/opencv_world${OpenCV_VERSION_MAJOR}${OpenCV_VERSION_MINOR}${OpenCV_VERSION_PATCH}.dll")
        file(GLOB OpenCV_FFMPEG_DLLS
            "${OpenCV_DIR}/x64/vc16/bin/opencv_videoio_ffmpeg*.dll")
        add_custom_command(TARGET face-alert POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${OpenCV_WORLD_DLL}" "$<TARGET_FILE_DIR:face-alert>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${OpenCV_FFMPEG_DLLS} "$<TARGET_FILE_DIR:face-alert>"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${OPENVINO_DIR}/../bin/intel64/Release"
                "$<TARGET_FILE_DIR:face-alert>"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${OPENVINO_DIR}/../3rdparty/tbb/bin"
                "$<TARGET_FILE_DIR:face-alert>"
            COMMENT "Copying OpenCV/OpenVINO runtime DLLs")
    else()
        add_executable(face-alert src/main.cpp src/web_service.cpp
            src/notifier.cpp src/notifier_posix.cpp third_party/sqlite/sqlite3.c)
        target_include_directories(face-alert PRIVATE src third_party
            third_party/sqlite third_party/httplib ${OpenCV_INCLUDE_DIRS})
        target_link_libraries(face-alert PRIVATE ${OpenCV_LIBS}
            openvino::runtime third_party_sqlite CURL::libcurl
            OpenSSL::Crypto Threads::Threads)
    endif()
endif()

enable_testing()
add_executable(core-test tests/core_test.cpp)
target_include_directories(core-test PRIVATE src)
if(DLSTREAMER_SERVER)
    target_link_libraries(core-test PRIVATE nlohmann_json::nlohmann_json
        SQLite::SQLite3)
else()
    target_include_directories(core-test PRIVATE third_party
        third_party/sqlite)
    target_link_libraries(core-test PRIVATE third_party_sqlite)
endif()
add_test(NAME core-test COMMAND core-test)
