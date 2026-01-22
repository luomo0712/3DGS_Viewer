#pragma once

#include <vector>
#include <string>
#include <fstream>
#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <mutex>
#include <condition_variable>  // 添加条件变量

// 3D Gaussian Splatting的数据结构
struct GaussianSplat {
    float x, y, z;              // 位置
    float nx, ny, nz;           // 法向量（如果有）
    float r, g, b;              // 颜色
    float opacity;              // 不透明度
    float rot_0, rot_1, rot_2, rot_3;  // 旋转四元数
    float scale_0, scale_1, scale_2;   // 缩放
};

// 异步加载状态枚举
enum class LoadStatus {
    NotStarted,     // 未开始
    Loading,        // 加载中
    Parsing,        // 解析中
    Converting,     // 转换中（3DGS格式转换）
    Complete,       // 完成
    Failed,         // 失败
    Cancelled       // 取消
};

// 加载进度信息
struct LoadProgress {
    LoadStatus status = LoadStatus::NotStarted;
    std::string currentFile;
    size_t loadedPoints = 0;     // 已加载点数
    size_t totalPoints = 0;      // 总点数
    float progress = 0.0f;       // 进度 0-1
    std::string statusMessage;   // 状态消息
    std::string errorMessage;    // 错误消息
};

class PLYLoader {
public:
    struct PropertyInfo {
        std::string name;
        std::string type;
    };
    
    // 同步加载（保持向后兼容）
    static bool LoadPLY(const std::string& filepath, std::vector<GaussianSplat>& splats);
    
    // 异步加载接口
    static bool StartAsyncLoad(const std::string& filepath);
    static bool IsLoading();
    static bool CancelLoading();
    static LoadProgress GetProgress();
    static bool GetResult(std::vector<GaussianSplat>& outSplats);
    static void CleanupAsync();
    static void GlobalCleanup();
    
    // 等待异步线程完成（新增）
    static bool WaitForCompletion(int timeoutMs = 5000);
    
private:
    // 异步加载状态（线程安全）
    static std::atomic<bool> s_isLoading;
    static std::atomic<bool> s_cancelRequested;
    static std::atomic<bool> s_shutdownRequested;  // 新增：关闭请求标志
    static std::atomic<size_t> s_loadedPoints;
    static std::atomic<size_t> s_totalPoints;
    static LoadProgress s_progress;
    static std::vector<GaussianSplat> s_loadedSplats;
    static std::string s_currentFile;
    static std::unique_ptr<std::thread> s_loadingThread;
    static std::mutex s_progressMutex;
    static std::condition_variable s_cleanupCV;  // 新增：清理条件变量
    static std::mutex s_cleanupMutex;           // 新增：清理互斥锁
    
    // 原有函数
    static bool ParseBinaryData(std::ifstream& file, int vertexCount, const std::vector<PropertyInfo>& properties, std::vector<GaussianSplat>& splats);
    static bool ParseASCIIData(std::ifstream& file, int vertexCount, const std::vector<PropertyInfo>& properties, std::vector<GaussianSplat>& splats);
    
    // 异步加载主函数
    static void AsyncLoadMain(const std::string& filepath);
    
    // 异步数据解析
    static bool ParseBinaryDataAsync(std::ifstream& file, int vertexCount, const std::vector<PropertyInfo>& properties, std::vector<GaussianSplat>& splats);
    static bool ParseASCIIDataAsync(std::ifstream& file, int vertexCount, const std::vector<PropertyInfo>& properties, std::vector<GaussianSplat>& splats);
    
    // 安全的线程终止（新增）
    static void SafeThreadTerminate();
};