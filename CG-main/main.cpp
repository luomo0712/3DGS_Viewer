#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include "imgui/imgui.h"
#include "imgui/backends/imgui_impl_glfw.h"
#include "imgui/backends/imgui_impl_opengl3.h"
#include "ply_loader.h"
#include "renderer.h"
#include "third_party/tinyfiledialogs.h"
#include <iostream>
#include <cmath>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// 相机参数
struct Camera {
    float posX = 0.0f, posY = 0.0f, posZ = 5.0f;
    float yaw = 90.0f, pitch = 0.0f;  // yaw=90看向+Z（场景方向）
    float fov = 45.0f;
    float nearPlane = 0.1f;
    float farPlane = 100.0f;
    float speed = 2.0f;           // 移动速度
    float mouseSensitivity = 0.1f; // 鼠标灵敏度
    bool mouseLocked = false;     // 鼠标是否锁定（默认不锁定）
    bool inverted = false;        // Y轴鼠标反转
} camera;

// 场景边界
struct SceneBounds {
    float minX = -100.0f, maxX = 100.0f;
    float minY = -100.0f, maxY = 100.0f;
    float minZ = -100.0f, maxZ = 100.0f;
} sceneBounds;

// 鼠标控制
bool firstMouse = true;
float lastX = 400.0f, lastY = 300.0f;

void ProcessInput(GLFWwindow* window, float deltaTime) {
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        glfwSetWindowShouldClose(window, true);
    
    // 切换鼠标锁定
    static bool spacePressed = false;
    if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS && !spacePressed) {
        camera.mouseLocked = !camera.mouseLocked;
        glfwSetInputMode(window, GLFW_CURSOR, camera.mouseLocked ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
        if (camera.mouseLocked) {
            firstMouse = true;
        }
        spacePressed = true;
    }
    if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_RELEASE) {
        spacePressed = false;
    }
    
    // 切换视角上下翻转
    static bool fPressed = false;
    if (glfwGetKey(window, GLFW_KEY_F) == GLFW_PRESS && !fPressed) {
        camera.inverted = !camera.inverted;
        fPressed = true;
    }
    if (glfwGetKey(window, GLFW_KEY_F) == GLFW_RELEASE) {
        fPressed = false;
    }
    
    // 调整移动速度
    if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) {
        camera.speed = 5.0f; // 加速
    } else if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS) {
        camera.speed = 0.5f; // 减速
    } else {
        camera.speed = 2.0f; // 正常速度
    }
    
    // 计算相机方向向量
    float yawRad = camera.yaw * M_PI / 180.0f;
    float pitchRad = camera.pitch * M_PI / 180.0f;
    float frontX = cos(yawRad) * cos(pitchRad);
    float frontY = sin(pitchRad);
    float frontZ = sin(yawRad) * cos(pitchRad);
    
    float rightX = cos(yawRad - M_PI / 2.0f);
    float rightZ = sin(yawRad - M_PI / 2.0f);
    
    float moveSpeed = camera.speed * deltaTime;
    
    // 基于相机朝向的移动（FPS风格）
    if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) {
        camera.posX += frontX * moveSpeed;
        camera.posY += frontY * moveSpeed;
        camera.posZ += frontZ * moveSpeed;
    }
    if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) {
        camera.posX -= frontX * moveSpeed;
        camera.posY -= frontY * moveSpeed;
        camera.posZ -= frontZ * moveSpeed;
    }
    if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) {
        camera.posX += rightX * moveSpeed;  // 修复：交换方向
        camera.posZ += rightZ * moveSpeed;
    }
    if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) {
        camera.posX -= rightX * moveSpeed;  // 修复：交换方向
        camera.posZ -= rightZ * moveSpeed;
    }
    if (glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS) {
        camera.posY -= moveSpeed;
    }
    if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS) {
        camera.posY += moveSpeed;
    }
    
    // 限制相机在场景边界内
    camera.posX = std::max(sceneBounds.minX, std::min(sceneBounds.maxX, camera.posX));
    camera.posY = std::max(sceneBounds.minY, std::min(sceneBounds.maxY, camera.posY));
    camera.posZ = std::max(sceneBounds.minZ, std::min(sceneBounds.maxZ, camera.posZ));
}

