#include "ply_loader.h"
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>


using namespace std::chrono_literals;

// 静态成员初始化
std::atomic<bool> PLYLoader::s_isLoading(false);
std::atomic<bool> PLYLoader::s_cancelRequested(false);
std::atomic<bool> PLYLoader::s_shutdownRequested(false);
std::atomic<size_t> PLYLoader::s_loadedPoints(0);
std::atomic<size_t> PLYLoader::s_totalPoints(0);
LoadProgress PLYLoader::s_progress;
std::vector<GaussianSplat> PLYLoader::s_loadedSplats;
std::string PLYLoader::s_currentFile;
std::unique_ptr<std::thread> PLYLoader::s_loadingThread;
std::mutex PLYLoader::s_progressMutex;
std::condition_variable PLYLoader::s_cleanupCV;
std::mutex PLYLoader::s_cleanupMutex;

// 球谐函数常数 C0 = sqrt(1/(4*pi))
static const float SH_C0 = 0.28209479177387814f;

// Sigmoid函数：将logit空间转换为概率
static float sigmoid(float x) {
    return 1.0f / (1.0f + std::exp(-x));
}

// 检测是否为3DGS格式（包含f_dc_0等属性）
static bool is3DGSFormat(const std::vector<PLYLoader::PropertyInfo>& properties) {
    for (const auto& prop : properties) {
        if (prop.name == "f_dc_0") return true;
    }
    return false;
}

bool PLYLoader::LoadPLY(const std::string& filepath, std::vector<GaussianSplat>& splats) {
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "Failed to open PLY file: " << filepath << std::endl;
        return false;
    }

    std::string line;
    bool isBinary = false;
    int vertexCount = 0;
    std::vector<PropertyInfo> properties;

    // 读取文件头
    std::getline(file, line);
    // 去除可能的\r字符
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "ply") {
        std::cerr << "Not a valid PLY file" << std::endl;
        return false;
    }

    // 解析头部
    while (std::getline(file, line)) {
        // 去除可能的\r字符
        if (!line.empty() && line.back() == '\r') line.pop_back();
        
        if (line.find("format") != std::string::npos) {
            if (line.find("binary") != std::string::npos) {
                isBinary = true;
            }
        } else if (line.find("element vertex") != std::string::npos) {
            std::istringstream iss(line);
            std::string dummy;
            iss >> dummy >> dummy >> vertexCount;
        } else if (line.find("property") != std::string::npos) {
            std::istringstream iss(line);
            std::string dummy, type, name;
            iss >> dummy >> type >> name;
            PropertyInfo prop;
            prop.name = name;
            prop.type = type;
            properties.push_back(prop);
        } else if (line == "end_header") {
            break;
        }
    }

    // 检测是否为3DGS格式
    bool is3DGS = is3DGSFormat(properties);
    if (is3DGS) {
        std::cout << "Detected 3DGS format PLY file" << std::endl;
    }

    splats.clear();
    splats.resize(vertexCount);

    // 初始化所有splat为默认值（多线程）
    const size_t numThreads = std::thread::hardware_concurrency();
    const size_t chunkSize = (vertexCount + numThreads - 1) / numThreads;
    std::vector<std::thread> initThreads;
    initThreads.reserve(numThreads);
    
    for (size_t t = 0; t < numThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = std::min(start + chunkSize, static_cast<size_t>(vertexCount));
        if (start >= static_cast<size_t>(vertexCount)) break;
        
        initThreads.emplace_back([&splats, start, end]() {
            for (size_t i = start; i < end; ++i) {
                splats[i].x = splats[i].y = splats[i].z = 0.0f;
                splats[i].nx = splats[i].ny = splats[i].nz = 0.0f;
                splats[i].r = splats[i].g = splats[i].b = 0.5f;
                splats[i].opacity = 1.0f;
                splats[i].rot_0 = 1.0f;
                splats[i].rot_1 = splats[i].rot_2 = splats[i].rot_3 = 0.0f;
                splats[i].scale_0 = splats[i].scale_1 = splats[i].scale_2 = 0.01f;
            }
        });
    }
    
    for (auto& t : initThreads) {
        t.join();
    }

    // 解析数据
    if (isBinary) {
        if (!ParseBinaryData(file, vertexCount, properties, splats)) {
            return false;
        }
    } else {
        if (!ParseASCIIData(file, vertexCount, properties, splats)) {
            return false;
        }
    }

    // 如果是3DGS格式，进行必要的转换（多线程）
    if (is3DGS) {
        std::cout << "Converting 3DGS data (SH->RGB, logit->opacity, log->scale)..." << std::endl;
        
        size_t n = splats.size();
        const size_t numThreads = std::thread::hardware_concurrency();
        const size_t chunkSize = (n + numThreads - 1) / numThreads;
        
        std::vector<std::thread> threads;
        threads.reserve(numThreads);
        
        for (size_t t = 0; t < numThreads; ++t) {
            size_t start = t * chunkSize;
            size_t end = std::min(start + chunkSize, n);
            if (start >= n) break;
            
            threads.emplace_back([&splats, start, end]() {
                for (size_t i = start; i < end; ++i) {
                    auto& splat = splats[i];
                    // 1. 球谐函数DC分量转换为RGB
                    splat.r = std::max(0.0f, std::min(1.0f, 0.5f + SH_C0 * splat.r));
                    splat.g = std::max(0.0f, std::min(1.0f, 0.5f + SH_C0 * splat.g));
                    splat.b = std::max(0.0f, std::min(1.0f, 0.5f + SH_C0 * splat.b));
                    
                    // 2. Opacity从logit空间转换为概率 [0,1]
                    splat.opacity = sigmoid(splat.opacity);
                    
                    // 3. Scale从对数空间转换为实际大小
                    splat.scale_0 = std::exp(splat.scale_0);
                    splat.scale_1 = std::exp(splat.scale_1);
                    splat.scale_2 = std::exp(splat.scale_2);
                }
            });
        }
        
        for (auto& t : threads) {
            t.join();
        }
        
        std::cout << "3DGS conversion complete" << std::endl;
        
        // 调试：打印前几个splat的数据
        std::cout << "=== Debug: First 3 splats after conversion ===" << std::endl;
        for (int i = 0; i < std::min(3, (int)splats.size()); i++) {
            std::cout << "Splat " << i << ": pos=(" << splats[i].x << ", " << splats[i].y << ", " << splats[i].z << ")"
                      << " color=(" << splats[i].r << ", " << splats[i].g << ", " << splats[i].b << ")"
                      << " opacity=" << splats[i].opacity
                      << " scale=(" << splats[i].scale_0 << ", " << splats[i].scale_1 << ", " << splats[i].scale_2 << ")"
                      << " rot=(" << splats[i].rot_0 << ", " << splats[i].rot_1 << ", " << splats[i].rot_2 << ", " << splats[i].rot_3 << ")"
                      << std::endl;
        }
    }

    file.close();
    std::cout << "Successfully loaded " << vertexCount << " Gaussian splats" << std::endl;
    return true;
}

