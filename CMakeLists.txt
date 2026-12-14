cmake_minimum_required(VERSION 3.16)
project(TrueCat VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(WIN32)
    add_executable(TrueCat WIN32
        src/core/animator.cpp
        src/platform/windows/metrics.cpp
        src/platform/windows/main.cpp
        src/platform/windows/resource.rc
    )

    target_include_directories(TrueCat PRIVATE src)

    # Link only essential Windows system libraries (zero external dependencies)
    target_link_libraries(TrueCat PRIVATE
        user32
        gdi32
        shell32
    )

    # Keep binary size small in Release builds
    if(MSVC)
        target_compile_options(TrueCat PRIVATE /W4 /O1)
        target_link_options(TrueCat PRIVATE /OPT:REF /OPT:ICF)
    else()
        target_compile_options(TrueCat PRIVATE -Wall -Wextra -Os)
        target_link_options(TrueCat PRIVATE -static -static-libgcc -static-libstdc++ -s)
    endif()
endif()
