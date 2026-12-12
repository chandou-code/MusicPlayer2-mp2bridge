#include "stdafx.h"
#include "MusicPlayer2.h"
#include "LyricBridge.h"
#include "Player.h"

#include <algorithm>
#include <vector>

namespace
{
    const int RECV_TIMEOUT_MS{ 2000 };

    std::string ToUtf8(const std::wstring& text)
    {
        if (text.empty())
            return std::string();
        int length{ ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
            nullptr, 0, nullptr, nullptr) };
        if (length <= 0)
            return std::string();
        std::string result(static_cast<size_t>(length), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
            &result[0], length, nullptr, nullptr);
        return result;
    }

    // 追加一个 JSON 字符串（不用第三方库，UTF-8 字节直接原样放进去）
    void AppendJsonString(std::string& out, const std::string& utf8)
    {
        out += '"';
        for (char c : utf8)
        {
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                    out += ' ';
                else
                    out += c;
                break;
            }
        }
        out += '"';
    }

    // 拼一行 LRC：[mm:ss.xx]文本
    void AppendLrcLine(std::string& out, int time_ms, std::wstring text)
    {
        if (time_ms < 0)
            time_ms = 0;
        // 歌词文本里偶尔有多行（同一时间标签下换行），LRC 是按行的，这里并成一行
        std::replace(text.begin(), text.end(), L'\n', L' ');
        std::replace(text.begin(), text.end(), L'\r', L' ');

        int minutes{ time_ms / 60000 };
        int seconds{ (time_ms % 60000) / 1000 };
        int centis{ (time_ms % 1000) / 10 };
        char tag[32]{};
        ::sprintf_s(tag, sizeof(tag), "[%02d:%02d.%02d]", minutes, seconds, centis);
        out += tag;
        out += ToUtf8(text);
        out += '\n';
    }

    std::string QueryValue(const std::string& query, const std::string& key)
    {
        size_t pos{ 0 };
        while (pos < query.size())
        {
            size_t end{ query.find('&', pos) };
            if (end == std::string::npos)
                end = query.size();
            std::string item{ query.substr(pos, end - pos) };
            size_t eq{ item.find('=') };
            if (eq != std::string::npos && item.substr(0, eq) == key)
                return item.substr(eq + 1);
            pos = end + 1;
        }
        return std::string();
    }

    void SendResponse(SOCKET client, int status, const std::string& body)
    {
        std::string header;
        header = (status == 200) ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Not Found\r\n";
        header += "Content-Type: application/json; charset=utf-8\r\n";
        header += "Cache-Control: no-store\r\n";
        header += "Access-Control-Allow-Origin: *\r\n";
        header += "Connection: close\r\n";
        header += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        header += "\r\n";

        std::string response{ header };
        response += body;

        size_t sent{ 0 };
        while (sent < response.size())
        {
            int n{ ::send(client, response.data() + sent, static_cast<int>(response.size() - sent), 0) };
            if (n <= 0)
                break;
            sent += static_cast<size_t>(n);
        }
    }
}

CLyricBridge& CLyricBridge::Instance()
{
    static CLyricBridge instance;
    return instance;
}

CLyricBridge::CLyricBridge()
{
}

CLyricBridge::~CLyricBridge()
{
    Stop();
}

void CLyricBridge::Start(HWND main_wnd, int port)
{
    if (m_running.load())
    {
        m_main_wnd = main_wnd;
        return;
    }

    WSADATA wsa_data{};
    if (::WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0)
        return;

    if (port < 1024 || port > 65535)
        port = DEFAULT_PORT;

    m_main_wnd = main_wnd;
    m_port = port;
    m_stop.store(false);
    m_running.store(true);
    m_thread = std::thread(&CLyricBridge::ServerThread, this);
}

void CLyricBridge::Stop()
{
    m_stop.store(true);
    if (m_thread.joinable())
        m_thread.join();
    m_running.store(false);
}

void CLyricBridge::ServerThread()
{
    SOCKET server{ ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP) };
    if (server == INVALID_SOCKET)
    {
        m_running.store(false);
        ::WSACleanup();
        return;
    }

    BOOL reuse{ TRUE };
    ::setsockopt(server, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = ::htons(static_cast<u_short>(m_port));
    addr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);        //只监听 127.0.0.1

    if (::bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR
        || ::listen(server, 8) == SOCKET_ERROR)
    {
        ::closesocket(server);
        m_running.store(false);
        ::WSACleanup();
        return;
    }

    while (!m_stop.load())
    {
        fd_set read_set;
        FD_ZERO(&read_set);
        FD_SET(server, &read_set);
        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 200 * 1000;           //200ms 醒一次，好及时响应退出
        int ready{ ::select(0, &read_set, nullptr, nullptr, &timeout) };
        if (ready <= 0)
            continue;

        SOCKET client{ ::accept(server, nullptr, nullptr) };
        if (client == INVALID_SOCKET)
            continue;

        DWORD recv_timeout{ RECV_TIMEOUT_MS };
        ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&recv_timeout), sizeof(recv_timeout));
        HandleClient(client);
        ::closesocket(client);
    }

    ::closesocket(server);
    m_running.store(false);
    ::WSACleanup();
}

