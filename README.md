<p align="center">
  <img src="artwork/viewer.png" width="88" alt="MyPic 图标">
</p>
<h1 align="center">MyPic 简洁、美观、顺手的看图软件</h1>
<p align="center">MyPic 1.0.4 · Windows 11 x64 · 免安装 · 解压即用</p>
<p align="center">
  <strong><a href="https://github.com/hippo-yf/MyPic/releases/latest">↓ 下载最新便携版</a></strong>
  &nbsp; · &nbsp; <a href="#常用操作">常用操作</a>
  &nbsp; · &nbsp; <a href="#相机-raw">相机 RAW</a>
  &nbsp; · &nbsp; <a href="#压缩包看图">压缩包看图</a>
  &nbsp; · &nbsp; <a href="#从源码构建">从源码构建</a>
</p>

**自用工具，不接受任何issue和PR，有问题去（[B站](https://www.bilibili.com/video/BV1y7CUzTEa5)）留言，符合我习惯的需求我会酌情添加，不会满足所有人。**

## 技术路线与优势

MyPic 采用 **C++20 + Win32** 构建原生界面，通过 Windows WIC、libjpeg-turbo 和 libwebp 在后台解码图片，使用 **Direct2D** 绘制。大窗口优先启用 GPU 加速。

- 🪶 **轻巧便携**　1.0.4 版便携包约 **1.47 MiB**，含 7-Zip 运行库，主程序约 **1.51 MiB**。
- ⚡ **流畅翻图**　按浏览方向预加载下一张，缓存上一张。遇到损坏的图片也会继续预加载。
- 📷 **相机 RAW**　默认读取内嵌预览，点击信息栏的「预览」或「RAW」即可切换所有 RAW 的加载方式。
- 📦 **压缩包看图**　直接翻看 ZIP、7Z、RAR 和漫画压缩包里的图片，按需解压到内存。
- 🔍 **大图省内存**　按窗口实际像素生成预览，放大时再加载可见区域的高清细节。
- 📌 **无边框置顶**　只显示图片，方便对照参考图。下次启动时恢复上次的窗口位置、大小和模式。
- 🏁 **透明背景**　浅色棋盘格标出透明区域，半透明边缘按原透明度显示。
- 🎨 **12 种主题**　从深海到暖纸，随心切换界面配色。

<p align="center">
  <img src="artwork/screenshot.png" width="800" alt="MyPic 深色首页，显示随机诗句和打开图片、打开文件夹两个入口">
</p>

## 常用操作

完整解压便携包，保留同目录的 `7z.dll`，运行 `MyPic.exe`。将图片、文件夹或压缩包拖进窗口即可浏览。右键或点击底部的「更多操作」可调整主题、信息栏、缩放步长和预加载，也可通过「关于和更新」检查新版本。

| 操作 | 快捷键 | 操作 | 快捷键 |
| --- | --- | --- | --- |
| 打开图片或压缩包 | `Ctrl+O` | 打开文件夹 | `Ctrl+Shift+O` |
| 上一张 / 下一张 | `←` / `→` 或滚轮 | 缩放 | `Ctrl` + 滚轮 |
| 第一张 / 最后一张 | `Home` / `End` | 重新加载 | `F5` |
| 适应窗口 / 原始大小 | `0` / `1` | 平移 | 左键拖动 |
| 适应宽度 / 高度 | `W` / `H` | 水平 / 垂直翻转 | `X` / `Y` |
| 向左 / 向右旋转 | `L` / `R` | 暂停 / 继续动画 | 空格 |
| 切换全屏 | 双击图片或 `F11` | 定位文件 | `Ctrl` + `E` |
| 无边框模式 | `B` | 退出无边框模式 | `Esc` 或 `B` |
| 复制路径 | `Ctrl+C` | 文件属性 | `Alt+Enter` |

### 无边框与窗口恢复

点击图钉可切换窗口置顶。无边框或全屏时，将鼠标移到右上角即可显示最小化、最大化或还原、关闭按钮。直接关闭后，下次启动会按上次的位置、大小和模式显示首页，不会自动打开上次浏览的图片。

首次按 `B` 或点击底部的山景图标进入无边框模式时，默认使用「窗口跟随图片」。右键打开「无边框模式」可选择「关闭」「固定窗口比例」或「窗口跟随图片」。本次运行中再次开启无边框时，会沿用上次选择的比例模式。

- **固定窗口比例**　拖动边缘或四角可自由调整窗口宽高。松手后，切图或旋转图片都会保留调整后的窗口大小和比例。
- **窗口跟随图片**　拖动时按图片比例缩放窗口，切图或旋转时自动调整窗口比例。

适应窗口时可直接拖动图片移动窗口，缩放后可按住 `Shift` 拖动窗口。

### 图片格式与透明度

支持 JPEG、PNG、BMP、TIFF、ICO、JPEG XR（JXR、WDP），以及 GIF 和 WebP 动图。HEIC、HEIF、AVIF 需要相应的系统解码器。

透明区域自动显示浅色棋盘格，半透明像素按原透明度与底色混合。缩放图片时格子大小保持不变，图片外的背景沿用当前显示模式的底色。

### 压缩包看图

用 `Ctrl+O` 选择整个 ZIP、7Z、RAR、CBZ、CB7 或 CBR 文件，也可以直接将压缩包拖进 MyPic。子目录中的图片按包内路径自然排序，用滚轮或方向键翻图。标题栏显示压缩包名、内部路径和序号。

MyPic 通过随附的 `7z.dll` 按需将图片解压到内存，不向临时目录写入图片。请将该 DLL 与 `MyPic.exe` 放在同一目录。压缩包只读，删除操作禁用，复制路径、定位和属性指向压缩包本身。

按 `F5` 重新读取压缩包时，MyPic 会按包内路径定位当前图片。遇到重名条目时，按同名图片出现的顺序定位。

单张图片文件解压后最多 256 MiB，压缩包最多 20 万个条目。暂不支持密码输入、分卷和嵌套压缩包。固实压缩包跳转到后面的图片时可能需要先解码前面的数据。

### 相机 RAW

支持 CR2、CR3、NEF、NRW、ARW、DNG、RAF、RW2、ORF、PEF、SRW 和 RAW。在「更多操作 → RAW 加载方式」选择「预览」或「高清」，也可点击完整或精简信息栏中带框的「RAW」或「预览」标识直接切换。设置自动保存，对所有 RAW 图片及其预加载生效，压缩包内的图片也遵循同一设置。

- **预览（默认）**　优先读取相机内嵌的 JPEG，适合快速翻图。放大细节受内嵌图分辨率限制。
- **高清**　优先通过 Windows WIC 解码 RAW，适合放大查看细节。相机支持情况取决于系统解码器，可尝试安装 [Microsoft RAW 图像扩展](https://apps.microsoft.com/detail/9nctdw2w1bh8)。

如果当前文件缺少可用的内嵌图，或系统无法解码 RAW，MyPic 会尝试另一种来源。信息栏标识显示实际来源，菜单保留全局选择。切换时会尽量保留原来的取景范围，相机预览和 RAW 的裁切及色彩可能不同。

信息栏内容居中排列，空间不足时自动缩小字号、换成两行，超出第二行的内容在右侧截断。

### 预加载与缓存

「更多操作 → 预加载下一张」默认开启，适用于所有支持的图片格式，普通目录和压缩包共用同一设置。切换到已缓存的图片时直接显示，快速连续滚动时合并中间请求。

静态图按窗口实际像素大小预加载，每张预览的像素缓存上限为 32 MiB。GIF 和动态 WebP 在上限内预加载全部帧，超过上限时只预加载缩小的首帧，切换后再加载完整动画。关闭预加载或最小化窗口会释放前后两张的缓存。

如果当前图片被其他程序替换，MyPic 会在检测到变更后停止加载旧视图的高清细节，并阻止将替换后的文件移到回收站。按 `F5` 可重新读取图片。

## 从源码构建

安装 Visual Studio 2022、Windows SDK 和 CMake 3.22 或更高版本后，在开发者 PowerShell 中运行

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target MyPic
```

生成的程序位于 `Bin/MyPic.exe`，构建会同时复制 `Bin/7z.dll` 和许可证。

运行 `cmake --build build --config Release --target ViewerTest` 构建测试程序。样片要求和回归测试命令见[测试说明](test/README.md)。

## 许可证

Copyright © 2026 Hippo-yf

MyPic 采用 [GNU 通用公共许可证第 3 版](LICENSE)（仅限第 3 版，`GPL-3.0-only`）。你可以依照该许可证使用、修改和再分发本软件。本软件按现状提供，在适用法律允许的范围内不提供任何担保。

在 [GitHub 发布页](https://github.com/hippo-yf/MyPic/releases) 选择与便携包版本相同的标签，下载该版本的源代码（Source code）。构建步骤见上文。

### 第三方组件

以下组件保留各自的版权声明及许可条款。仓库中的许可文件位于 [deps/licenses](deps/licenses)，便携包中位于 `licenses/`。

- [libjpeg-turbo 3.1.3 源码](https://github.com/libjpeg-turbo/libjpeg-turbo/tree/3.1.3) · IJG 和 BSD-3-Clause
- [libwebp 1.6.0 源码](https://github.com/webmproject/libwebp/tree/v1.6.0) · BSD-3-Clause
- [7-Zip 26.06 源码与 SDK](https://github.com/ip7z/7zip/releases/tag/26.06) · Igor Pavlov。使用 LZMA SDK 接口和官方 x64 版 `7z.dll`，运行库包含 GNU LGPL、BSD 和带 unRAR 限制的代码，详见 [7-Zip 许可文件](deps/licenses/7-Zip.txt)。

This software is based in part on the work of the Independent JPEG Group.
