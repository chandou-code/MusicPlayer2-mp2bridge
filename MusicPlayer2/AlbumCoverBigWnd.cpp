#include "stdafx.h"
#include "MusicPlayer2.h"
#include "AlbumCoverBigWnd.h"
#include "Player.h"
#include "DrawCommon.h"

CAlbumCoverBigWnd* CAlbumCoverBigWnd::m_instance{ nullptr };

BEGIN_MESSAGE_MAP(CAlbumCoverBigWnd, CWnd)
    ON_WM_PAINT()
    ON_WM_ERASEBKGND()
    ON_WM_LBUTTONDOWN()
    ON_WM_RBUTTONDOWN()
    ON_WM_DESTROY()
END_MESSAGE_MAP()

CAlbumCoverBigWnd::CAlbumCoverBigWnd()
{
}

CAlbumCoverBigWnd::~CAlbumCoverBigWnd()
{
}

bool CAlbumCoverBigWnd::IsShowing()
{
    return m_instance != nullptr && m_instance->GetSafeHwnd() != nullptr;
}

void CAlbumCoverBigWnd::CloseWindow()
{
    if (IsShowing())
        m_instance->DestroyWindow();
}

void CAlbumCoverBigWnd::ShowOrClose(CWnd* pOwner)
{
    //已经显示了就先关闭（再次点击缩略图相当于收起大图）
    if (IsShowing())
    {
        CloseWindow();
        return;
    }

    if (!CPlayer::GetInstance().AlbumCoverExist())
        return;

    CAlbumCoverBigWnd* pWnd{ new CAlbumCoverBigWnd };
    if (!pWnd->LoadCoverImage())
    {
        delete pWnd;
        return;
    }

    CImage* pImage{ pWnd->GetDisplayImage() };
    if (pImage == nullptr || pImage->IsNull() || pImage->GetWidth() <= 0 || pImage->GetHeight() <= 0)
    {
        delete pWnd;
        return;
    }

    int hint_height{ theApp.DPI(34) };      //底部提示条高度
    int img_width{ pImage->GetWidth() };
    int img_height{ pImage->GetHeight() };

    //计算可用的最大尺寸（不超过屏幕工作区的85%），并且不把图片放大到超过它原本的尺寸
    CRect work_area;
    ::SystemParametersInfo(SPI_GETWORKAREA, 0, &work_area, 0);
    int max_width{ work_area.Width() * 85 / 100 };
    int max_height{ work_area.Height() * 85 / 100 - hint_height };
    if (max_width <= 0) max_width = work_area.Width();
    if (max_height <= 0) max_height = work_area.Height() - hint_height;

    int show_width{ img_width };
    int show_height{ img_height };
    if (img_width > max_width || img_height > max_height)
    {
        double scale_x{ static_cast<double>(max_width) / img_width };
        double scale_y{ static_cast<double>(max_height) / img_height };
        double scale{ min(scale_x, scale_y) };
        show_width = max(1, static_cast<int>(img_width * scale));
        show_height = max(1, static_cast<int>(img_height * scale));
    }

    int win_width{ show_width };
    int win_height{ show_height + hint_height };

    //让窗口居中显示在所属窗口上
    int x{}, y{};
    if (pOwner != nullptr && ::IsWindow(pOwner->GetSafeHwnd()) && pOwner->IsWindowVisible())
    {
        CRect owner_rect;
        pOwner->GetWindowRect(&owner_rect);
        x = owner_rect.left + (owner_rect.Width() - win_width) / 2;
        y = owner_rect.top + (owner_rect.Height() - win_height) / 2;
    }
    else
    {
        x = work_area.left + (work_area.Width() - win_width) / 2;
        y = work_area.top + (work_area.Height() - win_height) / 2;
    }
    //保证窗口不会超出屏幕工作区
    if (x < work_area.left) x = work_area.left;
    if (y < work_area.top) y = work_area.top;
    if (x + win_width > work_area.right) x = work_area.right - win_width;
    if (y + win_height > work_area.bottom) y = work_area.bottom - win_height;

    pWnd->m_show_width = show_width;
    pWnd->m_show_height = show_height;
    pWnd->m_hint_height = hint_height;

    LPCTSTR wnd_class{ AfxRegisterWndClass(CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS, ::LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr) };
    HWND hwnd_owner{ pOwner != nullptr ? pOwner->GetSafeHwnd() : nullptr };
    if (!pWnd->CreateEx(WS_EX_TOOLWINDOW, wnd_class, L"", WS_POPUP, x, y, win_width, win_height, hwnd_owner, nullptr))
    {
        delete pWnd;
        return;
    }

    m_instance = pWnd;
    pWnd->ShowWindow(SW_SHOW);
    pWnd->SetForegroundWindow();
    pWnd->SetFocus();
    pWnd->Invalidate();
}

