#pragma once

//定时停止播放的设置面板：从标题栏的定时按钮下方弹出。
//面板上可以一键选择“N 分钟后停止”，也可以把“到指定时刻停止”的时刻微调后开始。
class CSleepTimerWnd :
    public CWnd
{
public:
    CSleepTimerWnd();
    virtual ~CSleepTimerWnd();

    //anchor_rect 是标题栏按钮在主窗口客户区中的矩形，面板会贴在它下方
    static void ShowPanel(CWnd* pOwner, const CRect& anchor_rect);
    static void HidePanel();
    static void DestroyPanel();
    static bool IsPanelShowing();

protected:
    afx_msg void OnPaint();
    afx_msg BOOL OnEraseBkgnd(CDC* pDC);
    afx_msg void OnLButtonUp(UINT nFlags, CPoint point);
    afx_msg void OnMouseMove(UINT nFlags, CPoint point);
    afx_msg void OnMouseLeave();
    afx_msg void OnTimer(UINT_PTR nIDEvent);
    afx_msg void OnActivate(UINT nState, CWnd* pWndOther, BOOL bMinimized);
    afx_msg void OnKeyDown(UINT nChar, UINT nRepCnt, UINT nFlags);
    afx_msg void OnDestroy();
    DECLARE_MESSAGE_MAP()

    virtual void PostNcDestroy();

private:
    enum Item
    {
        I_NONE,
        I_MIN_15, I_MIN_30, I_MIN_45, I_MIN_60, I_MIN_90,
        I_HOUR_MINUS, I_HOUR_PLUS, I_START, I_CANCEL, I_CLOSE
    };

    //面板上各个元素的位置（随 DPI 缩放）
    struct Layout
    {
        CRect title;
        CRect status;
        CRect label_duration;
        CRect chips[5];
        CRect label_time;
        CRect hour_minus;
        CRect hour_plus;
        CRect time_text;
        CRect start;
        CRect cancel;
        CRect close;
    };

    static CSleepTimerWnd* CreatePanel();
    Layout GetLayout() const;
    Item HitTest(CPoint point);
    Item GetHoverItem(CPoint point);
    void DrawPanel(CDC& dc);
    void UpdateTargetTime(int delta_minutes);   //微调到指定时刻（跨天回绕）
    void NotifyOwner();                         //让主界面重新绘制标题栏按钮的状态

private:
    static CSleepTimerWnd* m_instance;

    int m_target_hour{};
    int m_target_minute{};
    int m_last_minutes{ -1 };       //上一次点的时长，用来高亮
    Item m_hover{ I_NONE };
    bool m_mouse_tracking{};
    bool m_closing{ false };
};
