add_executable(circle_mc main.c options.c monte_carlo.c parallel.c)
target_compile_definitions(circle_mc PRIVATE _GNU_SOURCE)
target_compile_options(circle_mc PRIVATE -Wall -Wextra -Wpedantic -Wconversion -O2 -g)
target_link_libraries(circle_mc PRIVATE Threads::Threads m)