// ==================== 新增：安全线程终止函数 ====================
void PLYLoader::SafeThreadTerminate() {
    if (s_loadingThread && s_loadingThread->joinable()) {
        // 设置取消标志
        s_cancelRequested = true;
        s_shutdownRequested = true;
        
        // 等待一小段时间让线程有机会响应
        std::this_thread::sleep_for(10ms);
        
        // 尝试正常join
        auto startTime = std::chrono::steady_clock::now();
        while (s_isLoading && 
               std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - startTime).count() < 100) {
            std::this_thread::sleep_for(1ms);
        }
        
        // 如果线程还在运行，强制detach（避免terminate）
        if (s_loadingThread->joinable()) {
            try {
                s_loadingThread->detach();
                std::cerr << "Warning: Loading thread detached during shutdown" << std::endl;
            } catch (...) {
                // 忽略异常
            }
        }
        
        s_loadingThread.reset();
    }
}



// ==================== 异步加载公共接口 ====================

bool PLYLoader::StartAsyncLoad(const std::string& filepath) {
    if (s_isLoading) {
        std::cerr << "Already loading a file, cancel first" << std::endl;
        return false;
    }
    
    // 检查是否正在关闭
    if (s_shutdownRequested) {
        std::cerr << "Cannot start loading during shutdown" << std::endl;
        return false;
    }

    // 重置状态
    s_cancelRequested = false;
    s_loadedPoints = 0;
    s_totalPoints = 0;
    s_loadedSplats.clear();
    s_currentFile = filepath;
    
    // 初始化进度信息
    s_progress = LoadProgress();
    s_progress.status = LoadStatus::Loading;
    s_progress.currentFile = filepath;
    s_progress.statusMessage = "Opening file...";
    s_progress.progress = 0.0f;
    
    // 启动加载线程
    try {
        s_loadingThread = std::make_unique<std::thread>(AsyncLoadMain, filepath);
        s_isLoading = true;
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Failed to start loading thread: " << e.what() << std::endl;
        return false;
    } catch (...) {
        std::cerr << "Unknown error starting loading thread" << std::endl;
        return false;
    }
    
    return true;
}

bool PLYLoader::IsLoading() {
    return s_isLoading;
}

bool PLYLoader::CancelLoading() {
    if (!s_isLoading) return false;
    
    s_cancelRequested = true;
    {
        std::lock_guard<std::mutex> lock(s_progressMutex);
        s_progress.status = LoadStatus::Cancelled;
        s_progress.statusMessage = "Cancelling...";
    }
    
    // 等待线程结束
    if (s_loadingThread && s_loadingThread->joinable()) {
        // 最多等待500ms
        auto startTime = std::chrono::steady_clock::now();
        while (s_isLoading && 
               std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - startTime).count() < 500) {
            std::this_thread::sleep_for(10ms);
        }
        
        // 如果线程还在运行，强制detach
        if (s_loadingThread->joinable()) {
            try {
                s_loadingThread->detach();
                std::cerr << "Warning: Loading thread detached after cancellation" << std::endl;
            } catch (...) {
                // 忽略异常
            }
        }
        
        s_loadingThread.reset();
    }
    
    s_isLoading = false;
    return true;
}

