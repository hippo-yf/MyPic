<p align="center">
  <img src="artwork/viewer.png" width="88" alt="MyPic 图标">
</p>
<h1 align="center">MyPic</h1>
<p align="center">Windows 11 x64 原生看图工具 · 免安装 · 解压即用</p>
<p align="center">
  <strong><a href="https://github.com/hippo-yf/MyPic/releases/download/1.0.3/MyPic-1.0.3-Windows-x64-Portable.zip">↓ 下载 1.0.3 便携版</a></strong>
  &nbsp; · &nbsp; <a href="#常用操作">常用操作</a>
  &nbsp; · &nbsp; <a href="#从源码构建">从源码构建</a>
</p>

## 技术路线与优势

MyPic 用 **C++20 和 Win32** 构建原生界面，在后台解码图片，由 **Direct2D** 绘制。JPEG 和 WebP 分别使用 libjpeg-turbo 和 libwebp，其他常见格式交给 Windows 图像组件（WIC）。

| 使用场景 | 实现方式与优势 |
| --- | --- |
| 连续翻图 | 按窗口实际显示像素预加载下一张静态图，保留上一张的预览，快速滚动时合并加载请求。 |
| 放大看细节 | 大图先显示缩略预览，缩放或拖动停下后再加载视野附近的细节，缩短首屏等待时间。 |
| 窗口与全屏 | 小窗口使用软件渲染，大窗口优先使用 GPU 加速。全屏时隐藏元信息，以纯黑背景衬托照片。 |

<p align="center">
  <img src="artwork/screenshot.png" width="800" alt="MyPic 深色首页，显示随机诗句和打开图片、打开文件夹两个入口">
</p>

## 常用操作

解压后运行 `MyPic.exe`，将图片或文件夹拖入窗口。右键可切换 12 种主题、查看拍摄参数或调整缩放步长。

| 操作 | 快捷键 | 操作 | 快捷键 |
| --- | --- | --- | --- |
| 上一张 / 下一张 | `←` / `→` 或滚轮 | 缩放 | `Ctrl` + 滚轮 |
| 适应窗口 / 原始大小 | `0` / `1` | 平移 | 左键拖动 |
| 向左 / 向右旋转 | `L` / `R` | 暂停 / 继续动画 | 空格 |
| 切换全屏 | 双击图片或 `F11` | 定位文件 | `Ctrl` + `E` |
| 无边框模式 | `B` | 退出无边框模式 | `Esc` 或 `B` |

打开图片后，右键进入「无边框模式」，可选择「关闭」「固定窗口比例」或「窗口跟随图片」。点击底部全屏与置顶之间的山景图标，或按 `B`，可进入本次运行中上次使用的模式，首次默认固定窗口比例。

- **固定窗口比例**：拖动边缘或四角可自由调整窗口宽高。松手后，切图或旋转图片都会保留调整后的窗口大小和比例。
- **窗口跟随图片**：拖动时按图片比例缩放窗口，切图或旋转时自动调整窗口比例。

适应窗口时可直接拖动图片移动窗口，缩放后可按住 `Shift` 拖动窗口。

支持 JPEG、PNG、BMP、TIFF、ICO，以及 GIF 和 WebP 动图。HEIC、AVIF 需要系统解码器。

「更多操作」中的「预加载下一张」默认开启，设置会自动保存。每张静态预览最多占用 32 MiB 像素内存。关闭预加载或最小化窗口会释放前后两张的缓存。动图在切换到该文件时加载。

在「更多操作」中打开「关于和更新」，即可查看当前版本并检查 GitHub 最新正式版。

## 从源码构建

安装 Visual Studio 2022、Windows SDK 和 CMake 3.22 或更高版本后，在开发者 PowerShell 中运行

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target MyPic
```

生成的程序位于 `Bin/MyPic.exe`。

[第三方许可](deps/licenses) · This software is based in part on the work of the Independent JPEG Group.
