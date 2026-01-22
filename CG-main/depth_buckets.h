#pragma once

#include "ply_loader.h"
#include <vector>
#include <cstdint>
#include <algorithm>
#include <mutex>

// 深度分桶配置
struct DepthBucketConfig {
    // 深度范围
    float nearPlane = 0.1f;
    float farPlane = 200.0f;
    
    // 分桶策略
    enum BucketStrategy {
        LINEAR,     // 线性分桶
        LOGARITHMIC,// 对数分桶（推荐，符合视觉特性）
        HYBRID      // 混合分桶（近处线性，远处对数）
    } strategy = LOGARITHMIC;
    
    // 桶的区域配置
    struct BucketRegion {
        float nearDepth;          // 区域近平面
        float farDepth;           // 区域远平面
        int bucketCount;          // 该区域的桶数量
        bool sortInside;          // 是否在区域内排序
        bool strictOrder;         // 是否严格排序
        const char* description;  // 区域描述
        
        BucketRegion(float n, float f, int bc, bool si, bool so, const char* desc)
            : nearDepth(n), farDepth(f), bucketCount(bc), sortInside(si), strictOrder(so), description(desc) {}
    };
    
    // 默认配置：4个不同精度的区域
    std::vector<BucketRegion> regions;
    
    // 性能选项
    bool enableDynamicBuckets = true;    // 动态调整桶数量
    bool enableIncrementalUpdate = true; // 增量更新
    float cameraMovementThreshold = 0.5f; // 触发重排序的相机移动阈值
    float rotationThreshold = 5.0f;      // 触发重排序的旋转阈值（度）
    
    // 统计数据
    struct Statistics {
        size_t totalPoints = 0;
        size_t sortedPoints = 0;
        size_t unsortedPoints = 0;
        std::vector<size_t> bucketSizes;
        float sortTime = 0.0f;
        float bucketTime = 0.0f;
        
        void Reset() {
            totalPoints = 0;
            sortedPoints = 0;
            unsortedPoints = 0;
            bucketSizes.clear();
            sortTime = 0.0f;
            bucketTime = 0.0f;
        }
    } stats;
    
    DepthBucketConfig() {
        SetDefaultPreset();
    }
    
    void SetDefaultPreset();
    void SetPerformancePreset();
    void SetQualityPreset();
    
    // 获取区域索引
    int GetRegionIndex(float depth) const;
    
    // 获取桶索引
    int GetBucketIndex(float depth, int regionIdx) const;
    
    // 更新配置
    void UpdateFromCameraMovement(float movementDistance, float rotationAngle);
};

// 深度桶
class DepthBucket {
public:
    DepthBucket() = default;
    DepthBucket(int id, float minDepth, float maxDepth, bool shouldSort = false);
    
    void AddPoint(uint32_t pointIndex, float depth);
    void Clear();
    void SortByDepth(const std::vector<GaussianSplat>& splats, float cameraX, float cameraY, float cameraZ);
    
    // 属性
    int id = 0;
    float minDepth = 0.0f;
    float maxDepth = 0.0f;
    bool shouldSort = false;      // 这个桶是否需要排序
    std::vector<uint32_t> pointIndices;  // 桶内的点索引
    std::vector<float> pointDepths;      // 对应点的深度
    
    // 渲染相关
    size_t startIndex = 0;  // 在渲染数组中的起始位置
    size_t count = 0;       // 点的数量
    
    // 状态
    bool needsSort = false; // 是否需要重新排序
    bool isSorted = false;  // 是否已排序
    
private:
    void QuickSortIndices(int left, int right);
};

// 深度分桶管理器
class DepthBucketManager {
public:
    DepthBucketManager();
    ~DepthBucketManager();
    
    // 初始化
    bool Initialize(const DepthBucketConfig& config = DepthBucketConfig());
    
    // 主要接口
    void BuildBuckets(const std::vector<GaussianSplat>& splats, 
                     const float* viewMatrix,
                     bool forceRebuild = false);
    
    // 获取排序后的点索引（用于渲染）
    const std::vector<uint32_t>& GetSortedIndices() const { return sortedIndices; }
    
    // 获取桶信息
    const std::vector<DepthBucket>& GetBuckets() const { return buckets; }
    size_t GetBucketCount() const { return buckets.size(); }
    
    // 性能统计
    const DepthBucketConfig::Statistics& GetStats() const { return config.stats; }
    
    // 配置管理
    void SetConfig(const DepthBucketConfig& newConfig);
    const DepthBucketConfig& GetConfig() const { return config; }
    
    // 相机移动检测
    void UpdateCameraPosition(float x, float y, float z, float yaw, float pitch);
    bool NeedsRebuild() const;
    
    // 重置
    void Clear();
    
    // 设置点数据引用（用于排序）
    void SetSplatsReference(const std::vector<GaussianSplat>* splats) { allSplats = splats; }
    
private:
    // 内部方法
    void BuildRegions();
    void AssignPointsToBuckets(const std::vector<GaussianSplat>& splats, const float* viewMatrix);
    void SortBucketContents();
    void BuildSortedIndices();
    
    // 增量更新
    void IncrementalUpdate(const std::vector<GaussianSplat>& splats, const float* viewMatrix);
    void MarkDirtyBuckets(const float* oldViewMatrix, const float* newViewMatrix);
    
    // 计算点深度
    static float CalculatePointDepth(const GaussianSplat& splat, const float* viewMatrix);
    static float CalculatePointDepth(float x, float y, float z, float cameraX, float cameraY, float cameraZ);
    
    // 数据
    DepthBucketConfig config;
    std::vector<DepthBucket> buckets;
    
    // 排序结果
    std::vector<uint32_t> sortedIndices;
    std::vector<float> pointDepths;  // 缓存所有点的深度
    
    // 点数据引用
    const std::vector<GaussianSplat>* allSplats = nullptr;
    
    // 相机状态
    struct CameraState {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        float yaw = 0.0f, pitch = 0.0f;
        float matrix[16] = {0};
        
        bool HasMovedSignificantly(const CameraState& other, float distanceThreshold, float angleThreshold) const;
        float DistanceTo(const CameraState& other) const;
        float AngularDifference(const CameraState& other) const;
    };
    
    CameraState lastCameraState;
    CameraState currentCameraState;
    
    // 时间管理
    float lastRebuildTime = 0.0f;
    float rebuildCooldown = 0.1f;  // 最小重建间隔（秒）
    
    // 线程同步
    std::mutex assignmentMutex;
    
    // 多线程辅助结构
    struct ThreadData {
        size_t start;
        size_t end;
        const std::vector<GaussianSplat>* splats;
        const float* viewMatrix;
        std::vector<std::vector<uint32_t>>* bucketAssignments;
        std::vector<float>* depths;
        const DepthBucketConfig* config;
        std::vector<int>* regionStarts;
    };
    
    static void ThreadWorker(ThreadData* data);
    
    // 计算区域起始桶索引
    std::vector<int> regionBucketStarts;
};