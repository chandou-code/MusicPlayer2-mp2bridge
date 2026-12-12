#pragma once
#include <string>
#include <mutex>
#include <atomic>
#include <thread>
#include <winsock2.h>

// 本地歌词接口：把"正在播放的歌 + 进度 + 歌词"通过 127.0.0.1 上的一个只读 HTTP 接口发出去，
// 给 Minecraft 里的 DangoMusic mod 用（游戏内显示歌词、点歌词跳转，控制转回这个播放器）。
//
//   GET /now                         当前歌曲、进度、歌词（JSON，UTF-8）
//   GET /cmd?c=toggle|play|pause|next|prev|stop   控制播放
//   GET /cmd?c=seek&ms=123456        跳转到指定毫秒
//
// 只绑定回环地址，不对外网开放；数据是主线程定时准备好的快照，socket 线程不碰播放器对象。
class CLyricBridge
{
public:
    enum Cmd
    {
        CMD_NONE = 0,
        CMD_PLAY,
        CMD_PAUSE,
        CMD_TOGGLE,
        CMD_STOP,
        CMD_NEXT,
        CMD_PREV,
        CMD_SEEK,
    };

    static const int DEFAULT_PORT{ 18991 };

    static CLyricBridge& Instance();

    void Start(HWND main_wnd, int port);
    void Stop();
    bool IsRunning() const { return m_running.load(); }
    int GetPort() const { return m_port; }

    // 主线程调用（定时器里），把最新的歌曲/进度/歌词做成快照给 socket 线程用
    void UpdateSnapshot();

private:
    CLyricBridge();
    ~CLyricBridge();
    CLyricBridge(const CLyricBridge&) = delete;
    CLyricBridge& operator=(const CLyricBridge&) = delete;

    void ServerThread();
    void HandleClient(SOCKET client);
    void HandleCommand(const std::string& query);

private:
    HWND m_main_wnd{};
    int m_port{ DEFAULT_PORT };
    std::atomic<bool> m_running{ false };
    std::atomic<bool> m_stop{ false };
    std::thread m_thread;

    // 快照（主线程写、socket 线程读）
    std::mutex m_snapshot_mutex;
    std::string m_snapshot;             // UTF-8 JSON

    // 歌词缓存（只在主线程用）：换歌或歌词数量变化时才重新拼 LRC
    std::wstring m_lyric_key;
    std::string m_lrc;                  // UTF-8 的 LRC 原文
    std::string m_lrc_tr;               // UTF-8 的 LRC 翻译（可能为空）
    int m_lyric_version{};
    int m_seq{};                        // 每次换歌 +1，客户端据此判断切歌
};
