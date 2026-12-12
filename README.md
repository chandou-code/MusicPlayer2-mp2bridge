> **这是个人修改版，不是官方版本。** 基于 [zhongyang219/MusicPlayer2](https://github.com/zhongyang219/MusicPlayer2) 2.78（GPL-3.0）改的，
> 主要是给「桌面播放器放 ASMR 音声 / 本地专辑，同时在 Minecraft 里看同步字幕」这个用法服务。
> 原版请去上游下载；本版的问题不要报到上游。逐文件的改动明细在 [MODIFICATIONS.md](MODIFICATIONS.md)。

## 本版改了什么

一句话：**加了一块照抄 asmr.one 网页歌词查看器的歌词板，加上睡眠定时、输出设备保护，并开了一个本地接口让游戏读歌词。**

### 1. 仿 asmr.one 的歌词板（`LyricBoardWnd` + `lyricboard/`）

原版的桌面歌词是贴在屏幕上的一行行字，听歌够用，但听 ASMR 音声、广播剧、要看整段译文的时候不好使。所以另做了一个独立窗口，样式直接照 asmr.one 网页版歌词查看器来：

- 白底黑字，用原站的 Quasar 样式表，连 `app.css` 里的字体栈（`-apple-system` → `Segoe UI` → `PingFang SC` → `Microsoft YaHei`）和字号都照抄，切口音字形不会突然变；
- 竖排滚动列表，当前行高亮，原文一行、译文一行，往上滚可以回看；
- 用 WebView2 渲染，本质就是个网页，想改样子直接改 `lyricboard/lyric.html`；
- 拖窗口四条边改大小（左右和下方各留 5px 给边框，不然拖不到），`Ctrl+滚轮` 调字号（一格 0.1，`Ctrl+0` 复位），标题栏有「恢复默认大小」按钮；
- 默认**不置顶**，免得挡住别的窗口；但从最小化恢复、或被自动呼出时，会主动把自己排到播放器窗口上面，不会出现「弹出来了却被播放器盖住看不见」；
- 播放器从最小化恢复时自动呼出（可以在设置里关掉）。

### 2. 睡眠定时（`SleepTimer` / `SleepTimerWnd`）

- 工具栏上有按钮，弹出面板选 15 / 30 / 45 / 60 / 90 分钟，或者指定一个时刻；
- 到点是**暂停**，不是关程序，进度和播放列表都留着，第二天接着听；
- 用 `GetTickCount64` 单调计时，改系统时间不会算错；
- 按钮有激活态高亮，鼠标悬停的提示里显示还剩几分几秒。

### 3. 输出设备变了就暂停（防外放）

蓝牙耳机没电、拔掉小尾巴、显示器接手音箱，Windows 会悄悄换掉默认输出设备，声音就从音箱里出来了。现在监听到默认设备变化就暂停播放并给个提示，不会突然响一屋子。

### 4. 本地歌词接口（`LyricBridge`）

在 `127.0.0.1:18991` 上开一个只读 HTTP 接口，给 Minecraft 里的 DangoMusic mod 读：

```
GET /now                 歌名、歌手、专辑、时长、进度、播放状态、LRC 原文 + 翻译
GET /cmd?c=toggle        播放 / 暂停
GET /cmd?c=next | prev   下一首 / 上一首
GET /cmd?c=seek&ms=…     跳到第几毫秒
```

只监听回环地址，没有鉴权，也没有写文件的能力。游戏那边拿到的是播放器自己读出来的 LRC，不用按歌名去在线音源搜——所以 ASMR、同人音声、自己压的本地专辑这些搜不到的，字幕也能对得上轴。

### 5. 专辑封面大图

点界面上的封面缩略图，弹一个无边框窗口按原分辨率显示（最大不超过屏幕工作区），再点一次、`Esc` 或空格关闭。

许可：沿用上游 GPL-3.0，`LICENSE` 原样保留，各源文件里的版权声明也都在；本仓库的修改部分同样以 GPL-3.0 发布。

---

**简体中文 | [English](https://github.com/zhongyang219/MusicPlayer2/blob/master/README_en-us.md)**

# MusicPlayer2 简介

MusicPlayer2是一款集音乐播放、歌词显示、格式转换等众多功能于一身的音频播放软件。支持歌词显示、歌词卡拉OK样式显示、歌词在线下载、歌词编辑、歌曲标签识别、专辑封面显示、专辑封面在线下载、频谱分析、音效设置、任务栏缩略图按钮、主题颜色、格式转换等功能。播放内核为BASS音频库(V2.4)。播放器支持几乎所有常见的音频格式。

# 相关链接：

请[点击此处](https://github.com/zhongyang219/MusicPlayer2/releases)下载MusicPlayer2的最新版本。

国内备用下载链接：[百度网盘下载](https://pan.baidu.com/s/1i5QNwFF)

MusicPlayer2依赖于Microsoft Visual C++ 运行环境，如果程序启动时提示“找不到MSVC\*.dll”，请点击以下链接下载并安装Microsoft Visual C++ 运行环境。

[最新支持的 Visual C++ 可再发行程序包下载 | Microsoft Docs](https://docs.microsoft.com/zh-CN/cpp/windows/latest-supported-vc-redist?view=msvc-170)

若使用 [Scoop](https://github.com/ScoopInstaller/Scoop) 作为包管理的用户，目前 MusicPlayer2 的安装包已加入 Scoop 官方 [Extras](https://github.com/ScoopInstaller/Extras) 仓库进行维护，可通过以下 Powershell 命令进行安装：

```pwsh
scoop install extras/musicplayer2
```

# 主要特性

* 歌词显示
* 迷你模式
* 歌词卡拉OK样式显示
* 任务栏搜索框显示歌词
* 桌面歌词显示
* 歌词在线下载
* 歌词编辑
* 歌曲标签识别和编辑
* 频谱分析
* 专辑封面
* 自动匹配下载歌词和专辑封面
* 音效设置（均衡器和混响）
* 任务栏缩略图按钮
* 主题颜色
* 支持cue分轨
* 背景高斯模糊
* 格式转换
* 媒体库功能

# 使用说明

**[点击这里](https://github.com/zhongyang219/MusicPlayer2/wiki)查看说明文档。**

# 截图

播放器界面支持多种界面切换，支持深色和浅色模式。

主窗口（界面2 浅色模式）▼

<img src="Screenshots/Main_window.png" style="zoom:80%;" />

主窗口 （界面2 浅色模式 显示播放列表）▼

<img src="Screenshots/main_window_with_playlist.png" style="zoom:80%;" />

主窗口（界面2 深色模式）▼

<img src="Screenshots/Main_window2.png" style="zoom:80%;" />

主窗口（界面1）▼

<img src="Screenshots/main_window_ui1.png" style="zoom:80%;" />

主界面（界面2）▼

<img src="Screenshots/main_window_ui2.png" style="zoom:80%;" />

主窗口（界面3）▼

<img src="Screenshots/main_window_ui3.png" style="zoom:80%;" />

主窗口（界面4）▼

<img src="Screenshots/main_window_ui4.png" style="zoom:80%;" />

主窗口（界面5）▼

<img src="Screenshots/main_window_ui5.png" style="zoom:80%;" />

迷你模式▼

<img src="Screenshots/Mini_mode.png" style="zoom:80%;" />

Cortana搜索框显示歌词▼

<img src="Screenshots/Cortana_lyric.png" style="zoom:80%;" />

桌面歌词▼

<img src="Screenshots/desktop_lyric.jpg" style="zoom:80%;" />

选项设置——外观设置▼

<img src="Screenshots/options.png" style="zoom:80%;" />

选项设置——常规设置▼

<img src="Screenshots/options2.png" style="zoom:80%;" />

# 更新日志

**[点击此处查看更新日志](https://github.com/zhongyang219/MusicPlayer2/blob/master/Documents/update_log.md)**
