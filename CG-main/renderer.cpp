#include "renderer.h"
#include <GLFW/glfw3.h>
#include <iostream>
#include <cmath>
#include <algorithm>
#include <vector>
#include <thread>
#include <cstring>

// OpenGL 4.3+ Compute Shader常量
#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_SHADER_STORAGE_BARRIER_BIT
#define GL_SHADER_STORAGE_BARRIER_BIT 0x00002000
#endif
// OpenGL 3.2+ Sync对象常量
#ifndef GL_SYNC_GPU_COMMANDS_COMPLETE
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#endif
#ifndef GL_SYNC_FLUSH_COMMANDS_BIT
#define GL_SYNC_FLUSH_COMMANDS_BIT 0x00000001
#endif
#ifndef GL_ALREADY_SIGNALED
#define GL_ALREADY_SIGNALED 0x911A
#endif
#ifndef GL_CONDITION_SATISFIED
#define GL_CONDITION_SATISFIED 0x911C
#endif

// Compute Shader函数指针
typedef void (*PFNGLDISPATCHCOMPUTEPROC)(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z);
typedef void (*PFNGLMEMORYBARRIERPROC)(GLbitfield barriers);
typedef GLsync (*PFNGLFENCESYNCPROC)(GLenum condition, GLbitfield flags);
typedef GLenum (*PFNGLCLIENTWAITSYNCPROC)(GLsync sync, GLbitfield flags, GLuint64 timeout);
typedef void (*PFNGLDELETESYNCPROC)(GLsync sync);
typedef void (*PFNGLFLUSHPROC)();

static PFNGLDISPATCHCOMPUTEPROC glDispatchComputeFunc = nullptr;
static PFNGLMEMORYBARRIERPROC glMemoryBarrierFunc = nullptr;
static PFNGLFENCESYNCPROC glFenceSyncFunc = nullptr;
static PFNGLCLIENTWAITSYNCPROC glClientWaitSyncFunc = nullptr;
static PFNGLDELETESYNCPROC glDeleteSyncFunc = nullptr;
static PFNGLFLUSHPROC glFlushFunc = nullptr;

static void LoadComputeShaderFunctions() {
    if (!glDispatchComputeFunc) {
        glDispatchComputeFunc = (PFNGLDISPATCHCOMPUTEPROC)glfwGetProcAddress("glDispatchCompute");
    }
    if (!glMemoryBarrierFunc) {
        glMemoryBarrierFunc = (PFNGLMEMORYBARRIERPROC)glfwGetProcAddress("glMemoryBarrier");
    }
    if (!glFenceSyncFunc) {
        glFenceSyncFunc = (PFNGLFENCESYNCPROC)glfwGetProcAddress("glFenceSync");
    }
    if (!glClientWaitSyncFunc) {
        glClientWaitSyncFunc = (PFNGLCLIENTWAITSYNCPROC)glfwGetProcAddress("glClientWaitSync");
    }
    if (!glDeleteSyncFunc) {
        glDeleteSyncFunc = (PFNGLDELETESYNCPROC)glfwGetProcAddress("glDeleteSync");
    }
    if (!glFlushFunc) {
        glFlushFunc = (PFNGLFLUSHPROC)glfwGetProcAddress("glFlush");
    }
}

#define glFenceSync glFenceSyncFunc
#define glClientWaitSync glClientWaitSyncFunc
#define glDeleteSync glDeleteSyncFunc

#define glDispatchCompute glDispatchComputeFunc
#define glMemoryBarrier glMemoryBarrierFunc

Renderer::Renderer() : VAO(0), VBO(0), SurfelVAO(0), SurfelVBO(0), 
    depthComputeShader(0), bitonicSortShader(0), depthSSBO(0), indexSSBO(0), sortedSplatSSBO(0),
    gpuSortSync(nullptr), gpuSortInitialized(false), gpuSortInProgress(false),
    splatCount(0), surfelSplatCount(0), surfelShaderInitialized(false),
    sortingEnabled(true), renderRatio(1.0f), renderMode(RenderMode::Surfel),
    lastCamX(0), lastCamY(0), lastCamZ(0), frameCounter(0) {
}

