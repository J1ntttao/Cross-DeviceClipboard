cmake_minimum_required(VERSION 3.16)
project(CrossDeviceClipboard VERSION 1.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network)
add_executable(CrossDeviceClipboard WIN32
    main.cpp mainwindow.cpp mainwindow.h
    lansync.cpp lansync.h clipboardmanager.cpp clipboardmanager.h
    autostart.cpp autostart.h)
target_link_libraries(CrossDeviceClipboard PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
if(MSVC)
    target_compile_options(CrossDeviceClipboard PRIVATE /utf-8)
endif()
if(QT_VERSION_MAJOR EQUAL 6)
    set_property(TARGET CrossDeviceClipboard PROPERTY CXX_STANDARD 17)
endif()
