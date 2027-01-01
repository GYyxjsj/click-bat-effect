# 点击显示-蝙蝠版

Windows 桌面鼠标特效：纯原生 C（Win32 + GDI+）单进程托盘程序，无需 Electron / Chromium / 网页运行时，也不需要任何 pak 或额外 DLL。

## 效果

- **左键**：哥特命运阵（12 符文随机重排 / 大小 / 转向 / 转速 / 寿命）+ 猩红弹幕 + 小蝙蝠群 + 玫瑰瓣；法阵正中留空
- **右键**：红雾巨蝠（朝向 / 缩放 / 扇翼频率 / 寿命随机）+ 玫瑰瓣 + 星火
- **中键**：按住约 0.12 秒进入瞄准，枪尖实时跟随鼠标方向，松手射出冈格尼尔；短按随机角度发射
- 特效点击穿透，不挡鼠标操作，不改变系统指针

## 亮点

- 单个 exe（约 155KB，已内嵌图标），整个文件夹不到 1MB
- 启动时一次性预渲染全部精灵（法阵 4 套变体、蝙蝠、巨蝠、冈格尼尔、花瓣、弹幕、星火），运行期只做双线性仿射贴图与极少量矢量描边
- 动态包围盒透明分层窗口（`WS_EX_LAYERED` + `UpdateLayeredWindow`），特效结束立即隐藏并释放位图缓冲
- 空闲自动回收工作集：实测空闲工作集约 0.3~0.4MB、私有内存约 12MB；播放时工作集约 8~27MB
- 60fps 定时器只在特效播放期间运行，停手即关，空闲零唤醒
- 支持多显示器与 100% / 125% / 150% 等系统缩放

## 效果预览

| 左键 · 命运阵 | 左键 · 随机性对比 |
| :---: | :---: |
| ![左键·命运阵](docs/preview/left-fate-circle.jpg) | ![左键·随机性对比](docs/preview/left-random-compare.jpg) |
| **右键 · 红雾巨蝠** | **中键 · 冈格尼尔** |
| ![右键·红雾巨蝠](docs/preview/right-giant-bat.jpg) | ![中键·冈格尼尔](docs/preview/middle-gungnir.jpg) |

## 下载成品

仓库只存放源码，不包含编译产物。可直接运行的成品在 **Releases** 页面下载：

👉 https://github.com/GYyxjsj/click-bat-effect/releases/latest

Release 提供单 exe（`点击显示-蝙蝠版.exe`）以及完整成品压缩包（含 exe、托盘图标、使用说明、效果预览图）。

## 目录结构（仓库内仅代码）

```
点击显示-蝙蝠版/源码/
├─ native.h              公共类型与声明
├─ main.c                WinMain / 托盘 / 鼠标钩子 / 分层窗口 / 自启 / 自测
├─ sprites.c             启动预渲染全部精灵
├─ fx.c                  特效物理与渲染管线
├─ gfx.c                 表面 / 仿射 blit / 加法合成
├─ icon.rc               图标资源
├─ assets/icon.ico       编译用图标源文件
├─ build.ps1             一键编译脚本
├─ selftest.ps1          独立编译并运行自动化自测
├─ 源码说明.txt
└─ 自测说明.md
docs/preview/            README 效果预览图
```

## 编译

在 `点击显示-蝙蝠版/源码` 目录执行：

```powershell
pwsh -File .\build.ps1
```

依赖 MinGW-w64（`gcc` / `windres`），只链接 Windows 自带的 `gdiplus`、`gdi32`、`user32`、`shell32` 等系统库。

## 自测

内置的 `SCARLET_SELFTEST` 会依次执行左键、右键、中键蓄力瞄准/发射和再次左键六个截图阶段。可用脚本独立编译测试版并自动核对退出码、日志和截图：

```powershell
pwsh -File .\selftest.ps1
```

脚本不会覆盖正式成品；完整阶段和参数见 [自测说明](点击显示-蝙蝠版/源码/自测说明.md)。

## 开源协议

本项目基于 [MIT License](LICENSE) 开源，可自由使用、修改、分发与商用（保留版权声明即可）。