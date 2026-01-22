#include "depth_buckets.h"
#include <cmath>
#include <chrono>
#include <thread>
#include <iostream>
#include <algorithm>
#include <cstring>

// 使用高精度时钟
using Clock = std::chrono::high_resolution_clock;

// ==================== DepthBucketConfig 方法 ====================

void DepthBucketConfig::SetDefaultPreset() {
    regions.clear();
    regions.emplace_back(0.1f, 3.0f, 24, true, true, "Ultra Near");
    regions.emplace_back(3.0f, 10.0f, 16, true, false, "Near");
    regions.emplace_back(10.0f, 30.0f, 12, true, false, "Medium");
    regions.emplace_back(30.0f, 100.0f, 8, false, false, "Far");
    regions.emplace_back(100.0f, farPlane, 4, false, false, "Very Far");
    enableDynamicBuckets = true;
    enableIncrementalUpdate = true;
    cameraMovementThreshold = 0.3f;
    rotationThreshold = 3.0f;
}

void DepthBucketConfig::SetPerformancePreset() {
    regions.clear();
    regions.emplace_back(0.1f, 5.0f, 16, true, true, "Near");
    regions.emplace_back(5.0f, 20.0f, 8, true, false, "Medium");
    regions.emplace_back(20.0f, farPlane, 4, false, false, "Far/No Sort");
    enableDynamicBuckets = false;
    enableIncrementalUpdate = false;
    cameraMovementThreshold = 1.0f;
    rotationThreshold = 10.0f;
}

void DepthBucketConfig::SetQualityPreset() {
    regions.clear();
    regions.emplace_back(0.1f, 2.0f, 32, true, true, "Ultra Near");
    regions.emplace_back(2.0f, 8.0f, 24, true, true, "Near");
    regions.emplace_back(8.0f, 25.0f, 16, true, false, "Medium");
    regions.emplace_back(25.0f, 70.0f, 12, true, false, "Far");
    regions.emplace_back(70.0f, farPlane, 8, true, false, "Very Far");
    enableDynamicBuckets = true;
    enableIncrementalUpdate = true;
    cameraMovementThreshold = 0.1f;
    rotationThreshold = 2.0f;
}

