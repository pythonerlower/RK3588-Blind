cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
project(rk3588_blind_phase12 VERSION 12.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_RUNTIME "构建依赖 RKNN/RGA/OpenCV 的板端程序" ON)
option(BUILD_TESTING "构建宿主机可运行的纯逻辑测试" ON)
option(BUILD_AUDIO_RUNTIME "构建依赖 ALSA/eSpeak/sherpa-onnx 的 Phase6 音频服务" OFF)
set(SHERPA_ONNX_ROOT "" CACHE PATH "sherpa-onnx ARM64 runtime 安装前缀")

find_package(Threads REQUIRED)

add_library(phase6_audio_core STATIC
    src/audio/audio_arbitrator.cpp
    src/audio/command_router.cpp
    src/audio/pcm_channel_mapper.cpp
    src/audio/priority_audio_queue.cpp
    src/audio/vad_state_tracker.cpp
)
target_include_directories(phase6_audio_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase6_audio_core PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase7_safety_core STATIC
    src/safety/scene_state.cpp
    src/safety/safety_event_engine.cpp
    src/safety/command_router.cpp
    src/safety/multi_camera_event_fusion.cpp
)
target_include_directories(phase7_safety_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase7_safety_core PRIVATE -Wall -Wextra -Wpedantic -Werror)

if(BUILD_AUDIO_RUNTIME)
    if(NOT SHERPA_ONNX_ROOT)
        message(FATAL_ERROR "BUILD_AUDIO_RUNTIME=ON 需要 -DSHERPA_ONNX_ROOT=...")
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
    pkg_check_modules(ESPEAK_NG REQUIRED IMPORTED_TARGET espeak-ng)
    find_path(SHERPA_ONNX_INCLUDE_DIR NAMES sherpa-onnx/c-api/c-api.h
        HINTS ${SHERPA_ONNX_ROOT}/include REQUIRED)
    find_library(SHERPA_ONNX_C_API_LIBRARY NAMES sherpa-onnx-c-api
        HINTS ${SHERPA_ONNX_ROOT}/lib REQUIRED)

    add_library(phase6_audio_runtime STATIC
        src/audio/audio_capture.cpp
        src/audio/audio_playback.cpp
        src/audio/audio_service.cpp
        src/audio/vad_asr_worker.cpp
    )
    target_include_directories(phase6_audio_runtime PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${SHERPA_ONNX_INCLUDE_DIR}
    )
    target_link_libraries(phase6_audio_runtime PUBLIC
        phase6_audio_core
        PkgConfig::ALSA
        PkgConfig::ESPEAK_NG
        ${SHERPA_ONNX_C_API_LIBRARY}
        Threads::Threads
    )
    target_compile_options(phase6_audio_runtime PRIVATE -Wall -Wextra -Wpedantic -Werror)
    set_target_properties(phase6_audio_runtime PROPERTIES
        BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
        INSTALL_RPATH ${SHERPA_ONNX_ROOT}/lib
    )

    add_executable(phase6_audio_file_smoke tests/phase6_audio_file_smoke.cpp)
    target_include_directories(phase6_audio_file_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase6_audio_file_smoke PRIVATE
        phase6_audio_runtime phase7_safety_core)
    target_compile_options(phase6_audio_file_smoke PRIVATE -Wall -Wextra -Wpedantic -Werror)
    set_target_properties(phase6_audio_file_smoke PROPERTIES
        BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
    )

    add_executable(phase7_scenario_smoke tests/phase7_scenario_smoke.cpp)
    target_include_directories(phase7_scenario_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase7_scenario_smoke PRIVATE
        phase6_audio_runtime phase7_safety_core Threads::Threads)
    target_compile_options(phase7_scenario_smoke PRIVATE -Wall -Wextra -Wpedantic -Werror)
    set_target_properties(phase7_scenario_smoke PROPERTIES
        BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
    )
endif()