bool PLYLoader::WaitForCompletion(int timeoutMs) {
    if (!s_isLoading) return true;
    
    auto startTime = std::chrono::steady_clock::now();
    while (s_isLoading) {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - startTime).count() > timeoutMs) {
            return false; // 超时
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

LoadProgress PLYLoader::GetProgress() {
    std::lock_guard<std::mutex> lock(s_progressMutex);
    return s_progress;
}

bool PLYLoader::GetResult(std::vector<GaussianSplat>& outSplats) {
    if (s_isLoading) {
        std::cout << "GetResult: Still loading, can't get result" << std::endl;
        return false;
    }
    
    // 确保在锁定状态下访问数据
    std::lock_guard<std::mutex> lock(s_progressMutex);
    
    if (s_progress.status != LoadStatus::Complete) {
        std::cout << "GetResult: Load not complete, status = " << (int)s_progress.status << std::endl;
        return false;
    }
    
    if (s_loadedSplats.empty()) {
        std::cout << "GetResult: No splats loaded" << std::endl;
        return false;
    }
    
    // 交换数据（避免复制）
    outSplats = std::move(s_loadedSplats);
    
    // 清空已加载的数据
    s_loadedSplats.clear();
    s_loadedPoints = 0;
    s_totalPoints = 0;
    
    std::cout << "GetResult: Successfully returned " << outSplats.size() << " splats" << std::endl;
    return true;
}

void PLYLoader::CleanupAsync() {
    // 设置关闭标志
    s_shutdownRequested = true;
    
    // 取消当前加载
    CancelLoading();
    
    // 等待线程完全结束
    WaitForCompletion(1000);
    
    // 安全终止线程
    SafeThreadTerminate();
    
    // 清空数据，释放内存
    {
        std::lock_guard<std::mutex> lock(s_progressMutex);
        s_loadedSplats.clear();
        s_loadedSplats.shrink_to_fit();  // 释放内存
    }
    
    // 重置状态
    s_cancelRequested = false;
    s_loadedPoints = 0;
    s_totalPoints = 0;
    s_currentFile.clear();
    
    // 重置进度信息
    {
        std::lock_guard<std::mutex> lock(s_progressMutex);
        s_progress = LoadProgress();
    }
    
    // 重置关闭标志（允许重新开始）
    s_shutdownRequested = false;
}

// ==================== 异步加载主函数 ====================

void PLYLoader::AsyncLoadMain(const std::string& filepath) {
    // 设置线程为分离状态，这样当主线程退出时不会terminate
    // 但我们仍然会正常管理它
    
    try {
        std::ifstream file(filepath, std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Failed;
                s_progress.errorMessage = "Failed to open file: " + filepath;
            }
            s_isLoading = false;
            return;
        }
        
        // 获取文件大小
        size_t fileSize = static_cast<size_t>(file.tellg());
        file.seekg(0);
        
        {
            std::lock_guard<std::mutex> lock(s_progressMutex);
            s_progress.statusMessage = "Reading header...";
            s_progress.progress = 0.05f;
        }
        
        std::string line;
        bool isBinary = false;
        int vertexCount = 0;
        std::vector<PropertyInfo> properties;
        
        // 检查是否取消
        if (s_cancelRequested || s_shutdownRequested) {
            s_isLoading = false;
            return;
        }
        
        // 解析头部
        std::getline(file, line);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line != "ply") {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Failed;
                s_progress.errorMessage = "Not a valid PLY file";
            }
            s_isLoading = false;
            return;
        }
        
        // 解析头部信息
        while (std::getline(file, line)) {
            // 检查取消
            if (s_cancelRequested || s_shutdownRequested) {
                {
                    std::lock_guard<std::mutex> lock(s_progressMutex);
                    s_progress.status = LoadStatus::Cancelled;
                    s_progress.statusMessage = "Cancelled during header parsing";
                }
                s_isLoading = false;
                return;
            }
            
            if (!line.empty() && line.back() == '\r') line.pop_back();
            
            if (line.find("format") != std::string::npos) {
                if (line.find("binary") != std::string::npos) {
                    isBinary = true;
                }
            } else if (line.find("element vertex") != std::string::npos) {
                std::istringstream iss(line);
                std::string dummy;
                iss >> dummy >> dummy >> vertexCount;
                s_totalPoints = vertexCount;
                {
                    std::lock_guard<std::mutex> lock(s_progressMutex);
                    s_progress.totalPoints = vertexCount;
                }
            } else if (line.find("property") != std::string::npos) {
                std::istringstream iss(line);
                std::string dummy, type, name;
                iss >> dummy >> type >> name;
                PropertyInfo prop;
                prop.name = name;
                prop.type = type;
                properties.push_back(prop);
            } else if (line == "end_header") {
                break;
            }
        }
        
        if (vertexCount == 0) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Failed;
                s_progress.errorMessage = "No points found in file";
            }
            s_isLoading = false;
            return;
        }
        
        // 检查取消
        if (s_cancelRequested || s_shutdownRequested) {
            s_isLoading = false;
            return;
        }
        
        // 准备数据缓冲区
        s_loadedSplats.resize(vertexCount);
        
        // 初始化所有splat为默认值（多线程）
        const size_t numThreads = std::thread::hardware_concurrency();
        const size_t chunkSize = (vertexCount + numThreads - 1) / numThreads;
        std::vector<std::thread> initThreads;
        initThreads.reserve(numThreads);
        
        for (size_t t = 0; t < numThreads; ++t) {
            size_t start = t * chunkSize;
            size_t end = std::min(start + chunkSize, static_cast<size_t>(vertexCount));
            if (start >= static_cast<size_t>(vertexCount)) break;
            
            initThreads.emplace_back([start, end]() {
                for (size_t i = start; i < end; ++i) {
                    s_loadedSplats[i].x = s_loadedSplats[i].y = s_loadedSplats[i].z = 0.0f;
                    s_loadedSplats[i].nx = s_loadedSplats[i].ny = s_loadedSplats[i].nz = 0.0f;
                    s_loadedSplats[i].r = s_loadedSplats[i].g = s_loadedSplats[i].b = 0.5f;
                    s_loadedSplats[i].opacity = 1.0f;
                    s_loadedSplats[i].rot_0 = 1.0f;
                    s_loadedSplats[i].rot_1 = s_loadedSplats[i].rot_2 = s_loadedSplats[i].rot_3 = 0.0f;
                    s_loadedSplats[i].scale_0 = s_loadedSplats[i].scale_1 = s_loadedSplats[i].scale_2 = 0.01f;
                }
            });
        }
        
        for (auto& t : initThreads) {
            t.join();
        }
        
        {
            std::lock_guard<std::mutex> lock(s_progressMutex);
            s_progress.status = LoadStatus::Parsing;
            s_progress.statusMessage = isBinary ? "Parsing binary data..." : "Parsing ASCII data...";
            s_progress.progress = 0.1f;
        }
        
        // 检查取消
        if (s_cancelRequested || s_shutdownRequested) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Cancelled;
                s_progress.statusMessage = "Cancelled before parsing";
            }
            s_isLoading = false;
            return;
        }
        
        // 解析数据
        bool success = false;
        if (isBinary) {
            success = ParseBinaryDataAsync(file, vertexCount, properties, s_loadedSplats);
        } else {
            success = ParseASCIIDataAsync(file, vertexCount, properties, s_loadedSplats);
        }
        
        if (!success) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Failed;
                s_progress.errorMessage = "Failed to parse file data";
            }
            s_isLoading = false;
            return;
        }
        
        // 检查是否取消
        if (s_cancelRequested || s_shutdownRequested) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Cancelled;
                s_progress.statusMessage = "Cancelled after parsing";
            }
            s_isLoading = false;
            return;
        }
        
        // 如果是3DGS格式，进行转换（多线程）
        if (is3DGSFormat(properties)) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Converting;
                s_progress.statusMessage = "Converting 3DGS data...";
                s_progress.progress = 0.9f;
            }
            
            size_t n = s_loadedSplats.size();
            const size_t numThreads = std::thread::hardware_concurrency();
            const size_t chunkSize = (n + numThreads - 1) / numThreads;
            
            std::vector<std::thread> threads;
            threads.reserve(numThreads);
            std::atomic<size_t> processedCount(0);
            
            for (size_t t = 0; t < numThreads; ++t) {
                size_t start = t * chunkSize;
                size_t end = std::min(start + chunkSize, n);
                if (start >= n) break;
                
                threads.emplace_back([&s_loadedSplats, start, end, &processedCount, n]() {
                    for (size_t i = start; i < end; ++i) {
                        auto& splat = s_loadedSplats[i];
                        splat.r = std::max(0.0f, std::min(1.0f, 0.5f + SH_C0 * splat.r));
                        splat.g = std::max(0.0f, std::min(1.0f, 0.5f + SH_C0 * splat.g));
                        splat.b = std::max(0.0f, std::min(1.0f, 0.5f + SH_C0 * splat.b));
                        splat.opacity = sigmoid(splat.opacity);
                        splat.scale_0 = std::exp(splat.scale_0);
                        splat.scale_1 = std::exp(splat.scale_1);
                        splat.scale_2 = std::exp(splat.scale_2);
                        
                        size_t count = ++processedCount;
                        if (count % 10000 == 0 || count == n) {
                            s_loadedPoints = count;
                            {
                                std::lock_guard<std::mutex> lock(s_progressMutex);
                                s_progress.loadedPoints = count;
                                s_progress.progress = 0.9f + (0.1f * count / n);
                            }
                        }
                    }
                });
            }
            
            for (auto& t : threads) {
                t.join();
            }
            
            // 检查是否取消
            if (s_cancelRequested || s_shutdownRequested) {
                {
                    std::lock_guard<std::mutex> lock(s_progressMutex);
                    s_progress.status = LoadStatus::Cancelled;
                    s_progress.statusMessage = "Cancelled during conversion";
                }
                s_isLoading = false;
                return;
            }
        }
        
        file.close();
        
        if (s_cancelRequested || s_shutdownRequested) {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Cancelled;
                s_progress.statusMessage = "Cancelled at the end";
            }
        } else {
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.status = LoadStatus::Complete;
                s_progress.loadedPoints = s_loadedSplats.size();
                s_progress.statusMessage = "Loading complete!";
                s_progress.progress = 1.0f;
            }
        }
        
        s_isLoading = false;
        
    } catch (const std::exception& e) {
        std::cerr << "Exception in AsyncLoadMain: " << e.what() << std::endl;
        {
            std::lock_guard<std::mutex> lock(s_progressMutex);
            s_progress.status = LoadStatus::Failed;
            s_progress.errorMessage = std::string("Exception: ") + e.what();
        }
        s_isLoading = false;
    } catch (...) {
        std::cerr << "Unknown exception in AsyncLoadMain" << std::endl;
        {
            std::lock_guard<std::mutex> lock(s_progressMutex);
            s_progress.status = LoadStatus::Failed;
            s_progress.errorMessage = "Unknown exception";
        }
        s_isLoading = false;
    }
}

