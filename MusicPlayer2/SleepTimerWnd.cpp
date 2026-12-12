#include "stdafx.h"
#include "MusicPlayer2.h"
#include "SleepTimerWnd.h"
#include "SleepTimer.h"
#include "CPlayerUIHelper.h"

CSleepTimerWnd* CSleepTimerWnd::m_instance{ nullptr };

//面板尺寸（未按 DPI 缩放时的值）
static const int PANEL_WIDTH{ 320 };
static const int PANEL_HEIGHT{ 222 };
static const int PANEL_PAD{ 14 };

//上一次面板被关掉的时间。用它实现“再点一下标题栏的定时按钮就把面板关上”：
//点击主窗口时面板先收到失活消息而关闭，紧接着按钮的点击事件又会要求打开面板，
//两次动作在很短的时间内连续发生，这里用这个时间戳把第二次打开挡掉
static ULONGLONG s_last_hide_tick{};

//面板里列出的“一键时长”
static const int QUICK_MINUTES[5]{ 15, 30, 45, 60, 90 };

BEGIN_MESSAGE_MAP(CSleepTimerWnd, CWnd)
    ON_WM_PAINT()
    ON_WM_ERASEBKGND()
    ON_WM_LBUTTONUP()
    ON_WM_MOUSEMOVE()
    ON_WM_MOUSELEAVE()
    ON_WM_TIMER()
    ON_WM_ACTIVATE()
    ON_WM_KEYDOWN()
    ON_WM_DESTROY()
END_MESSAGE_MAP()

//填充圆角矩形并描边
static void FillRoundRect(CDC& dc, const CRect& rect, COLORREF fill, COLORREF border, int radius)
{
    if (radius < 1)
        radius = 1;
    CBrush brush{ fill };
    CPen pen{ PS_SOLID, 1, border };
    CBrush* p_old_brush{ dc.SelectObject(&brush) };
    CPen* p_old_pen{ dc.SelectObject(&pen) };
    dc.RoundRect(rect, CPoint(radius * 2, radius * 2));
    dc.SelectObject(p_old_brush);
    dc.SelectObject(p_old_pen);
}

//用界面自带的字体系列创建粗体，保证和界面其他文字是同一套字体
static void CreateBoldFont(CFont& font, int font_size)
{
    LOGFONT log_font{};
    theApp.m_font_set.GetFontBySize(font_size).GetFont().GetLogFont(&log_font);
    log_font.lfWeight = FW_BOLD;
    font.CreateFontIndirect(&log_font);
}

static void DrawTextInRect(CDC& dc, CRect rect, const std::wstring& text, CFont& font, COLORREF color, UINT format)
{
    CFont* p_old_font{ dc.SelectObject(&font) };
    dc.SetBkMode(TRANSPARENT);
    dc.SetTextColor(color);
    dc.DrawText(text.c_str(), &rect, format | DT_NOPREFIX);
    dc.SelectObject(p_old_font);
}

CSleepTimerWnd::CSleepTimerWnd()
{
    SleepTimer::GetDefaultTargetTime(m_target_hour, m_target_minute);
    if (SleepTimer::IsActive() && SleepTimer::GetMode() == SleepTimer::Mode::AtTime)
        SleepTimer::GetTargetTime(m_target_hour, m_target_minute);
}

CSleepTimerWnd::~CSleepTimerWnd()
{
}

bool CSleepTimerWnd::IsPanelShowing()
{
    return m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()) && m_instance->IsWindowVisible();
}

CSleepTimerWnd* CSleepTimerWnd::CreatePanel()
{
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
        return m_instance;

    CSleepTimerWnd* pWnd{ new CSleepTimerWnd };
    LPCTSTR wnd_class{ AfxRegisterWndClass(CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS, ::LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr) };
    //和菜单一样是不带任务栏按钮的顶层小窗口
    if (!pWnd->CreateEx(WS_EX_TOOLWINDOW, wnd_class, L"定时停止播放", WS_POPUP,
        0, 0, theApp.DPI(PANEL_WIDTH), theApp.DPI(PANEL_HEIGHT), nullptr, nullptr))
    {
        delete pWnd;
        return nullptr;
    }
    m_instance = pWnd;
    return pWnd;
}