Renderer::~Renderer() {
    Cleanup();
}

bool Renderer::Initialize() {
    std::cerr << "Initializing PointCloud shader..." << std::endl;
    if (!InitializePointCloudShader()) {
        std::cerr << "Failed to initialize PointCloud shader" << std::endl;
        return false;
    }
    std::cerr << "PointCloud shader initialized successfully" << std::endl;

    std::cerr << "Initializing Surfel shader..." << std::endl;
    if (!InitializeSurfelShader()) {
        std::cerr << "Warning: Failed to initialize surfel shader. Using PointCloud mode." << std::endl;
        renderMode = RenderMode::PointCloud;
    } else {
        std::cerr << "Surfel shader initialized successfully" << std::endl;
    }

    // 初始化GPU排序
    if (InitializeGPUSorting()) {
        std::cerr << "GPU sorting enabled!" << std::endl;
    } else {
        std::cerr << "GPU sorting not available, using CPU sorting." << std::endl;
    }

    return true;
}

bool Renderer::InitializePointCloudShader() {
    const char* vertexShaderSource = R"(
#version 330 core
layout (location = 0) in vec3 position;
layout (location = 1) in vec3 color;
layout (location = 2) in float opacity;
layout (location = 3) in vec4 rotation;
layout (location = 4) in vec3 scale;

uniform mat4 viewMatrix;
uniform mat4 projMatrix;
uniform vec2 viewportSize;

out vec3 fragColor;
out float fragOpacity;

void main() {
    fragColor = color;
    fragOpacity = opacity;
    
    vec3 flippedPos = vec3(position.x, -position.y, position.z);
    vec4 viewPos = viewMatrix * vec4(flippedPos, 1.0);
    gl_Position = projMatrix * viewPos;
    
    float dist = length(viewPos.xyz);
    float pointSize = (scale.x == 1.0 && scale.y == 1.0 && scale.z == 1.0) 
        ? max(0.5, 20.0 / max(dist, 0.1)) 
        : max(0.5, sqrt(scale.x * scale.y) * 10.0 / max(dist, 0.1));
    gl_PointSize = pointSize;
}
)";

    const char* fragmentShaderSource = R"(
#version 330 core
in vec3 fragColor;
in float fragOpacity;

out vec4 FragColor;

void main() {
    vec2 coord = gl_PointCoord - vec2(0.5);
    float dist = length(coord);
    
    if (dist > 0.5) {
        discard;
    }
    
    float alpha = exp(-8.0 * dist * dist) * fragOpacity;
    FragColor = vec4(fragColor, alpha);
}
)";

    return shader.LoadFromString(vertexShaderSource, fragmentShaderSource);
}

