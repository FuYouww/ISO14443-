cmake_minimum_required(VERSION 3.16)

# 统一项目名：和文件夹一致
project(ISO14443_DEBUG_1 VERSION 0.1 LANGUAGES CXX)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 合并依赖，简化写法
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets SerialPort Core)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core)

# 所有源文件完整列表（包含read_card，无遗漏）
set(PROJECT_SOURCES
        main.cpp
        mainwindow.cpp
        mainwindow.h
        mainwindow.ui
        basic_communication.cpp
        basic_communication.h
        chunk_operation.cpp
        chunk_operation.h
        file_operation.cpp
        file_operation.h
        read_card.cpp
        read_card.h
        cmd_config_manager.h
        cmd_config_manager.cpp
)

# Qt6 编译规则
if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(ISO14443_DEBUG_1
        MANUAL_FINALIZATIONs
        ${PROJECT_SOURCES}
    )
else()
    # Qt5 编译规则（仅用统一的源文件列表，不重复添加）
    if(ANDROID)
        add_library(ISO14443_DEBUG_1 SHARED ${PROJECT_SOURCES}
            chunk_operation.h chunk_operation.cpp)
    else()
        add_executable(ISO14443_DEBUG_1 ${PROJECT_SOURCES}
            cmd_config_manager.h cmd_config_manager.cpp
            iso14443_adapter.h iso14443_adapter.cpp)
    endif()
endif()

# 统一链接库
target_link_libraries(ISO14443_DEBUG_1 PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::SerialPort
    Qt${QT_VERSION_MAJOR}::Core
)
target_link_libraries(ISO14443_DEBUG_1 PRIVATE Qt${QT_VERSION_MAJOR}::Core)

# 程序配置
set_target_properties(ISO14443_DEBUG_1 PROPERTIES
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

include(GNUInstallDirs)
install(TARGETS ISO14443_DEBUG_1
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(ISO14443_DEBUG_1)
endif()