bool PLYLoader::ParseBinaryDataAsync(std::ifstream& file, int vertexCount, 
                                     const std::vector<PropertyInfo>& properties, 
                                     std::vector<GaussianSplat>& splats) {
    // 记录开始时间（用于性能统计）
    auto startTime = std::chrono::steady_clock::now();
    
    for (int i = 0; i < vertexCount; i++) {
        // ==================== 取消检查 ====================
        if (s_cancelRequested) {
            std::cout << "Parsing cancelled at point " << i << " of " << vertexCount << std::endl;
            return false;
        }
        
        // ==================== 解析每个点的属性 ====================
        for (const auto& prop : properties) {
            if (prop.name == "x") {
                file.read(reinterpret_cast<char*>(&splats[i].x), sizeof(float));
            } else if (prop.name == "y") {
                file.read(reinterpret_cast<char*>(&splats[i].y), sizeof(float));
            } else if (prop.name == "z") {
                file.read(reinterpret_cast<char*>(&splats[i].z), sizeof(float));
            } else if (prop.name == "nx") {
                file.read(reinterpret_cast<char*>(&splats[i].nx), sizeof(float));
            } else if (prop.name == "ny") {
                file.read(reinterpret_cast<char*>(&splats[i].ny), sizeof(float));
            } else if (prop.name == "nz") {
                file.read(reinterpret_cast<char*>(&splats[i].nz), sizeof(float));
            } else if (prop.name == "red" || prop.name == "r" || prop.name == "f_dc_0") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].r = val / 255.0f;
                } else {
                    float val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(float));
                    splats[i].r = val;
                }
            } else if (prop.name == "green" || prop.name == "g" || prop.name == "f_dc_1") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].g = val / 255.0f;
                } else {
                    float val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(float));
                    splats[i].g = val;
                }
            } else if (prop.name == "blue" || prop.name == "b" || prop.name == "f_dc_2") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].b = val / 255.0f;
                } else {
                    float val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(float));
                    splats[i].b = val;
                }
            } else if (prop.name == "opacity" || prop.name == "alpha") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].opacity = val / 255.0f;
                } else {
                    file.read(reinterpret_cast<char*>(&splats[i].opacity), sizeof(float));
                }
            } else if (prop.name == "rot_0") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_0), sizeof(float));
            } else if (prop.name == "rot_1") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_1), sizeof(float));
            } else if (prop.name == "rot_2") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_2), sizeof(float));
            } else if (prop.name == "rot_3") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_3), sizeof(float));
            } else if (prop.name == "scale_0") {
                file.read(reinterpret_cast<char*>(&splats[i].scale_0), sizeof(float));
            } else if (prop.name == "scale_1") {
                file.read(reinterpret_cast<char*>(&splats[i].scale_1), sizeof(float));
            } else if (prop.name == "scale_2") {
                file.read(reinterpret_cast<char*>(&splats[i].scale_2), sizeof(float));
            } else {
                // 跳过未知属性
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char dummy;
                    file.read(reinterpret_cast<char*>(&dummy), sizeof(unsigned char));
                } else if (prop.type == "float") {
                    float dummy;
                    file.read(reinterpret_cast<char*>(&dummy), sizeof(float));
                } else if (prop.type == "int" || prop.type == "int32") {
                    int dummy;
                    file.read(reinterpret_cast<char*>(&dummy), sizeof(int));
                }
            }
        }
        
        // ==================== 进度更新 ====================
        // 动态更新频率：小文件更频繁，大文件较少
        int updateFrequency = std::max(1, vertexCount / 1000); // 每0.1%更新一次
        
        if (i % updateFrequency == 0 || i == vertexCount - 1) {
            s_loadedPoints = i + 1;
            s_progress.loadedPoints = i + 1;
            
            // 计算进度百分比（0.1 - 0.9范围，因为解析占80%的工作量）
            float baseProgress = 0.1f;
            float progressRange = 0.8f;
            s_progress.progress = baseProgress + (progressRange * (i + 1) / vertexCount);
            
            // 更新状态消息
            std::stringstream ss;
            ss << "Parsing: " << (i + 1) << " / " << vertexCount << " points";
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.statusMessage = ss.str();
            }
            
            // 偶尔输出到控制台（每10%）
            if (i % (vertexCount / 10) == 0 && i > 0) {
                auto now = std::chrono::steady_clock::now();
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime).count();
                double pointsPerMs = (i + 1) / static_cast<double>(elapsed);
                std::cout << "Parsed " << (i + 1) << " points (" 
                          << (100 * (i + 1) / vertexCount) << "%) - " 
                          << pointsPerMs << " points/ms" << std::endl;
            }
        }
    }
    
    // ==================== 解析完成统计 ====================
    auto endTime = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    double parseRate = vertexCount / (elapsed / 1000.0);
    
    std::cout << "Binary parsing complete: " << vertexCount << " points in " 
              << elapsed << "ms (" << parseRate << " points/sec)" << std::endl;
    
    // 检查文件读取状态
    if (file.fail()) {
        std::cerr << "File read error during parsing" << std::endl;
        {
            std::lock_guard<std::mutex> lock(s_progressMutex);
            s_progress.errorMessage = "File read error";
        }
        return false;
    }
    
    return true;
}