bool CAlbumCoverBigWnd::LoadCoverImage()
{
    m_loaded = false;
    m_p_cover = nullptr;

    //优先从封面文件加载，这样可以按原始分辨率显示（播放器里已经加载的封面可能是缩小过的）
    wstring cover_path{ CPlayer::GetInstance().GetAlbumCoverPath() };
    if (!cover_path.empty() && CCommon::FileExist(cover_path))
    {
        m_image.Load(cover_path.c_str());
        m_loaded = !m_image.IsNull();
    }

    //无法从文件加载时，直接使用播放器中的封面图片
    if (!m_loaded)
    {
        CImage& cover{ CPlayer::GetInstance().GetAlbumCover() };
        if (!cover.IsNull())
            m_p_cover = &cover;
    }

    return GetDisplayImage() != nullptr;
}

CImage* CAlbumCoverBigWnd::GetDisplayImage()
{
    if (m_loaded && !m_image.IsNull())
        return &m_image;
    if (m_p_cover != nullptr && !m_p_cover->IsNull())
        return m_p_cover;
    return nullptr;
}

void CAlbumCoverBigWnd::OnPaint()
{
    CPaintDC dc(this);
    CRect client_rect;
    GetClientRect(&client_rect);
    dc.FillSolidRect(client_rect, RGB(26, 26, 26));

    //绘制封面图片
    CImage* pImage{ GetDisplayImage() };
    if (pImage != nullptr)
    {
        CRect img_rect{ 0, 0, m_show_width, m_show_height };
        CDrawCommon draw;
        draw.Create(&dc);
        draw.DrawImage(*pImage, img_rect.TopLeft(), img_rect.Size(), CDrawCommon::StretchMode::FIT);
    }

    //绘制底部的提示文字
    if (m_hint_height > 0)
    {
        CRect hint_rect{ 0, client_rect.bottom - m_hint_height, client_rect.right, client_rect.bottom };
        dc.FillSolidRect(hint_rect, RGB(18, 18, 18));
        CFont font;
        font.CreateFont(-theApp.DPI(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"微软雅黑");
        CFont* p_old_font{ dc.SelectObject(&font) };
        dc.SetBkMode(TRANSPARENT);
        dc.SetTextColor(RGB(158, 158, 158));
        dc.DrawText(L"点击任意位置或按 Esc 关闭", hint_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        dc.SelectObject(p_old_font);
    }
}

BOOL CAlbumCoverBigWnd::OnEraseBkgnd(CDC* pDC)
{
    return TRUE;        //背景在OnPaint中绘制，避免闪烁
}

void CAlbumCoverBigWnd::OnLButtonDown(UINT nFlags, CPoint point)
{
    CloseWindow();
    CWnd::OnLButtonDown(nFlags, point);
}

void CAlbumCoverBigWnd::OnRButtonDown(UINT nFlags, CPoint point)
{
    CloseWindow();
    CWnd::OnRButtonDown(nFlags, point);
}

void CAlbumCoverBigWnd::OnDestroy()
{
    m_instance = nullptr;
    CWnd::OnDestroy();
}

BOOL CAlbumCoverBigWnd::PreTranslateMessage(MSG* pMsg)
{
    //按Esc或空格关闭大图
    if (pMsg->message == WM_KEYDOWN || pMsg->message == WM_SYSKEYDOWN)
    {
        if (pMsg->wParam == VK_ESCAPE || pMsg->wParam == VK_SPACE || pMsg->wParam == VK_RETURN)
        {
            CloseWindow();
            return TRUE;
        }
    }
    return CWnd::PreTranslateMessage(pMsg);
}

void CAlbumCoverBigWnd::PostNcDestroy()
{
    CWnd::PostNcDestroy();
    delete this;
}
