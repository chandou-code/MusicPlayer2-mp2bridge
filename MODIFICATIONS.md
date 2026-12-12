# 这是个改过的 MusicPlayer2

本仓库是 [zhongyang219/MusicPlayer2](https://github.com/zhongyang219/MusicPlayer2) 的**个人修改版**，
基于 2.78 的源码，只为配合 Minecraft 里的 DangoMusic mod（游戏内显示歌词、跟着桌面播放器切歌）而改。
**不是官方版本，和原作者无关**；原项目的问题请不要报到上游去。

许可：沿用上游的 GPL-3.0（见 `LICENSE`），原作者版权声明保留在各源文件里，本仓库的修改部分同样以 GPL-3.0 发布。

## 加了什么

| 文件 | 作用 |
| --- | --- |
| `MusicPlayer2/LyricBridge.*` | 在本机 `127.0.0.1:18991` 开一个只读 HTTP 接口：`/now` 返回当前歌曲、进度、LRC 原文和翻译；`/cmd?c=toggle/next/prev/seek&ms=` 转发播放控制。给 mod 读歌词用，比系统媒体控件靠谱（不用拿歌名去音源搜，轴对得准、离线也能用）。 |
| `MusicPlayer2/LyricBoardWnd.*` + `MusicPlayer2/lyricboard/` | 独立的歌词板窗口（WebView2 渲染 `lyric.html`）：可拖边缘改大小、`Ctrl+滚轮` 调字号、标题栏一键恢复默认大小；默认不置顶，但会保证盖在播放器窗口上面。 |
| `MusicPlayer2/SleepTimer.*`、`SleepTimerWnd.*` | 睡眠定时：15/30/45/60/90 分钟或指定时刻，到点暂停播放（进度保留）。工具栏上有按钮，提示里显示剩余时间。 |
| `MusicPlayer2/MusicPlayerDlg.*` | 最小化恢复时自动呼出歌词板；**输出设备变了就暂停**（防止蓝牙耳机没电后音乐突然外放）；睡眠定时挂在 1 秒定时器上；上面这些开关的配置读写。 |
| `MusicPlayer2/CDevicesManager.cpp` | 默认输出设备变化改投自定义消息（`WM_DEFAULT_AUDIO_DEVICE_CHANGED`）。 |
| `MusicPlayer2/CPlayerUIBase.*` | 工具栏加睡眠定时按钮。 |
| `MusicPlayer2/MusicPlayer2.vcxproj` | 加入上面新增的源文件；链接 WebView2（`third_party/webview2` 已随仓库带上，不用另装）。 |

## 编译

- Visual Studio 2022（v143 工具集），`Release|x64`。
- 直接开 `MusicPlayer2.sln` 编译即可；第三方库（BASS、taglib 等）仓库里已有。
- 运行需要 WebView2 Runtime（Win10/11 一般自带）。

## 接口约定

```
GET http://127.0.0.1:18991/now
{ "idle": false, "seq": 12, "title": "...", "artist": "...", "duration": 253000,
  "position": 41000, "playing": true, "lrc": "[00:01.00]...", "lrc_tr": "..." }

GET http://127.0.0.1:18991/cmd?c=toggle     # 播放 / 暂停
GET http://127.0.0.1:18991/cmd?c=next
GET http://127.0.0.1:18991/cmd?c=prev
GET http://127.0.0.1:18991/cmd?c=seek&ms=41000
```

只监听回环地址，没有鉴权，也没有写文件的能力。
