cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
project(rk3588_blind_phase5 VERSION 5.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_RUNTIME "构建依赖 RKNN/RGA/OpenCV 的板端程序" ON)
option(BUILD_TESTING "构建宿主机可运行的纯逻辑测试" ON)

find_package(Threads REQUIRED)

add_library(phase5_cpu_affinity STATIC src/runtime/cpu_affinity.cpp)
target_include_directories(phase5_cpu_affinity PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase5_cpu_affinity PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase3_worker_scheduler STATIC src/runtime/worker_scheduler.cpp)
target_include_directories(phase3_worker_scheduler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase3_worker_scheduler PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase2_io_mode STATIC src/runtime/io_mode.cpp)
set_target_properties(phase2_io_mode PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(phase2_io_mode PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase2_io_mode PRIVATE -Wall -Wextra -Wpedantic -Werror)

add_library(phase1_letterbox STATIC src/video/letterbox.cpp)
target_include_directories(phase1_letterbox PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(phase1_letterbox PRIVATE -Wall -Wextra -Wpedantic -Werror)

if(BUILD_RUNTIME)
    find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs highgui videoio)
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
        phase1_preprocess phase2_io_mode phase3_worker_scheduler phase5_cpu_affinity
        model_engine nn_process Threads::Threads ${OpenCV_LIBS}
    )
    target_compile_options(yolov5_phase5 PRIVATE -Wall -Wextra -Wpedantic -Werror)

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
endif()