void MouseCallback(GLFWwindow* window, double xpos, double ypos) {
    (void)window; // 未使用参数
    if (!camera.mouseLocked) {
        return;
    }
    
    if (firstMouse) {
        lastX = static_cast<float>(xpos);
        lastY = static_cast<float>(ypos);
        firstMouse = false;
        return;  // 第一帧不移动，防止跳动
    }

    float xoffset = static_cast<float>(xpos) - lastX;
    float yoffset = lastY - static_cast<float>(ypos);  // Y反转：鼠标上移=视角上看
    lastX = static_cast<float>(xpos);
    lastY = static_cast<float>(ypos);

    xoffset *= camera.mouseSensitivity;
    yoffset *= camera.mouseSensitivity;

    // 标准FPS控制：
    // 鼠标右移 -> yaw增加 -> 向右看
    // 鼠标上移 -> pitch增加 -> 向上看（如果inverted则相反）
    camera.yaw += xoffset;
    camera.pitch += camera.inverted ? -yoffset : yoffset;

    // 限制俯仰角
    if (camera.pitch > 89.0f)
        camera.pitch = 89.0f;
    if (camera.pitch < -89.0f)
        camera.pitch = -89.0f;
    
    // 保持yaw在合理范围内，防止数值溢出
    while (camera.yaw > 180.0f) camera.yaw -= 360.0f;
    while (camera.yaw < -180.0f) camera.yaw += 360.0f;
}

void ScrollCallback(GLFWwindow* window, double xoffset, double yoffset) {
    (void)window; // 未使用参数
    (void)xoffset; // 未使用参数
    camera.fov -= (float)yoffset;
    if (camera.fov < 1.0f)
        camera.fov = 1.0f;
    if (camera.fov > 120.0f)
        camera.fov = 120.0f;
}

void CalculateViewMatrix(float* viewMatrix) {
    // 计算相机方向（标准FPS相机）
    float yawRad = camera.yaw * static_cast<float>(M_PI) / 180.0f;
    float pitchRad = camera.pitch * static_cast<float>(M_PI) / 180.0f;
    
    // 前向量（相机看向的方向）
    float frontX = cos(yawRad) * cos(pitchRad);
    float frontY = sin(pitchRad);
    float frontZ = sin(yawRad) * cos(pitchRad);
    
    // 上向量
    float upX = 0.0f, upY = 1.0f, upZ = 0.0f;
    
    // 右向量 = front × up
    float rightX = frontY * upZ - frontZ * upY;
    float rightY = frontZ * upX - frontX * upZ;
    float rightZ = frontX * upY - frontY * upX;
    
    // 归一化右向量
    float rightLen = sqrt(rightX*rightX + rightY*rightY + rightZ*rightZ);
    if (rightLen > 0.0001f) {
        rightX /= rightLen;
        rightY /= rightLen;
        rightZ /= rightLen;
    }
    
    // 重新计算上向量 = right × front（确保正交）
    float newUpX = rightY * frontZ - rightZ * frontY;
    float newUpY = rightZ * frontX - rightX * frontZ;
    float newUpZ = rightX * frontY - rightY * frontX;
    
    // 相机位置
    float eyeX = camera.posX, eyeY = camera.posY, eyeZ = camera.posZ;
    
    // 构建视图矩阵（OpenGL列优先）
    // 第一列：右向量
    viewMatrix[0] = rightX;
    viewMatrix[1] = newUpX;
    viewMatrix[2] = -frontX;
    viewMatrix[3] = 0.0f;
    
    // 第二列：上向量
    viewMatrix[4] = rightY;
    viewMatrix[5] = newUpY;
    viewMatrix[6] = -frontY;
    viewMatrix[7] = 0.0f;
    
    // 第三列：后向量（-front）
    viewMatrix[8] = rightZ;
    viewMatrix[9] = newUpZ;
    viewMatrix[10] = -frontZ;
    viewMatrix[11] = 0.0f;
    
    // 第四列：平移（-eye在各轴上的投影）
    viewMatrix[12] = -(rightX * eyeX + rightY * eyeY + rightZ * eyeZ);
    viewMatrix[13] = -(newUpX * eyeX + newUpY * eyeY + newUpZ * eyeZ);
    viewMatrix[14] = (frontX * eyeX + frontY * eyeY + frontZ * eyeZ);
    viewMatrix[15] = 1.0f;
}

void CalculateProjMatrix(float* projMatrix, int width, int height) {
    float aspect = (float)width / (float)height;
    float fovRad = camera.fov * M_PI / 180.0f;
    float tanHalfFov = tan(fovRad / 2.0f);
    
    float zRange = camera.farPlane - camera.nearPlane;
    
    projMatrix[0] = 1.0f / (aspect * tanHalfFov);
    projMatrix[1] = 0.0f;
    projMatrix[2] = 0.0f;
    projMatrix[3] = 0.0f;
    
    projMatrix[4] = 0.0f;
    projMatrix[5] = 1.0f / tanHalfFov;
    projMatrix[6] = 0.0f;
    projMatrix[7] = 0.0f;
    
    projMatrix[8] = 0.0f;
    projMatrix[9] = 0.0f;
    projMatrix[10] = -(camera.farPlane + camera.nearPlane) / zRange;
    projMatrix[11] = -1.0f;
    
    projMatrix[12] = 0.0f;
    projMatrix[13] = 0.0f;
    projMatrix[14] = -(2.0f * camera.farPlane * camera.nearPlane) / zRange;
    projMatrix[15] = 0.0f;
}

