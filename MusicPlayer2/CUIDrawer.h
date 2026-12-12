#pragma once
#include "DrawCommon.h"
#include "CPlayerUIHelper.h"

class CUIDrawer :
    public CDrawCommon
{
public:
    enum SpectrumCol        //绘制频谱分析的柱形数量
    {
        SC_64,
        SC_32,
        SC_16,
        SC_8
    };

public:
    CUIDrawer(UIColors& colors);
    ~CUIDrawer();

    // 设置歌词&翻译字体
    void SetLyricFont(CFont* lyric_font, CFont* lyric_tr_font);

    void DrawLryicCommon(CRect rect, Alignment align = Alignment::AUTO, bool show_song_info = false);

    int GetLyricTextHeight() const;
    int GetLyricStampHeight() const;				//时间戳小字的高度（歌词板样式用）
    virtual void Create(CDC* pDC, CFont* pFont/* = nullptr */) override;
    bool IsDrawMultiLine(int height) const;			//根据一个高度判断是否绘制多行歌词
    void SetForCortanaLyric(bool for_cortana_lyric = true);

    // 歌词滚动查看：鼠标滚轮在歌词区域上下滚动，可以翻看全部歌词（上下都能翻）
    bool OnLyricMouseWheel(int delta);				//处理歌词区域的滚轮消息，delta为WM_MOUSEWHEEL的zDelta
    bool OnLyricClick(CPoint point);				//点击某一句歌词时跳转到该句开始的位置播放
    void ResetLyricScroll();						//回到跟随当前播放行的状态
    void CheckLyricScrollTimeout();					//长时间未滚动时自动回到跟随当前播放行的状态
    static bool HitTestLyricArea(CPoint point);		//鼠标是否位于歌词区域内（由实际绘制歌词的地方记录）
    static bool IsLyricWheelHandledRecently();		//刚刚（200毫秒内）是否由歌词区域处理过滚轮，用于阻止同一次滚轮同时调整音量
    static CRect GetLyricAreaRect();				//获取最近一次绘制歌词时的歌词区域（用于诊断日志）
    static void ClearLyricAreaRect();				//清空记录的歌词区域（本帧没有绘制歌词时不再响应歌词区域的鼠标操作）
    static bool IsLyricAreaScrollable();			//歌词区域当前是否支持滚动查看（多行显示且有歌词时）
    // 歌词悬停高亮：鼠标指向哪一句就高亮哪一句
    static bool UpdateLyricHover(CPoint point);		//更新鼠标指向的歌词行，返回true表示悬停的歌词行发生了变化（需要重绘）
    static bool ClearLyricHover();					//清除悬停高亮，返回true表示原来有高亮（需要重绘）

    // 调用绘制多行滚动歌词
    void DrawLyricTextMultiLine(CRect rect, Alignment align = Alignment::AUTO, bool show_song_info = false);
    // 调用以自适应绘制单双行歌词，需要提供静态变量flag以记忆双行切换状态
    void DrawLyricTextSingleLine(CRect rect, int& flag, bool double_line = true, Alignment align = Alignment::AUTO, bool show_song_info = false);

    //绘制频谱分析
    //rect：频谱的矩形区域
    //col：频谱的柱形的数量
    //draw_reflex：是否绘制倒影
    //fixed_width：每个柱形是否使用相同的宽度
    void DrawSpectrum(CRect rect, SpectrumCol col = SC_64, bool draw_reflex = false, bool low_freq_in_center = false, bool fixed_width = false, Alignment alignment = Alignment::LEFT);
    
    //绘制频谱分析
    //col_width：每一个柱形的宽度
    //gap_width：柱形间间隙的宽度
    //cols：频谱的柱形的数量，必须为2的n次方，且小于或等于SPECTRUM_COL
    //color：频谱分析的颜色
    //draw_reflex：是否绘制倒影
    //draw_peak: 是否绘制顶端
    //sprctrum_height: 设置频谱整体的高度，大于0有效，否则使用设置中的值theApp.m_app_setting_data.sprctrum_height
    void DrawSpectrum(CRect rect, int col_width, int gap_width, int cols, COLORREF color, bool draw_reflex = false, bool low_freq_in_center = false, Alignment alignment = Alignment::LEFT, bool draw_peak = true, int sprctrum_height = 0);

    int DPI(int pixel);

private:
    // 实际绘制双行歌词
    void DrawLyricDoubleLine(CRect rect, LPCTSTR lyric, LPCTSTR next_lyric, Alignment align, int progress, bool switch_flag, int fade_percent = 100);

private:
    UIColors& m_colors;
    CFont* m_lyric_font = nullptr;
    CFont* m_lyric_tr_font = nullptr;
    CFont m_lyric_bold_font;			//当前播放的那一句用加粗字体（歌词板样式）
    CFont m_lyric_stamp_font;			//每句上方的时间戳小字（歌词板样式）
    CFont* m_stamp_source_font{ nullptr };	//衍生字体是根据哪个歌词字体创建的，用于避免每帧重复创建
    bool m_for_cortana_lyric{ false };		//是否用于显示搜索框歌词

    //歌词拖动查看的滚动状态保存在CUIDrawer.cpp中（进程内共享），
    //因为界面中接收鼠标事件的对象和实际绘制歌词的对象可能不是同一个实例。
};

