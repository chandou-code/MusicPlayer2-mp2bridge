#pragma once
#include <string>
#include <memory>
#include <atomic>
#include <wrl.h>
#include <WebView2.h>

//WebView2 异步初始化回调使用的上下文（窗口销毁后回调仍可能到达，用它判断对象是否还存在）
struct CWebViewContext
{
    std::atomic<bool> alive{ true };
    class CLyricBoardWnd* owner{ nullptr };
};

//歌词板窗口：用 WebView2 显示一个和网页版（asmr.one 的歌词查看器）一致的歌词列表
//页面文件放在程序目录的 lyricboard 文件夹中，样式沿用原站的 Quasar CSS
//点击某一句歌词跳转到该句播放，正在播放的一句高亮并自动居中跟随
class CLyricBoardWnd :
    public CWnd
{
public:
    CLyricBoardWnd();
    virtual ~CLyricBoardWnd();

    static void ShowOrClose(CWnd* pOwner);      //显示歌词板，如果已经显示则关闭
    //只打开、不关闭：已经显示就什么也不做。
    //activate 为 false 时不抢焦点（主窗口从最小化恢复时自动打开歌词板用，
    //这样播放器仍然是当前窗口，歌词板只是浮出来显示）
    static void OpenIfClosed(CWnd* pOwner, bool activate = false);
    static bool IsShowing();
    static void CloseWindow();
    static void DestroyBoard();                 //真正销毁窗口、释放 WebView2（程序退出时用）

    //预加载：提前把窗口和 WebView2 创建好放在屏幕外，这样点按钮时是瞬间出现而不是等初始化。
    //由主窗口在启动后延迟几秒调用，重复调用无副作用
    static void Preload();

    //歌词板是否浮在其他程序上面。默认不置顶，启动时从配置文件恢复用户上次的选择
    static void SetInitialTopMost(bool on);
    static bool IsTopMost();

    //用户拖动窗口边缘调整过的大小（物理像素，0 表示用默认大小）。启动时从配置文件恢复
    static void SetInitialSize(int width, int height);
    static CSize GetSavedSize();

    //歌词文字大小（Ctrl+滚轮调整），用百分比表示：100 = 原站的 14px
    static void SetInitialFontScale(int percent);
    static int GetFontScalePercent();

    //不置顶时，歌词板也不应该被播放器本身挡住。播放器窗口被激活/提到前面时会调用它，
    //把歌词板重新排到播放器上面（仍然在其他程序下面，不是强制置顶）
    static void EnsureAbovePlayer();

protected:
    afx_msg void OnPaint();
    afx_msg BOOL OnEraseBkgnd(CDC* pDC);
    afx_msg void OnSize(UINT nType, int cx, int cy);
    afx_msg void OnTimer(UINT_PTR nIDEvent);
    afx_msg void OnLButtonUp(UINT nFlags, CPoint point);
    afx_msg void OnMouseMove(UINT nFlags, CPoint point);
    afx_msg void OnMouseLeave();
    afx_msg LRESULT OnNcHitTest(CPoint point);
    afx_msg void OnGetMinMaxInfo(MINMAXINFO* lpMMI);
    afx_msg void OnExitSizeMove();
    afx_msg void OnDestroy();
    DECLARE_MESSAGE_MAP()

    virtual void PostNcDestroy();

private:
    //窗口与显示状态
    static CLyricBoardWnd* CreateBoard(CWnd* pOwner, bool offscreen, bool activate = true);   //创建窗口与WebView2，offscreen表示预加载放在屏幕外
    void ShowBoard(CWnd* pOwner, bool activate = true);     //把已经创建好的窗口显示出来（定位、置顶、开始刷新）
    void HideBoard();                       //隐藏窗口但保留WebView2实例，下次打开是瞬间的

    //WebView2
    void InitWebView();
    void OnWebViewCreated(ICoreWebView2Controller* controller);
    void OnWebMessage(ICoreWebView2WebMessageReceivedEventArgs* args);
    void ResizeWebView();
    void RunScript(const CString& js);

    //数据同步
    void UpdateLoop();
    void PushData(bool force);
    void PushCurrentIndex(int index);
    void PushFontScale();
    CString BuildDataScript();
    bool IsSongChanged();
    int GetPlayPosition();
    int GetCurrentLyricIndex();
    void SeekTo(int ms);

    //界面
    CRect GetCloseBtnRect() const;
    CRect GetPinBtnRect() const;
    CRect GetResetSizeBtnRect() const;
    void ResetSizeToDefault();              //把窗口大小恢复成默认的一屏六句
    void SetTopMost(bool on);
    void DrawHeader(CDC& dc);
    void DrawInitError(CDC& dc);

private:
    static CLyricBoardWnd* m_instance;

    Microsoft::WRL::ComPtr<ICoreWebView2Controller> m_controller;
    Microsoft::WRL::ComPtr<ICoreWebView2> m_webview;
    std::shared_ptr<CWebViewContext> m_ctx;
    EventRegistrationToken m_msg_token{};
    bool m_webview_ready{ false };          //页面已经加载完成并通知了宿主
    bool m_init_failed{ false };
    bool m_closing{ false };

    int m_header_height{};
    bool m_close_hover{ false };
    bool m_pin_hover{ false };
    bool m_reset_hover{ false };
    bool m_topmost{ true };                 //窗口是否浮在其他程序上面
    bool m_offscreen{ false };              //预加载状态：窗口已经建好但放在屏幕外，还没真正打开过
    bool m_mouse_tracking{ false };

    CString m_last_script;                  //上一次推送的数据，用于判断歌词是否变化
    int m_last_index{ -2 };
    int m_seek_target{ -1 };                //点击跳转的目标位置，用于修正跳转后的显示
    ULONGLONG m_seek_time{};
    std::wstring m_song_path;
    int m_lyric_count{ -1 };
};
