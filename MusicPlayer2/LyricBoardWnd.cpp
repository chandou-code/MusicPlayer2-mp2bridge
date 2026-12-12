#include "stdafx.h"
#include "MusicPlayer2.h"
#include "LyricBoardWnd.h"
#include "Player.h"
#include <shlobj.h>

CLyricBoardWnd* CLyricBoardWnd::m_instance{ nullptr };

//窗口是否浮在其他程序上面。默认不置顶：和普通窗口一样，点别的程序它就退到后面
static bool s_topmost{ false };
//用户拖动边缘调整过的窗口大小（物理像素）。0 表示没调整过、使用默认大小
static int s_saved_width{ 0 };
static int s_saved_height{ 0 };
//歌词文字大小，百分比（100 = 原站的 14px），Ctrl+滚轮调整
static int s_font_scale_percent{ 100 };

BEGIN_MESSAGE_MAP(CLyricBoardWnd, CWnd)
    ON_WM_PAINT()
    ON_WM_ERASEBKGND()
    ON_WM_SIZE()
    ON_WM_TIMER()
    ON_WM_LBUTTONUP()
    ON_WM_MOUSEMOVE()
    ON_WM_MOUSELEAVE()
    ON_WM_NCHITTEST()
    ON_WM_GETMINMAXINFO()
    ON_WM_EXITSIZEMOVE()
    ON_WM_DESTROY()
END_MESSAGE_MAP()

//窗口尺寸：原站歌词面板的高度是视口的 80vh（#lyric-layout style="height:80vh"），
//宽度按工作区比例取一个窄栏宽度，另外窗口顶部还有一条和原站 q-header 一样高的标题栏
//窗口尺寸照原站歌词面板来：
//原站内容区是 main.q-page 的 min-height:372px，一行约 53px，一屏正好 6~7 句；
//宽度取 Quasar q-dialog 的默认上限 560px
static const int LYRIC_BOARD_CONTENT_HEIGHT{ 372 };     //内容区高度（不含标题栏）
static const int LYRIC_BOARD_WIDTH{ 560 };              //窗口宽度
static const int LYRIC_BOARD_HEADER_HEIGHT{ 57 };       //原站 q-header 的高度

//配色：固定亮色主题（和原站一致的白底黑字），不跟随播放器的深色模式
static const COLORREF COLOR_BG{ RGB(255, 255, 255) };
static const COLORREF COLOR_LINE{ RGB(224, 224, 224) };         //rgba(0,0,0,.12)
static const COLORREF COLOR_FIELD_BORDER{ RGB(196, 196, 196) }; //描边下拉框
static const COLORREF COLOR_ICON{ RGB(97, 97, 97) };
static const COLORREF COLOR_ICON_HOVER_BG{ RGB(240, 240, 240) };
static const COLORREF COLOR_TEXT_GRAY{ RGB(117, 117, 117) };    //rgba(0,0,0,.54)

static COLORREF GetBackColor()
{
    return COLOR_BG;
}

//把字符串转义成 JSON 字符串的内容（不含两侧引号）
static CString JsonEscape(const wstring& str)
{
    CString result;
    for (wchar_t ch : str)
    {
        switch (ch)
        {
        case L'"': result += L"\\\""; break;
        case L'\\': result += L"\\\\"; break;
        case L'\n': result += L"\\n"; break;
        case L'\r': result += L"\\r"; break;
        case L'\t': result += L"\\t"; break;
        default:
            if (ch < 0x20)
            {
                CString temp;
                temp.Format(L"\\u%04x", static_cast<unsigned int>(ch));
                result += temp;
            }
            else
            {
                result += ch;
            }
            break;
        }
    }
    return result;
}

//时间标签，格式和原站一致：[分:秒.百分秒]（分钟 1~9 补 0）
static CString FormatLrcTime(int ms)
{
    if (ms < 0)
        ms = 0;
    int minute{ ms / 60000 };
    int second{ (ms % 60000) / 1000 };
    int centisecond{ (ms % 1000) / 10 };
    CString text;
    if (minute >= 1 && minute <= 9)
        text.Format(L"[0%d:%02d.%02d]", minute, second, centisecond);
    else
        text.Format(L"[%d:%02d.%02d]", minute, second, centisecond);
    return text;
}

//获取歌词板页面所在的文件夹（程序目录下的 lyricboard）
static CString GetHtmlFolder()
{
    CString path;
    ::GetModuleFileName(nullptr, path.GetBuffer(MAX_PATH), MAX_PATH);
    path.ReleaseBuffer();
    int pos{ path.ReverseFind(L'\\') };
    if (pos > 0)
        path = path.Left(pos);
    path += L"\\lyricboard";
    return path;
}

//WebView2 的用户数据目录
static CString GetWebViewDataFolder()
{
    CString path;
    wchar_t buffer[MAX_PATH]{};
    if (SUCCEEDED(::SHGetFolderPath(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buffer)))
    {
        path = buffer;
        path += L"\\MusicPlayer2\\WebView2";
    }
    else
    {
        path = GetHtmlFolder();
        path += L"\\..\\WebView2Data";
    }
    return path;
}

static CString GetFileUrl(const CString& folder)
{
    CString url{ folder };
    url.Replace(L'\\', L'/');
    url = L"file:///" + url + L"/lyric.html";
    return url;
}

CLyricBoardWnd::CLyricBoardWnd()
{
    m_header_height = theApp.DPI(LYRIC_BOARD_HEADER_HEIGHT);
}

CLyricBoardWnd::~CLyricBoardWnd()
{
}

bool CLyricBoardWnd::IsShowing()
{
    //注意：要同时判断窗口是否可见。预加载之后窗口对象会一直存在（放在屏幕外或隐藏），
    //只判断句柄是否有效会让“已经打开了”永远成立
    return m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd())
        && m_instance->IsWindowVisible() && !m_instance->m_offscreen;
}

