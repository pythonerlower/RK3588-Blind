cmake_minimum_required(VERSION 3.10 FATAL_ERROR)
project(rk3566-demo VERSION 0.0.1 LANGUAGES CXX)
message(STATUS "System: ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_VERSION}")

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

SET(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++11 -lpthread")

set(LIB_ARCH "aarch64")

set(RKNN_API_PATH ${CMAKE_CURRENT_SOURCE_DIR}/librknn_api)
set(RKNN_API_INCLUDE_PATH ${RKNN_API_PATH}/include)
set(RKNN_API_LIB_PATH ${RKNN_API_PATH}/${LIB_ARCH}/librknnrt.so)

set(3RDPARTY_PATH ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty)
set(OpenCV_DIR ${3RDPARTY_PATH}/opencv/opencv-linux-${LIB_ARCH}/lib)


find_package(OpenCV REQUIRED)
message(STATUS "    include path: ${OpenCV_INCLUDE_DIRS}")
include_directories(
    ${OpenCV_INCLUDE_DIRS}
    ${RKNN_API_INCLUDE_PATH}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
add_library(nn_process SHARED
            src/postprocess.cpp
)

#add_executable(yolov5_video src/main.cpp)
#
#target_link_libraries(yolov5_video
#        nn_process
#        ${RKNN_API_LIB_PATH}
#        ${OpenCV_LIBS}
#)

add_library(model_engine SHARED src/yolov5model.cpp) 

target_link_libraries(model_engine
    ${RKNN_API_LIB_PATH}
    nn_process
    ${OpenCV_LIBS}
)

add_executable(yolov5_thread_pool 
    src/main_thread_camera.cpp
    src/yolov5threadpool.cpp
    )

target_link_libraries(yolov5_thread_pool
        model_engine
)