void CLyricBridge::HandleClient(SOCKET client)
{
    char buffer[4096]{};
    int received{ ::recv(client, buffer, sizeof(buffer) - 1, 0) };
    if (received <= 0)
        return;
    buffer[received] = '\0';

    std::string request{ buffer };
    std::string path;
    std::string query;
    if (request.compare(0, 4, "GET ") == 0)
    {
        size_t start{ 4 };
        size_t end{ request.find(' ', start) };
        if (end == std::string::npos)
            end = request.size();
        std::string target{ request.substr(start, end - start) };
        size_t mark{ target.find('?') };
        if (mark == std::string::npos)
        {
            path = target;
        }
        else
        {
            path = target.substr(0, mark);
            query = target.substr(mark + 1);
        }
    }

    if (path == "/now" || path == "/")
    {
        std::string body;
        {
            std::lock_guard<std::mutex> lock{ m_snapshot_mutex };
            body = m_snapshot;
        }
        if (body.empty())
            body = "{\"ok\":true,\"idle\":true,\"lrc\":\"\"}";
        SendResponse(client, 200, body);
        return;
    }

    if (path == "/cmd")
    {
        HandleCommand(query);
        SendResponse(client, 200, "{\"ok\":true}");
        return;
    }

    SendResponse(client, 404, "{\"ok\":false}");
}

void CLyricBridge::HandleCommand(const std::string& query)
{
    std::string name{ QueryValue(query, "c") };
    Cmd command{ CMD_NONE };
    if (name == "play")
        command = CMD_PLAY;
    else if (name == "pause")
        command = CMD_PAUSE;
    else if (name == "toggle")
        command = CMD_TOGGLE;
    else if (name == "stop")
        command = CMD_STOP;
    else if (name == "next")
        command = CMD_NEXT;
    else if (name == "prev")
        command = CMD_PREV;
    else if (name == "seek")
        command = CMD_SEEK;
    else
        return;

    LPARAM argument{ 0 };
    if (command == CMD_SEEK)
    {
        std::string ms_text{ QueryValue(query, "ms") };
        int ms{ ms_text.empty() ? -1 : ::atoi(ms_text.c_str()) };
        if (ms < 0)
            return;
        argument = static_cast<LPARAM>(ms);
    }

    //播放器的状态只能在主线程改，交给主窗口去执行
    if (m_main_wnd != nullptr && ::IsWindow(m_main_wnd))
        ::PostMessage(m_main_wnd, WM_LYRIC_BRIDGE_CMD, static_cast<WPARAM>(command), argument);
}

void CLyricBridge::UpdateSnapshot()
{
    if (!m_running.load())
        return;

    CPlayer& player{ CPlayer::GetInstance() };
    const SongInfo& info{ player.GetSafeCurrentSongInfo() };
    const CLyrics& lyrics{ player.m_Lyrics };
    int length{ player.GetSongLength() };
    int count{ lyrics.GetLyricCount() };

    //换歌、时长变了、歌词数量变了（歌词可能是切歌后过一会才加载出来）都要重拼 LRC
    std::wstring key{ info.GetFileName() };
    key += L'|';
    key += std::to_wstring(length);
    key += L'|';
    key += std::to_wstring(count);
    if (count > 0)
    {
        key += L'|';
        key += std::to_wstring(lyrics.GetLyric(0).time_start);
    }
    if (key != m_lyric_key)
    {
        m_lyric_key = key;
        m_lrc.clear();
        m_lrc_tr.clear();
        for (int i = 0; i < count; i++)
        {
            CLyrics::Lyric lyric{ lyrics.GetLyric(i) };
            AppendLrcLine(m_lrc, lyric.time_start, lyric.text);
            if (!lyric.translate.empty())
                AppendLrcLine(m_lrc_tr, lyric.time_start, lyric.translate);
        }
        ++m_seq;
        ++m_lyric_version;
    }

    std::string title{ ToUtf8(info.GetTitle()) };
    bool idle{ title.empty() && length <= 0 };

    std::string json;
    json.reserve(m_lrc.size() + 512);
    json += "{\"ok\":true,\"v\":1";
    if (idle)
    {
        json += ",\"idle\":true";
    }
    else
    {
        json += ",\"idle\":false";
        json += ",\"seq\":";
        json += std::to_string(m_seq);
        json += ",\"playing\":";
        json += player.IsPlaying() ? "true" : "false";
        json += ",\"duration\":";
        json += std::to_string(length);
        json += ",\"position\":";
        json += std::to_string(player.GetCurrentPosition());
        json += ",\"title\":";
        AppendJsonString(json, title);
        json += ",\"artist\":";
        AppendJsonString(json, ToUtf8(info.GetArtist()));
        json += ",\"album\":";
        AppendJsonString(json, ToUtf8(info.GetAlbum()));
        json += ",\"file\":";
        AppendJsonString(json, ToUtf8(info.GetFileName()));
    }
    json += ",\"lyric_version\":";
    json += std::to_string(m_lyric_version);
    json += ",\"lrc\":";
    AppendJsonString(json, m_lrc);
    json += ",\"lrc_tr\":";
    AppendJsonString(json, m_lrc_tr);
    json += "}";

    {
        std::lock_guard<std::mutex> lock{ m_snapshot_mutex };
        m_snapshot.swap(json);
    }
}
