cmake_minimum_required(VERSION 3.10)
project(3DGSViewer)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 设置输出目录
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# 包含目录
include_directories(
    ${CMAKE_SOURCE_DIR}/glad/include
    ${CMAKE_SOURCE_DIR}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/include
    ${CMAKE_SOURCE_DIR}/imgui
    ${CMAKE_SOURCE_DIR}/imgui/backends
    ${CMAKE_SOURCE_DIR}/third_party/stb
)

# 源文件
set(SOURCES
    main.cpp
    ply_loader.cpp
    shader.cpp
    renderer.cpp
    glad/src/glad.c
    third_party/tinyfiledialogs.c
    imgui/imgui.cpp
    imgui/imgui_demo.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_glfw.cpp
    imgui/backends/imgui_impl_opengl3.cpp
)

# 创建可执行文件
add_executable(${PROJECT_NAME} ${SOURCES})

# 链接库
if(WIN32)
    # Windows平台
    if(MSVC)
        # Visual Studio
        target_link_libraries(${PROJECT_NAME}
            ${CMAKE_SOURCE_DIR}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/lib-vc2022/glfw3dll.lib
        )
        # 复制DLL
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/lib-vc2022/glfw3.dll
            $<TARGET_FILE_DIR:${PROJECT_NAME}>
        )
    else()
        # MinGW
        target_link_libraries(${PROJECT_NAME}
            ${CMAKE_SOURCE_DIR}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/lib-mingw-w64/libglfw3dll.a
        )
        # 复制DLL
        add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/glfw-3.4.bin.WIN64/glfw-3.4.bin.WIN64/lib-mingw-w64/glfw3.dll
            $<TARGET_FILE_DIR:${PROJECT_NAME}>
        )
    endif()
elseif(APPLE)
    # macOS
    find_library(COCOA_FRAMEWORK Cocoa)
    find_library(IOKIT_FRAMEWORK IOKit)
    find_library(COREVIDEO_FRAMEWORK CoreVideo)
    target_link_libraries(${PROJECT_NAME} ${COCOA_FRAMEWORK} ${IOKIT_FRAMEWORK} ${COREVIDEO_FRAMEWORK})
else()
    # Linux
    find_package(OpenGL REQUIRED)
    find_package(glfw3 REQUIRED)
    target_link_libraries(${PROJECT_NAME} OpenGL::GL glfw)
endif()

# OpenGL库（Windows需要）
if(WIN32)
    target_link_libraries(${PROJECT_NAME} opengl32)
endif()

# 编译选项
if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /W4 /utf-8)
    set_target_properties(${PROJECT_NAME} PROPERTIES VS_GLOBAL_EnableWindowsTargetingPlatformVersion "10.0")
else()
    target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)
endif()

