#pragma once

#include "ply_loader.h"
#include "shader.h"
#include <vector>
#include <glad/glad.h>

enum class RenderMode {
    PointCloud,  // 点云模式
    Surfel       // Surfel模式（定向圆盘，推荐）
};

class Renderer {
public:
    Renderer();
    ~Renderer();

    bool Initialize();
    void LoadSplats(const std::vector<GaussianSplat>& splats);
    void Render(const float* viewMatrix, const float* projMatrix, int width, int height);
    void Cleanup();
    
    void SetRenderMode(RenderMode mode) { renderMode = mode; }
    RenderMode GetRenderMode() const { return renderMode; }
    void ToggleRenderMode() { 
        renderMode = (renderMode == RenderMode::PointCloud) ? RenderMode::Surfel : RenderMode::PointCloud;
    }
    
    // 性能选项
    void SetSortingEnabled(bool enabled) { sortingEnabled = enabled; }
    bool IsSortingEnabled() const { return sortingEnabled; }
    void SetRenderRatio(float ratio) { renderRatio = std::max(0.1f, std::min(1.0f, ratio)); }
    float GetRenderRatio() const { return renderRatio; }
    size_t GetSplatCount() const { return splatCount; }
    bool IsGPUSortEnabled() const { return gpuSortInitialized; }

private:
    GLuint VAO, VBO;                    // PointCloud模式缓冲区
    GLuint SurfelVAO, SurfelVBO;        // Surfel模式缓冲区
    GLuint depthComputeShader;          // GPU深度计算Compute Shader
    GLuint bitonicSortShader;           // GPU双调排序Compute Shader
    GLuint depthSSBO;                   // GPU深度缓冲区
    GLuint indexSSBO;                   // GPU索引缓冲区
    GLuint sortedSplatSSBO;             // GPU排序后的splat缓冲区
    GLsync gpuSortSync;                  // GPU排序同步对象
    bool gpuSortInitialized;            // GPU排序是否初始化
    bool gpuSortInProgress;             // GPU排序是否正在进行
    size_t splatCount;
    size_t surfelSplatCount;            // Surfel模式渲染的点数
    Shader shader;                      // PointCloud着色器
    Shader surfelShader;                // Surfel着色器
    bool surfelShaderInitialized;
    RenderMode renderMode;
    std::vector<GaussianSplat> allSplats;  // 存储所有点
    
    // 性能优化选项
    bool sortingEnabled;                // 是否启用排序
    float renderRatio;                  // 渲染比例（0.1-1.0）
    
    // 深度排序相关
    std::vector<uint32_t> sortedIndices;
    std::vector<GaussianSplat> sortedSplatsCache;
    std::vector<float> depthCache;
    float lastCamX, lastCamY, lastCamZ;
    int frameCounter;
    
    // 深度排序函数
    void SortSplatsByDepth(const float* viewMatrix);
    void SortSplatsByDepthGPU(const float* viewMatrix);
    bool InitializeGPUSorting();
    
    // 缓冲区设置函数
    void SetupBuffers(const std::vector<GaussianSplat>& splats);
    void SetupSurfelBuffers(const std::vector<GaussianSplat>& splats);
    
    // 着色器初始化函数
    bool InitializePointCloudShader();
    bool InitializeSurfelShader();
    
    // 渲染函数
    void RenderPointCloud(const float* viewMatrix, const float* projMatrix, int width, int height);
    void RenderSurfel(const float* viewMatrix, const float* projMatrix, int width, int height);
};
