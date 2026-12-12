#pragma once

// 专辑封面大图窗口
// 点击界面上的专辑封面缩略图时，弹出一个无边框窗口以原始分辨率（最大不超过屏幕工作区）显示封面大图
// 点击窗口任意位置、按 Esc 或空格即可关闭，再次点击缩略图也会关闭
class CAlbumCoverBigWnd : public CWnd
{
public:
    CAlbumCoverBigWnd();
    virtual ~CAlbumCoverBigWnd();

    // 显示当前播放歌曲的封面大图；如果已经显示了则关闭
    // pOwner：所属窗口，大图窗口会显示在它的中央并且保持在其上方
    static void ShowOrClose(CWnd* pOwner);
    static bool IsShowing();
    static void CloseWindow();

protected:
    // 加载当前歌曲的封面图片，返回false表示没有可显示的封面
    bool LoadCoverImage();
    // 获取要显示的图片（优先使用从封面文件加载的图片）
    CImage* GetDisplayImage();

protected:
    CImage m_image;                     // 从封面文件加载的图片
    CImage* m_p_cover{};                // 无法从文件加载时，直接使用播放器中已经加载好的封面
    bool m_loaded{ false };             // m_image 是否已成功加载
    int m_show_width{};                 // 图片显示区域的宽度
    int m_show_height{};                // 图片显示区域的高度
    int m_hint_height{};                // 底部提示条的高度

    static CAlbumCoverBigWnd* m_instance;

protected:
    DECLARE_MESSAGE_MAP()
    afx_msg void OnPaint();
    afx_msg BOOL OnEraseBkgnd(CDC* pDC);
    afx_msg void OnLButtonDown(UINT nFlags, CPoint point);
    afx_msg void OnRButtonDown(UINT nFlags, CPoint point);
    afx_msg void OnDestroy();
    virtual BOOL PreTranslateMessage(MSG* pMsg);
    virtual void PostNcDestroy();
};