int DepthBucketConfig::GetRegionIndex(float depth) const {
    for (size_t i = 0; i < regions.size(); ++i) {
        if (depth >= regions[i].nearDepth && depth <= regions[i].farDepth) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int DepthBucketConfig::GetBucketIndex(float depth, int regionIdx) const {
    if (regionIdx < 0 || regionIdx >= static_cast<int>(regions.size())) {
        return -1;
    }
    
    const auto& region = regions[regionIdx];
    float normalized = (depth - region.nearDepth) / (region.farDepth - region.nearDepth);
    normalized = std::max(0.0f, std::min(1.0f, normalized));
    
    return static_cast<int>(normalized * region.bucketCount);
}

void DepthBucketConfig::UpdateFromCameraMovement(float movementDistance, float rotationAngle) {
    if (!enableDynamicBuckets) return;
    
    // 根据相机移动速度动态调整桶精度
    float speedFactor = std::min(1.0f, movementDistance / cameraMovementThreshold);
    
    // 快速移动时降低精度
    if (speedFactor > 0.7f) {
        for (auto& region : regions) {
            if (!region.strictOrder) {
                region.bucketCount = std::max(2, region.bucketCount / 2);
            }
        }
    }
    // 慢速或静止时提高精度
    else if (speedFactor < 0.2f) {
        for (auto& region : regions) {
            if (region.sortInside) {
                region.bucketCount = std::min(64, region.bucketCount * 2);
            }
        }
    }
}

// ==================== DepthBucket 方法 ====================

DepthBucket::DepthBucket(int id, float minDepth, float maxDepth, bool shouldSort)
    : id(id), minDepth(minDepth), maxDepth(maxDepth), shouldSort(shouldSort) {
}

void DepthBucket::AddPoint(uint32_t pointIndex, float depth) {
    pointIndices.push_back(pointIndex);
    if (shouldSort) {
        pointDepths.push_back(depth);
        needsSort = true;
    }
}

void DepthBucket::Clear() {
    pointIndices.clear();
    pointDepths.clear();
    needsSort = false;
    isSorted = false;
    startIndex = 0;
    count = 0;
}

void DepthBucket::SortByDepth(const std::vector<GaussianSplat>& splats, 
                             float cameraX, float cameraY, float cameraZ) {
    if (pointIndices.empty() || !needsSort || !shouldSort) {
        isSorted = true;
        return;
    }
    
    // 计算所有点的深度（如果需要）
    if (pointDepths.size() != pointIndices.size()) {
        pointDepths.resize(pointIndices.size());
        for (size_t i = 0; i < pointIndices.size(); ++i) {
            const auto& splat = splats[pointIndices[i]];
            float dx = splat.x - cameraX;
            float dy = (-splat.y) - cameraY;
            float dz = splat.z - cameraZ;
            pointDepths[i] = dx*dx + dy*dy + dz*dz;
        }
    }
    
    // 使用快速排序
    QuickSortIndices(0, static_cast<int>(pointIndices.size()) - 1);
    needsSort = false;
    isSorted = true;
}

void DepthBucket::QuickSortIndices(int left, int right) {
    if (left >= right) return;
    
    // 选择中间点作为枢轴
    int pivotIdx = left + (right - left) / 2;
    float pivotDepth = pointDepths[pivotIdx];
    
    // 将枢轴移动到最右边
    std::swap(pointIndices[pivotIdx], pointIndices[right]);
    std::swap(pointDepths[pivotIdx], pointDepths[right]);
    
    int storeIdx = left;
    for (int i = left; i < right; ++i) {
        // 从远到近排序
        if (pointDepths[i] > pivotDepth) {
            std::swap(pointIndices[i], pointIndices[storeIdx]);
            std::swap(pointDepths[i], pointDepths[storeIdx]);
            storeIdx++;
        }
    }
    
    // 将枢轴放回正确位置
    std::swap(pointIndices[storeIdx], pointIndices[right]);
    std::swap(pointDepths[storeIdx], pointDepths[right]);
    
    // 递归排序
    QuickSortIndices(left, storeIdx - 1);
    QuickSortIndices(storeIdx + 1, right);
}

// ==================== DepthBucketManager 方法 ====================

DepthBucketManager::DepthBucketManager() {
    config.SetDefaultPreset();
}

DepthBucketManager::~DepthBucketManager() {
    Clear();
}

bool DepthBucketManager::Initialize(const DepthBucketConfig& config) {
    this->config = config;
    BuildRegions();
    return true;
}

void DepthBucketManager::BuildBuckets(const std::vector<GaussianSplat>& splats, 
                                     const float* viewMatrix,
                                     bool forceRebuild) {
    auto startTime = Clock::now();
    
    // 保存点数据引用
    if (allSplats != &splats) {
        allSplats = &splats;
    }
    
    // 检查是否需要重建
    if (!forceRebuild && !NeedsRebuild()) {
        return;
    }
    
    // 更新相机状态
    memcpy(currentCameraState.matrix, viewMatrix, 16 * sizeof(float));
    
    // 计算相机位置
    currentCameraState.x = -(viewMatrix[0] * viewMatrix[12] + 
                            viewMatrix[1] * viewMatrix[13] + 
                            viewMatrix[2] * viewMatrix[14]);
    currentCameraState.y = -(viewMatrix[4] * viewMatrix[12] + 
                            viewMatrix[5] * viewMatrix[13] + 
                            viewMatrix[6] * viewMatrix[14]);
    currentCameraState.z = -(viewMatrix[8] * viewMatrix[12] + 
                            viewMatrix[9] * viewMatrix[13] + 
                            viewMatrix[10] * viewMatrix[14]);
    
    // 增量更新或完全重建
    if (config.enableIncrementalUpdate && 
        !forceRebuild && 
        lastCameraState.x != 0) {  // 不是第一次
        IncrementalUpdate(splats, viewMatrix);
    } else {
        // 完全重建
        AssignPointsToBuckets(splats, viewMatrix);
        SortBucketContents();
        BuildSortedIndices();
    }
    
    // 更新最后相机状态
    lastCameraState = currentCameraState;
    lastRebuildTime = std::chrono::duration<float>(
        Clock::now() - startTime).count();
    
    // 更新统计数据
    config.stats.Reset();
    config.stats.totalPoints = splats.size();
    
    for (const auto& bucket : buckets) {
        config.stats.bucketSizes.push_back(bucket.pointIndices.size());
        if (bucket.isSorted) {
            config.stats.sortedPoints += bucket.pointIndices.size();
        } else {
            config.stats.unsortedPoints += bucket.pointIndices.size();
        }
    }
}

void DepthBucketManager::BuildRegions() {
    buckets.clear();
    regionBucketStarts.clear();
    
    int bucketId = 0;
    int totalBuckets = 0;
    
    // 计算每个区域的桶起始索引
    for (const auto& regionCfg : config.regions) {
        regionBucketStarts.push_back(totalBuckets);
        totalBuckets += regionCfg.bucketCount;
    }
    
    // 为每个区域创建桶
    for (size_t regionIdx = 0; regionIdx < config.regions.size(); ++regionIdx) {
        const auto& regionCfg = config.regions[regionIdx];
        float depthRange = regionCfg.farDepth - regionCfg.nearDepth;
        
        for (int i = 0; i < regionCfg.bucketCount; ++i) {
            float minDepth = regionCfg.nearDepth + (depthRange * i) / regionCfg.bucketCount;
            float maxDepth = regionCfg.nearDepth + (depthRange * (i + 1)) / regionCfg.bucketCount;
            
            // 确定这个桶是否需要排序
            bool shouldSort = regionCfg.sortInside;
            if (regionCfg.strictOrder && i < regionCfg.bucketCount / 2) {
                shouldSort = true;  // 严格排序区域的近端桶
            }
            
            DepthBucket bucket(bucketId++, minDepth, maxDepth, shouldSort);
            buckets.push_back(bucket);
        }
    }
}

void DepthBucketManager::AssignPointsToBuckets(const std::vector<GaussianSplat>& splats, 
                                              const float* viewMatrix) {
    auto startTime = Clock::now();
    
    // 清除所有桶
    for (auto& bucket : buckets) {
        bucket.Clear();
    }
    
    // 计算所有点的深度
    pointDepths.resize(splats.size());
    const size_t numThreads = std::thread::hardware_concurrency();
    const size_t chunkSize = (splats.size() + numThreads - 1) / numThreads;
    
    std::vector<std::thread> threads;
    threads.reserve(numThreads);
    
    // 每个线程处理一部分点
    for (size_t t = 0; t < numThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = std::min(start + chunkSize, splats.size());
        if (start >= splats.size()) break;
        
        threads.emplace_back([&, start, end, viewMatrix]() {
            for (size_t i = start; i < end; ++i) {
                pointDepths[i] = CalculatePointDepth(splats[i], viewMatrix);
            }
        });
    }
    
    for (auto& t : threads) {
        t.join();
    }
    
    // 分配点到桶中
    std::vector<std::vector<uint32_t>> bucketAssignments(buckets.size());
    
    threads.clear();
    for (size_t t = 0; t < numThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = std::min(start + chunkSize, splats.size());
        if (start >= splats.size()) break;
        
        threads.emplace_back([&, start, end]() {
            std::vector<std::vector<uint32_t>> localAssignments(buckets.size());
            
            for (size_t i = start; i < end; ++i) {
                float depth = pointDepths[i];
                
                // 找到区域
                int regionIdx = config.GetRegionIndex(depth);
                if (regionIdx < 0) continue;
                
                // 找到桶
                int bucketIdx = config.GetBucketIndex(depth, regionIdx);
                if (bucketIdx < 0) continue;
                
                // 计算全局桶索引
                int globalBucketIdx = regionBucketStarts[regionIdx] + bucketIdx;
                
                if (globalBucketIdx < static_cast<int>(localAssignments.size())) {
                    localAssignments[globalBucketIdx].push_back(static_cast<uint32_t>(i));
                }
            }
            
            // 合并到全局分配
            std::lock_guard<std::mutex> lock(assignmentMutex);
            for (size_t b = 0; b < localAssignments.size(); ++b) {
                if (!localAssignments[b].empty()) {
                    bucketAssignments[b].insert(bucketAssignments[b].end(),
                                              localAssignments[b].begin(),
                                              localAssignments[b].end());
                }
            }
        });
    }
    
    for (auto& t : threads) {
        t.join();
    }
    
    // 将分配结果设置到桶中
    for (size_t b = 0; b < buckets.size(); ++b) {
        buckets[b].pointIndices = std::move(bucketAssignments[b]);
        // 设置是否需要排序（已经在创建桶时设置）
    }
    
    config.stats.bucketTime = std::chrono::duration<float>(
        Clock::now() - startTime).count();
}

void DepthBucketManager::SortBucketContents() {
    auto startTime = Clock::now();
    
    std::vector<std::thread> threads;
    const size_t numThreads = std::thread::hardware_concurrency();
    
    // 为每个需要排序的桶创建任务
    std::vector<DepthBucket*> bucketsToSort;
    for (auto& bucket : buckets) {
        if (bucket.shouldSort && bucket.needsSort && !bucket.pointIndices.empty()) {
            bucketsToSort.push_back(&bucket);
        }
    }
    
    const size_t bucketsPerThread = (bucketsToSort.size() + numThreads - 1) / numThreads;
    
    for (size_t t = 0; t < numThreads; ++t) {
        size_t start = t * bucketsPerThread;
        size_t end = std::min(start + bucketsPerThread, bucketsToSort.size());
        if (start >= bucketsToSort.size()) break;
        
        threads.emplace_back([&, start, end]() {
            for (size_t i = start; i < end; ++i) {
                DepthBucket* bucket = bucketsToSort[i];
                if (allSplats) {
                    bucket->SortByDepth(*allSplats,
                                      currentCameraState.x,
                                      currentCameraState.y,
                                      currentCameraState.z);
                }
            }
        });
    }
    
    for (auto& t : threads) {
        t.join();
    }
    
    config.stats.sortTime = std::chrono::duration<float>(
        Clock::now() - startTime).count();
}

void DepthBucketManager::BuildSortedIndices() {
    sortedIndices.clear();
    
    // 从远到近收集所有点索引
    // 桶的顺序已经是按深度从远到近排列的
    size_t totalPoints = 0;
    for (const auto& bucket : buckets) {
        totalPoints += bucket.pointIndices.size();
    }
    
    sortedIndices.reserve(totalPoints);
    
    // 收集所有点索引（保持桶的顺序）
    for (const auto& bucket : buckets) {
        sortedIndices.insert(sortedIndices.end(),
                           bucket.pointIndices.begin(),
                           bucket.pointIndices.end());
    }
}

void DepthBucketManager::SetConfig(const DepthBucketConfig& newConfig) {
    config = newConfig;
    BuildRegions();
}

void DepthBucketManager::UpdateCameraPosition(float x, float y, float z, 
                                            float yaw, float pitch) {
    currentCameraState.x = x;
    currentCameraState.y = y;
    currentCameraState.z = z;
    currentCameraState.yaw = yaw;
    currentCameraState.pitch = pitch;
}

bool DepthBucketManager::NeedsRebuild() const {
    // 检查距离阈值
    float distance = lastCameraState.DistanceTo(currentCameraState);
    float angle = lastCameraState.AngularDifference(currentCameraState);
    
    return (distance > config.cameraMovementThreshold) ||
           (angle > config.rotationThreshold);
}

void DepthBucketManager::Clear() {
    for (auto& bucket : buckets) {
        bucket.Clear();
    }
    buckets.clear();
    sortedIndices.clear();
    pointDepths.clear();
    regionBucketStarts.clear();
    allSplats = nullptr;
    
    // 重置相机状态
    lastCameraState = CameraState();
    currentCameraState = CameraState();
}

// ==================== 相机状态方法 ====================

bool DepthBucketManager::CameraState::HasMovedSignificantly(
    const CameraState& other, 
    float distanceThreshold, 
    float angleThreshold) const {
    
    float distance = DistanceTo(other);
    float angle = AngularDifference(other);
    
    return (distance > distanceThreshold) || (angle > angleThreshold);
}

float DepthBucketManager::CameraState::DistanceTo(const CameraState& other) const {
    float dx = x - other.x;
    float dy = y - other.y;
    float dz = z - other.z;
    return std::sqrt(dx*dx + dy*dy + dz*dz);
}

float DepthBucketManager::CameraState::AngularDifference(const CameraState& other) const {
    // 简单的角度差计算
    float yawDiff = std::abs(yaw - other.yaw);
    float pitchDiff = std::abs(pitch - other.pitch);
    
    // 规范化角度差
    if (yawDiff > 180.0f) yawDiff = 360.0f - yawDiff;
    if (pitchDiff > 180.0f) pitchDiff = 360.0f - pitchDiff;
    
    return std::max(yawDiff, pitchDiff);
}

// ==================== 辅助方法 ====================

float DepthBucketManager::CalculatePointDepth(const GaussianSplat& splat, 
                                            const float* viewMatrix) {
    // 使用视图矩阵变换点位置
    float viewX = viewMatrix[0] * splat.x + viewMatrix[4] * (-splat.y) + 
                 viewMatrix[8] * splat.z + viewMatrix[12];
    float viewY = viewMatrix[1] * splat.x + viewMatrix[5] * (-splat.y) + 
                 viewMatrix[9] * splat.z + viewMatrix[13];
    float viewZ = viewMatrix[2] * splat.x + viewMatrix[6] * (-splat.y) + 
                 viewMatrix[10] * splat.z + viewMatrix[14];
    
    // 返回正的深度值（相机看向-Z方向）
    return -viewZ;
}

float DepthBucketManager::CalculatePointDepth(float x, float y, float z,
                                            float cameraX, float cameraY, 
                                            float cameraZ) {
    float dx = x - cameraX;
    float dy = (-y) - cameraY;  // 注意Y轴翻转
    float dz = z - cameraZ;
    return dx*dx + dy*dy + dz*dz;  // 返回距离的平方（用于排序）
}

// ==================== 增量更新方法（简化版）====================

void DepthBucketManager::IncrementalUpdate(const std::vector<GaussianSplat>& splats, 
                                         const float* viewMatrix) {
    // 简化版：标记受影响的桶为脏，然后重新处理这些桶
    MarkDirtyBuckets(lastCameraState.matrix, viewMatrix);
    
    // 重新计算受影响的桶
    for (auto& bucket : buckets) {
        if (bucket.needsSort) {
            bucket.Clear();
        }
    }
    
    // 重新分配受影响的点（简化：重新分配所有点）
    AssignPointsToBuckets(splats, viewMatrix);
    SortBucketContents();
    BuildSortedIndices();
}

void DepthBucketManager::MarkDirtyBuckets(const float* oldViewMatrix, 
                                        const float* newViewMatrix) {
    // 简化实现：如果相机移动超过阈值，标记所有需要排序的桶
    if (NeedsRebuild()) {
        for (auto& bucket : buckets) {
            if (bucket.shouldSort) {
                bucket.needsSort = true;
            }
        }
    }
}

// 多线程辅助函数
void DepthBucketManager::ThreadWorker(ThreadData* data) {
    for (size_t i = data->start; i < data->end; ++i) {
        const auto& splat = (*data->splats)[i];
        
        // 计算深度
        float depth = CalculatePointDepth(splat, data->viewMatrix);
        (*data->depths)[i] = depth;
        
        // 分配到桶（简化）
        int regionIdx = data->config->GetRegionIndex(depth);
        if (regionIdx >= 0) {
            int bucketIdx = data->config->GetBucketIndex(depth, regionIdx);
            if (bucketIdx >= 0) {
                // 计算全局桶索引
                int globalBucketIdx = (*data->regionStarts)[regionIdx] + bucketIdx;
                
                if (globalBucketIdx < static_cast<int>(data->bucketAssignments->size())) {
                    (*data->bucketAssignments)[globalBucketIdx].push_back(static_cast<uint32_t>(i));
                }
            }
        }
    }
}