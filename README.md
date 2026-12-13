# MyPic

Windows 11 x64 便携看图工具。把图片或文件夹拖进窗口，就能用滚轮翻图。

**[下载 MyPic 1.0.0 便携版](https://github.com/hippo-yf/MyPic/releases/download/1.0.0/MyPic-1.0.0-Windows-x64-Portable.zip)** · 解压后运行 `MyPic.exe`，无需安装。

![MyPic 深色首页，显示随机诗句和打开图片、打开文件夹两个入口](artwork/screenshot.png)

支持 JPEG、PNG、BMP、TIFF、ICO，以及 GIF 和 WebP 动图。HEIC、AVIF 需要系统解码器。

右键可切换 12 种主题、查看拍摄参数或调整缩放步长。旋转和翻转只改变当前视图，原图保持不变。

## 常用操作

| 操作 | 快捷键 |
| --- | --- |
| 上一张 / 下一张 | 滚轮或 `←` / `→` |
| 缩放 / 平移 | `Ctrl` + 滚轮 / 左键拖动 |
| 适应窗口 / 原始大小 | `0` / `1` |
| 向左 / 向右旋转 | `L` / `R` |
| 暂停 / 继续动画 | 空格 |
| 切换全屏 | 双击图片或 `F11` |

## 从源码构建

安装 Visual Studio 2022、Windows SDK 和 CMake 3.22 或更高版本，在开发者 PowerShell 中运行

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target MyPic
```

生成的程序位于 `Bin/MyPic.exe`。项目使用 [libjpeg-turbo 和 libwebp](deps/licenses)。This software is based in part on the work of the Independent JPEG Group.
