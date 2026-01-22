# GLAD Setup Instructions

GLAD (OpenGL Loader-Generator) 需要从官方网站生成：

1. 访问 https://glad.dav1d.de/
2. 选择以下配置：
   - Language: C/C++
   - Specification: OpenGL
   - API gl: Version 4.6
   - Profile: Core
   - Generate a loader: 勾选
3. 点击 "Generate" 下载
4. 解压后将以下文件放到对应位置：
   - `include/glad/glad.h` -> `third_party/glad/include/glad/glad.h`
   - `include/KHR/khrplatform.h` -> `third_party/glad/include/KHR/khrplatform.h`
   - `src/glad.c` -> `third_party/glad/src/glad.c`

或者使用命令行工具生成（如果已安装）：
```bash
glad --generator=c --spec=gl --profile=core --api=gl=4.6 --out-path=third_party/glad
```


