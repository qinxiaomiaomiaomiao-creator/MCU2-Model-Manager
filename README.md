# MCU2-Model-Manager

在 Intel MCU2 版 Tesla Model 3 的中控屏上预览、下载和切换自车 3D 模型。资源通过临时挂载生效，原厂只读分区保持不变。

本分支基于 [DooperJ/MCU2-Model-Manager v0.2.0](https://github.com/DooperJ/MCU2-Model-Manager/tree/001152e4ebf79d54735e0164247e26169f5d1261)，默认订阅[个人模型库](https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models)。此版本不含天气、补能和应用自更新功能。

[English summary](#english-summary)

| 设置（全屏 UI） |
|---|
| ![设置页](assets/screenshots/settings.png) |

> [!WARNING]
> 这是个人实验项目，与 Tesla 无关，未经任何认证。它以 root 身份运行在车机上，通过 `mount --bind` 临时覆盖模型资源、通过运行态内存开关解锁全屏 UI。请只在停车（P 挡）时安装、切换模型和调试，风险自负。

## 项目状态

各版本的变化见[更新日志](CHANGELOG.md)。

本分支保留版本号 **0.2.0**。内置订阅、胎压图、恢复流程和自定义车型均待实车验证。下表的车型和固件来自上游测试记录。

## 开始之前

缺少任何一项都无法使用：

1. **Intel MCU2 车机**，并且**已经有 root 权限和 SSH 登录**。本项目不提供获取 root 的方法。
2. 一台能用 SSH 连上车机的电脑，**Windows、macOS、Linux 都可以**。使用本分支功能请按下文[自行编译](#自行编译)打包。

上游仅在以下环境验证过，其他车型、固件和地区未知：

| 项目 | 版本 |
|---|---|
| 车机 | Tesla Model 3，MCU2（Intel Atom A3950） |
| 固件 | 中国区 `2026.26.200.11`、`2025.45.32.1` |
| 车机运行库 | glibc 2.41 |

菜单图标默认配置了中国区。车机升级固件后，若模型没有在新版本上测试过，程序不会自动换上它，会提示重新选择；缺少所需原厂文件的模型不能使用。

## 功能

- **在线订阅与下载**：内置订阅公开模型仓库 [`tesla-apviz-models`](https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models)，也可在“订阅”页添加自定义 GitHub / GitLab 仓库（差异包只包含新增和替换文件，每个文件均核对大小和 SHA-256）。
- **360° 交互预览**：切换前可左右拖动旋转预览，并查看大灯、刹车、转向、倒车、车门、前后备箱等细节图。
- **安全切换与自动回退**：
  - 原厂文件从不改写，仅用 `mount --bind` 临时覆盖 `/usr/tesla/UI/assets/ap_visualization.zip` 并重启 `apviz`；
  - 切换前检查车型和原厂依赖。未测试的版本需要手动确认。若渲染器未正常出帧或报告新增资源加载失败，程序会等到车机明确报告 P 挡再自动恢复原厂。
  - 自动恢复上次选择、处理换模中断和恢复胎压小图时，挡位未知或为 R、N、D 都会等待。期间可以浏览和下载。新下载的版本需重新选择才会启用。
  - **手动操作务必先确认车辆已停稳并挂入 P 挡。** 手动换模、恢复原厂和更换胎压图会拦截 R、N、D。若车机未报告有效挡位，仍沿用上游的对话框确认流程。
- **胎压小图跟随车模**。设置页可开关，仅替换图片，保留胎压读数和告警。放好图片时不重启中控。需要刷新界面时，屏幕会黑屏十几秒。模型库可用 [tools/tire/add.py](tools/tire/add.py) 在 `preview.tire` 中登记 600×500 的日夜透明 PNG。
- **启动帧率**。切换成功后，详情页显示本次加载后渲染器启动日志里最后一条有效的平均帧率。低于 30 FPS 时只提示，不触发回退。无记录时不显示。这一读数仅反映启动阶段。
- **全屏 UI 开关（免重启 `QtCar`）**：
  - 在“设置”页开启 **全屏 UI** 后，动态按符号特征解锁 `QtCar` 运行态全屏限制（不修改任何文件、无需重启 `QtCar`、零黑屏），左侧栏边缘会出现原生拖动条，可自由展开 `1920×1100` 全屏模型界面；
  - 固件 `2025.45` 没有自动展开和收回的指令，需要自己拖动左侧栏，开关下面会有提示；其他未适配的固件上开关不可用；
  - 挂挡行驶时车机原生自动缩回左侧栏，停车或关闭应用后原生自动恢复；关闭开关即可立即收回并还原原厂状态。

## 安装

下面的命令在 Windows（PowerShell）、macOS 和 Linux 上都一样。把 `<车机地址>` 换成你的，`0.2.0` 换成实际下载的版本。

### 1. 准备安装包

准备本分支编译生成的 `MCU2-Model-Manager-0.2.0.tar.gz`，不用解压。[上游安装包](https://github.com/DooperJ/MCU2-Model-Manager/releases)不含本分支的默认订阅与胎压小图功能。

### 2. 传到车机

在下载目录打开终端：

```sh
ssh root@<车机地址> "mkdir -p /tmp/model-manager"
scp MCU2-Model-Manager-0.2.0.tar.gz root@<车机地址>:/tmp/model-manager/
```

如果 `scp` 报 `subsystem request failed`，改用 `scp -O` 再试。

### 3. 安装并启动

用 `ssh root@<车机地址>` 登录车机，然后运行：

```sh
cd /tmp/model-manager
tar -xzf MCU2-Model-Manager-0.2.0.tar.gz
sh MCU2-Model-Manager/install.sh
sh /home/thirdparty/apviz-models/scripts/start.sh
sh /home/thirdparty/apviz-models/scripts/register.sh
```

- `install.sh` 校验全部文件后安装到 `/home/thirdparty/apviz-models/`，保留已下载的模型与设置。
- `start.sh` 启动后台服务 `apviz-modelsd`。
- `register.sh` 把“车辆模型”图标注册到车机应用菜单（仅首次安装或车机重启后需要执行；**会重启 `QtCar` 导致中控屏黑屏约 10 秒，请务必停车操作**）。

安装完成后，清理临时目录：

```sh
rm -rf /tmp/model-manager
```

### 4. 使用

1. 在车机应用菜单打开 **车辆模型**。
2. 在 **模型** 页下载并切换想要的模型（切换时请保持 P 挡，左侧车辆画面会消失十几秒）。
3. 在 **设置** 页可一键开启或关闭 **全屏 UI**。

**车机重启后需要再运行一次 `start.sh` 和 `register.sh`**（已下载的模型、订阅仓库和设置都会保留；`start.sh` 会在 P 挡时自动把上次选中的模型换回来）。

### 升级

下载新版安装包，重复第 2、3 步（如果图标没有变化，无需再运行 `register.sh`，不会黑屏）。

## 停止与恢复原厂

以下命令都在车机上以 root 运行：

```sh
cd /home/thirdparty/apviz-models/scripts

sh stop.sh                                  # 停止程序
umount -l /usr/tesla/UI/assets/ap_visualization.zip && sv restart apviz   # 手动换回原厂模型（若当前挂载着自定义模型）
```

重启车机会清除临时挂载和运行态开关。想长期使用原厂模型，请先在应用里切回原厂，否则下次启动管理器仍会在停车后恢复上次选择。

## 订阅与模型格式

- 默认内置订阅公开仓库 [`qinxiaomiaomiaomiao-creator/tesla-apviz-models`](https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models)。订阅地址不带分支名，每次检查更新时解析默认分支的提交。已有自定义订阅和本地模型会保留。
- 需要上游模型时，在“订阅”页手动添加 [DooperJ/tesla-apviz-models](https://github.com/DooperJ/tesla-apviz-models)。旧的个人库 `@feat/mission-s` 订阅自动合并到默认源，已保存的默认源设置优先。旧分支安装的车模保留原来的本地编号，可能与新库中的同款车型分开显示。
- 刷新列表时每款车只取一张封面，打开详情后再加载环绕图和状态图。内置库按清单对应的提交下载所选车型的资源及胎压图，日夜同图只取一次。内置库已有车型的网格和贴图（`.mesh`、`.stex`）经大小和 SHA-256 校验后可跨车型复用，无需额外缓存。校验不符会重新下载，下载后仍不符则终止安装。自定义 GitHub 和 GitLab 订阅仍下载仓库归档。
- `base_sha256` 中的 `untested` 表示尚未验证。只有匹配当前原厂包摘要的车型才显示为已测试。
- 仓库目录结构、差异包格式说明和导入工具见 [`tesla-apviz-models/docs/format.md`](https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models/blob/main/docs/format.md)。
- 支持链接写法：`https://github.com/用户/仓库`、`https://gitlab.com/组/仓库`、`gitlab+https://自建地址/组/仓库`，末尾可加 `@分支或标签`。
- 也可以直接编辑 `/home/thirdparty/apviz-models/data/state/sources.json`（`{"sources":[{"link":"…"}]}`），再执行 `pkill -HUP -x apviz-modelsd` 热加载。

> 注意：虽然本应用限制模型包只替换 `Ego/` 和 `.import/` 下的文件，但 Godot 场景本身可携带脚本，请只订阅你信任的仓库。

## 自行编译

在 Linux x86-64 上构建，需要 CMake、C++17、pkg-config、X11、EGL、GLESv2、FreeType、libjpeg 和 zlib 开发包。离线测试还需要 Python 3 和中文字体。

本应用共用 [`MCU2-CarPlay`](https://github.com/DooperJ/MCU2-CarPlay) 中的 `src/`（绘制、主题、日志和外壳进程），两个仓库需要并列放在同一目录（或用 `-DCARPLAY=<路径>` 指定）：

```sh
git clone https://github.com/DooperJ/MCU2-CarPlay.git
git -C MCU2-CarPlay checkout --detach 53bba5b6897d6e6705cdf139706d8f88ddb54674
git clone https://github.com/qinxiaomiaomiaomiao-creator/MCU2-Model-Manager.git
cd MCU2-Model-Manager
cmake -S . -B build && cmake --build build -j2
ctest --test-dir build --output-on-failure -j4
./build/test_models catalog    # 单独复测订阅、下载、切换、恢复和胎压图
./deploy/package.sh            # 生成 dist/MCU2-Model-Manager-<version>.tar.gz
```

常用调试命令：

```sh
# 车机只读环境检查（空间、网络、挡位）
ssh root@<车机地址> sh -s < deploy/probe.sh
# 只读检查胎压小图的缓存和挂载
ssh root@<车机地址> sh -s < deploy/probe-tire.sh
# 运行日志
ssh root@<车机地址> 'tail -n 50 /run/thirdparty/apviz-models/log'
# 看某个固件的全屏 UI 能否识别（参数是车机上的 /usr/tesla/UI/lib/libQtCarGUI.so）
./build/test_models library <libQtCarGUI.so>
```

## English Summary

**MCU2-Model-Manager** is an experimental native app for the Tesla Model 3 Intel MCU2 head unit (requires root & SSH). It lets you browse, 360°-preview, download, and switch custom 3D ego car models from GitHub/GitLab repositories (such as [`tesla-apviz-models`](https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models)) via non-destructive `mount --bind` overlays, with automatic rollback to the factory model if rendering fails. It also includes a **Fullscreen UI** toggle that unlocks the native expandable visualization view at runtime without restarting `QtCar`. Rebooting the car restores everything to stock. Licensed under GPL-3.0.
