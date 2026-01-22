# GLAD CMakeLists.txt
# 如果GLAD目录存在，则编译GLAD

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/glad.c)
    add_library(glad STATIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src/glad.c
    )
    
    target_include_directories(glad PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    
    # 设置OpenGL包含目录
    if(OpenGL_FOUND)
        target_link_libraries(glad PUBLIC OpenGL::GL)
    endif()
    
    message(STATUS "GLAD found and will be compiled")
else()
    message(WARNING "GLAD source file not found. Please download GLAD from https://glad.dav1d.de/")
endif()