bool PLYLoader::ParseASCIIDataAsync(std::ifstream& file, int vertexCount, 
                                    const std::vector<PropertyInfo>& properties, 
                                    std::vector<GaussianSplat>& splats) {
    // 记录开始时间
    auto startTime = std::chrono::steady_clock::now();
    std::string line;
    
    for (int i = 0; i < vertexCount; i++) {
        // ==================== 取消检查 ====================
        if (s_cancelRequested) {
            std::cout << "ASCII parsing cancelled at point " << i << " of " << vertexCount << std::endl;
            return false;
        }
        
        // ==================== 读取一行数据 ====================
        if (!std::getline(file, line)) {
            std::cerr << "Unexpected end of file at point " << i << std::endl;
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.errorMessage = "Unexpected end of file";
            }
            return false;
        }
        
        std::istringstream iss(line);
        
        // ==================== 解析每个属性 ====================
        for (const auto& prop : properties) {
            if (prop.name == "x") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse x at point " << i << std::endl;
                    return false;
                }
                splats[i].x = value;
            } else if (prop.name == "y") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse y at point " << i << std::endl;
                    return false;
                }
                splats[i].y = value;
            } else if (prop.name == "z") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse z at point " << i << std::endl;
                    return false;
                }
                splats[i].z = value;
            } else if (prop.name == "nx") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse nx at point " << i << std::endl;
                    return false;
                }
                splats[i].nx = value;
            } else if (prop.name == "ny") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse ny at point " << i << std::endl;
                    return false;
                }
                splats[i].ny = value;
            } else if (prop.name == "nz") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse nz at point " << i << std::endl;
                    return false;
                }
                splats[i].nz = value;
            } else if (prop.name == "red" || prop.name == "r" || prop.name == "f_dc_0") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    int value;
                    if (!(iss >> value)) {
                        std::cerr << "Failed to parse red at point " << i << std::endl;
                        return false;
                    }
                    splats[i].r = value / 255.0f;
                } else {
                    float value;
                    if (!(iss >> value)) {
                        std::cerr << "Failed to parse red at point " << i << std::endl;
                        return false;
                    }
                    splats[i].r = value;
                }
            } else if (prop.name == "green" || prop.name == "g" || prop.name == "f_dc_1") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    int value;
                    if (!(iss >> value)) {
                        std::cerr << "Failed to parse green at point " << i << std::endl;
                        return false;
                    }
                    splats[i].g = value / 255.0f;
                } else {
                    float value;
                    if (!(iss >> value)) {
                        std::cerr << "Failed to parse green at point " << i << std::endl;
                        return false;
                    }
                    splats[i].g = value;
                }
            } else if (prop.name == "blue" || prop.name == "b" || prop.name == "f_dc_2") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    int value;
                    if (!(iss >> value)) {
                        std::cerr << "Failed to parse blue at point " << i << std::endl;
                        return false;
                    }
                    splats[i].b = value / 255.0f;
                } else {
                    float value;
                    if (!(iss >> value)) {
                        std::cerr << "Failed to parse blue at point " << i << std::endl;
                        return false;
                    }
                    splats[i].b = value;
                }
            } else if (prop.name == "opacity" || prop.name == "alpha") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse opacity at point " << i << std::endl;
                    return false;
                }
                splats[i].opacity = value;
            } else if (prop.name == "rot_0") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse rot_0 at point " << i << std::endl;
                    return false;
                }
                splats[i].rot_0 = value;
            } else if (prop.name == "rot_1") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse rot_1 at point " << i << std::endl;
                    return false;
                }
                splats[i].rot_1 = value;
            } else if (prop.name == "rot_2") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse rot_2 at point " << i << std::endl;
                    return false;
                }
                splats[i].rot_2 = value;
            } else if (prop.name == "rot_3") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse rot_3 at point " << i << std::endl;
                    return false;
                }
                splats[i].rot_3 = value;
            } else if (prop.name == "scale_0") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse scale_0 at point " << i << std::endl;
                    return false;
                }
                splats[i].scale_0 = value;
            } else if (prop.name == "scale_1") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse scale_1 at point " << i << std::endl;
                    return false;
                }
                splats[i].scale_1 = value;
            } else if (prop.name == "scale_2") {
                float value;
                if (!(iss >> value)) {
                    std::cerr << "Failed to parse scale_2 at point " << i << std::endl;
                    return false;
                }
                splats[i].scale_2 = value;
            } else {
                // 跳过未知属性
                std::string dummy;
                if (!(iss >> dummy)) {
                    std::cerr << "Failed to skip unknown property at point " << i << std::endl;
                    return false;
                }
            }
        }
        
        // ==================== 进度更新 ====================
        // 动态更新频率
        int updateFrequency = std::max(1, vertexCount / 1000);
        
        if (i % updateFrequency == 0 || i == vertexCount - 1) {
            s_loadedPoints = i + 1;
            s_progress.loadedPoints = i + 1;
            
            // 计算进度百分比
            float baseProgress = 0.1f;
            float progressRange = 0.8f;
            s_progress.progress = baseProgress + (progressRange * (i + 1) / vertexCount);
            
            // 更新状态消息
            std::stringstream ss;
            ss << "Parsing ASCII: " << (i + 1) << " / " << vertexCount << " points";
            {
                std::lock_guard<std::mutex> lock(s_progressMutex);
                s_progress.statusMessage = ss.str();
            }
        }
    }
    
    // ==================== 解析完成统计 ====================
    auto endTime = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    double parseRate = vertexCount / (elapsed / 1000.0);
    
    std::cout << "ASCII parsing complete: " << vertexCount << " points in " 
              << elapsed << "ms (" << parseRate << " points/sec)" << std::endl;
    
    return true;
}