add_library(phase5_cpu_affinity STATIC src/runtime/cpu_affinity.cpp)
target_include_directories(phase5_cpu_affinity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase5_cpu_affinity PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase3_worker_scheduler STATIC src/runtime/worker_scheduler.cpp)
target_include_directories(phase3_worker_scheduler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase3_worker_scheduler PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase11_multi_camera_core STATIC
    src/video/camera_types.cpp
    src/video/frame_pair_synchronizer.cpp
    src/runtime/camera_scheduler.cpp
)
target_include_directories(phase11_multi_camera_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase11_multi_camera_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
# Safety 事件携带 CameraRole，显式建立链接依赖，避免静态库链接顺序隐式成立。
target_link_libraries(phase7_safety_core PUBLIC phase11_multi_camera_core)
# NPU 线程池的 Latest Frame 公平选择复用同一调度核心。
target_link_libraries(phase3_worker_scheduler PUBLIC phase11_multi_camera_core)

add_library(phase2_io_mode STATIC src/runtime/io_mode.cpp)
set_target_properties(phase2_io_mode PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(phase2_io_mode PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase2_io_mode PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase1_letterbox STATIC src/video/letterbox.cpp)
target_include_directories(phase1_letterbox PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase1_letterbox PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase8_media_core STATIC src/media/media_config.cpp)
target_include_directories(phase8_media_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase8_media_core PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase9_runtime_config STATIC src/runtime/phase9_config.cpp)
target_include_directories(phase9_runtime_config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase9_runtime_config PRIVATE -Wall -Wextra -Wpedantic -Werror)

if(BUILD_RUNTIME)
    find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs highgui videoio)
    find_package(PkgConfig REQUIRED)
    find_path(RGA_INCLUDE_DIR rga/im2d.hpp REQUIRED)
    find_library(RGA_LIBRARY rga REQUIRED)

    set(REFERENCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/reference/threadcamera_end)
    set(RKNN_INCLUDE_DIR ${REFERENCE_DIR}/librknn_api/include)
    set(RKNN_LIBRARY ${REFERENCE_DIR}/librknn_api/aarch64/librknnrt.so)
    if(NOT EXISTS ${RKNN_INCLUDE_DIR}/rknn_api.h)
        message(FATAL_ERROR "缺少 RKNN 头文件: ${RKNN_INCLUDE_DIR}/rknn_api.h")
    endif()
    if(NOT EXISTS ${RKNN_LIBRARY})
        message(FATAL_ERROR "缺少 RKNN 动态库: ${RKNN_LIBRARY}")
    endif()

    add_library(nn_process SHARED ${REFERENCE_DIR}/src/postprocess.cpp)
    target_include_directories(nn_process PUBLIC ${REFERENCE_DIR}/src)

    add_library(phase2_rknn_io STATIC src/runtime/rknn_io_buffer.cpp)
    set_target_properties(phase2_rknn_io PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(phase2_rknn_io PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${RGA_INCLUDE_DIR}
    )
    target_link_libraries(phase2_rknn_io PUBLIC phase1_letterbox ${RKNN_LIBRARY} ${RGA_LIBRARY})
    target_compile_options(phase2_rknn_io PRIVATE -Wall -Wextra -Wpedantic -Werror)

    add_library(model_engine SHARED src/yolov5model.cpp)
    target_include_directories(model_engine PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
    )
    target_link_libraries(model_engine PRIVATE
        phase2_rknn_io phase2_io_mode ${RKNN_LIBRARY}
    )
    target_compile_options(model_engine PRIVATE -Wall -Wextra -Wpedantic -Werror)

    add_library(phase1_preprocess STATIC src/video/rga_preprocess.cpp)
    target_include_directories(phase1_preprocess PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${OpenCV_INCLUDE_DIRS}
        ${RGA_INCLUDE_DIR}
    )
    target_link_libraries(phase1_preprocess PUBLIC phase1_letterbox ${RGA_LIBRARY} ${OpenCV_LIBS})
    target_compile_options(phase1_preprocess PRIVATE -Wall -Wextra -Wpedantic -Werror)

    pkg_check_modules(ROCKCHIP_MPP REQUIRED IMPORTED_TARGET rockchip_mpp)
    pkg_check_modules(GSTREAMER_APP REQUIRED IMPORTED_TARGET gstreamer-app-1.0)
    add_library(phase8_media_runtime STATIC
        src/media/file_sink.cpp
        src/media/media_service.cpp
        src/media/mpp_encoder.cpp
        src/media/stream_sink.cpp
    )
    target_include_directories(phase8_media_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase8_media_runtime PUBLIC
        phase8_media_core PkgConfig::ROCKCHIP_MPP PkgConfig::GSTREAMER_APP Threads::Threads)
    target_compile_options(phase8_media_runtime PRIVATE -Wall -Wextra -Wpedantic -Werror)

    add_executable(yolov5_phase2
        src/main_thread_camera.cpp
        src/yolov5threadpool.cpp
    )
    target_include_directories(yolov5_phase2 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(yolov5_phase2 PRIVATE
        phase1_preprocess
        phase2_io_mode
        phase9_runtime_config
        phase3_worker_scheduler
        phase5_cpu_affinity
        model_engine
        nn_process
        Threads::Threads
        ${OpenCV_LIBS}
    )

    # Phase2 可执行名保留给既有脚本；Phase3 使用独立入口避免 benchmark 误选旧产物。
    add_executable(yolov5_phase3
        src/main_thread_camera.cpp
        src/yolov5threadpool.cpp
    )
    target_include_directories(yolov5_phase3 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(yolov5_phase3 PRIVATE
        phase1_preprocess
        phase2_io_mode
        phase9_runtime_config
        phase3_worker_scheduler
        phase5_cpu_affinity
        model_engine
        nn_process
        Threads::Threads
        ${OpenCV_LIBS}
    )
    target_compile_options(yolov5_phase3 PRIVATE -Wall -Wextra -Wpedantic -Werror)

    # Phase5 独立入口保留 Phase3 可恢复基线；代码路径相同，仅新增显式 CPU 亲和性契约。
    add_executable(yolov5_phase5
        src/main_thread_camera.cpp
        src/yolov5threadpool.cpp
    )
    target_include_directories(yolov5_phase5 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(yolov5_phase5 PRIVATE
        phase1_preprocess phase2_io_mode phase9_runtime_config phase3_worker_scheduler phase5_cpu_affinity
        model_engine nn_process Threads::Threads ${OpenCV_LIBS}
    )
    target_compile_options(yolov5_phase5 PRIVATE -Wall -Wextra -Wpedantic -Werror)

    # Phase8 只依赖已验证的 Phase5 视觉基线；Phase7 音频共存由 Phase9 统一验收。
    add_executable(yolov5_phase8
        src/main_thread_camera.cpp
        src/yolov5threadpool.cpp
    )
    target_compile_definitions(yolov5_phase8 PRIVATE RK3588_BLIND_PHASE8_MEDIA=1)
    target_include_directories(yolov5_phase8 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(yolov5_phase8 PRIVATE
        phase1_preprocess phase2_io_mode phase9_runtime_config phase3_worker_scheduler phase5_cpu_affinity
        phase8_media_runtime model_engine nn_process Threads::Threads ${OpenCV_LIBS}
    )
    target_compile_options(yolov5_phase8 PRIVATE -Wall -Wextra -Wpedantic -Werror)

    if(BUILD_AUDIO_RUNTIME)
        # Phase6 独立目标保护 Phase5 已验证基线；音频服务失败时显式终止，不静默退回旧 system/aplay。
        add_executable(yolov5_phase6
            src/main_thread_camera.cpp
            src/yolov5threadpool.cpp
        )
        target_compile_definitions(yolov5_phase6 PRIVATE RK3588_BLIND_PHASE6_AUDIO=1)
        target_include_directories(yolov5_phase6 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${REFERENCE_DIR}/src
            ${RKNN_INCLUDE_DIR}
            ${OpenCV_INCLUDE_DIRS}
        )
        target_link_libraries(yolov5_phase6 PRIVATE
            phase1_preprocess phase2_io_mode phase3_worker_scheduler phase5_cpu_affinity
            phase6_audio_runtime phase9_runtime_config model_engine nn_process Threads::Threads
            ${OpenCV_LIBS}
        )
        target_compile_options(yolov5_phase6 PRIVATE -Wall -Wextra -Wpedantic -Werror)
        set_target_properties(yolov5_phase6 PROPERTIES
            BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
            INSTALL_RPATH ${SHERPA_ONNX_ROOT}/lib
        )

        # Phase7 独立目标保护 Phase6 可恢复基线，并接入 SceneState/风险/TTS 仲裁闭环。
        add_executable(yolov5_phase7
            src/main_thread_camera.cpp
            src/yolov5threadpool.cpp
        )
        target_compile_definitions(yolov5_phase7 PRIVATE
            RK3588_BLIND_PHASE6_AUDIO=1 RK3588_BLIND_PHASE7_SAFETY=1)
        target_include_directories(yolov5_phase7 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${REFERENCE_DIR}/src
            ${RKNN_INCLUDE_DIR}
            ${OpenCV_INCLUDE_DIRS}
        )
        target_link_libraries(yolov5_phase7 PRIVATE
            phase1_preprocess phase2_io_mode phase3_worker_scheduler phase5_cpu_affinity
            phase6_audio_runtime phase7_safety_core phase9_runtime_config model_engine nn_process
            Threads::Threads ${OpenCV_LIBS}
        )
        target_compile_options(yolov5_phase7 PRIVATE -Wall -Wextra -Wpedantic -Werror)
        set_target_properties(yolov5_phase7 PROPERTIES
            BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
            INSTALL_RPATH ${SHERPA_ONNX_ROOT}/lib
        )

        # Phase9 只组合 Phase4/5/7/8 已验证配置；独立目标避免破坏任一阶段基线。
        add_executable(yolov5_phase9
            src/main_thread_camera.cpp
            src/yolov5threadpool.cpp
        )
        target_compile_definitions(yolov5_phase9 PRIVATE
            RK3588_BLIND_PHASE6_AUDIO=1 RK3588_BLIND_PHASE7_SAFETY=1
            RK3588_BLIND_PHASE8_MEDIA=1 RK3588_BLIND_PHASE9_FINAL=1)
        target_include_directories(yolov5_phase9 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${REFERENCE_DIR}/src
            ${RKNN_INCLUDE_DIR}
            ${OpenCV_INCLUDE_DIRS}
        )
        target_link_libraries(yolov5_phase9 PRIVATE
            phase1_preprocess phase2_io_mode phase3_worker_scheduler phase5_cpu_affinity
            phase6_audio_runtime phase7_safety_core phase8_media_runtime phase9_runtime_config
            model_engine nn_process Threads::Threads ${OpenCV_LIBS}
        )
        target_compile_options(yolov5_phase9 PRIVATE -Wall -Wextra -Wpedantic -Werror)
        set_target_properties(yolov5_phase9 PROPERTIES
            BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
            INSTALL_RPATH ${SHERPA_ONNX_ROOT}/lib
        )

        # Phase11 在 Phase9 最终基线上只增加双摄编排；旧目标继续作为单摄回退基线。
        add_executable(yolov5_phase11
            src/main_thread_camera.cpp
            src/yolov5threadpool.cpp
        )
        target_compile_definitions(yolov5_phase11 PRIVATE
            RK3588_BLIND_PHASE6_AUDIO=1 RK3588_BLIND_PHASE7_SAFETY=1
            RK3588_BLIND_PHASE8_MEDIA=1 RK3588_BLIND_PHASE9_FINAL=1
            RK3588_BLIND_PHASE11_MULTI_CAMERA=1)
        target_include_directories(yolov5_phase11 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${REFERENCE_DIR}/src
            ${RKNN_INCLUDE_DIR}
            ${OpenCV_INCLUDE_DIRS}
        )
        target_link_libraries(yolov5_phase11 PRIVATE
            phase1_preprocess phase2_io_mode phase3_worker_scheduler phase5_cpu_affinity
            phase6_audio_runtime phase7_safety_core phase8_media_runtime phase9_runtime_config
            phase11_multi_camera_core model_engine nn_process Threads::Threads ${OpenCV_LIBS}
        )
        target_compile_options(yolov5_phase11 PRIVATE -Wall -Wextra -Wpedantic -Werror)
        set_target_properties(yolov5_phase11 PROPERTIES
            BUILD_RPATH ${SHERPA_ONNX_ROOT}/lib
            INSTALL_RPATH ${SHERPA_ONNX_ROOT}/lib
        )
    endif()

    # 独立 RGA smoke 不初始化摄像头/RKNN，先隔离验证旧 BSP 的 IM2D 路径。
    add_executable(rga_preprocess_smoke tests/rga_preprocess_smoke.cpp)
    target_include_directories(rga_preprocess_smoke PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(rga_preprocess_smoke PRIVATE phase1_preprocess ${OpenCV_LIBS})
    target_compile_options(rga_preprocess_smoke PRIVATE -Wall -Wextra -Wpedantic -Werror)

    # 固定合成帧验证 copy/zero-copy 的所有输出 tensor 完全一致，隔离摄像头变化。
    add_executable(zero_copy_parity_smoke tests/zero_copy_parity_smoke.cpp)
    target_include_directories(zero_copy_parity_smoke PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(zero_copy_parity_smoke PRIVATE
        phase1_preprocess model_engine phase2_io_mode ${OpenCV_LIBS}
    )
    target_compile_options(zero_copy_parity_smoke PRIVATE -Wall -Wextra -Wpedantic -Werror)

    # Phase4 使用固定视频帧隔离摄像头变化；profile context 与生产 context 分离。
    add_executable(phase4_model_probe tests/phase4_model_probe.cpp)
    target_include_directories(phase4_model_probe PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${REFERENCE_DIR}/src
        ${RKNN_INCLUDE_DIR}
        ${OpenCV_INCLUDE_DIRS}
    )
    target_link_libraries(phase4_model_probe PRIVATE
        phase1_preprocess model_engine phase2_io_mode nn_process ${OpenCV_LIBS}
    )
    target_compile_options(phase4_model_probe PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(BUILD_TESTING)
    enable_testing()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(phase1_unit_tests
        tests/phase1_unit_tests.cpp
    )
    target_include_directories(phase1_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase1_unit_tests PRIVATE phase1_letterbox Threads::Threads)
    target_compile_options(phase1_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase1_unit_tests COMMAND phase1_unit_tests)

    add_executable(phase2_unit_tests tests/phase2_unit_tests.cpp)
    target_include_directories(phase2_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase2_unit_tests PRIVATE phase2_io_mode)
    target_compile_options(phase2_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase2_unit_tests COMMAND phase2_unit_tests)

    add_executable(phase3_unit_tests tests/phase3_unit_tests.cpp)
    target_include_directories(phase3_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase3_unit_tests PRIVATE phase3_worker_scheduler)
    target_compile_options(phase3_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase3_unit_tests COMMAND phase3_unit_tests)
    add_test(NAME phase3_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase3.py)
    add_test(NAME phase4_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase4.py)

    add_executable(phase5_unit_tests tests/phase5_unit_tests.cpp)
    target_include_directories(phase5_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase5_unit_tests PRIVATE phase5_cpu_affinity)
    target_compile_options(phase5_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase5_unit_tests COMMAND phase5_unit_tests)
    add_test(NAME phase5_tool_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_phase5_tools.py)

    add_executable(phase6_unit_tests tests/phase6_unit_tests.cpp)
    target_include_directories(phase6_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase6_unit_tests PRIVATE phase6_audio_core Threads::Threads)
    target_compile_options(phase6_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase6_unit_tests COMMAND phase6_unit_tests)
    add_test(NAME phase6_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase6.py)
    add_test(NAME phase7_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase7.py)

    add_executable(phase7_unit_tests tests/phase7_unit_tests.cpp)
    target_include_directories(phase7_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase7_unit_tests PRIVATE
        phase6_audio_core phase7_safety_core Threads::Threads)
    target_compile_options(phase7_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase7_unit_tests COMMAND phase7_unit_tests)

    add_executable(phase8_unit_tests tests/phase8_unit_tests.cpp)
    target_include_directories(phase8_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase8_unit_tests PRIVATE phase8_media_core Threads::Threads)
    target_compile_options(phase8_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase8_unit_tests COMMAND phase8_unit_tests)
    add_test(NAME phase8_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase8.py)

    add_executable(phase9_unit_tests tests/phase9_unit_tests.cpp)
    target_include_directories(phase9_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase9_unit_tests PRIVATE phase9_runtime_config)
    target_compile_options(phase9_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase9_unit_tests COMMAND phase9_unit_tests)
    add_test(NAME phase9_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase9.py)

    add_executable(phase11_unit_tests tests/phase11_unit_tests.cpp)
    target_include_directories(phase11_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(phase11_unit_tests PRIVATE
        phase11_multi_camera_core phase7_safety_core phase6_audio_core Threads::Threads)
    target_compile_options(phase11_unit_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    add_test(NAME phase11_unit_tests COMMAND phase11_unit_tests)
    add_test(NAME phase11_summary_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_summarize_phase11.py)
endif()