int main(int argc, char** argv) {
    // 注册退出处理
    std::atexit([]() {
        PLYLoader::GlobalCleanup();
    });

    enum class LoadingState {
        Idle,           // 空闲
        Loading,        // 加载中
        Completed,      // 已完成（等待关闭）
        Failed,         // 失败（等待关闭）
        Cancelled       // 取消（等待关闭）
    };

    LoadingState loadingState = LoadingState::Idle;
    int loadingCloseDelay = 0;  // 关闭延迟计数器
    bool popupWasOpen = false;  // 跟踪弹出窗口状态

    // 初始化GLFW
    glfwSetErrorCallback([](int error, const char* description) {
        std::cerr << "GLFW Error " << error << ": " << description << std::endl;
    });
    
    if (!glfwInit()) {
        return -1;
    }

    // 配置OpenGL - 升级到4.3以支持Compute Shader进行GPU加速
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    // 创建窗口
    GLFWwindow* window = glfwCreateWindow(1280, 720, "3D Gaussian Splatting Viewer", nullptr, nullptr);
    if (window == nullptr) {
        std::cerr << "Failed to create GLFW window" << std::endl;
        glfwTerminate();
        return -1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // 启用垂直同步

    // 初始化GLAD
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Failed to initialize GLAD" << std::endl;
        glfwTerminate();
        return -1;
    }

    // 设置回调
    glfwSetCursorPosCallback(window, MouseCallback);
    glfwSetScrollCallback(window, ScrollCallback);
    // 默认启用鼠标（不锁定），用户可以通过Space键切换
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);

    // 初始化ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    // 初始化渲染器
    Renderer renderer;
    if (!renderer.Initialize()) {
        std::cerr << "Failed to initialize renderer" << std::endl;
        return -1;
    }

    // 加载PLY文件
    std::string plyPath = "point_cloud.ply";
    if (argc > 1) {
        plyPath = argv[1];
    }

    std::vector<GaussianSplat> splats;
    if (!PLYLoader::LoadPLY(plyPath, splats)) {
        std::cerr << "Failed to load PLY file: " << plyPath << std::endl;
        std::cerr << "Usage: " << argv[0] << " <path_to_ply_file>" << std::endl;
    } else {
        std::cout << "Successfully loaded: " << plyPath << ", splats: " << splats.size() << std::endl;
        renderer.LoadSplats(splats);
    }

    // 计算场景边界（用于设置初始相机位置）
    float initialCameraX = camera.posX;
    float initialCameraY = camera.posY;
    float initialCameraZ = camera.posZ;
    float initialYaw = camera.yaw;
    float initialPitch = camera.pitch;
    
    if (!splats.empty()) {
        // 找到第一个有效点
        float minX = 0, maxX = 0;
        float minY = 0, maxY = 0;
        float minZ = 0, maxZ = 0;
        bool foundValid = false;
        
        for (const auto& splat : splats) {
            // 跳过NaN和无穷大的值
            if (std::isnan(splat.x) || std::isnan(splat.y) || std::isnan(splat.z) ||
                std::isinf(splat.x) || std::isinf(splat.y) || std::isinf(splat.z)) {
                continue;
            }
            
            if (!foundValid) {
                minX = maxX = splat.x;
                minY = maxY = splat.y;
                minZ = maxZ = splat.z;
                foundValid = true;
            } else {
            minX = std::min(minX, splat.x);
            maxX = std::max(maxX, splat.x);
            minY = std::min(minY, splat.y);
            maxY = std::max(maxY, splat.y);
            minZ = std::min(minZ, splat.z);
            maxZ = std::max(maxZ, splat.z);
        }
        }
        
        // 打印调试信息
        std::cout << "Scene bounds: X[" << minX << ", " << maxX << "] "
                  << "Y[" << minY << ", " << maxY << "] "
                  << "Z[" << minZ << ", " << maxZ << "]" << std::endl;
        
        if (foundValid) {
        float centerX = (minX + maxX) / 2.0f;
        float centerY = (minY + maxY) / 2.0f;
        float centerZ = (minZ + maxZ) / 2.0f;
        float maxDist = std::max({maxX - minX, maxY - minY, maxZ - minZ});
            
            std::cout << "Scene center: (" << centerX << ", " << centerY << ", " << centerZ << ")" << std::endl;
            std::cout << "Scene max distance: " << maxDist << std::endl;
        
        // 设置初始相机位置
        camera.posX = centerX;
        camera.posY = centerY;
        camera.posZ = centerZ + maxDist * 1.5f;
        initialCameraX = camera.posX;
        initialCameraY = camera.posY;
        initialCameraZ = camera.posZ;
            
            std::cout << "Initial camera position: (" << camera.posX << ", " << camera.posY << ", " << camera.posZ << ")" << std::endl;
        
        // 设置场景边界（稍微扩大一点）
            float padding = maxDist * 0.5f;  // 增大padding，给相机更多移动空间
        sceneBounds.minX = minX - padding;
        sceneBounds.maxX = maxX + padding;
        sceneBounds.minY = minY - padding;
        sceneBounds.maxY = maxY + padding;
        sceneBounds.minZ = minZ - padding;
        sceneBounds.maxZ = maxZ + padding;
        } else {
            std::cerr << "Warning: No valid points found in the point cloud!" << std::endl;
        }
    }

    // 渲染循环
    float viewMatrix[16];
    float projMatrix[16];
    bool showUI = true;

    // ==================== 异步加载状态 ====================
    LoadProgress asyncLoadProgress;
    std::string asyncLoadingFile;

    std::string currentPlyPath = plyPath;
    
    // 时间管理
    float lastFrameTime = 0.0f;

    while (!glfwWindowShouldClose(window)) {
        // 计算deltaTime
        float currentFrameTime = static_cast<float>(glfwGetTime());
        float deltaTime = currentFrameTime - lastFrameTime;
        if (deltaTime > 0.1f) deltaTime = 0.1f; // 限制最大deltaTime避免卡顿
        lastFrameTime = currentFrameTime;
        
        ProcessInput(window, deltaTime);

        // ==================== 异步加载状态检查 ====================
        if (PLYLoader::IsLoading()) {
            asyncLoadProgress = PLYLoader::GetProgress();
            loadingState = LoadingState::Loading;
            loadingCloseDelay = 0;  // 重置延迟
            popupWasOpen = false;   // 重置弹出窗口状态
        } else {
            // 检查状态是否发生了变化
            if (loadingState == LoadingState::Loading) {
                // 加载线程结束，更新状态
                asyncLoadProgress = PLYLoader::GetProgress();
                
                switch (asyncLoadProgress.status) {
                    case LoadStatus::Complete: {
                        loadingState = LoadingState::Completed;
                        loadingCloseDelay = 30;  // 30帧延迟关闭
                        
                        // 处理数据
                        std::vector<GaussianSplat> newSplats;
                        if (PLYLoader::GetResult(newSplats)) {
                            splats = newSplats;
                            
                            // 检查渲染器加载是否成功
                            size_t beforeCount = renderer.GetSplatCount();
                            renderer.LoadSplats(splats);
                            size_t afterCount = renderer.GetSplatCount();
                            
                            if (afterCount == splats.size()) {
                                std::cout << "Renderer successfully loaded " << afterCount << " splats" << std::endl;
                            } else {
                                std::cerr << "WARNING: Renderer expected " << splats.size() 
                                        << " splats but got " << afterCount << std::endl;
                            }
                            
                            currentPlyPath = asyncLoadingFile;
                        }
                        break;
                    }
                        
                    case LoadStatus::Failed: {
                        loadingState = LoadingState::Failed;
                        loadingCloseDelay = 60;  // 失败时延迟更长，让用户看到错误信息
                        std::cerr << "Async load failed: " << asyncLoadProgress.errorMessage << std::endl;
                        if (asyncLoadProgress.errorMessage.find("open") != std::string::npos) {
                            tinyfd_messageBox("Error", "Failed to open file", "ok", "error", 1);
                        }
                        break;
                    }
                        
                    case LoadStatus::Cancelled: {
                        loadingState = LoadingState::Cancelled;
                        loadingCloseDelay = 30;
                        std::cout << "Loading cancelled by user" << std::endl;
                        break;
                    }
                        
                    default:
                        // 其他状态，设置为Idle
                        loadingState = LoadingState::Idle;
                        break;
                }
            }
    
            // 更新延迟计数器
            if (loadingCloseDelay > 0) {
                loadingCloseDelay--;
                if (loadingCloseDelay <= 0) {
                    loadingState = LoadingState::Idle;
                }
            }
        }
        
        // 键盘快捷键处理
        bool ctrlPressed = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS || 
                          glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
        
        // Ctrl+O: Open file(改为异步)
        static bool oPressed = false;
        if (ctrlPressed && glfwGetKey(window, GLFW_KEY_O) == GLFW_PRESS && !oPressed) {
            const char* filters[] = { "*.ply", "*.PLY" };
            const char* filePath = tinyfd_openFileDialog(
                "Select PLY File",
                "",
                2,
                filters,
                "PLY Files (*.ply)",
                0
            );
            if (filePath != nullptr) {
                // 取消当前加载（如果有）
                if (PLYLoader::IsLoading()) {
                    PLYLoader::CancelLoading();
                }
                
                // 开始异步加载
                if (PLYLoader::StartAsyncLoad(filePath)) {
                    asyncLoadingFile = filePath;
                    loadingState = LoadingState::Loading;  // 使用新的状态变量
                    loadingCloseDelay = 0;  // 重置延迟
                    popupWasOpen = false;   // 重置弹出窗口状态
                }
            }
            oPressed = true;
        }
        if (glfwGetKey(window, GLFW_KEY_O) == GLFW_RELEASE) {
            oPressed = false;
        }
        
        // Ctrl+R: 重新加载文件（改为异步）
        static bool rCtrlPressed = false;
        if (ctrlPressed && glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS && !rCtrlPressed && !currentPlyPath.empty()) {
            // 取消当前加载（如果有）
            if (PLYLoader::IsLoading()) {
                PLYLoader::CancelLoading();
            }
            
            // 开始异步加载
            if (PLYLoader::StartAsyncLoad(currentPlyPath)) {
                asyncLoadingFile = currentPlyPath;
                loadingState = LoadingState::Loading;  // 使用新的状态变量
                loadingCloseDelay = 0;  // 重置延迟
                popupWasOpen = false;   // 重置弹出窗口状态
            }
            rCtrlPressed = true;
        }
        if (glfwGetKey(window, GLFW_KEY_R) == GLFW_RELEASE) {
            rCtrlPressed = false;
        }
        
        // R (无Ctrl): 切换渲染模式
        static bool rPressed = false;
        if (!ctrlPressed && glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS && !rPressed) {
            renderer.ToggleRenderMode();
            rPressed = true;
        }
        if (glfwGetKey(window, GLFW_KEY_R) == GLFW_RELEASE) {
            rPressed = false;
        }

        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // 计算矩阵
        CalculateViewMatrix(viewMatrix);
        CalculateProjMatrix(projMatrix, display_w, display_h);

        // 渲染3DGS
        if (!splats.empty()) {
            renderer.Render(viewMatrix, projMatrix, display_w, display_h);
        } else {
            // 如果点云为空，显示提示信息
            static bool warned = false;
            if (!warned) {
                std::cerr << "Warning: No splats loaded. Please load a PLY file (Ctrl+O)" << std::endl;
                warned = true;
            }
        }

        // ImGui界面
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // 菜单栏
        if (ImGui::BeginMainMenuBar()) {
            // 文件菜单
            if (ImGui::BeginMenu("File")) {
                // 使用 MenuItem 的 enabled 参数来控制禁用状态
                if (ImGui::MenuItem("Open File...", "Ctrl+O", false, loadingState == LoadingState::Idle)) {
                    const char* filters[] = { "*.ply", "*.PLY" };
                    const char* filePath = tinyfd_openFileDialog(
                        "Select PLY File",
                        "",
                        2,
                        filters,
                        "PLY Files (*.ply)",
                        0
                    );
                    if (filePath != nullptr) {
                        // 取消当前加载（如果有）
                        if (PLYLoader::IsLoading()) {
                            PLYLoader::CancelLoading();
                        }
                        
                        // 开始异步加载
                        if (PLYLoader::StartAsyncLoad(filePath)) {
                            asyncLoadingFile = filePath;
                            loadingState = LoadingState::Loading;
                            loadingCloseDelay = 0;
                            popupWasOpen = false;
                        }
                    }
                }
                
                // 重新加载按钮，当没有当前文件或正在加载时禁用
                bool canReload = !currentPlyPath.empty() && (loadingState == LoadingState::Idle);
                if (ImGui::MenuItem("Reload", "Ctrl+R", false, canReload)) {
                    // 开始异步加载
                    if (PLYLoader::StartAsyncLoad(currentPlyPath)) {
                        asyncLoadingFile = currentPlyPath;
                        loadingState = LoadingState::Loading;
                        loadingCloseDelay = 0;
                        popupWasOpen = false;
                    }
                }
                
                ImGui::Separator();
                if (ImGui::MenuItem("Exit", "Alt+F4")) {
                    glfwSetWindowShouldClose(window, true);
                }
                ImGui::EndMenu();
            }
            
            // 设置菜单
            if (ImGui::BeginMenu("Settings")) {
                if (ImGui::MenuItem("Show/Hide Control Panel", nullptr, &showUI)) {
                    // showUI 已经自动切换
                }
                ImGui::Separator();
                
                RenderMode currentMode = renderer.GetRenderMode();
                if (ImGui::MenuItem("Point Cloud Mode", nullptr, currentMode == RenderMode::PointCloud)) {
                    renderer.SetRenderMode(RenderMode::PointCloud);
                }
                if (ImGui::MenuItem("Surfel Mode (Recommended)", nullptr, currentMode == RenderMode::Surfel)) {
                    renderer.SetRenderMode(RenderMode::Surfel);
                }
                ImGui::Separator();
                
                if (ImGui::MenuItem("Reset Camera", nullptr, false)) {
                    camera.posX = initialCameraX;
                    camera.posY = initialCameraY;
                    camera.posZ = initialCameraZ;
                    camera.yaw = initialYaw;
                    camera.pitch = initialPitch;
                    camera.fov = 45.0f;
                    firstMouse = true;
                }
                if (ImGui::MenuItem("Center View", nullptr, false, !splats.empty())) {
                    if (!splats.empty()) {
                        float minX = splats[0].x, maxX = splats[0].x;
                        float minY = splats[0].y, maxY = splats[0].y;
                        float minZ = splats[0].z, maxZ = splats[0].z;
                        for (const auto& splat : splats) {
                            minX = std::min(minX, splat.x);
                            maxX = std::max(maxX, splat.x);
                            minY = std::min(minY, splat.y);
                            maxY = std::max(maxY, splat.y);
                            minZ = std::min(minZ, splat.z);
                            maxZ = std::max(maxZ, splat.z);
                        }
                        float centerX = (minX + maxX) / 2.0f;
                        float centerY = (minY + maxY) / 2.0f;
                        float centerZ = (minZ + maxZ) / 2.0f;
                        float maxDist = std::max({maxX - minX, maxY - minY, maxZ - minZ});
                        camera.posX = centerX;
                        camera.posY = centerY + maxDist * 0.3f;
                        camera.posZ = centerZ - maxDist * 2.0f;
                        camera.yaw = 90.0f;  // 看向+Z（场景方向）
                        camera.pitch = -5.0f;
                        firstMouse = true;
                    }
                }
                ImGui::EndMenu();
            }
            
            // 帮助菜单
            if (ImGui::BeginMenu("Help")) {
                if (ImGui::MenuItem("About")) {
                    tinyfd_messageBox(
                        "About",
                        "3D Gaussian Splatting Viewer\n\n"
                        "A viewer for 3D Gaussian Splatting point cloud data.\n\n"
                        "Controls:\n"
                        "WASD - Move camera\n"
                        "QE - Move up/down\n"
                        "Mouse - Rotate view\n"
                        "Scroll - Zoom\n"
                        "Space - Toggle mouse lock\n"
                        "R - Toggle render mode",
                        "ok",
                        "info",
                        1
                    );
                }
                ImGui::EndMenu();
            }
            
            ImGui::EndMainMenuBar();
        }

        if (showUI) {
            ImGui::Begin("Control Panel");
            ImGui::Text("3D Gaussian Splatting Viewer");
            ImGui::Separator();

            // 显示异步加载状态
            if (loadingState != LoadingState::Idle) {
                ImGui::Separator();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.8f, 0.0f, 1.0f));
                
                // 根据状态显示不同的消息
                const char* stateStr = "";
                switch (loadingState) {
                    case LoadingState::Loading: stateStr = "Loading"; break;
                    case LoadingState::Completed: stateStr = "Completed"; break;
                    case LoadingState::Failed: stateStr = "Failed"; break;
                    case LoadingState::Cancelled: stateStr = "Cancelled"; break;
                    default: stateStr = "Unknown";
                }
                ImGui::Text("Status: %s - %s", stateStr, asyncLoadingFile.c_str());
                ImGui::PopStyleColor();
                
                // 进度条
                ImGui::ProgressBar(asyncLoadProgress.progress, ImVec2(-1, 20));
                
                // 状态消息
                ImGui::Text("Status: %s", asyncLoadProgress.statusMessage.c_str());
                
                // 加载点数
                if (asyncLoadProgress.totalPoints > 0) {
                    ImGui::Text("Points: %zu / %zu (%.1f%%)", 
                                asyncLoadProgress.loadedPoints, 
                                asyncLoadProgress.totalPoints,
                                asyncLoadProgress.loadedPoints * 100.0f / asyncLoadProgress.totalPoints);
                }
                
                // 取消按钮（仅在加载中显示）
                if (loadingState == LoadingState::Loading && ImGui::Button("Cancel Loading")) {
                    PLYLoader::CancelLoading();
                }
                
                ImGui::Separator();
            }
            
            ImGui::Text("Camera Controls:");
            ImGui::BulletText("WASD - Move (FPS style)");
            ImGui::BulletText("QE - Move Up/Down");
            ImGui::BulletText("Shift - Speed Up");
            ImGui::BulletText("Ctrl - Slow Down");
            ImGui::BulletText("Space - Toggle Mouse Lock");
            ImGui::BulletText("F - Toggle View Invert (上下翻转)");
            ImGui::BulletText("R - Toggle Render Mode (平滑/点云)");
            ImGui::BulletText("Mouse - Rotate View");
            ImGui::BulletText("Scroll - Zoom (FOV)");
            ImGui::Separator();
            
            ImGui::Text("Camera Info:");
            ImGui::Text("Position: (%.2f, %.2f, %.2f)", camera.posX, camera.posY, camera.posZ);
            ImGui::Text("Rotation: Yaw=%.1f, Pitch=%.1f", camera.yaw, camera.pitch);
            ImGui::Text("Speed: %.1f", camera.speed);
            ImGui::Text("FOV: %.1f", camera.fov);
            ImGui::Text("View Inverted: %s", camera.inverted ? "Yes" : "No");
            ImGui::Separator();
            
            ImGui::Text("Render Mode:");
            RenderMode mode = renderer.GetRenderMode();
            const char* modeName;
            if (mode == RenderMode::Surfel) {
                modeName = "Surfel (Recommended)";
            } else {
                modeName = "Point Cloud";
            }
            ImGui::Text("Current: %s", modeName);
            ImGui::Separator();
            
            // 相机设置
            ImGui::SliderFloat("Mouse Sensitivity", &camera.mouseSensitivity, 0.01f, 1.0f);
            ImGui::SliderFloat("Base Speed", &camera.speed, 0.1f, 10.0f);
            
            if (ImGui::Button("Reset Camera")) {
                camera.posX = initialCameraX;
                camera.posY = initialCameraY;
                camera.posZ = initialCameraZ;
                camera.yaw = initialYaw;
                camera.pitch = initialPitch;
                camera.fov = 45.0f;
                firstMouse = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Center View")) {
                if (!splats.empty()) {
                    float minX = splats[0].x, maxX = splats[0].x;
                    float minY = splats[0].y, maxY = splats[0].y;
                    float minZ = splats[0].z, maxZ = splats[0].z;
                    for (const auto& splat : splats) {
                        minX = std::min(minX, splat.x);
                        maxX = std::max(maxX, splat.x);
                        minY = std::min(minY, splat.y);
                        maxY = std::max(maxY, splat.y);
                        minZ = std::min(minZ, splat.z);
                        maxZ = std::max(maxZ, splat.z);
                    }
                    float centerX = (minX + maxX) / 2.0f;
                    float centerY = (minY + maxY) / 2.0f;
                    float centerZ = (minZ + maxZ) / 2.0f;
                    float maxDist = std::max({maxX - minX, maxY - minY, maxZ - minZ});
                    
                    // 将相机放在场景后方，看向场景中心
                    camera.posX = centerX;
                    camera.posY = centerY + maxDist * 0.3f;  // 稍微抬高
                    camera.posZ = centerZ - maxDist * 2.0f;  // 放在场景后方（-Z）
                    camera.yaw = 90.0f;   // 看向+Z（场景方向）
                    camera.pitch = -5.0f;  // 稍微向下看
                    firstMouse = true;
                }
            }
            ImGui::Separator();
            
            ImGui::Text("File Info:");
            ImGui::Text("Current File: %s", currentPlyPath.c_str());
            ImGui::Text("Total Splats: %zu", splats.size());
            ImGui::Separator();
            
            if (ImGui::Button("Reload File")) {
                // std::vector<GaussianSplat> newSplats;
                // if (PLYLoader::LoadPLY(currentPlyPath, newSplats)) {
                //     splats = newSplats;
                //     renderer.LoadSplats(splats);
                // }
                // 开始异步加载
                if (PLYLoader::StartAsyncLoad(currentPlyPath)) {
                    asyncLoadingFile = currentPlyPath;
                    loadingState = LoadingState::Loading;
                    loadingCloseDelay = 0;
                    popupWasOpen = false;
                }
            }
            
            ImGui::Separator();
            ImGui::Text("Performance Options:");
            
            // 排序开关
            bool sortingEnabled = renderer.IsSortingEnabled();
            if (ImGui::Checkbox("Enable Depth Sorting", &sortingEnabled)) {
                renderer.SetSortingEnabled(sortingEnabled);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Disable for higher FPS (may cause visual artifacts)");
            }
            
            // 渲染比例滑块
            float renderRatio = renderer.GetRenderRatio();
            if (ImGui::SliderFloat("Render Ratio", &renderRatio, 0.1f, 1.0f, "%.1f")) {
                renderer.SetRenderRatio(renderRatio);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Lower = faster but less detail (renders %.0f%% of points)", renderRatio * 100);
            }
            
            // 快速预设按钮
            if (ImGui::Button("Fast Mode")) {
                renderer.SetSortingEnabled(false);
                renderer.SetRenderRatio(0.3f);
            }
            ImGui::SameLine();
            if (ImGui::Button("Quality Mode")) {
                renderer.SetSortingEnabled(true);
                renderer.SetRenderRatio(1.0f);
            }
            
            ImGui::Separator();
            ImGui::Text("Performance Stats:");
            ImGui::Text("FPS: %.1f", io.Framerate);
            ImGui::Text("Frame Time: %.2f ms", 1000.0f / io.Framerate);
            ImGui::Text("Rendered Points: %zu / %zu", 
                static_cast<size_t>(renderer.GetSplatCount() * renderer.GetRenderRatio()),
                renderer.GetSplatCount());
            
            // GPU加速状态
            if (renderer.IsGPUSortEnabled()) {
                ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.0f, 1.0f), "GPU Sorting: ENABLED");
            } else {
                ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "GPU Sorting: CPU Fallback");
            }
            ImGui::End();
        }

        // ==================== 添加异步加载模态窗口 ====================
        if (loadingState != LoadingState::Idle && !popupWasOpen) {
            ImGui::OpenPopup("Loading...");
            popupWasOpen = true;
        } else if (loadingState == LoadingState::Idle && popupWasOpen) {
            // 确保模态窗口被关闭
            ImGui::CloseCurrentPopup();
            popupWasOpen = false;
        }
        
        // 居中显示加载窗口
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), 
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        
        bool showLoadingPopup = (loadingState != LoadingState::Idle) && popupWasOpen;

        if (showLoadingPopup && ImGui::BeginPopupModal("Loading...", nullptr, 
                       ImGuiWindowFlags_AlwaysAutoResize | 
                       ImGuiWindowFlags_NoMove | 
                       ImGuiWindowFlags_NoCollapse)) {
            
            // 如果状态已经是 Idle，立即关闭窗口
            if (loadingState == LoadingState::Idle) {
                ImGui::CloseCurrentPopup();
                popupWasOpen = false;
                ImGui::EndPopup();
                // 跳过后续绘制代码
                // 不需要 return，继续执行后面的 ImGui::Render() 等代码
            } else {
                ImGui::Text("Loading file...");
                ImGui::Separator();
                
                // 文件名
                ImGui::Text("File: %s", asyncLoadingFile.c_str());
                
                // 进度条
                ImGui::ProgressBar(asyncLoadProgress.progress, ImVec2(300, 20));
                
                // 状态
                const char* statusStr = "";
                switch (asyncLoadProgress.status) {
                    case LoadStatus::Loading: statusStr = "Opening file..."; break;
                    case LoadStatus::Parsing: statusStr = "Parsing data..."; break;
                    case LoadStatus::Converting: statusStr = "Converting 3DGS data..."; break;
                    default: statusStr = asyncLoadProgress.statusMessage.c_str();
                }
                ImGui::Text("Status: %s", statusStr);
                
                // 加载点数
                if (asyncLoadProgress.totalPoints > 0) {
                    ImGui::Text("Points: %zu / %zu", 
                                asyncLoadProgress.loadedPoints, 
                                asyncLoadProgress.totalPoints);
                }
                
                ImGui::Separator();
                
                // 根据状态显示不同的按钮
                if (loadingState == LoadingState::Loading) {
                    // 加载中：显示取消按钮
                    if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                        PLYLoader::CancelLoading();
                    }
                } else {
                    // 已完成/失败/取消：显示关闭按钮
                    if (ImGui::Button("Close", ImVec2(120, 0))) {
                        loadingState = LoadingState::Idle;
                        loadingCloseDelay = 0;
                        ImGui::CloseCurrentPopup();
                    }
                    
                    // 自动关闭倒计时
                    if (loadingCloseDelay > 0) {
                        ImGui::SameLine();
                        ImGui::Text("Auto Closing...");
                    }
                }
                
                ImGui::EndPopup();
            }
        }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
        glfwPollEvents();
    }


    // ==================== 改进的清理顺序 ====================
    // 1. 首先取消任何正在进行的异步加载
    PLYLoader::CancelLoading();
    
    // 2. 等待一小段时间确保异步线程收到取消信号
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    
    // 3. 清理渲染器（释放OpenGL资源）
    renderer.Cleanup();
    
    // 4. 清理ImGui
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    
    // 5. 清理GLFW窗口
    glfwDestroyWindow(window);
    
    // 6. 最后进行全面的异步清理
    PLYLoader::GlobalCleanup();
    
    // 7. 等待确保所有线程都已完成
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    
    // 8. 终止GLFW
    glfwTerminate();

    return 0;
}