bool PLYLoader::ParseBinaryData(std::ifstream& file, int vertexCount, const std::vector<PropertyInfo>& properties, std::vector<GaussianSplat>& splats) {
    for (int i = 0; i < vertexCount; i++) {
        for (const auto& prop : properties) {
            if (prop.name == "x") {
                file.read(reinterpret_cast<char*>(&splats[i].x), sizeof(float));
            } else if (prop.name == "y") {
                file.read(reinterpret_cast<char*>(&splats[i].y), sizeof(float));
            } else if (prop.name == "z") {
                file.read(reinterpret_cast<char*>(&splats[i].z), sizeof(float));
            } else if (prop.name == "nx") {
                file.read(reinterpret_cast<char*>(&splats[i].nx), sizeof(float));
            } else if (prop.name == "ny") {
                file.read(reinterpret_cast<char*>(&splats[i].ny), sizeof(float));
            } else if (prop.name == "nz") {
                file.read(reinterpret_cast<char*>(&splats[i].nz), sizeof(float));
            } else if (prop.name == "red" || prop.name == "r" || prop.name == "f_dc_0") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].r = val / 255.0f;
                } else {
                    float val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(float));
                    splats[i].r = val;
                }
            } else if (prop.name == "green" || prop.name == "g" || prop.name == "f_dc_1") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].g = val / 255.0f;
                } else {
                    float val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(float));
                    splats[i].g = val;
                }
            } else if (prop.name == "blue" || prop.name == "b" || prop.name == "f_dc_2") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].b = val / 255.0f;
                } else {
                    float val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(float));
                    splats[i].b = val;
                }
            } else if (prop.name == "opacity" || prop.name == "alpha") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char val;
                    file.read(reinterpret_cast<char*>(&val), sizeof(unsigned char));
                    splats[i].opacity = val / 255.0f;
                } else {
                file.read(reinterpret_cast<char*>(&splats[i].opacity), sizeof(float));
                }
            } else if (prop.name == "rot_0") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_0), sizeof(float));
            } else if (prop.name == "rot_1") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_1), sizeof(float));
            } else if (prop.name == "rot_2") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_2), sizeof(float));
            } else if (prop.name == "rot_3") {
                file.read(reinterpret_cast<char*>(&splats[i].rot_3), sizeof(float));
            } else if (prop.name == "scale_0") {
                file.read(reinterpret_cast<char*>(&splats[i].scale_0), sizeof(float));
            } else if (prop.name == "scale_1") {
                file.read(reinterpret_cast<char*>(&splats[i].scale_1), sizeof(float));
            } else if (prop.name == "scale_2") {
                file.read(reinterpret_cast<char*>(&splats[i].scale_2), sizeof(float));
            } else {
                // 跳过未知属性
                if (prop.type == "uchar" || prop.type == "uint8") {
                    unsigned char dummy;
                    file.read(reinterpret_cast<char*>(&dummy), sizeof(unsigned char));
                } else if (prop.type == "float") {
                    float dummy;
                    file.read(reinterpret_cast<char*>(&dummy), sizeof(float));
                } else if (prop.type == "int" || prop.type == "int32") {
                    int dummy;
                    file.read(reinterpret_cast<char*>(&dummy), sizeof(int));
                }
            }
        }
    }

    return true;
}