void CLyricBoardWnd::CloseWindow()
{
    //关闭只是隐藏，窗口和 WebView2 实例都留着，下次点按钮是瞬间打开的
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
        m_instance->HideBoard();
}

void CLyricBoardWnd::DestroyBoard()
{
    //关闭按钮只是隐藏窗口，程序退出时才真正销毁并释放 WebView2 进程
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
        m_instance->DestroyWindow();
}

void CLyricBoardWnd::Preload()
{
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
        return;
    CreateBoard(nullptr, true);
}

void CLyricBoardWnd::SetInitialTopMost(bool on)
{
    s_topmost = on;
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
        m_instance->SetTopMost(on);
}

bool CLyricBoardWnd::IsTopMost()
{
    return s_topmost;
}

void CLyricBoardWnd::SetInitialSize(int width, int height)
{
    s_saved_width = (width > 0) ? width : 0;
    s_saved_height = (height > 0) ? height : 0;
}

CSize CLyricBoardWnd::GetSavedSize()
{
    return CSize(s_saved_width, s_saved_height);
}

void CLyricBoardWnd::SetInitialFontScale(int percent)
{
    if (percent < 70) percent = 70;         //和页面里的 0.7~2.6 保持一致
    if (percent > 260) percent = 260;
    s_font_scale_percent = percent;
}

int CLyricBoardWnd::GetFontScalePercent()
{
    return s_font_scale_percent;
}

//判断 hwnd 是否排在 base 的后面（也就是被 base 挡住了）
static bool IsWindowBehind(HWND hwnd, HWND base)
{
    for (HWND h{ ::GetWindow(base, GW_HWNDNEXT) }; h != nullptr; h = ::GetWindow(h, GW_HWNDNEXT))
    {
        if (h == hwnd)
            return true;
    }
    return false;
}

