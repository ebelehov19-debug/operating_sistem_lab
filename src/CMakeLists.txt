foreach(program IN ITEMS parent child)
    add_executable(${program} ${program}.c io.c)
    target_compile_options(${program} PRIVATE -Wall -Wextra -Wpedantic -g)
endforeach()