bool Renderer::InitializeSurfelShader() {
    const char* vertexShaderSource = R"(
#version 330 core
layout (location = 0) in vec3 position;
layout (location = 1) in vec3 color;
layout (location = 2) in float opacity;
layout (location = 3) in vec4 rotation;
layout (location = 4) in vec3 scale;

uniform mat4 viewMatrix;
uniform mat4 projMatrix;
uniform vec2 viewportSize;
uniform float focalX;
uniform float focalY;
uniform float tanFovX;
uniform float tanFovY;

out vec3 fragColor;
out float fragOpacity;
out vec3 fragConic;
out vec2 fragCenter;

mat3 quatToRotMat(vec4 q) {
    float w = q.x, x = q.y, y = q.z, z = q.w;
    float len2 = w*w + x*x + y*y + z*z;
    if (len2 > 0.0001) {
        float invLen = inversesqrt(len2);
        w *= invLen; x *= invLen; y *= invLen; z *= invLen;
    }
    y = -y;
    return mat3(
        1.0 - 2.0*(y*y + z*z), 2.0*(x*y - w*z), 2.0*(x*z + w*y),
        2.0*(x*y + w*z), 1.0 - 2.0*(x*x + z*z), 2.0*(y*z - w*x),
        2.0*(x*z - w*y), 2.0*(y*z + w*x), 1.0 - 2.0*(x*x + y*y)
    );
}

void main() {
    fragColor = color;
    fragOpacity = opacity;
    
    vec3 flippedPos = vec3(position.x, -position.y, position.z);
    vec4 viewPos = viewMatrix * vec4(flippedPos, 1.0);
    float depth = -viewPos.z;
    
    if (depth < 0.1 || depth > 1000.0) {
        gl_Position = vec4(0, 0, -1000, 1);
        gl_PointSize = 0.0;
        fragConic = vec3(0);
        return;
    }
    
    mat3 R = quatToRotMat(rotation);
    mat3 S = mat3(scale.x, 0, 0, 0, scale.y, 0, 0, 0, scale.z);
    mat3 M = R * S;
    mat3 cov3D = M * transpose(M);
    
    vec3 t = vec3(viewPos.x, viewPos.y, depth);
    
    float limx = 1.3 * tanFovX;
    float limy = 1.3 * tanFovY;
    float txtz = t.x / t.z;
    float tytz = t.y / t.z;
    t.x = min(limx, max(-limx, txtz)) * t.z;
    t.y = min(limy, max(-limy, tytz)) * t.z;
    
    float focal_z = focalX / t.z;
    float focal_z2 = focalX / (t.z * t.z);
    mat3 J = mat3(
        focal_z, 0.0, -focal_z2 * t.x,
        0.0, focalY / t.z, -focalY / (t.z * t.z) * t.y,
        0.0, 0.0, 0.0
    );
    
    mat3 W = mat3(viewMatrix);
    mat3 T_mat = J * W;
    mat3 cov2D_full = T_mat * cov3D * transpose(T_mat);
    
    float cov2D_00 = cov2D_full[0][0];
    float cov2D_01 = cov2D_full[0][1];
    float cov2D_11 = cov2D_full[1][1];
    
    float filter_value = 0.1;
    cov2D_00 += filter_value;
    cov2D_11 += filter_value;
    
    float det = cov2D_00 * cov2D_11 - cov2D_01 * cov2D_01;
    if (det <= 0.0001) {
        gl_Position = vec4(0, 0, -1000, 1);
        gl_PointSize = 0.0;
        fragConic = vec3(0);
        return;
    }
    float det_inv = 1.0 / det;
    fragConic = vec3(cov2D_11 * det_inv, -cov2D_01 * det_inv, cov2D_00 * det_inv);
    
    float mid = 0.5 * (cov2D_00 + cov2D_11);
    float discriminant = mid * mid - det;
    float lambda1 = mid + sqrt(max(0.01, discriminant));
    float lambda2 = mid - sqrt(max(0.01, discriminant));
    float maxRadius = sqrt(max(lambda1, lambda2));
    
    float radius = ceil(3.0 * maxRadius);
    gl_PointSize = clamp(radius * 2.0, 1.0, 2048.0);
    
    gl_Position = projMatrix * viewPos;
    vec2 ndc = gl_Position.xy / gl_Position.w;
    fragCenter = (ndc * 0.5 + 0.5) * viewportSize;
}
)";

    const char* fragmentShaderSource = R"(
#version 330 core
in vec3 fragColor;
in float fragOpacity;
in vec3 fragConic;
in vec2 fragCenter;

out vec4 FragColor;

void main() {
    vec2 d = gl_FragCoord.xy - fragCenter;
    
    float power = -0.5 * (fragConic.x * d.x * d.x + fragConic.z * d.y * d.y) - fragConic.y * d.x * d.y;
    
    if (power > 0.0) discard;
    
    float gaussian = exp(power);
    float alpha = fragOpacity * gaussian;
    
    if (alpha < 1.0/512.0) discard;
    
    alpha = min(alpha, 0.99);
    
    FragColor = vec4(fragColor * alpha, alpha);
}
)";

    bool result = surfelShader.LoadFromString(vertexShaderSource, fragmentShaderSource);
    surfelShaderInitialized = result;
    return result;
}

