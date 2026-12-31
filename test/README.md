# MyPic 看图测试

直接用 MyPic 打开本目录可浏览 29 张样片。HEIC、HEIF、AVIF 和 RAW 的显示效果取决于系统解码器。

## 相机 RAW

本目录覆盖 MyPic 识别的 12 种 RAW 扩展名。下列 9 张实拍样片来自 [raw.pixls.us](https://raw.pixls.us/)，均标为 CC0。[下载地址与 SHA-256 校验值](raw-sources.csv) 可用于核对原文件。

| 相机 | 格式 | 有效像素 |
|---|---|---|
| 索尼 α7 III（ILCE-7M3） | ARW | 6024 × 4024 |
| 松下 DMC-GX85 | RW2 | 4608 × 3464 |
| 松下 DMC-FZ8 | RAW | 3096 × 2319 |
| 富士 X-T2 | RAF | 6032 × 4028 |
| 奥林巴斯 E-3 | ORF | 3720 × 2800 |
| 宾得 K10D | PEF | 3896 × 2616 |
| 尼康 COOLPIX P1000 | NRW | 4624 × 3470 |
| 三星 NX500 | SRW | 6496 × 4336 |
| 佳能 EOS R6（1.6 倍裁切 C-RAW） | CR3 | 3407 × 2271 |

## 其他样片

- `iss030e122639.NEF` 和 `RAW_CANON_40D_SRAW_V103.CR2` 来自 [rawpy 测试集](https://github.com/letmaik/rawpy/tree/main/test)，保留原始文件。分发前请核对原作者的使用条件。
- `Earth*` 使用 NEF 中的极光预览图转码，可比较不同格式的细节。WDP 做了水平镜像，HEIF 做了竖向旋转。JXR 和 WDP 都是 JPEG XR。
- `Synthetic-RGGB.dng` 是由上述照片合成的 16 位 RGGB 马赛克数据，用于测试 DNG 解码。它不能代表特定相机的实拍兼容性。
- `Orientation-6.jpeg` 应自动旋转为横图。`CMYK.jpe`、`Monochrome.jfif`、`Gradient-16bit.tif` 分别测试 CMYK、灰度和 16 位渐变。
- PNG 和 ICO 来自项目图标。两张 Animation 动图应循环播放 12 帧。

## 自动测试

在项目根目录运行以下命令。第一条命令检查缩放时的鼠标锚点，并对需要加载局部高清图的样片比较预览与高清画面的对应像素。请保留子目录中的文件名和数量，`smoke/12-broken.jpg` 是故意损坏的错误提示测试用例。

```powershell
.\build\Release\ViewerTest.exe --zoom-check test
.\build\Release\ViewerTest.exe --zoom-check-hd test
.\build\Release\ViewerTest.exe --raw-wheel test
.\build\Release\ViewerTest.exe --raw-mode test
.\build\Release\ViewerTest.exe --preload-check test
.\build\Release\ViewerTest.exe --preload-check-hd test
.\build\Release\ViewerTest.exe --empty
.\build\Release\ViewerTest.exe --settings
.\build\Release\ViewerTest.exe --folders
.\build\Release\ViewerTest.exe --window-state
.\build\Release\ViewerTest.exe --slideshow
.\build\Release\ViewerTest.exe --changes
.\build\Release\ViewerTest.exe --transparency
.\build\Release\ViewerTest.exe test\smoke
.\build\Release\ViewerTest.exe test\preload
```

`--zoom-check` 和 `--preload-check` 默认使用 RAW 预览，加上 `-hd` 后缀验证高清模式。`--raw-mode` 检查菜单、完整和精简信息栏的点击切换、设置保存、连续切换及前后缓存。该测试可传入目录或压缩包，按名称排序的前两张 RAW 需同时具备内嵌 JPEG 和可用的系统 RAW 解码器。

`--empty` 和 `--slideshow` 检查首页、看图以及放映期间的菜单层级，确认主菜单仅保留操作和设置窗口入口。传入单张图片路径还会在 13 种主题下绘制并检查各级菜单。

`--settings` 检查设置浮窗的单实例、五个选项卡、主题同步、遍历深度、键盘切换、偏好保存、关闭和重开。来回拖动缩放和放映滑块时会采样轨道颜色，检查局部重绘残影。文件格式会逐项和按组切换再撤销，关联的写入与恢复由 `--empty` 使用模拟注册表检查。

`--folders` 在构建目录中创建多层目录，检查自然排序、指定深度、不限深度、实时切换、刷新、跨目录预加载和放映。还会检查滚轮操作互换、多个窗口模式的缩放行为，以及连续滚动时渲染尺寸是否跟上窗口。

`--window-state` 检查窗口恢复、悬浮按钮和奇偶尺寸切换时的中心位置。`--changes` 在构建目录中创建独立副本，检查连续打开、缓存失效、缩放和删除确认期间的文件替换。

`--slideshow` 用离屏画面检查淡入淡出、推移和中心展开的起始帧、中间帧及末帧，再验证放映起点、间隔、循环、暂停、停止、最小化、预加载、坏图、动图和窗口模式。压缩包内自动翻图和刷新时结束放映由 `archive_check.py` 覆盖。

`--transparency` 使用项目图标和截图检查透明度识别、半透明边缘的混色、图片外的留白，以及旋转、镜像、DPI 变化和局部放大时的棋盘格位置。

### SVG 测试

安装 Pillow 后，在项目根目录运行 `python test/svg_check.py`。脚本在 `build` 下生成临时 SVG 文件和 ZIP，检查画布尺寸、路径、CSS、渐变、透明度、裁剪、内嵌图片、外部图片隔离、文字及 UTF-8 和 UTF-16 编码。安装微软雅黑的系统还会检查中文字形回退。测试会放大小图标并比较局部矢量重绘与原始视图的位置和颜色，同时检查预加载、错误恢复、幻灯片和文件关联。

### PSD 和 AI 预览测试

安装 Pillow 后，在项目根目录运行 `python test/design_check.py`。脚本在 `build` 下临时生成 PSD、带两页 PDF 内容的 AI、内嵌缩略图和损坏文件，逐项检查预览来源、尺寸、颜色、透明度和缩放定位，并在目录和 ZIP 中验证预加载与错误恢复。文件关联测试使用内存中的模拟注册表，检查默认注册列表会跳过 PSD 和 AI。

### 大动图测试

安装支持 WebP 的 Pillow 后，运行 `python test/animation_check.py`。脚本生成 3200 × 2000 的 GIF 和 WebP，覆盖整幅首帧、透明区域和有偏移的局部首帧。每次单独运行 `--cover-check`，记录完整动画解码前的进程峰值工作集，并对比预览和完整首帧的对应像素。随后验证目录和 ZIP 中的预加载、播放与回看缓存。

### 压缩包测试

运行 `python test/archive_check.py`。脚本使用项目图标和截图生成含中文子目录的 ZIP、CBZ、空包、损坏包和重名条目，验证只读浏览、前后翻图、缩放和错误提示。测试进程的临时目录指向一个普通文件，以检查浏览期间是否依赖可写的临时目录。

其他格式可用 `ViewerTest.exe --archive-check 相册.7z` 测试。请准备至少两张静态图片放在排序最前面，以便验证预加载和回看缓存。可用 `ViewerTest.exe --zoom-check 相册.7z` 单独检查缩放。
