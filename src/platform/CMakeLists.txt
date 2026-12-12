set(vedam_platform_sources
    posix/memory.c
    posix/string.c
    posix/thread.c
    posix/sleep.c
    posix/env.c
    posix/process.c
    posix/futex.c
    posix/wait.c
    posix/dl.c
)

vedam_module(vedam_platform ${vedam_platform_sources})
target_link_libraries(vedam_platform PUBLIC Threads::Threads rt ${CMAKE_DL_LIBS})