void Renderer::SetupBuffers(const std::vector<GaussianSplat>& splats) {
    if (VAO != 0) glDeleteVertexArrays(1, &VAO);
    if (VBO != 0) glDeleteBuffers(1, &VBO);

    glGenVertexArrays(1, &VAO);
    glGenBuffers(1, &VBO);

    glBindVertexArray(VAO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);
    glBufferData(GL_ARRAY_BUFFER, splats.size() * sizeof(GaussianSplat), splats.data(), GL_STATIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, x));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, r));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, opacity));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, rot_0));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, scale_0));
    glEnableVertexAttribArray(4);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Renderer::SetupSurfelBuffers(const std::vector<GaussianSplat>& splats) {
    if (SurfelVAO != 0) glDeleteVertexArrays(1, &SurfelVAO);
    if (SurfelVBO != 0) glDeleteBuffers(1, &SurfelVBO);

    glGenVertexArrays(1, &SurfelVAO);
    glGenBuffers(1, &SurfelVBO);

    glBindVertexArray(SurfelVAO);
    glBindBuffer(GL_ARRAY_BUFFER, SurfelVBO);
    glBufferData(GL_ARRAY_BUFFER, splats.size() * sizeof(GaussianSplat), splats.data(), GL_DYNAMIC_DRAW);

    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, x));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, r));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, opacity));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, rot_0));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(GaussianSplat), (void*)offsetof(GaussianSplat, scale_0));
    glEnableVertexAttribArray(4);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Renderer::LoadSplats(const std::vector<GaussianSplat>& splats) {
    allSplats = splats;
    splatCount = splats.size();
    SetupBuffers(splats);
    
    surfelSplatCount = splats.size();
    SetupSurfelBuffers(splats);
    std::cout << "Loaded " << splatCount << " splats" << std::endl;
    
    // 初始化GPU排序缓冲区
    if (gpuSortInitialized || InitializeGPUSorting()) {
        size_t n = splats.size();
        size_t paddedSize = 1;
        while (paddedSize < n) paddedSize <<= 1;
        
        if (sortedSplatSSBO == 0) glGenBuffers(1, &sortedSplatSSBO);
        if (depthSSBO == 0) glGenBuffers(1, &depthSSBO);
        if (indexSSBO == 0) glGenBuffers(1, &indexSSBO);
        
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, sortedSplatSSBO);
        glBufferData(GL_SHADER_STORAGE_BUFFER, n * sizeof(GaussianSplat), splats.data(), GL_DYNAMIC_DRAW);
        
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, depthSSBO);
        glBufferData(GL_SHADER_STORAGE_BUFFER, paddedSize * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
        
        std::vector<uint32_t> initialIndices(paddedSize, UINT32_MAX);
        for (size_t i = 0; i < n; i++) initialIndices[i] = static_cast<uint32_t>(i);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, indexSSBO);
        glBufferData(GL_SHADER_STORAGE_BUFFER, paddedSize * sizeof(uint32_t), initialIndices.data(), GL_DYNAMIC_DRAW);
        
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        std::cout << "GPU sorting buffers initialized" << std::endl;
    }
}

void Renderer::Render(const float* viewMatrix, const float* projMatrix, int width, int height) {
    if (splatCount == 0) return;

    switch (renderMode) {
        case RenderMode::PointCloud:
            RenderPointCloud(viewMatrix, projMatrix, width, height);
            break;
        case RenderMode::Surfel:
            if (surfelShaderInitialized) {
                RenderSurfel(viewMatrix, projMatrix, width, height);
            } else {
                RenderPointCloud(viewMatrix, projMatrix, width, height);
            }
            break;
    }
}

void Renderer::RenderPointCloud(const float* viewMatrix, const float* projMatrix, int width, int height) {
    if (VAO == 0 || splatCount == 0) return;
    
    shader.Use();
    shader.SetUniform("viewMatrix", viewMatrix);
    shader.SetUniform("projMatrix", projMatrix);
    shader.SetUniform2f("viewportSize", static_cast<float>(width), static_cast<float>(height));
    
    glBindVertexArray(VAO);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_PROGRAM_POINT_SIZE);
    
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(splatCount));
    glBindVertexArray(0);
}

