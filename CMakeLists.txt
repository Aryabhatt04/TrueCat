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

    target_include_directories(TrueCat PRIVATE src ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(TrueCat PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)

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
        target_compile_options(TrueCat PRIVATE -Wall -Wextra -Os -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections)
        target_link_options(TrueCat PRIVATE -static -static-libgcc -Wl,--gc-sections -s)
    endif()
elseif(APPLE)
    enable_language(OBJCXX)

    set(MAC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/TrueCat.icns")
    set(MAC_SOURCES
        src/core/animator.cpp
        src/platform/macos/metrics.mm
        src/platform/macos/main.mm
    )
    if(EXISTS "${MAC_ICON}")
        set_source_files_properties("${MAC_ICON}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources"
        )
        list(APPEND MAC_SOURCES "${MAC_ICON}")
    endif()

    add_executable(TrueCat MACOSX_BUNDLE ${MAC_SOURCES})

    target_include_directories(TrueCat PRIVATE src ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(TrueCat PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
    set_target_properties(TrueCat PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "TrueCat"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.aryabhatt04.truecat"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "TrueCat.icns"
        XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    )

    target_compile_options(TrueCat PRIVATE -Wall -Wextra -Os -fobjc-arc)
    target_link_libraries(TrueCat PRIVATE
        "-framework Cocoa"
        "-framework IOKit"
        "-framework CoreFoundation"
        "-framework CoreGraphics"
    )
endif()
