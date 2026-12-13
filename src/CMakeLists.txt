set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)

add_library(implementation_1 SHARED implementation_1.c)
add_library(implementation_2 SHARED implementation_2.c)

add_executable(main_linked main_linked.c)
target_link_libraries(main_linked PRIVATE implementation_1)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(main_dynamic main_dynamic.c)
    target_link_libraries(main_dynamic PRIVATE ${CMAKE_DL_LIBS})
    add_dependencies(main_dynamic implementation_1 implementation_2)
endif()