void Renderer::SortSplatsByDepth(const float* viewMatrix) {
    if (allSplats.empty()) return;
    
    size_t n = allSplats.size();
    
    if (sortedIndices.size() != n) {
        sortedIndices.resize(n);
        for (size_t i = 0; i < n; i++) {
            sortedIndices[i] = static_cast<uint32_t>(i);
        }
        depthCache.resize(n);
    }
    
    float camX = -(viewMatrix[0] * viewMatrix[12] + viewMatrix[1] * viewMatrix[13] + viewMatrix[2] * viewMatrix[14]);
    float camY = -(viewMatrix[4] * viewMatrix[12] + viewMatrix[5] * viewMatrix[13] + viewMatrix[6] * viewMatrix[14]);
    float camZ = -(viewMatrix[8] * viewMatrix[12] + viewMatrix[9] * viewMatrix[13] + viewMatrix[10] * viewMatrix[14]);
    
    const size_t numThreads = std::thread::hardware_concurrency();
    const size_t chunkSize = (n + numThreads - 1) / numThreads;
    
    std::vector<std::thread> threads;
    threads.reserve(numThreads);
    
    for (size_t t = 0; t < numThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = std::min(start + chunkSize, n);
        if (start >= n) break;
        
        threads.emplace_back([this, start, end, camX, camY, camZ]() {
            for (size_t i = start; i < end; i++) {
                float dx = allSplats[i].x - camX;
                float dy = (-allSplats[i].y) - camY;
                float dz = allSplats[i].z - camZ;
                depthCache[i] = dx*dx + dy*dy + dz*dz;
            }
        });
    }
    for (auto& t : threads) t.join();
    
    for (size_t i = 0; i < n; i++) {
        sortedIndices[i] = static_cast<uint32_t>(i);
    }
    
    std::sort(sortedIndices.begin(), sortedIndices.end(), 
        [this](uint32_t a, uint32_t b) {
            return depthCache[a] > depthCache[b];
        });
}

bool Renderer::InitializeGPUSorting() {
    LoadComputeShaderFunctions();
    
    if (!glDispatchComputeFunc || !glMemoryBarrierFunc) {
        return false;
    }
    
    // 检查sync函数是否可用（OpenGL 3.2+）
    if (!glFenceSyncFunc || !glClientWaitSyncFunc || !glDeleteSyncFunc) {
        std::cerr << "Warning: GPU sync functions not available, using synchronous GPU compute" << std::endl;
    }
    
    const char* depthComputeSource = R"(
#version 430 core
layout(local_size_x = 256) in;

struct GaussianSplat {
    float x, y, z;
    float nx, ny, nz;
    float r, g, b;
    float opacity;
    float rot_0, rot_1, rot_2, rot_3;
    float scale_0, scale_1, scale_2;
};

layout(std430, binding = 0) readonly buffer SplatsBuffer {
    GaussianSplat splats[];
};

layout(std430, binding = 1) writeonly buffer DepthBuffer {
    float depths[];
};

layout(std430, binding = 2) buffer IndexBuffer {
    uint indices[];
};

uniform vec3 camPos;
uniform uint numSplats;

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= numSplats) return;
    
    float dx = splats[idx].x - camPos.x;
    float dy = (-splats[idx].y) - camPos.y;
    float dz = splats[idx].z - camPos.z;
    
    depths[idx] = dx*dx + dy*dy + dz*dz;
    indices[idx] = idx;
}
)";

    const char* bitonicSortSource = R"(
#version 430 core
layout(local_size_x = 256) in;

layout(std430, binding = 1) readonly buffer DepthBuffer {
    float depths[];
};

layout(std430, binding = 2) buffer IndexBuffer {
    uint indices[];
};

uniform uint numSplats;
uniform uint stage;
uniform uint passOfStage;

