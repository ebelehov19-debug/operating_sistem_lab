find_path(ZMQ_INCLUDE_DIR zmq.h)
find_library(ZMQ_LIBRARY zmq)

if(NOT ZMQ_INCLUDE_DIR OR NOT ZMQ_LIBRARY)
    message(FATAL_ERROR "ZeroMQ development files are required (libzmq3-dev on Ubuntu).")
endif()

add_library(worker_process STATIC worker_process.c)
target_include_directories(worker_process PUBLIC
    "${PROJECT_SOURCE_DIR}/include"
    "${ZMQ_INCLUDE_DIR}"
)
target_link_libraries(worker_process PUBLIC "${ZMQ_LIBRARY}")

add_library(worker_exec STATIC exec.c timer.c)
target_link_libraries(worker_exec PUBLIC worker_process)

add_executable(controller controller.c)
target_link_libraries(controller PRIVATE worker_exec)

add_executable(worker worker.c)
target_link_libraries(worker PRIVATE worker_exec)
add_dependencies(controller worker)
