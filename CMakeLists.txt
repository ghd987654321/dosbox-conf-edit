cmake_minimum_required(VERSION 3.16)
project(dosbox-conf-edit)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

# 1. Base sources
set(APP_SOURCES main.cpp resources.qrc)

# 2. Add OS-specific icon files to the source list
if(WIN32)
    list(APPEND APP_SOURCES appicon.rc)
elseif(APPLE)
    list(APPEND APP_SOURCES icon.icns)
endif()

# macOS specific setting to build an App Bundle instead of a raw binary
if(APPLE)
    add_executable(dosbox-conf-edit MACOSX_BUNDLE ${APP_SOURCES})
else()
    add_executable(dosbox-conf-edit ${APP_SOURCES})
endif()

# 3. Apply macOS bundle properties
if(APPLE)
    set_target_properties(dosbox-conf-edit PROPERTIES
        MACOSX_BUNDLE_ICON_FILE icon.icns
        RESOURCE icon.icns
    )
endif()

target_link_libraries(dosbox-conf-edit Qt6::Widgets)