void main() {
    uint idx = gl_GlobalInvocationID.x;
    
    uint pairDistance = 1u << (stage - passOfStage);
    uint blockWidth = 2u << stage;
    
    uint leftId = (idx % pairDistance) + (idx / pairDistance) * blockWidth;
    uint rightId = leftId + pairDistance;
    
    if (rightId >= numSplats) return;
    
    uint leftIdx = indices[leftId];
    uint rightIdx = indices[rightId];
    
    float leftDepth = depths[leftIdx];
    float rightDepth = depths[rightIdx];
    
    uint sameDirectionBlockWidth = 1u << stage;
    bool ascending = ((idx / sameDirectionBlockWidth) % 2) == 0;
    
    bool swap = ascending ? (leftDepth < rightDepth) : (leftDepth > rightDepth);
    
    if (swap) {
        indices[leftId] = rightIdx;
        indices[rightId] = leftIdx;
    }
}
)";

    GLuint depthShaderObj = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(depthShaderObj, 1, &depthComputeSource, nullptr);
    glCompileShader(depthShaderObj);
    
    GLint success;
    glGetShaderiv(depthShaderObj, GL_COMPILE_STATUS, &success);
    if (!success) {
        glDeleteShader(depthShaderObj);
        return false;
    }
    
    depthComputeShader = glCreateProgram();
    glAttachShader(depthComputeShader, depthShaderObj);
    glLinkProgram(depthComputeShader);
    glDeleteShader(depthShaderObj);
    
    glGetProgramiv(depthComputeShader, GL_LINK_STATUS, &success);
    if (!success) return false;
    
    GLuint sortShaderObj = glCreateShader(GL_COMPUTE_SHADER);
    glShaderSource(sortShaderObj, 1, &bitonicSortSource, nullptr);
    glCompileShader(sortShaderObj);
    
    glGetShaderiv(sortShaderObj, GL_COMPILE_STATUS, &success);
    if (!success) {
        glDeleteShader(sortShaderObj);
        return false;
    }
    
    bitonicSortShader = glCreateProgram();
    glAttachShader(bitonicSortShader, sortShaderObj);
    glLinkProgram(bitonicSortShader);
    glDeleteShader(sortShaderObj);
    
    glGetProgramiv(bitonicSortShader, GL_LINK_STATUS, &success);
    if (!success) return false;
    
    gpuSortInitialized = true;
    return true;
}

void Renderer::SortSplatsByDepthGPU(const float* viewMatrix) {
    if (!gpuSortInitialized || allSplats.empty()) return;
    
    // 如果之前的计算还在进行，等待完成
    if (gpuSortInProgress && gpuSortSync && glClientWaitSyncFunc && glDeleteSyncFunc) {
        GLenum waitResult = glClientWaitSync(gpuSortSync, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
        if (waitResult == GL_ALREADY_SIGNALED || waitResult == GL_CONDITION_SATISFIED) {
            // 之前的计算已完成，清理sync对象
            glDeleteSync(gpuSortSync);
            gpuSortSync = nullptr;
            gpuSortInProgress = false;
        } else {
            // 计算还在进行，跳过本次排序
            return;
        }
    } else if (gpuSortSync && glDeleteSyncFunc) {
        // 清理旧的sync对象
        glDeleteSync(gpuSortSync);
        gpuSortSync = nullptr;
        gpuSortInProgress = false;
    }
    
    size_t n = allSplats.size();
    size_t paddedSize = 1;
    while (paddedSize < n) paddedSize <<= 1;
    
    float camX = -(viewMatrix[0] * viewMatrix[12] + viewMatrix[1] * viewMatrix[13] + viewMatrix[2] * viewMatrix[14]);
    float camY = -(viewMatrix[4] * viewMatrix[12] + viewMatrix[5] * viewMatrix[13] + viewMatrix[6] * viewMatrix[14]);
    float camZ = -(viewMatrix[8] * viewMatrix[12] + viewMatrix[9] * viewMatrix[13] + viewMatrix[10] * viewMatrix[14]);
    
    // 异步上传数据到GPU
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, sortedSplatSSBO);
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, n * sizeof(GaussianSplat), allSplats.data());
    
    // 启动GPU计算
    glUseProgram(depthComputeShader);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, sortedSplatSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, depthSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, indexSSBO);
    
    glUniform3f(glGetUniformLocation(depthComputeShader, "camPos"), camX, camY, camZ);
    glUniform1ui(glGetUniformLocation(depthComputeShader, "numSplats"), static_cast<GLuint>(n));
    
    GLuint workGroups = (static_cast<GLuint>(n) + 255) / 256;
    glDispatchCompute(workGroups, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    
    glUseProgram(bitonicSortShader);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, depthSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, indexSSBO);
    glUniform1ui(glGetUniformLocation(bitonicSortShader, "numSplats"), static_cast<GLuint>(paddedSize));
    
    for (uint32_t stage = 0; stage < 32; stage++) {
        if ((1u << stage) > paddedSize) break;
        
        for (uint32_t passOfStage = 0; passOfStage <= stage; passOfStage++) {
            glUniform1ui(glGetUniformLocation(bitonicSortShader, "stage"), stage);
            glUniform1ui(glGetUniformLocation(bitonicSortShader, "passOfStage"), passOfStage);
            
            GLuint sortWorkGroups = (static_cast<GLuint>(paddedSize) / 2 + 255) / 256;
            glDispatchCompute(sortWorkGroups, 1, 1);
            glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
        }
    }
    
    // 创建fence sync对象，标记GPU计算开始
    if (glFenceSyncFunc) {
        gpuSortSync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        gpuSortInProgress = true;
    }
    
    // 刷新命令队列，确保GPU开始执行
    if (glFlushFunc) {
        glFlush();
    }
}

