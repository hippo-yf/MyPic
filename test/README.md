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
.\build\Release\ViewerTest.exe --raw-wheel test
.\build\Release\ViewerTest.exe --preload-check test
.\build\Release\ViewerTest.exe test\smoke
.\build\Release\ViewerTest.exe test\preload
```

### 压缩包测试

运行 `python test/archive_check.py`。脚本使用项目图标和截图生成含中文子目录的 ZIP、CBZ、空包、损坏包和重名条目，验证只读浏览、前后翻图、缩放和错误提示。测试进程的临时目录指向一个普通文件，以检查浏览期间是否依赖可写的临时目录。

其他格式可用 `ViewerTest.exe --archive-check 相册.7z` 测试。请准备至少两张静态图片放在排序最前面，以便验证预加载和回看缓存。可用 `ViewerTest.exe --zoom-check 相册.7z` 单独检查缩放。
