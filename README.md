# OnVita

**为 PS Vita 重做的高性能 ONS 引擎。**

目标是让现有 ONS 游戏包在 PSV 上获得顺畅的阅读、及时的输入响应，以及简洁的游戏管理界面。

当前提供**基线构建**：以 ONScripter-jh-PSVita（yuri 分支 v0.5.1.3，提交 `01955d7`）为基础，修正编译优化，适配当前 VitaSDK。引擎逻辑、启动器和游戏目录与上游一致，用于在实机上确认编译优化的实际收益。兼容性测试结果尚未产出。

## 基线构建

上游官方 VPK 的引擎 C++ 代码未开启编译优化。VitaSDK 工具链默认 `CMAKE_CXX_FLAGS` 为空，上游只给 C 代码加了 `-O3`，也未指定构建类型，而引擎几乎全部是 C++。

验证方式（桌面静态分析，非实机测量）：同一份源码分别以 `-O0`、`-O2` 编译。`-O0` 版本中，SIMD 包装函数作为 28 段独立函数体保留；`-O2` 版本中全部被内联，这类函数一个都不剩。在官方 v0.5.1.3 的 `onsjh.bin` 里，能逐字节找到其中 7 段 24–40 字节的 `-O0` 函数体，`-O2` 版本中一段也没有。也就是说，官方构建每混合一个像素，都要经过 `alphaBlendPixelCore32` 等函数调用，以及 NEON 寄存器的栈读写。

本项目默认使用 `RelWithDebInfo`（`-O2 -g`），保留符号，便于解析实机崩溃地址。其余改动：

- 适配 GCC 15 和新版 vita-headers：补全头文件，删除空的电源回调判断。
- SDL2 系列库与 freetype 的静态链接顺序改由 pkg-config 提供；新版 SDL2_mixer、SDL2_image 依赖 opus、xmp、webpdemux。
- 启动器字体换成 Noto Sans SC 子集，覆盖 GB2312、JIS X 0208 和启动器自身文字。上游附带的是苹方，不可再分发。游戏内文字仍使用游戏目录下的 `default.ttf`，与上游一致。
- 应用名 OnVita，TITLEID `ONVT00001`，可与官方 Vita Ons（`VITAONSJH`）同时安装。两者共用 `ux0:onsemu/` 游戏目录和 `ux0:data/onsemu/ONSConfig.ini`。

### 编译

需要 VitaSDK 及以下 vdpm 包：

```sh
vdpm install sdl2 sdl2_image sdl2_mixer sdl2_ttf libvita2d libvita2d_ext luajit \
  libwebp flac mpg123 libvorbis libogg libmikmod libmodplug freetype bzip2 \
  libpng libjpeg-turbo taihen zlib

cmake -S . -B build
make -C build -j vpk          # 生成 build/OnVita.vpk
```

需要上游的未优化构建作对照时，用 `-DCMAKE_BUILD_TYPE=None` 配置。

### 回归测试

引擎也可以在电脑上编译。`test/scenes` 里的脚本覆盖立绘、透明通道、旋转缩放、加减混合、文字窗口、滤镜和特效。测试在后台运行这些脚本截图，与 `test/expected.txt` 中的像素哈希逐张比对。改动合成、文字或画面提交代码后，先跑这组测试。

```sh
brew install sdl2 sdl2_image sdl2_mixer sdl2_ttf luajit pkgconf   # macOS
cmake -S . -B build-host -DONVITA_HOST=ON
make -C build-host -j
test/run.py --engine build-host/src/onsjh/onsjh
```

画面有意改变时，用 `--keep DIR` 导出截图检查，确认无误再用 `--update` 更新基准。

### 实机对比

在同一台 PSV、同一个游戏、同一个存档上，分别用 Vita Ons 和 OnVita 打开，比较：

1. 静止画面下的出字速度，以及出字过程中按键的响应；
2. 打开菜单、移动选项的延迟；
3. 立绘切换和全屏转场是否仍然卡顿。

官方 VPK 使用 2023 年的依赖库，本构建使用 VitaSDK 2026.08 的依赖库。若需单独确认编译优化的作用，可再对比本仓库的 `None` 构建。

## 方向

- **兼容优先。** 评估复用成熟的脚本解释与存档实现，把改造集中在绘图、加载和事件调度。首批验证以现有中文 ONS 包和《素晴日》为代表。
- **性能以实机为准。** 使用保持优化的开发构建，保留符号；分别测量输入、脚本、文字、合成、纹理更新和画面提交的耗时。
- **结构保持克制。** 模块、目录和依赖随实际实现引入；界面只保留选游戏、继续阅读和必要设置。
- **使用者保有原始数据。** 原游戏包保持原样，处理后的资源可删除、可重建。