void Renderer::RenderSurfel(const float* viewMatrix, const float* projMatrix, int width, int height) {
    if (SurfelVAO == 0 || surfelSplatCount == 0 || !surfelShaderInitialized) return;
    
    frameCounter++;
    
    size_t actualRenderCount = static_cast<size_t>(surfelSplatCount * renderRatio);
    if (actualRenderCount == 0) actualRenderCount = 1;
    
    if (sortingEnabled && !allSplats.empty()) {
        float camX = -(viewMatrix[0] * viewMatrix[12] + viewMatrix[1] * viewMatrix[13] + viewMatrix[2] * viewMatrix[14]);
        float camY = -(viewMatrix[4] * viewMatrix[12] + viewMatrix[5] * viewMatrix[13] + viewMatrix[6] * viewMatrix[14]);
        float camZ = -(viewMatrix[8] * viewMatrix[12] + viewMatrix[9] * viewMatrix[13] + viewMatrix[10] * viewMatrix[14]);
        
        float cameraDelta = (camX - lastCamX) * (camX - lastCamX) + 
                            (camY - lastCamY) * (camY - lastCamY) + 
                            (camZ - lastCamZ) * (camZ - lastCamZ);
        
        const float SORT_THRESHOLD = 0.0001f;
        const int SORT_INTERVAL = gpuSortInitialized ? 2 : 10;
        
        bool needSort = (cameraDelta > SORT_THRESHOLD) || (frameCounter % SORT_INTERVAL == 0);
        
        if (needSort) {
            lastCamX = camX;
            lastCamY = camY;
            lastCamZ = camZ;
            
            if (gpuSortInitialized) {
                SortSplatsByDepthGPU(viewMatrix);
            } else {
                if (sortedSplatsCache.size() != allSplats.size()) {
                    sortedSplatsCache.resize(allSplats.size());
                }
                
                SortSplatsByDepth(viewMatrix);
                
                for (size_t i = 0; i < sortedIndices.size(); ++i) {
                    sortedSplatsCache[i] = allSplats[sortedIndices[i]];
                }
                
                glBindBuffer(GL_ARRAY_BUFFER, SurfelVBO);
                glBufferSubData(GL_ARRAY_BUFFER, 0, sortedSplatsCache.size() * sizeof(GaussianSplat), sortedSplatsCache.data());
                glBindBuffer(GL_ARRAY_BUFFER, 0);
            }
        }
        
        // 检查GPU计算是否完成（非阻塞）
        if (gpuSortInitialized && gpuSortInProgress && gpuSortSync && 
            glClientWaitSyncFunc && glDeleteSyncFunc) {
            GLenum waitResult = glClientWaitSync(gpuSortSync, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
            if (waitResult == GL_ALREADY_SIGNALED || waitResult == GL_CONDITION_SATISFIED) {
                // GPU计算完成，读取结果
                size_t n = allSplats.size();
                glBindBuffer(GL_SHADER_STORAGE_BUFFER, indexSSBO);
                
                // 使用异步映射读取（如果支持）
                void* gpuIndices = glMapBuffer(GL_SHADER_STORAGE_BUFFER, GL_READ_ONLY);
                if (gpuIndices) {
                    if (sortedSplatsCache.size() != n) {
                        sortedSplatsCache.resize(n);
                    }
                    
                    uint32_t* indices = static_cast<uint32_t*>(gpuIndices);
                    for (size_t i = 0; i < n; ++i) {
                        uint32_t idx = indices[i];
                        if (idx < n) {
                            sortedSplatsCache[i] = allSplats[idx];
                        }
                    }
                    glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
                    
                    // 异步更新VBO
                    glBindBuffer(GL_ARRAY_BUFFER, SurfelVBO);
                    glBufferSubData(GL_ARRAY_BUFFER, 0, n * sizeof(GaussianSplat), sortedSplatsCache.data());
                    glBindBuffer(GL_ARRAY_BUFFER, 0);
                }
                
                // 清理sync对象
                glDeleteSync(gpuSortSync);
                gpuSortSync = nullptr;
                gpuSortInProgress = false;
            }
        }
    }
    
    surfelShader.Use();
    surfelShader.SetUniform("viewMatrix", viewMatrix);
    surfelShader.SetUniform("projMatrix", projMatrix);
    surfelShader.SetUniform2f("viewportSize", static_cast<float>(width), static_cast<float>(height));
    
    float fy = projMatrix[5];
    float fx = projMatrix[0];
    float tanFovY = 1.0f / fy;
    float tanFovX = 1.0f / fx;
    float focalY = height * 0.5f / tanFovY;
    float focalX = width * 0.5f / tanFovX;
    
    surfelShader.SetUniform("focalX", focalX);
    surfelShader.SetUniform("focalY", focalY);
    surfelShader.SetUniform("tanFovX", tanFovX);
    surfelShader.SetUniform("tanFovY", tanFovY);
    
    glBindVertexArray(SurfelVAO);
    
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_PROGRAM_POINT_SIZE);
    
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(actualRenderCount));
    
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
}