void CSleepTimerWnd::ShowPanel(CWnd* pOwner, const CRect& anchor_rect)
{
    //刚才被按钮自己“顶掉”的，这次点击视为关闭
    if (s_last_hide_tick != 0 && ::GetTickCount64() - s_last_hide_tick < 250)
        return;

    CSleepTimerWnd* pWnd{ CreatePanel() };
    if (pWnd == nullptr)
        return;

    //面板里的时刻每次打开都重新取一次：正在按“到指定时刻”定时的话就显示那个时刻，
    //否则沿用上次调过的时刻（第一次打开时是默认值）
    if (SleepTimer::IsActive() && SleepTimer::GetMode() == SleepTimer::Mode::AtTime)
        SleepTimer::GetTargetTime(pWnd->m_target_hour, pWnd->m_target_minute);

    int width{ theApp.DPI(PANEL_WIDTH) };
    int height{ theApp.DPI(PANEL_HEIGHT) };

    //定位：贴在按钮下方，右对齐；下方放不下就放到按钮上方
    CRect anchor_screen{ anchor_rect };
    if (pOwner != nullptr && ::IsWindow(pOwner->GetSafeHwnd()))
    {
        pOwner->ClientToScreen(&anchor_screen);
    }
    else
    {
        CPoint cursor;
        ::GetCursorPos(&cursor);
        anchor_screen = CRect(cursor.x, cursor.y, cursor.x + 1, cursor.y + 1);
    }

    CRect work_area;
    ::SystemParametersInfo(SPI_GETWORKAREA, 0, &work_area, 0);

    int x{ anchor_screen.right - width };
    int y{ anchor_screen.bottom + theApp.DPI(4) };
    if (y + height > work_area.bottom)
        y = anchor_screen.top - height - theApp.DPI(4);
    if (x < work_area.left) x = work_area.left;
    if (x + width > work_area.right) x = work_area.right - width;
    if (y < work_area.top) y = work_area.top;

    pWnd->SetWindowPos(nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    pWnd->m_hover = I_NONE;
    pWnd->ShowWindow(SW_SHOWNOACTIVATE);
    //像菜单一样：面板拿到焦点，点到别处时面板自动关闭
    pWnd->SetForegroundWindow();
    pWnd->SetFocus();
    pWnd->SetTimer(1, 1000, nullptr);
    pWnd->Invalidate(FALSE);
}

void CSleepTimerWnd::HidePanel()
{
    if (m_instance == nullptr || !::IsWindow(m_instance->GetSafeHwnd()))
        return;
    m_instance->KillTimer(1);
    m_instance->ShowWindow(SW_HIDE);
    s_last_hide_tick = ::GetTickCount64();
}

void CSleepTimerWnd::DestroyPanel()
{
    if (m_instance != nullptr && ::IsWindow(m_instance->GetSafeHwnd()))
        m_instance->DestroyWindow();
}

CSleepTimerWnd::Layout CSleepTimerWnd::GetLayout() const
{
    CRect client;
    GetClientRect(&client);
    int width{ client.Width() };
    int pad{ theApp.DPI(PANEL_PAD) };
    int gap{ theApp.DPI(6) };

    //各行的高度和位置
    const int y_title{ theApp.DPI(12) };
    const int h_title{ theApp.DPI(22) };
    const int y_status{ theApp.DPI(38) };
    const int h_status{ theApp.DPI(18) };
    const int y_label1{ theApp.DPI(62) };
    const int h_label{ theApp.DPI(16) };
    const int y_chip{ theApp.DPI(80) };
    const int h_chip{ theApp.DPI(30) };
    const int y_label2{ theApp.DPI(118) };
    const int y_step{ theApp.DPI(136) };
    const int h_step{ theApp.DPI(30) };
    const int y_cancel{ theApp.DPI(174) };
    const int h_cancel{ theApp.DPI(30) };

    Layout layout{};

    //标题和关闭按钮
    layout.close = CRect(width - pad - theApp.DPI(22), y_title, width - pad, y_title + h_title);
    layout.title = CRect(pad, y_title, layout.close.left - theApp.DPI(6), y_title + h_title);
    layout.status = CRect(pad, y_status, width - pad, y_status + h_status);
    layout.label_duration = CRect(pad, y_label1, width - pad, y_label1 + h_label);

    //时长按钮：一行 5 个
    int chip_width{ (width - pad * 2 - gap * 4) / 5 };
    for (int i{}; i < 5; i++)
    {
        int left{ pad + i * (chip_width + gap) };
        int right{ (i == 4) ? (width - pad) : (left + chip_width) };
        layout.chips[i] = CRect(left, y_chip, right, y_chip + h_chip);
    }

    //到指定时刻：[-] 23:00 [+]，右侧是“开始”按钮
    layout.label_time = CRect(pad, y_label2, width - pad, y_label2 + h_label);
    int btn_width{ theApp.DPI(30) };
    layout.hour_minus = CRect(pad, y_step, pad + btn_width, y_step + h_step);
    layout.time_text = CRect(layout.hour_minus.right + gap, y_step, layout.hour_minus.right + gap + theApp.DPI(78), y_step + h_step);
    layout.hour_plus = CRect(layout.time_text.right + gap, y_step, layout.time_text.right + gap + btn_width, y_step + h_step);
    int start_width{ theApp.DPI(68) };
    layout.start = CRect(width - pad - start_width, y_step, width - pad, y_step + h_step);

    layout.cancel = CRect(pad, y_cancel, width - pad, y_cancel + h_cancel);

    return layout;
}

CSleepTimerWnd::Item CSleepTimerWnd::HitTest(CPoint point)
{
    Layout layout{ GetLayout() };
    if (layout.close.PtInRect(point)) return I_CLOSE;
    for (int i{}; i < 5; i++)
    {
        if (layout.chips[i].PtInRect(point))
            return static_cast<Item>(static_cast<int>(I_MIN_15) + i);
    }
    if (layout.hour_minus.PtInRect(point)) return I_HOUR_MINUS;
    if (layout.hour_plus.PtInRect(point)) return I_HOUR_PLUS;
    if (layout.start.PtInRect(point)) return I_START;
    if (layout.cancel.PtInRect(point)) return I_CANCEL;
    return I_NONE;
}

CSleepTimerWnd::Item CSleepTimerWnd::GetHoverItem(CPoint point)
{
    //没启用定时时“取消定时”是灰的，不给悬停效果
    Item item{ HitTest(point) };
    if (item == I_CANCEL && !SleepTimer::IsActive())
        return I_NONE;
    return item;
}

void CSleepTimerWnd::DrawPanel(CDC& dc)
{
    CRect client;
    GetClientRect(&client);

    bool dark{ theApp.m_app_setting_data.dark_mode };
    UIColors colors{ CPlayerUIHelper::GetUIColors(dark, false) };
    COLORREF border_color{ dark ? RGB(78, 78, 78) : RGB(206, 206, 206) };
    COLORREF text_color{ colors.color_text };
    COLORREF sub_color{ dark ? RGB(150, 150, 150) : RGB(110, 110, 110) };
    COLORREF hover_color{ colors.color_button_hover };
    COLORREF checked_color{ colors.color_button_checked };
    COLORREF disable_color{ dark ? RGB(105, 105, 105) : RGB(175, 175, 175) };

    //背景 + 圆角边框
    dc.FillSolidRect(client, colors.color_back);
    CRect frame{ client };
    frame.right -= 1;
    frame.bottom -= 1;
    FillRoundRect(dc, frame, colors.color_back, border_color, theApp.DPI(6));

    Layout layout{ GetLayout() };

    CFont font_title;
    CFont font_normal;
    CFont font_small;
    CFont font_big;
    CreateBoldFont(font_title, 11);
    LOGFONT log_font{};
    theApp.m_font_set.GetFontBySize(10).GetFont().GetLogFont(&log_font);
    font_normal.CreateFontIndirect(&log_font);
    theApp.m_font_set.GetFontBySize(9).GetFont().GetLogFont(&log_font);
    font_small.CreateFontIndirect(&log_font);
    CreateBoldFont(font_big, 12);

    //标题
    DrawTextInRect(dc, layout.title, L"定时停止播放", font_title, text_color, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    //关闭按钮（叉）
    {
        if (m_hover == I_CLOSE)
            FillRoundRect(dc, layout.close, hover_color, hover_color, theApp.DPI(4));
        CPen pen{ PS_SOLID, theApp.DPI(1) > 1 ? theApp.DPI(1) : 1, sub_color };
        CPen* p_old_pen{ dc.SelectObject(&pen) };
        CPoint center{ layout.close.CenterPoint() };
        int half{ theApp.DPI(5) };
        dc.MoveTo(center.x - half, center.y - half);
        dc.LineTo(center.x + half + 1, center.y + half + 1);
        dc.MoveTo(center.x + half, center.y - half);
        dc.LineTo(center.x - half - 1, center.y + half + 1);
        dc.SelectObject(p_old_pen);
    }

    //当前状态
    {
        bool active{ SleepTimer::IsActive() };
        DrawTextInRect(dc, layout.status,
            active ? (L"当前：" + SleepTimer::GetStatusText()) : std::wstring(L"当前未启用"),
            font_normal, active ? text_color : sub_color, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    //“时长”标签
    DrawTextInRect(dc, layout.label_duration, L"时长", font_small, sub_color, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    //时长按钮
    for (int i{}; i < 5; i++)
    {
        Item item{ static_cast<Item>(static_cast<int>(I_MIN_15) + i) };
        bool hover{ m_hover == item };
        bool checked{ m_last_minutes == QUICK_MINUTES[i] };
        COLORREF fill{ checked ? checked_color : colors.color_back };
        if (hover)
            fill = hover_color;
        FillRoundRect(dc, layout.chips[i], fill, border_color, theApp.DPI(4));
        CString text;
        text.Format(L"%d 分钟", QUICK_MINUTES[i]);
        DrawTextInRect(dc, layout.chips[i], std::wstring(text), font_normal, text_color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    //“到指定时刻”标签
    DrawTextInRect(dc, layout.label_time, L"到指定时刻", font_small, sub_color, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    //[-] [+] 和时刻
    auto draw_step_button = [&](const CRect& rect, Item item, const wchar_t* text) {
        COLORREF fill{ m_hover == item ? hover_color : colors.color_back };
        FillRoundRect(dc, rect, fill, border_color, theApp.DPI(4));
        DrawTextInRect(dc, rect, text, font_normal, text_color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    draw_step_button(layout.hour_minus, I_HOUR_MINUS, L"－");
    draw_step_button(layout.hour_plus, I_HOUR_PLUS, L"＋");
    {
        CString text;
        text.Format(L"%02d:%02d", m_target_hour, m_target_minute);
        DrawTextInRect(dc, layout.time_text, std::wstring(text), font_big, text_color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    //“开始”按钮
    {
        COLORREF fill{ m_hover == I_START ? hover_color : colors.color_back };
        FillRoundRect(dc, layout.start, fill, border_color, theApp.DPI(4));
        DrawTextInRect(dc, layout.start, L"开始", font_normal, text_color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    //“取消定时”按钮
    {
        bool active{ SleepTimer::IsActive() };
        COLORREF fill{ (active && m_hover == I_CANCEL) ? hover_color : colors.color_back };
        FillRoundRect(dc, layout.cancel, fill, border_color, theApp.DPI(4));
        DrawTextInRect(dc, layout.cancel, L"取消定时", font_normal, active ? text_color : disable_color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

void CSleepTimerWnd::UpdateTargetTime(int delta_minutes)
{
    int total{ m_target_hour * 60 + m_target_minute + delta_minutes };
    total %= 24 * 60;
    if (total < 0)
        total += 24 * 60;
    m_target_hour = total / 60;
    m_target_minute = total % 60;
    Invalidate(FALSE);
}

void CSleepTimerWnd::NotifyOwner()
{
    //让主界面重绘标题栏按钮（定时启用时按钮显示为选中状态）
    if (theApp.m_pMainWnd != nullptr && ::IsWindow(theApp.m_pMainWnd->GetSafeHwnd()))
        ::SendMessage(theApp.m_pMainWnd->GetSafeHwnd(), WM_SET_UI_FORCE_FRESH_FLAG, 0, 0);
}

BOOL CSleepTimerWnd::OnEraseBkgnd(CDC* pDC)
{
    CRect client;
    GetClientRect(&client);
    pDC->FillSolidRect(client, CPlayerUIHelper::GetUIColors(theApp.m_app_setting_data.dark_mode, false).color_back);
    return TRUE;
}

void CSleepTimerWnd::OnPaint()
{
    CPaintDC dc{ this };
    DrawPanel(dc);
}

void CSleepTimerWnd::OnLButtonUp(UINT nFlags, CPoint point)
{
    Item item{ HitTest(point) };
    switch (item)
    {
    case I_MIN_15: case I_MIN_30: case I_MIN_45: case I_MIN_60: case I_MIN_90:
    {
        int index{ static_cast<int>(item) - static_cast<int>(I_MIN_15) };
        m_last_minutes = QUICK_MINUTES[index];
        SleepTimer::StartAfterMinutes(m_last_minutes);
        NotifyOwner();
        //面板不关：状态那一行会立刻变成“当前：剩余 xx”，用户能看到定时已经生效
        Invalidate(FALSE);
    }
    break;
    case I_HOUR_MINUS:
        UpdateTargetTime(-15);
        break;
    case I_HOUR_PLUS:
        UpdateTargetTime(15);
        break;
    case I_START:
        SleepTimer::StartAtTime(m_target_hour, m_target_minute);
        m_last_minutes = -1;
        NotifyOwner();
        Invalidate(FALSE);
        break;
    case I_CANCEL:
        if (SleepTimer::IsActive())
        {
            SleepTimer::Cancel();
            m_last_minutes = -1;
            NotifyOwner();
            Invalidate(FALSE);
        }
        break;
    case I_CLOSE:
        HidePanel();
        break;
    default:
        break;
    }
    CWnd::OnLButtonUp(nFlags, point);
}

void CSleepTimerWnd::OnMouseMove(UINT nFlags, CPoint point)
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

    Item hover{ GetHoverItem(point) };
    if (hover != m_hover)
    {
        m_hover = hover;
        Invalidate(FALSE);
    }
    CWnd::OnMouseMove(nFlags, point);
}

void CSleepTimerWnd::OnMouseLeave()
{
    m_mouse_tracking = false;
    if (m_hover != I_NONE)
    {
        m_hover = I_NONE;
        Invalidate(FALSE);
    }
    CWnd::OnMouseLeave();
}

void CSleepTimerWnd::OnTimer(UINT_PTR nIDEvent)
{
    //每秒刷新一次剩余时间
    if (nIDEvent == 1)
        Invalidate(FALSE);
    CWnd::OnTimer(nIDEvent);
}

void CSleepTimerWnd::OnActivate(UINT nState, CWnd* pWndOther, BOOL bMinimized)
{
    CWnd::OnActivate(nState, pWndOther, bMinimized);
    //点到别的地方了（和菜单一样），把面板收起来
    if (nState == WA_INACTIVE && !m_closing)
        HidePanel();
}

void CSleepTimerWnd::OnKeyDown(UINT nChar, UINT nRepCnt, UINT nFlags)
{
    if (nChar == VK_ESCAPE)
    {
        HidePanel();
        return;
    }
    CWnd::OnKeyDown(nChar, nRepCnt, nFlags);
}

void CSleepTimerWnd::OnDestroy()
{
    m_closing = true;
    KillTimer(1);
    if (m_instance == this)
        m_instance = nullptr;
    CWnd::OnDestroy();
}

void CSleepTimerWnd::PostNcDestroy()
{
    CWnd::PostNcDestroy();
    delete this;
}