具体采用哪一个上游版本、哪些操作进入 GPU，待兼容性与实机基线明确后决定。本项目是独立项目。

## 资源处理：导入索引与持久缓存

在设备上自动处理资源可行，但 PSV 上的转换本身会消耗 CPU、内存、电量和存储空间。方案以减少重复工作为目标：

1. 首次导入建立资源索引，识别脚本与资源规格。
2. 运行时按需加载；值得复用的解码或转换结果保存为派生缓存。
3. 后续启动复用有效缓存。缓存按原始资源、转换版本和设置失效，支持清除与重建。

耗时转换应安排在明确的准备阶段，或在预算允许时交给后台任务，避免阻塞出字与按键处理。是否值得持久化某种资源，由实测的转换时间、读取时间和占用空间决定。

默认优先兼容。图片缩小、有损音视频转码作为可选策略；图像的逻辑尺寸、裁剪、遮罩、动画单元、点击区域和像素读取语义需要一起验证。缓存采用完整写入后提交的方式，未完成的转换不能成为有效缓存。

## 实机开发：先建立无线闭环

首个开发里程碑是让电脑直接获取实机数据，减少人工传包和口述反馈。

预期流程：

```text
电脑构建 → Wi-Fi 增量部署 → 启动测试场景 → 回收性能数据与日志 → 对比同一场景
```

- **部署与控制：** 评估使用 [Vita Companion](https://github.com/devnoname120/vitacompanion) 的文件传输、应用启动和输入模拟能力。首次安装与必要设备设置由用户在实机上完成，后续尽量通过局域网操作。
- **性能数据：** 在开发版引擎内埋点，记录构建标识、测试场景、阶段耗时、内存和缓存命中情况。通过有界缓冲和批量回传控制测量开销，保留断线后的本地结果。
- **可重复测试：** 使用固定场景与输入序列，比较延迟分布及各阶段耗时；静态阅读场景不单凭平均 FPS 判断性能。
- **工具入口：** 先提供可脚本化的电脑端命令；需要时再封装 MCP 接口。MCP 负责调度，实际测量来自引擎。

无线部署需要设备在线。系统崩溃或连接中断后的恢复，仍可能需要实机操作。GPU 提交耗时与真正的 GPU 执行时间必须区分，不能将前者冒充 GPU 时间戳。

[VitaDebugger](https://github.com/zm2283145/VitaDebugger) 的用户态 profiler 可作为后续候选；具体接入需先核对固件、工具链和验证范围。当前未选定调试依赖，也未配置设备连接。

## 实现顺序

1. 建立正确优化的兼容引擎基线。已完成编译和静态验证，等待实机对比。
2. 打通无线部署、日志回收与可重复的实机测量，确认《素晴日》等测试包的实际瓶颈。
3. 按数据改造帧提交、文字与图片处理，再推进 GPU 绘图和资源缓存。

每一步以可运行、可验证的结果收尾，不预置空模块或占位实现。

## 参考项目

- [ONScripter-jh-PSVita / wetor](https://github.com/wetor/ONScripter-jh-PSVita)
- [ONScripter-jh-PSVita / YuriSizuku](https://github.com/YuriSizuku/psv-OnscripterJH)
- [Onscripter-Yuri](https://github.com/YuriSizuku/OnscripterYuri)
- [Umineko Vita / ONScripter-RU](https://github.com/stoicpingu/umineko-vita)

项目代码采用 **GPL-2.0-or-later**，见 [LICENSE](LICENSE)。后续引入的第三方代码保留各自的版权与许可说明。

- 引擎（`src/onsjh`）源自 ONScripter（Ogapee）、ONScripter-Jh（jh10001）及其 PSV 移植（wetor、YuriSizuku），各文件头标明 GPL-2.0-or-later。
- 启动器（`src/onsjh_vitagui`）沿用上游实现。wetor 的致谢列出了 VitaShell、vita-savemgr、vhbb 等项目；上游另附一份 CC BY-NC-SA 4.0 文本（`licenses/license.txt`），但未说明适用范围。启动器的来源未完全厘清，计划替换为本项目自己的实现。
- 启动器字体是 Noto Sans SC 的子集，采用 SIL Open Font License 1.1，见 `licenses/NotoSansSC-OFL.txt`。