bool PLYLoader::ParseASCIIData(std::ifstream& file, int vertexCount, const std::vector<PropertyInfo>& properties, std::vector<GaussianSplat>& splats) {
    std::string line;
    for (int i = 0; i < vertexCount; i++) {
        if (!std::getline(file, line)) {
            std::cerr << "File ended prematurely" << std::endl;
            return false;
        }

        std::istringstream iss(line);

        for (const auto& prop : properties) {
            if (prop.name == "x") {
                float value;
                iss >> value;
                splats[i].x = value;
            } else if (prop.name == "y") {
                float value;
                iss >> value;
                splats[i].y = value;
            } else if (prop.name == "z") {
                float value;
                iss >> value;
                splats[i].z = value;
            } else if (prop.name == "nx") {
                float value;
                iss >> value;
                splats[i].nx = value;
            } else if (prop.name == "ny") {
                float value;
                iss >> value;
                splats[i].ny = value;
            } else if (prop.name == "nz") {
                float value;
                iss >> value;
                splats[i].nz = value;
            } else if (prop.name == "red" || prop.name == "r" || prop.name == "f_dc_0") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    int value;
                    iss >> value;
                    splats[i].r = value / 255.0f;
                } else {
                    float value;
                    iss >> value;
                    splats[i].r = value;
                }
            } else if (prop.name == "green" || prop.name == "g" || prop.name == "f_dc_1") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    int value;
                    iss >> value;
                    splats[i].g = value / 255.0f;
                } else {
                    float value;
                    iss >> value;
                    splats[i].g = value;
                }
            } else if (prop.name == "blue" || prop.name == "b" || prop.name == "f_dc_2") {
                if (prop.type == "uchar" || prop.type == "uint8") {
                    int value;
                    iss >> value;
                    splats[i].b = value / 255.0f;
                } else {
                    float value;
                    iss >> value;
                    splats[i].b = value;
                }
            } else if (prop.name == "opacity" || prop.name == "alpha") {
                float value;
                iss >> value;
                splats[i].opacity = value;
            } else if (prop.name == "rot_0") {
                float value;
                iss >> value;
                splats[i].rot_0 = value;
            } else if (prop.name == "rot_1") {
                float value;
                iss >> value;
                splats[i].rot_1 = value;
            } else if (prop.name == "rot_2") {
                float value;
                iss >> value;
                splats[i].rot_2 = value;
            } else if (prop.name == "rot_3") {
                float value;
                iss >> value;
                splats[i].rot_3 = value;
            } else if (prop.name == "scale_0") {
                float value;
                iss >> value;
                splats[i].scale_0 = value;
            } else if (prop.name == "scale_1") {
                float value;
                iss >> value;
                splats[i].scale_1 = value;
            } else if (prop.name == "scale_2") {
                float value;
                iss >> value;
                splats[i].scale_2 = value;
            } else {
                // 跳过未知属性
                std::string dummy;
                iss >> dummy;
            }
        }
    }

    return true;
}

void PLYLoader::GlobalCleanup() {
    CleanupAsync();
    
    // 额外等待确保线程完全结束
    std::this_thread::sleep_for(50ms);
    
    // 清空数据，释放内存
    std::vector<GaussianSplat>().swap(s_loadedSplats);
    
    // 重置所有状态
    s_isLoading = false;
    s_cancelRequested = false;
    s_shutdownRequested = false;
    s_loadedPoints = 0;
    s_totalPoints = 0;
    s_currentFile.clear();
    
    // 重置进度
    s_progress = LoadProgress();
}