void CLyricBoardWnd::EnsureAbovePlayer()
{
    if (m_instance == nullptr || !::IsWindow(m_instance->GetSafeHwnd()))
        return;
    if (!m_instance->IsWindowVisible() || m_instance->m_offscreen)
        return;
    //已经置顶了：本来就浮在最前面，不用管
    if (m_instance->m_topmost)
        return;
    //页面还没建好时不做（避免和初次定位抢顺序）
    if (m_instance->m_init_failed)
        return;

    HWND board{ m_instance->GetSafeHwnd() };
    HWND main_wnd{ (theApp.m_pMainWnd != nullptr) ? theApp.m_pMainWnd->GetSafeHwnd() : nullptr };
    if (main_wnd == nullptr || !::IsWindow(main_wnd))
        return;
    //播放器没在屏幕上（最小化/隐藏到托盘）时不需要调整：这时候没人挡它
    if (!::IsWindowVisible(main_wnd) || ::IsIconic(main_wnd))
        return;

    //歌词板没有被播放器挡住就直接返回，避免每次都改 Z 序造成闪烁
    if (!IsWindowBehind(board, main_wnd))
        return;

    //把歌词板插到“播放器前一个窗口”的下面，也就是紧贴播放器上方。
    //不激活窗口，所以焦点仍然留在播放器上；播放器之上的其他程序窗口仍然在歌词板之上
    HWND insert_after{ ::GetWindow(main_wnd, GW_HWNDPREV) };
    if (insert_after == board)
        return;
    ::SetWindowPos(board, (insert_after != nullptr) ? insert_after : HWND_TOP, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

//计算歌词板的窗口大小和位置
static void GetBoardGeometry(CWnd* pOwner, int header_height, int& x, int& y, int& win_width, int& win_height)
{
    CRect work_area;
    ::SystemParametersInfo(SPI_GETWORKAREA, 0, &work_area, 0);

    //高度：内容区和原站一样高，再加上标题栏；用户拖动调整过的话用记住的大小
    if (s_saved_height > 0)
        win_height = s_saved_height;
    else
        win_height = theApp.DPI(LYRIC_BOARD_CONTENT_HEIGHT) + header_height;
    int max_height{ work_area.Height() * 92 / 100 };
    if (win_height > max_height)
        win_height = max_height;
    int min_height{ theApp.DPI(200) };
    if (win_height < min_height)
        win_height = min_height;

    //宽度：原站对话框的宽度，同样优先用用户调整过的大小
    win_width = (s_saved_width > 0) ? s_saved_width : theApp.DPI(LYRIC_BOARD_WIDTH);
    if (win_width > work_area.Width() * 92 / 100)
        win_width = work_area.Width() * 92 / 100;
    if (win_width < theApp.DPI(240))
        win_width = theApp.DPI(240);

    //优先放在主窗口的右侧（主窗口已最小化时不参考它的位置），放不下就放在工作区中间
    bool placed{ false };
    if (pOwner != nullptr && ::IsWindow(pOwner->GetSafeHwnd()) && pOwner->IsWindowVisible() && !pOwner->IsIconic())
    {
        CRect owner_rect;
        pOwner->GetWindowRect(&owner_rect);
        if (owner_rect.right + win_width + theApp.DPI(8) <= work_area.right)
        {
            x = owner_rect.right + theApp.DPI(8);
            y = owner_rect.top;
            placed = true;
        }
    }
    if (!placed)
    {
        x = work_area.left + (work_area.Width() - win_width) / 2;
        y = work_area.top + (work_area.Height() - win_height) / 2;
    }
    if (x < work_area.left) x = work_area.left;
    if (y < work_area.top) y = work_area.top;
    if (x + win_width > work_area.right) x = work_area.right - win_width;
    if (y + win_height > work_area.bottom) y = work_area.bottom - win_height;
}

CLyricBoardWnd* CLyricBoardWnd::CreateBoard(CWnd* pOwner, bool offscreen, bool activate)
{
    CLyricBoardWnd* pWnd{ new CLyricBoardWnd };

    int header_height{ theApp.DPI(LYRIC_BOARD_HEADER_HEIGHT) };
    int x{}, y{}, win_width{}, win_height{};
    GetBoardGeometry(pOwner, header_height, x, y, win_width, win_height);
    bool offscreen_visible{ offscreen };        //预加载的窗口是否真的显示在屏幕外（单显示器时）

    if (offscreen)
    {
        //预加载：窗口放到工作区右边外面，用户看不到，但它处于“可见”状态。
        //WebView2 只在可见窗口上创建合成器，隐藏窗口的第一次显示会白屏一会儿，
        //所以这里宁可让它可见地待在屏幕外。
        //例外：多显示器时“屏幕外”可能就是另一块屏幕，那就只能真的隐藏起来。
        if (::GetSystemMetrics(SM_CMONITORS) > 1)
        {
            offscreen_visible = false;
        }
        else
        {
            CRect work_area;
            ::SystemParametersInfo(SPI_GETWORKAREA, 0, &work_area, 0);
            x = work_area.right + theApp.DPI(40);
            y = work_area.top;
        }
    }

    LPCTSTR wnd_class{ AfxRegisterWndClass(CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS, ::LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr) };
    //不要设置 owner：有 owner 的窗口在所有者最小化/隐藏时会被系统连带隐藏，
    //最小化播放器时歌词板就跟着消失了。改成没有 owner 的独立顶层窗口，
    //由 UpdateLoop 里的检查负责在播放器退出时把它关掉。
    if (!pWnd->CreateEx(WS_EX_TOOLWINDOW, wnd_class, L"歌词板", WS_POPUP, x, y, win_width, win_height, nullptr, nullptr))
    {
        delete pWnd;
        return nullptr;
    }

    pWnd->m_header_height = header_height;
    pWnd->m_offscreen = offscreen;
    m_instance = pWnd;
    pWnd->m_topmost = s_topmost;        //沿用上一次的置顶设置
    pWnd->SetTopMost(s_topmost);
    //预加载时不激活窗口，免得抢走当前程序的焦点；多显示器下则完全不显示
    if (offscreen_visible)
        pWnd->ShowWindow(offscreen ? SW_SHOWNOACTIVATE : (activate ? SW_SHOW : SW_SHOWNOACTIVATE));
    pWnd->InitWebView();
    pWnd->SetTimer(1, 150, nullptr);
    if (!offscreen && activate)
    {
        pWnd->SetForegroundWindow();
        pWnd->SetFocus();
    }
    pWnd->Invalidate(FALSE);
    return pWnd;
}

void CLyricBoardWnd::ShowBoard(CWnd* pOwner, bool activate)
{
    if (!::IsWindow(m_hWnd))
        return;

    m_offscreen = false;

    int header_height{ theApp.DPI(LYRIC_BOARD_HEADER_HEIGHT) };
    int x{}, y{}, win_width{}, win_height{};
    GetBoardGeometry(pOwner, header_height, x, y, win_width, win_height);
    SetWindowPos(nullptr, x, y, win_width, win_height, SWP_NOZORDER | SWP_NOACTIVATE);

    if (m_controller != nullptr)
        m_controller->put_IsVisible(TRUE);

    ShowWindow(activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    //置顶要保留：不激活地显示之后仍然浮在其他程序上面
    SetTopMost(m_topmost);
    SetTimer(1, 150, nullptr);

    //强制重新推一次数据：预加载期间列表可能还是上一首歌的
    m_last_script.Empty();
    m_last_index = -2;
    m_song_path.clear();
    m_lyric_count = -1;
    m_seek_target = -1;
    PushData(true);
    PushFontScale();

    if (activate)
    {
        SetForegroundWindow();
        SetFocus();
    }
    Invalidate(FALSE);
}

void CLyricBoardWnd::HideBoard()
{
    if (!::IsWindow(m_hWnd))
        return;
    KillTimer(1);
    //暂停 WebView2 的渲染，隐藏期间不再占 CPU
    if (m_controller != nullptr)
        m_controller->put_IsVisible(FALSE);
    ShowWindow(SW_HIDE);
}

void CLyricBoardWnd::ShowOrClose(CWnd* pOwner)
{
    //已经有窗口了：显示中就是关闭（收起），否则直接显示出来
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
    {
        if (m_instance->IsWindowVisible() && !m_instance->m_offscreen)
            m_instance->HideBoard();
        else
            m_instance->ShowBoard(pOwner);
        return;
    }

    //没有预加载过（比如启动后很快就点了按钮）：现创建并显示
    CLyricBoardWnd* pWnd{ CreateBoard(pOwner, false) };
    if (pWnd != nullptr)
    {
        pWnd->ShowBoard(pOwner);
    }
}

void CLyricBoardWnd::OpenIfClosed(CWnd* pOwner, bool activate)
{
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
    {
        //已经显示出来了就什么都不做，不要再触发一次定位和刷新
        if (m_instance->IsWindowVisible() && !m_instance->m_offscreen)
            return;
        m_instance->ShowBoard(pOwner, activate);
        return;
    }

    CLyricBoardWnd* pWnd{ CreateBoard(pOwner, false, activate) };
    if (pWnd != nullptr)
        pWnd->ShowBoard(pOwner, activate);
}


void CLyricBoardWnd::InitWebView()
{
    //WebView2 需要 STA 线程的 COM 环境（主线程可能已经初始化过，重复调用不会出问题）
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    CString data_folder{ GetWebViewDataFolder() };
    ::SHCreateDirectoryEx(nullptr, data_folder, nullptr);
    std::wstring folder{ data_folder.GetString() };

    m_ctx = std::make_shared<CWebViewContext>();
    m_ctx->owner = this;
    std::shared_ptr<CWebViewContext> ctx{ m_ctx };

    HRESULT hr{ CreateCoreWebView2EnvironmentWithOptions(nullptr, folder.c_str(), nullptr,
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [ctx](HRESULT result, ICoreWebView2Environment* env) -> HRESULT
            {
                //窗口可能已经被销毁，此时 owner 指针不再有效
                if (!ctx->alive || ctx->owner == nullptr)
                    return S_OK;
                CLyricBoardWnd* self{ ctx->owner };
                if (!::IsWindow(self->GetSafeHwnd()))
                    return S_OK;
                if (FAILED(result) || env == nullptr)
                {
                    self->m_init_failed = true;
                    self->Invalidate(FALSE);
                    return S_OK;
                }
                env->CreateCoreWebView2Controller(self->GetSafeHwnd(),
                    Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [ctx](HRESULT result2, ICoreWebView2Controller* controller) -> HRESULT
                        {
                            if (!ctx->alive || ctx->owner == nullptr)
                                return S_OK;
                            CLyricBoardWnd* self2{ ctx->owner };
                            if (!::IsWindow(self2->GetSafeHwnd()))
                                return S_OK;
                            if (FAILED(result2) || controller == nullptr)
                            {
                                self2->m_init_failed = true;
                                self2->Invalidate(FALSE);
                                return S_OK;
                            }
                            self2->OnWebViewCreated(controller);
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get()) };

    if (FAILED(hr))
    {
        m_init_failed = true;
        Invalidate(FALSE);
    }
}

void CLyricBoardWnd::OnWebViewCreated(ICoreWebView2Controller* controller)
{
    m_controller = controller;
    m_controller->get_CoreWebView2(&m_webview);
    if (m_webview == nullptr)
    {
        m_init_failed = true;
        Invalidate(FALSE);
        return;
    }

    //页面默认背景色，避免加载过程中出现白闪
    Microsoft::WRL::ComPtr<ICoreWebView2Controller2> controller2;
    if (SUCCEEDED(m_controller.As(&controller2)) && controller2 != nullptr)
    {
        COREWEBVIEW2_COLOR color{};
        color.A = 255;
        COLORREF back{ GetBackColor() };
        color.R = GetRValue(back);
        color.G = GetGValue(back);
        color.B = GetBValue(back);
        controller2->put_DefaultBackgroundColor(color);
    }

    Microsoft::WRL::ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(m_webview->get_Settings(&settings)) && settings != nullptr)
    {
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_IsBuiltInErrorPageEnabled(FALSE);
    }

    //接收页面发来的消息（点击歌词跳转、关闭按钮等）
    m_webview->add_WebMessageReceived(
        Microsoft::WRL::Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this](ICoreWebView2* /*sender*/, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT
            {
                OnWebMessage(args);
                return S_OK;
            }).Get(), &m_msg_token);

    //把页面所在的文件夹映射成一个虚拟域名，这样可以用 https 协议加载本地文件
    CString html_folder{ GetHtmlFolder() };
    CString url;
    Microsoft::WRL::ComPtr<ICoreWebView2_3> webview3;
    if (SUCCEEDED(m_webview.As(&webview3)) && webview3 != nullptr &&
        SUCCEEDED(webview3->SetVirtualHostNameToFolderMapping(L"lyricboard.local", html_folder,
            COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW)))
    {
        url = L"https://lyricboard.local/lyric.html";
    }
    else
    {
        url = GetFileUrl(html_folder);
    }

    m_webview->Navigate(url);
    ResizeWebView();

    //多显示器下的预加载窗口是隐藏的，先把渲染停掉，真正打开时再恢复
    if (!IsWindowVisible() && m_controller != nullptr)
        m_controller->put_IsVisible(FALSE);
}

void CLyricBoardWnd::OnWebMessage(ICoreWebView2WebMessageReceivedEventArgs* args)
{
    LPWSTR raw{ nullptr };
    if (FAILED(args->get_WebMessageAsJson(&raw)) || raw == nullptr)
        return;
    CString message{ raw };
    ::CoTaskMemFree(raw);

    if (message.Find(L"\"ready\"") >= 0)
    {
        //页面已就绪，把歌词和记住的字号推过去
        m_webview_ready = true;
        m_last_script.Empty();
        m_last_index = -2;
        PushData(true);
        PushFontScale();
        return;
    }

    if (message.Find(L"\"font_scale\"") >= 0)
    {
        //{"type":"font_scale","scale":1.2}：Ctrl+滚轮调了字号，记下来（退出时写进配置文件）
        int pos{ message.Find(L"\"scale\":") };
        if (pos >= 0)
        {
            double scale{ ::_wtof(message.Mid(pos + 8)) };
            if (scale > 0.0)
            {
                int percent{ static_cast<int>(scale * 100.0 + 0.5) };
                if (percent < 70) percent = 70;
                if (percent > 260) percent = 260;
                s_font_scale_percent = percent;
            }
        }
        return;
    }

    if (message.Find(L"\"seek\"") >= 0)
    {
        //{"type":"seek","index":3,"ms":7020}
        int pos{ message.Find(L"\"ms\":") };
        if (pos >= 0)
        {
            int ms{ ::_wtoi(message.Mid(pos + 5)) };
            if (ms >= 0)
                SeekTo(ms);
        }
        return;
    }

    if (message.Find(L"\"close\"") >= 0)
    {
        //从 WebView2 的回调里直接销毁窗口不安全，改为投递关闭消息
        PostMessage(WM_CLOSE);
    }
}

void CLyricBoardWnd::ResizeWebView()
{
    if (m_controller == nullptr || !::IsWindow(m_hWnd))
        return;
    CRect client;
    GetClientRect(&client);
    //左右和底部给窗口自己留出一条细边：WebView2 是子窗口，会盖住父窗口的那几像素，
    //留出来之后鼠标贴在边缘时才能命中父窗口去做拖动缩放
    int border{ theApp.DPI(5) };
    RECT bounds{};
    bounds.left = border;
    bounds.top = m_header_height;
    bounds.right = (client.right - border > bounds.left) ? (client.right - border) : client.right;
    bounds.bottom = (client.bottom - border > bounds.top) ? (client.bottom - border) : client.bottom;
    m_controller->put_Bounds(bounds);
}

void CLyricBoardWnd::RunScript(const CString& js)
{
    if (m_webview != nullptr && m_webview_ready)
        m_webview->ExecuteScript(js, nullptr);
}

bool CLyricBoardWnd::IsSongChanged()
{
    wstring path{ CPlayer::GetInstance().GetSafeCurrentSongInfo().file_path };
    int count{ CPlayer::GetInstance().m_Lyrics.GetLyricCount() };
    if (path != m_song_path || count != m_lyric_count)
    {
        m_song_path = path;
        m_lyric_count = count;
        return true;
    }
    return false;
}

int CLyricBoardWnd::GetPlayPosition()
{
    int position{ CPlayer::GetInstance().GetCurrentPosition() };
    if (m_seek_target < 0)
        return position;
    //跳转后的一小段时间内播放核心报告的位置可能还停留在跳转前，用“跳转目标+流逝时间”修正显示
    ULONGLONG elapsed{ GetTickCount64() - m_seek_time };
    if (elapsed > 1500)
    {
        m_seek_target = -1;
        return position;
    }
    int expect{ m_seek_target };
    if (CPlayer::GetInstance().IsPlaying())
        expect += static_cast<int>(elapsed);
    if (abs(position - expect) > 250)
        return expect;
    m_seek_target = -1;
    return position;
}

int CLyricBoardWnd::GetCurrentLyricIndex()
{
    CPlayTime time{ GetPlayPosition() };
    return CPlayer::GetInstance().m_Lyrics.GetLyricIndex(time);
}

CString CLyricBoardWnd::BuildDataScript()
{
    CLyrics& lyrics{ CPlayer::GetInstance().m_Lyrics };
    int count{ lyrics.GetLyricCount() };

    CString lines;
    for (int i{}; i < count; i++)
    {
        const CLyrics::Lyric lyric{ lyrics.GetLyric(i) };
        if (i > 0)
            lines += L',';
        lines += L"{\"t\":\"";
        lines += JsonEscape(FormatLrcTime(lyric.time_start).GetString());
        lines += L"\",\"s\":\"";
        lines += JsonEscape(lyric.text);
        lines += L"\"";
        if (!lyric.translate.empty())
        {
            lines += L",\"tr\":\"";
            lines += JsonEscape(lyric.translate);
            lines += L"\"";
        }
        CString ms_text;
        ms_text.Format(L",\"ms\":%d", lyric.time_start);
        lines += ms_text;
        lines += L"}";
    }

    int current{ GetCurrentLyricIndex() };
    CString title{ JsonEscape(CPlayer::GetInstance().GetSafeCurrentSongInfo().GetTitle()).GetString() };

    CString script;
    script.Format(L"window.mp2.setData({\"cur\":%d,\"title\":\"%s\",\"lines\":[", current, title.GetString());
    script += lines;
    script += L"]});";
    return script;
}

void CLyricBoardWnd::PushData(bool force)
{
    if (m_webview == nullptr || !m_webview_ready)
        return;
    CString script{ BuildDataScript() };
    if (!force && script == m_last_script)
        return;
    m_last_script = script;
    m_webview->ExecuteScript(script, nullptr);
}

void CLyricBoardWnd::PushCurrentIndex(int index)
{
    CString script;
    script.Format(L"window.mp2.setCurrent(%d);", index);
    RunScript(script);
}

void CLyricBoardWnd::PushFontScale()
{
    //用百分比传送：页面里再除以 100，避免小数点受区域设置影响
    CString script;
    script.Format(L"window.mp2&&window.mp2.setFontScale(%d/100);", s_font_scale_percent);
    RunScript(script);
}

void CLyricBoardWnd::SeekTo(int ms)
{
    CPlayer::GetInstance().SeekTo(ms);
    m_seek_target = ms;
    m_seek_time = GetTickCount64();
    //跳转后重新把这一句标记为当前行
    int index{ GetCurrentLyricIndex() };
    if (index != m_last_index)
    {
        m_last_index = index;
        PushCurrentIndex(index);
    }
}

void CLyricBoardWnd::UpdateLoop()
{
    //歌词板是没有 owner 的独立窗口，播放器退出时要自己关掉，否则会留下一个孤儿窗口
    if (theApp.m_pMainWnd == nullptr || !::IsWindow(theApp.m_pMainWnd->GetSafeHwnd()))
    {
        PostMessage(WM_CLOSE);
        return;
    }

    if (m_init_failed)
        return;

    //不置顶的时候，播放器被切到前台会把歌词板压到下面去，这里每轮检查一次把它拉回来
    EnsureAbovePlayer();

    //预加载阶段（窗口在屏幕外、还没真正打开）：只需要保证列表数据不落后于当前歌曲，
    //不用跟播放进度，省掉每 150ms 一次的计算
    if (m_offscreen)
    {
        if (IsSongChanged())
            PushData(true);
        return;
    }

    bool song_changed{ IsSongChanged() };
    if (song_changed)
    {
        m_seek_target = -1;
        PushData(true);
        return;
    }

    int index{ GetCurrentLyricIndex() };
    if (index != m_last_index)
    {
        m_last_index = index;
        PushCurrentIndex(index);
    }
}

CRect CLyricBoardWnd::GetCloseBtnRect() const
{
    CRect client;
    GetClientRect(&client);
    int btn_size{ theApp.DPI(36) };
    CRect rect;
    rect.right = client.right - theApp.DPI(10);
    rect.left = rect.right - btn_size;
    rect.top = (m_header_height - btn_size) / 2;
    rect.bottom = rect.top + btn_size;
    return rect;
}

CRect CLyricBoardWnd::GetPinBtnRect() const
{
    CRect close_rect{ GetCloseBtnRect() };
    int btn_size{ close_rect.Width() };
    CRect rect{ close_rect };
    rect.right = close_rect.left - theApp.DPI(2);
    rect.left = rect.right - btn_size;
    return rect;
}

CRect CLyricBoardWnd::GetResetSizeBtnRect() const
{
    CRect pin_rect{ GetPinBtnRect() };
    CRect rect{ pin_rect };
    rect.right = pin_rect.left - theApp.DPI(2);
    rect.left = rect.right - pin_rect.Width();
    return rect;
}

//把窗口大小恢复成默认的一屏六句（左上角位置不变，超出屏幕就夹回来）
void CLyricBoardWnd::ResetSizeToDefault()
{
    if (!::IsWindow(m_hWnd))
        return;

    CRect work_area;
    ::SystemParametersInfo(SPI_GETWORKAREA, 0, &work_area, 0);
    int width{ theApp.DPI(LYRIC_BOARD_WIDTH) };
    int height{ theApp.DPI(LYRIC_BOARD_CONTENT_HEIGHT) + m_header_height };

    CRect rect;
    GetWindowRect(&rect);
    int x{ rect.left }, y{ rect.top };
    if (x + width > work_area.right) x = work_area.right - width;
    if (y + height > work_area.bottom) y = work_area.bottom - height;
    if (x < work_area.left) x = work_area.left;
    if (y < work_area.top) y = work_area.top;

    //恢复默认大小后就不再记住之前拖动的大小了，下次打开也是默认大小
    s_saved_width = 0;
    s_saved_height = 0;

    SetWindowPos(nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    Invalidate(FALSE);
}

void CLyricBoardWnd::SetTopMost(bool on)
{
    m_topmost = on;
    s_topmost = on;
    if (::IsWindow(m_hWnd))
    {
        ::SetWindowPos(m_hWnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    //取消置顶之后马上回到“比播放器高一层”的位置，否则会被播放器挡住
    if (!on)
        EnsureAbovePlayer();
}

void CLyricBoardWnd::DrawHeader(CDC& dc)
{
    CRect client;
    GetClientRect(&client);

    //白色工具栏 + 底部 1px 分隔线（对应原站的 q-header--bordered bg-white text-black）
    dc.FillSolidRect(CRect(0, 0, client.right, m_header_height), COLOR_BG);
    dc.FillSolidRect(0, m_header_height - 1, client.right, 1, COLOR_LINE);

    CRect close_rect{ GetCloseBtnRect() };
    CRect pin_rect{ GetPinBtnRect() };
    CRect reset_rect{ GetResetSizeBtnRect() };
    int pad{ theApp.DPI(16) };
    int box_height{ theApp.DPI(40) };

    CRect box_rect;
    box_rect.left = pad;
    box_rect.top = (m_header_height - box_height) / 2;
    box_rect.right = reset_rect.left - theApp.DPI(10);
    box_rect.bottom = box_rect.top + box_height;
    if (box_rect.right - box_rect.left < theApp.DPI(80))
        box_rect.right = box_rect.left + theApp.DPI(80);

    //左侧：描边圆角框（对应原版的 q-field--outlined 下拉框）
    HGDIOBJ old_brush{ ::SelectObject(dc.GetSafeHdc(), ::GetStockObject(NULL_BRUSH)) };
    CPen field_pen{ PS_SOLID, 1, COLOR_FIELD_BORDER };
    CPen* p_old_pen{ dc.SelectObject(&field_pen) };
    dc.RoundRect(box_rect, CPoint(theApp.DPI(4), theApp.DPI(4)));
    dc.SelectObject(p_old_pen);
    ::SelectObject(dc.GetSafeHdc(), old_brush);

    //框内文字：当前曲名（原版这里显示的是字幕文件名）
    CFont font;
    font.CreateFont(-theApp.DPI(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    CFont* p_old_font{ dc.SelectObject(&font) };
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(RGB(0, 0, 0));
    CString title{ CPlayer::GetInstance().GetSafeCurrentSongInfo().GetTitle().c_str() };
    if (title.IsEmpty())
        title = L"歌词";
    CRect text_rect{ box_rect };
    text_rect.DeflateRect(theApp.DPI(12), 0);
    text_rect.right -= theApp.DPI(14);
    dc.DrawText(title, text_rect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    dc.SelectObject(p_old_font);

    //框右侧的下拉三角（原版的 arrow_drop_down 图标）
    CBrush caret_brush{ COLOR_ICON };
    CPen caret_pen{ PS_SOLID, 1, COLOR_ICON };
    CBrush* p_old_brush{ dc.SelectObject(&caret_brush) };
    p_old_pen = dc.SelectObject(&caret_pen);
    int caret_x{ box_rect.right - theApp.DPI(14) };
    int caret_y{ box_rect.CenterPoint().y };
    int caret_half{ theApp.DPI(4) };
    CPoint caret[3]{ CPoint(caret_x - caret_half, caret_y - caret_half / 2),
                     CPoint(caret_x + caret_half, caret_y - caret_half / 2),
                     CPoint(caret_x, caret_y + caret_half) };
    dc.Polygon(caret, 3);
    dc.SelectObject(p_old_brush);
    dc.SelectObject(p_old_pen);

    //置顶按钮（浮在其他程序上面）：圆形悬停底 + 置顶图标，开启时用主题紫
    if (m_pin_hover)
    {
        CBrush hover_brush{ COLOR_ICON_HOVER_BG };
        CPen hover_pen{ PS_SOLID, 1, COLOR_ICON_HOVER_BG };
        CBrush* p_old_pin_brush{ dc.SelectObject(&hover_brush) };
        CPen* p_old_pin_pen{ dc.SelectObject(&hover_pen) };
        dc.Ellipse(pin_rect);
        dc.SelectObject(p_old_pin_brush);
        dc.SelectObject(p_old_pin_pen);
    }

    {
        COLORREF pin_color{ m_topmost ? RGB(156, 39, 176) : COLOR_ICON };
        int u{ theApp.DPI(1) };
        CPoint pin_center{ pin_rect.CenterPoint() };

        //顶部的横条
        dc.FillSolidRect(CRect(pin_center.x - 6 * u, pin_center.y - 9 * u,
            pin_center.x + 6 * u, pin_center.y - 7 * u), pin_color);
        //向上的箭头
        CPoint arrow[3]{ CPoint(pin_center.x - 5 * u, pin_center.y - 2 * u),
                         CPoint(pin_center.x + 5 * u, pin_center.y - 2 * u),
                         CPoint(pin_center.x, pin_center.y - 7 * u) };
        CBrush arrow_brush{ pin_color };
        CPen arrow_pen{ PS_SOLID, 1, pin_color };
        CBrush* p_old_arrow_brush{ dc.SelectObject(&arrow_brush) };
        CPen* p_old_arrow_pen{ dc.SelectObject(&arrow_pen) };
        dc.Polygon(arrow, 3);
        dc.SelectObject(p_old_arrow_brush);
        dc.SelectObject(p_old_arrow_pen);
        //竖杆
        dc.FillSolidRect(CRect(pin_center.x - u, pin_center.y - 2 * u,
            pin_center.x + u, pin_center.y + 8 * u), pin_color);
    }

    //恢复默认大小按钮：两个叠在一起的方框（还原图标），悬停时出现圆形浅灰底
    if (m_reset_hover)
    {
        CBrush hover_brush{ COLOR_ICON_HOVER_BG };
        CPen hover_pen{ PS_SOLID, 1, COLOR_ICON_HOVER_BG };
        CBrush* p_old_reset_brush{ dc.SelectObject(&hover_brush) };
        CPen* p_old_reset_pen{ dc.SelectObject(&hover_pen) };
        dc.Ellipse(reset_rect);
        dc.SelectObject(p_old_reset_brush);
        dc.SelectObject(p_old_reset_pen);
    }
    {
        int u{ theApp.DPI(1) };
        CPoint c{ reset_rect.CenterPoint() };
        CPen icon_pen{ PS_SOLID, 1, COLOR_ICON };
        HGDIOBJ old_brush{ ::SelectObject(dc.GetSafeHdc(), ::GetStockObject(NULL_BRUSH)) };
        CPen* p_old_reset_pen{ dc.SelectObject(&icon_pen) };
        //后面的窗口
        dc.Rectangle(c.x - 9 * u, c.y - 9 * u, c.x + 2 * u, c.y + 2 * u);
        //前面的窗口：填白底，把后面窗口被压住的部分盖掉
        CBrush white_brush{ COLOR_BG };
        dc.SelectObject(&white_brush);
        dc.Rectangle(c.x - 3 * u, c.y - 3 * u, c.x + 8 * u, c.y + 8 * u);
        dc.SelectObject(p_old_reset_pen);
        ::SelectObject(dc.GetSafeHdc(), old_brush);
    }

    //右侧关闭按钮：圆形，悬停时出现浅灰底（对应原版 q-btn--round 的 q-focus-helper）
    if (m_close_hover)
    {
        CBrush hover_brush{ COLOR_ICON_HOVER_BG };
        CPen hover_pen{ PS_SOLID, 1, COLOR_ICON_HOVER_BG };
        p_old_brush = dc.SelectObject(&hover_brush);
        p_old_pen = dc.SelectObject(&hover_pen);
        dc.Ellipse(close_rect);
        dc.SelectObject(p_old_brush);
        dc.SelectObject(p_old_pen);
    }

    int pen_width{ theApp.DPI(2) };
    CPen icon_pen{ PS_SOLID, pen_width, COLOR_ICON };
    p_old_pen = dc.SelectObject(&icon_pen);
    CPoint center{ close_rect.CenterPoint() };
    int half{ theApp.DPI(7) };
    dc.MoveTo(center.x - half, center.y - half);
    dc.LineTo(center.x + half + 1, center.y + half + 1);
    dc.MoveTo(center.x + half, center.y - half);
    dc.LineTo(center.x - half - 1, center.y + half + 1);
    dc.SelectObject(p_old_pen);
}

void CLyricBoardWnd::DrawInitError(CDC& dc)
{
    CRect client;
    GetClientRect(&client);
    dc.FillSolidRect(client, GetBackColor());

    CFont font;
    font.CreateFont(-theApp.DPI(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"微软雅黑");
    CFont* p_old{ dc.SelectObject(&font) };
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(COLOR_TEXT_GRAY);

    CString text;
    text.Format(L"无法加载歌词板界面。\n\n请确认程序目录下存在 lyricboard 文件夹，\n并且系统已安装 WebView2 运行时。");
    CRect text_rect{ client };
    text_rect.DeflateRect(theApp.DPI(24), theApp.DPI(60));
    dc.DrawText(text, text_rect, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);

    dc.SelectObject(p_old);
}

BOOL CLyricBoardWnd::OnEraseBkgnd(CDC* pDC)
{
    CRect client;
    GetClientRect(&client);
    pDC->FillSolidRect(client, GetBackColor());
    return TRUE;
}

void CLyricBoardWnd::OnPaint()
{
    CPaintDC dc{ this };
    //边框区（留给拖动缩放的那几像素）刷成和页面一样的白色，看不出边界
    CRect client;
    GetClientRect(&client);
    dc.FillSolidRect(client, GetBackColor());
    DrawHeader(dc);
    if (m_init_failed)
        DrawInitError(dc);
}

void CLyricBoardWnd::OnSize(UINT nType, int cx, int cy)
{
    CWnd::OnSize(nType, cx, cy);
    ResizeWebView();
    Invalidate(FALSE);
}

void CLyricBoardWnd::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == 1)
        UpdateLoop();
    CWnd::OnTimer(nIDEvent);
}

void CLyricBoardWnd::OnLButtonUp(UINT nFlags, CPoint point)
{
    //恢复默认大小
    if (GetResetSizeBtnRect().PtInRect(point))
    {
        ResetSizeToDefault();
        return;
    }
    //切换是否浮在其他程序上面
    if (GetPinBtnRect().PtInRect(point))
    {
        SetTopMost(!m_topmost);
        InvalidateRect(GetPinBtnRect(), FALSE);
        return;
    }
    //点击标题栏右侧的关闭按钮
    if (GetCloseBtnRect().PtInRect(point))
    {
        CloseWindow();
        return;
    }
    CWnd::OnLButtonUp(nFlags, point);
}

void CLyricBoardWnd::OnMouseMove(UINT nFlags, CPoint point)
{
    if (!m_mouse_tracking)
    {
        TRACKMOUSEEVENT tme{};
        tme.cbSize = sizeof(TRACKMOUSEEVENT);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = m_hWnd;
        ::TrackMouseEvent(&tme);
        m_mouse_tracking = true;
    }

    CRect close_rect{ GetCloseBtnRect() };
    CRect pin_rect{ GetPinBtnRect() };
    CRect reset_rect{ GetResetSizeBtnRect() };

    bool hover{ close_rect.PtInRect(point) != FALSE };
    if (hover != m_close_hover)
    {
        m_close_hover = hover;
        InvalidateRect(CRect(close_rect.left - 2, close_rect.top - 2, close_rect.right + 2, close_rect.bottom + 2), FALSE);
    }

    bool pin_hover{ pin_rect.PtInRect(point) != FALSE };
    if (pin_hover != m_pin_hover)
    {
        m_pin_hover = pin_hover;
        InvalidateRect(CRect(pin_rect.left - 2, pin_rect.top - 2, pin_rect.right + 2, pin_rect.bottom + 2), FALSE);
    }

    bool reset_hover{ reset_rect.PtInRect(point) != FALSE };
    if (reset_hover != m_reset_hover)
    {
        m_reset_hover = reset_hover;
        InvalidateRect(CRect(reset_rect.left - 2, reset_rect.top - 2, reset_rect.right + 2, reset_rect.bottom + 2), FALSE);
    }
    CWnd::OnMouseMove(nFlags, point);
}

void CLyricBoardWnd::OnMouseLeave()
{
    m_mouse_tracking = false;
    if (m_close_hover || m_pin_hover || m_reset_hover)
    {
        m_close_hover = false;
        m_pin_hover = false;
        m_reset_hover = false;
        Invalidate(FALSE);
    }
    CWnd::OnMouseLeave();
}

LRESULT CLyricBoardWnd::OnNcHitTest(CPoint point)
{
    CRect window_rect;
    GetWindowRect(&window_rect);

    int border{ theApp.DPI(5) };
    bool left{ point.x >= window_rect.left && point.x < window_rect.left + border };
    bool right{ point.x <= window_rect.right && point.x > window_rect.right - border };
    bool top{ point.y >= window_rect.top && point.y < window_rect.top + border };
    bool bottom{ point.y <= window_rect.bottom && point.y > window_rect.bottom - border };

    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;

    //标题栏区域可以拖动窗口（按钮除外）
    if (point.y > window_rect.top && point.y < window_rect.top + m_header_height)
    {
        CPoint client_point{ point };
        ScreenToClient(&client_point);
        if (!GetCloseBtnRect().PtInRect(client_point) && !GetPinBtnRect().PtInRect(client_point)
            && !GetResetSizeBtnRect().PtInRect(client_point))
            return HTCAPTION;
    }

    return HTCLIENT;
}

void CLyricBoardWnd::OnGetMinMaxInfo(MINMAXINFO* lpMMI)
{
    lpMMI->ptMinTrackSize.x = theApp.DPI(300);
    lpMMI->ptMinTrackSize.y = theApp.DPI(240);
    CWnd::OnGetMinMaxInfo(lpMMI);
}

void CLyricBoardWnd::OnExitSizeMove()
{
    CWnd::OnExitSizeMove();

    //用户拖动边缘调整完大小：记住这次的大小，下次打开/下次启动继续用
    if (!::IsWindow(m_hWnd) || m_offscreen || !IsWindowVisible())
        return;

    CRect rect;
    GetWindowRect(&rect);
    int default_width{ theApp.DPI(LYRIC_BOARD_WIDTH) };
    int default_height{ theApp.DPI(LYRIC_BOARD_CONTENT_HEIGHT) + m_header_height };
    if (abs(rect.Width() - default_width) <= theApp.DPI(4) && abs(rect.Height() - default_height) <= theApp.DPI(4))
    {
        //和默认大小差不多：就别记了
        s_saved_width = 0;
        s_saved_height = 0;
    }
    else
    {
        s_saved_width = rect.Width();
        s_saved_height = rect.Height();
    }

    //尺寸变了画面要重排
    ResizeWebView();
    Invalidate(FALSE);
}

void CLyricBoardWnd::OnDestroy()
{
    m_closing = true;
    m_webview_ready = false;
    //标记上下文已失效，之后到达的 WebView2 回调不会再访问本对象
    if (m_ctx != nullptr)
        m_ctx->alive = false;
    KillTimer(1);

    if (m_webview != nullptr)
    {
        if (m_msg_token.value != 0)
            m_webview->remove_WebMessageReceived(m_msg_token);
        m_webview.Reset();
    }
    if (m_controller != nullptr)
    {
        m_controller->Close();
        m_controller.Reset();
    }

    if (m_instance == this)
        m_instance = nullptr;

    CWnd::OnDestroy();
}

void CLyricBoardWnd::PostNcDestroy()
{
    CWnd::PostNcDestroy();
    delete this;
}