void Renderer::Cleanup() {
    // 首先检查OpenGL上下文是否仍然有效
    if (glfwGetCurrentContext() == nullptr) {
        std::cerr << "Warning: OpenGL context already lost during Renderer::Cleanup()" << std::endl;
        return;
    }
    
    // 使用安全的方式删除OpenGL资源
    GLuint resources[] = {VAO, VBO, SurfelVAO, SurfelVBO, 
                         depthSSBO, indexSSBO, sortedSplatSSBO};
    GLuint shaders[] = {depthComputeShader, bitonicSortShader};
    
    // 删除缓冲区
    for (GLuint resource : resources) {
        if (resource != 0) {
            GLuint temp = resource;
            glDeleteBuffers(1, &temp);
        }
    }
    
    // 删除着色器程序
    for (GLuint shader : shaders) {
        if (shader != 0) {
            GLuint temp = shader;
            glDeleteProgram(temp);
        }
    }
    
    // 清理GPU sync对象
    if (gpuSortSync && glDeleteSyncFunc) {
        glDeleteSync(gpuSortSync);
        gpuSortSync = nullptr;
    }
    gpuSortInProgress = false;
    
    // 删除顶点数组
    if (VAO != 0) {
        GLuint temp = VAO;
        glDeleteVertexArrays(1, &temp);
        VAO = 0;
    }
    
    if (SurfelVAO != 0) {
        GLuint temp = SurfelVAO;
        glDeleteVertexArrays(1, &temp);
        SurfelVAO = 0;
    }
    
    // 重置所有ID为0
    VAO = VBO = SurfelVAO = SurfelVBO = 0;
    depthComputeShader = bitonicSortShader = 0;
    depthSSBO = indexSSBO = sortedSplatSSBO = 0;
    gpuSortInitialized = false;
    
    // 清空CPU端数据
    allSplats.clear();
    sortedIndices.clear();
    sortedSplatsCache.clear();
    depthCache.clear();
    splatCount = 0;
    surfelSplatCount = 0;
}
