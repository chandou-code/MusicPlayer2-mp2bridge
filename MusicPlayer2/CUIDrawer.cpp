#include "stdafx.h"
#include "CUIDrawer.h"
#include "MusicPlayer2.h"
#include "Player.h"
#include <mutex>

CUIDrawer::CUIDrawer(UIColors& colors)
    : m_colors(colors)
{
}

//歌词板样式：多行歌词里每句上方显示一行时间戳小字，当前播放的一句加粗并铺一层淡色底
//（视觉上和歌词板、网页版歌词列表一致）。想回到原来的样子把这个改成 false 重新编译即可
static const bool LYRIC_BOARD_STYLE{ true };

//最近一次绘制歌词的区域（客户区坐标）以及是否为多行显示。
//由真正绘制歌词的CUIDrawer记录，供鼠标事件判断是否落在歌词区域上，
//这样不依赖于“正在处理鼠标消息的对象”和“正在绘制歌词的对象”是否为同一个实例。
static CRect g_lyric_area_rect;
static bool g_lyric_area_multi_line{ false };

//歌词滚轮查看的滚动状态（进程内共享，原因同上）
static int g_lyric_scroll_px{ 0 };				//歌词内容向上滚动的像素数（可以为负，负值表示向下滚动查看前面的歌词），0表示跟随当前播放行
static int g_lyric_min_scroll{ 0 };				//滚动位置的下限，绘制时计算
static int g_lyric_max_scroll{ 0 };				//滚动位置的上限，绘制时计算
static int g_lyric_wheel_acc{ 0 };				//滚轮增量累加值（触控板会发送较小的增量）
static int g_lyric_line_step_px{ 0 };			//滚动一格移动的像素数（一行歌词的高度），绘制时记录
static ULONGLONG g_lyric_wheel_time{ 0 };		//最后一次由歌词区域处理滚轮的时间，用于阻止同一次滚轮同时调整音量
static int g_lyric_scroll_anchor_index{ -2 };	//开始滚动时锚定的歌词行号，-2表示未锚定
static wstring g_lyric_scroll_song;				//滚动时歌词所属的歌曲，换歌后自动复位
static ULONGLONG g_lyric_scroll_time{ 0 };		//最后一次滚动的时间
//每句歌词在屏幕上的矩形，下标k对应歌词序号k-1（下标0为歌曲标题行），绘制时记录，用于点击歌词跳转
//绘制歌词在线程里进行，而鼠标消息在主线程处理，因此用互斥量保护对它的读写
static std::mutex g_lyric_line_mutex;
static vector<CRect> g_lyric_line_rects;
//鼠标当前指向的歌词行（下标同上），-2表示没有指向任何一句歌词
static int g_lyric_hover_line{ -2 };
static ULONGLONG g_lyric_hover_miss_time{ 0 };		//第一次没有命中任何歌词行的时间，用于延迟取消高亮
//点击歌词跳转后的位置修正：BASS跳转后的一小段时间内报告的位置可能还停留在跳转前，
//这段时间内用“跳转目标+已经过去的时间”作为显示位置，避免歌词先闪回跳转前的那一句
static int g_lyric_seek_target{ -1 };			//跳转的目标位置，-1表示没有正在生效的跳转
static ULONGLONG g_lyric_seek_time{ 0 };		//执行跳转的时间


//以下三个函数用于在互斥量保护下读写每句歌词的矩形
static void SetLyricLineRects(const vector<CRect>& rects)
{
    std::lock_guard<std::mutex> lock(g_lyric_line_mutex);
    g_lyric_line_rects = rects;
}

static void ClearLyricLineRects()
{
    std::lock_guard<std::mutex> lock(g_lyric_line_mutex);
    g_lyric_line_rects.clear();
}

static vector<CRect> GetLyricLineRects()
{
    std::lock_guard<std::mutex> lock(g_lyric_line_mutex);
    return g_lyric_line_rects;
}

CUIDrawer::~CUIDrawer()
{
}

void CUIDrawer::SetLyricFont(CFont* lyric_font, CFont* lyric_tr_font)
{
    m_lyric_font = lyric_font;
    m_lyric_tr_font = lyric_tr_font;

    //这个函数每帧都会被调用，字体没变时不要重复创建下面的衍生字体
    if (lyric_font == m_stamp_source_font && m_lyric_bold_font.GetSafeHandle() != nullptr)
        return;
    m_stamp_source_font = lyric_font;

    //歌词板样式要用的两个衍生字体：当前行的加粗版、每句上方时间戳的小号版。
    //都从歌词字体复制 LOGFONT 再改，这样字体设置变了以后会自动跟着变
    if (m_lyric_bold_font.GetSafeHandle() != nullptr)
        m_lyric_bold_font.DeleteObject();
    if (m_lyric_stamp_font.GetSafeHandle() != nullptr)
        m_lyric_stamp_font.DeleteObject();
    LOGFONT lf{};
    if (m_lyric_font != nullptr && m_lyric_font->GetLogFont(&lf))
    {
        LOGFONT lf_bold{ lf };
        lf_bold.lfWeight = FW_BOLD;
        m_lyric_bold_font.CreateFontIndirect(&lf_bold);

        LOGFONT lf_stamp{ lf };
        lf_stamp.lfHeight = static_cast<LONG>(lf.lfHeight * 72 / 100);   //小一号：时间戳用
        if (lf_stamp.lfHeight == 0)
            lf_stamp.lfHeight = -12;
        lf_stamp.lfWeight = FW_NORMAL;
        m_lyric_stamp_font.CreateFontIndirect(&lf_stamp);
    }
}

int CUIDrawer::GetLyricStampHeight() const
{
    if (m_lyric_stamp_font.GetSafeHandle() == nullptr || m_pDC == nullptr)
        return 0;
    CFont* pOldFont = m_pDC->SelectObject(const_cast<CFont*>(&m_lyric_stamp_font));
    int height = m_pDC->GetTextExtent(L"[0:00.00]").cy;
    m_pDC->SelectObject(pOldFont);
    return height;
}

//时间戳，格式和歌词板一致：[分:秒.百分秒]
static CString FormatLyricStamp(int ms)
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

void CUIDrawer::DrawLryicCommon(CRect rect, Alignment align, bool show_song_info)
{
    DrawAreaGuard guard(this, rect);
    static int flag{};
    bool multi_line{ IsDrawMultiLine(rect.Height()) };
    g_lyric_area_rect = rect;                       //记录歌词区域，供鼠标滚轮滚动歌词时做命中判断
    g_lyric_area_multi_line = multi_line;
    if (!multi_line)
    {
        ResetLyricScroll();     //单行/双行歌词不支持滚动查看
        ClearLyricLineRects();
        DrawLyricTextSingleLine(rect, flag, true, align, show_song_info);
    }
    else
        DrawLyricTextMultiLine(rect, align, show_song_info);
}

bool CUIDrawer::HitTestLyricArea(CPoint point)
{
    return !g_lyric_area_rect.IsRectEmpty() && g_lyric_area_rect.PtInRect(point) != FALSE;
}

void CUIDrawer::ClearLyricAreaRect()
{
    g_lyric_area_rect.SetRectEmpty();
    g_lyric_area_multi_line = false;
    ClearLyricLineRects();
}

bool CUIDrawer::IsLyricWheelHandledRecently()
{
    return g_lyric_wheel_time > 0 && GetTickCount64() - g_lyric_wheel_time < 200;
}

bool CUIDrawer::UpdateLyricHover(CPoint point)
{
    int hover{ -2 };        //默认没有指向任何一句歌词
    if (g_lyric_area_multi_line && !CPlayer::GetInstance().m_Lyrics.IsEmpty() && g_lyric_area_rect.PtInRect(point))
    {
        vector<CRect> line_rects{ GetLyricLineRects() };
        for (int k{}; k < static_cast<int>(line_rects.size()); k++)
        {
            if (point.y >= line_rects[k].top && point.y < line_rects[k].bottom)
            {
                //下标0是歌曲标题行，没有对应的歌词，不需要高亮
                if (k > 0) hover = k;
                break;
            }
        }
    }
    //命中失败时不立即取消高亮：
    //绘制线程每帧都会先清空歌词区域再重新绘制（例如DrawInfo开头清空g_lyric_area_rect），
    //如果鼠标恰好在两次绘制之间移动，会读到“本帧还没有歌词”的状态而误判为没有指向任何一句，
    //立即取消再恢复就会表现为高亮闪烁。因此要求连续一段时间（200毫秒）都没有命中才取消。
    if (hover == -2 && g_lyric_hover_line != -2)
    {
        ULONGLONG now{ GetTickCount64() };
        if (g_lyric_hover_miss_time == 0)
        {
            g_lyric_hover_miss_time = now;      //第一次没有命中，先保持高亮观察一段时间
            return false;
        }
        if (now - g_lyric_hover_miss_time < 200)
            return false;                       //还没有到取消的时间，继续保持高亮
    }
    g_lyric_hover_miss_time = 0;
    if (hover == g_lyric_hover_line)
        return false;
    g_lyric_hover_line = hover;
    return true;
}

bool CUIDrawer::ClearLyricHover()
{
    g_lyric_hover_miss_time = 0;
    if (g_lyric_hover_line == -2)
        return false;
    g_lyric_hover_line = -2;
    return true;
}

CRect CUIDrawer::GetLyricAreaRect()
{
    return g_lyric_area_rect;
}

bool CUIDrawer::IsLyricAreaScrollable()
{
    return g_lyric_area_multi_line && !CPlayer::GetInstance().m_Lyrics.IsEmpty();
}

//获取用于计算歌词位置的播放位置。
//播放核心在执行跳转后的一小段时间内返回的位置可能还停留在跳转前（会表现为先闪回上一句歌词），
//因此在跳转后的一小段时间内使用“跳转目标+已经过去的时间”作为显示位置，等播放核心跟上后再恢复正常。
static int GetLyricDisplayPosition()
{
    int position{ CPlayer::GetInstance().GetCurrentPosition() };
    if (g_lyric_seek_target < 0)
        return position;

    ULONGLONG elapsed{ GetTickCount64() - g_lyric_seek_time };
    if (elapsed > 1500)         //超过1.5秒还没跟上就不再修正，避免一直使用错误的位置
    {
        g_lyric_seek_target = -1;
        return position;
    }
    //暂停时播放位置不会推进，只使用跳转目标，不按流逝的时间累加
    int expect_position{ g_lyric_seek_target };
    if (CPlayer::GetInstance().IsPlaying())
        expect_position += static_cast<int>(elapsed);
    if (abs(position - expect_position) > 250)
        return expect_position;         //播放核心报告的位置和预期相差较大，说明还没有跟上跳转
    g_lyric_seek_target = -1;           //已经跟上跳转，恢复正常
    return position;
}

int CUIDrawer::GetLyricTextHeight() const
{
    //计算文本高度
    CFont* pOldFont = m_pDC->SelectObject(m_lyric_font);
    int height = m_pDC->GetTextExtent(L"文").cy;
    m_pDC->SelectObject(pOldFont);
    return height;  //根据当前的字体设置计算文本的高度
}

void CUIDrawer::Create(CDC* pDC, CFont* pFont)
{
    CDrawCommon::Create(pDC, pFont);
}

bool CUIDrawer::IsDrawMultiLine(int height) const
{
    return height >= static_cast<int>(GetLyricTextHeight() * 3.5);
}

void CUIDrawer::SetForCortanaLyric(bool for_cortana_lyric)
{
    m_for_cortana_lyric = for_cortana_lyric;
}

void CUIDrawer::DrawLyricTextMultiLine(CRect lyric_area, Alignment align, bool show_song_info)
{
    // AUTO时多行歌词居中显示
    if (align == Alignment::AUTO) align = Alignment::CENTER;

    int line_space{};
    if (m_for_cortana_lyric)
    {
        line_space = theApp.DPI(4);
    }
    else
    {
        line_space = theApp.m_lyric_setting_data.lyric_line_space;
        if (theApp.m_ui_data.full_screen)
            line_space = static_cast<int>(line_space * CONSTVAL::FULL_SCREEN_ZOOM_FACTOR);
    }

    //歌词板样式：每句歌词上方要留一行时间戳的位置
    int stamp_height{};
    if (LYRIC_BOARD_STYLE)
        stamp_height = GetLyricStampHeight() + DPI(1);

    int lyric_height = GetLyricTextHeight() + line_space + stamp_height;			//文本高度加上行间距
    int lyric_height2 = lyric_height * 2 + line_space;		//包含翻译的歌词高度

    //注意：这里不在绘制前清空每句歌词的矩形，而是在本帧确实没有绘制多行歌词时才清空。
    //鼠标线程会在两次绘制之间读取这些矩形（悬停高亮、点击跳转都依赖它），
    //如果每帧先清空再重新记录，两次绘制之间读到的就是空数据，会导致悬停高亮闪烁、点击偶尔失效。
    bool lyric_rects_valid{ false };

    CFont* pOldFont = SetFont(m_lyric_font);
    if (CPlayer::GetInstance().IsPlaylistEmpty())   //当前播放为空时在歌词区域显示播放提示
    {
        CFont* font = SetFont(&theApp.m_font_set.GetFontBySize(10).GetFont());
        wstring no_track_tip_str = theApp.m_str_table.LoadTextFormat(L"UI_LYRIC_NO_TRACKS_TIP", {
            theApp.m_accelerator_res.GetShortcutDescriptionById(ID_SHOW_PLAYLIST),
            theApp.m_accelerator_res.GetShortcutDescriptionById(ID_FILE_OPEN),
            theApp.m_accelerator_res.GetShortcutDescriptionById(ID_FILE_OPEN_FOLDER),
            theApp.m_accelerator_res.GetShortcutDescriptionById(ID_MEDIA_LIB)});
        DrawWindowText(lyric_area, no_track_tip_str.c_str(), m_colors.color_text_2, Alignment::LEFT, false, true);
        SetFont(font);
    }
    else if (CPlayerUIHelper::IsMidiLyric())
    {
        wstring current_lyric{ CPlayer::GetInstance().GetMidiLyric() };
        DrawWindowText(lyric_area, current_lyric.c_str(), m_colors.color_text, Alignment::CENTER, false, true);
    }
    else if (CPlayer::GetInstance().m_Lyrics.IsEmpty())
    {
        //没有歌词时显示歌曲信息
        if (theApp.m_lyric_setting_data.show_song_info_if_lyric_not_exist || show_song_info)
        {
            CString song_info_str;
            const SongInfo& cur_song{ CPlayer::GetInstance().GetSafeCurrentSongInfo() };
            std::wstring artist{ cur_song.album_artist };
            if (artist.empty())
                artist = cur_song.GetArtist();
            song_info_str.Format(_T("%s - %s\r\n%s"), artist.c_str(), cur_song.GetAlbum().c_str(), cur_song.GetTitle().c_str());
            DrawWindowText(lyric_area, song_info_str, m_colors.color_text, align, false, true);
        }
        //显示“当前歌曲没有歌词”
        else
        {
            static const wstring& no_lyric_info = theApp.m_str_table.LoadText(L"UI_LYRIC_NONE");
            DrawWindowText(lyric_area, no_lyric_info.c_str(), m_colors.color_text_2, Alignment::CENTER);
        }
    }
    else
    {
        //CRect arect{ lyric_area };		//一行歌词的矩形区域
        //arect.bottom = arect.top + lyric_height;
        //vector<CRect> rects(CPlayer::GetInstance().m_Lyrics.GetLyricCount() + 1, arect);
        //为每一句歌词创建一个矩形，保存在容器里
        vector<CRect> rects;
        int lyric_count = CPlayer::GetInstance().m_Lyrics.GetLyricCount() + 1;		//获取歌词数量（由于第一行歌词需要显示标题，所以这里要+1）
        for (int i{}; i < lyric_count; i++)
        {
            CRect arect{ lyric_area };
            if (!CPlayer::GetInstance().m_Lyrics.GetLyric(i - 1).translate.empty() && theApp.m_lyric_setting_data.show_translate)
                arect.bottom = arect.top + lyric_height2;
            else
                arect.bottom = arect.top + lyric_height;
            rects.push_back(arect);
        }
        int center_pos = (lyric_area.top + lyric_area.bottom) / 2;		//歌词区域的中心y坐标
        CPlayTime time{ GetLyricDisplayPosition() };		//当前播放时间
        int lyric_index = CPlayer::GetInstance().m_Lyrics.GetLyricIndex(time);		            // 当前歌词的序号
        int progress{ CPlayer::GetInstance().m_Lyrics.GetLyricProgress(time, false, false, [this](const wstring& str) { return GetTextExtent(str.c_str()).cx; }) };		// 当前歌词进度（范围为0~1000），多行歌词使用的进度不含进度符号
        int y_progress;			//当前歌词在y轴上的进度
        if (!CPlayer::GetInstance().m_Lyrics.GetLyric(lyric_index).translate.empty() && theApp.m_lyric_setting_data.show_translate)
            y_progress = progress * lyric_height2 / 1000;
        else
            y_progress = progress * lyric_height / 1000;
        //int start_pos = center_pos - y_progress - (lyric_index + 1)*lyric_height;		//第1句歌词的起始y坐标
        //计算第1句歌词的起始y坐标
        //由于当前歌词需要显示在歌词区域的中心位置，因此从中心位置开始，减去当前歌词在Y轴上的进度
        //再依次减去之前每一句歌词的高度，即得到了第一句歌词的起始位置
        //——滚动查看歌词——
        //换歌后自动回到跟随当前播放行的状态
        if (g_lyric_scroll_px != 0)
        {
            wstring cur_song_path{ CPlayer::GetInstance().GetSafeCurrentSongInfo().file_path };
            if (cur_song_path != g_lyric_scroll_song)
            {
                g_lyric_scroll_song = cur_song_path;
                ResetLyricScroll();
            }
        }
        //滚动查看时以开始滚动时的那一句歌词为基准定位，避免正在播放的歌词继续把画面顶上去
        int base_index{ lyric_index };
        int base_progress{ y_progress };
        if (g_lyric_scroll_px != 0 && g_lyric_scroll_anchor_index >= -1 && g_lyric_scroll_anchor_index < static_cast<int>(rects.size()) - 1)
        {
            base_index = g_lyric_scroll_anchor_index;
            base_progress = 0;
        }
        int start_pos;
        start_pos = center_pos - base_progress;
        for (int i{ base_index - 1 }; i >= -1; i--)
        {
            if (theApp.m_lyric_setting_data.show_translate && !CPlayer::GetInstance().m_Lyrics.GetLyric(i).translate.empty())
                start_pos -= lyric_height2;
            else
                start_pos -= lyric_height;
        }
        g_lyric_line_step_px = lyric_height;          //滚动一格移动一行歌词的高度
        //计算全部歌词内容的总高度，用于限制滚动的范围
        int content_height{ 0 };
        for (const CRect& rect_i : rects)
            content_height += rect_i.Height();
        //滚动的下限：向上滚动查看前面的歌词时，第一句歌词最多滚动到歌词区域的顶部
        //滚动的上限：向下滚动查看后面的歌词时，最后一句歌词最多滚动到歌词区域的底部
        //下限不会大于0、上限不会小于0，以保证0（跟随当前播放行）始终是合法的位置
        int min_scroll{ min(0, start_pos - lyric_area.top) };
        int max_scroll{ max(0, start_pos + content_height - lyric_area.bottom) };
        g_lyric_min_scroll = min_scroll;
        g_lyric_max_scroll = max_scroll;
        if (g_lyric_scroll_px < min_scroll) g_lyric_scroll_px = min_scroll;
        if (g_lyric_scroll_px > max_scroll) g_lyric_scroll_px = max_scroll;
        if (g_lyric_scroll_px == 0)
            g_lyric_scroll_anchor_index = -2;       //停在跟随当前播放行的位置时取消锚定
        //应用滚动偏移
        start_pos -= g_lyric_scroll_px;

        //依次绘制每一句歌词
        for (int i{ -1 }; i < static_cast<int>(rects.size()) - 1; i++)
        {
            //计算每一句歌词的位置
            if (i == -1)
                rects[i + 1].MoveToY(start_pos);
            else
                rects[i + 1].MoveToY(rects[i].bottom);
            //绘制歌词文本
            if (!(rects[i + 1] & lyric_area).IsRectEmpty())		//只有当一句歌词的矩形区域和歌词区域的矩形有交集时，才绘制歌词
            {
                const CLyrics::Lyric& lyric_i = CPlayer::GetInstance().m_Lyrics.GetLyric(i);
                const bool is_current{ i == lyric_index && progress < 1000 };      //是否正在播放的这一句

                //鼠标指向某一句歌词时，给该句铺一层淡淡的高亮背景，提示这一句可以点击跳转播放
                bool hovered{ (i + 1) == g_lyric_hover_line };
                if (hovered)
                {
                    CRect hover_rect;
                    hover_rect.IntersectRect(rects[i + 1], lyric_area);
                    hover_rect.DeflateRect(DPI(2), DPI(1));
                    if (!hover_rect.IsRectEmpty())
                        DrawRoundRect(hover_rect, m_colors.color_text, DPI(4), 34);
                }
                //正在播放的这一句：铺一层更淡的底色（对应歌词板里当前行的 bg-purple-1）
                if (is_current && LYRIC_BOARD_STYLE)
                {
                    CRect cur_rect;
                    cur_rect.IntersectRect(rects[i + 1], lyric_area);
                    cur_rect.DeflateRect(DPI(2), DPI(1));
                    if (!cur_rect.IsRectEmpty())
                        DrawRoundRect(cur_rect, m_colors.color_text_heighlight, DPI(4), 24);
                }

                //每句上方的时间戳小字（歌词板里每行上半部分那个 [0:07.02]）
                if (stamp_height > 0 && i >= 0)
                {
                    CFont* p_old_stamp{ SetFont(&m_lyric_stamp_font) };
                    CRect rect_stamp{ rects[i + 1] };
                    rect_stamp.top += DPI(1);
                    rect_stamp.bottom = rect_stamp.top + GetLyricStampHeight();
                    CString stamp{ FormatLyricStamp(lyric_i.time_start) };
                    DrawWindowText(rect_stamp, stamp.GetString(), m_colors.color_text_2, align, true);
                    SetFont(p_old_stamp);
                }

                //设置歌词文本和翻译文本的矩形区域
                CRect rect_text{ rects[i + 1] };
                CRect rect_translate;
                //当前播放的一句用加粗字体（歌词板样式）
                CFont* p_lyric_font{ m_lyric_font };
                if (is_current && LYRIC_BOARD_STYLE && m_lyric_bold_font.GetSafeHandle() != nullptr)
                    p_lyric_font = &m_lyric_bold_font;
                if (!lyric_i.translate.empty() && theApp.m_lyric_setting_data.show_translate)
                {
                    rect_text.MoveToY(rect_text.top + stamp_height);
                    rect_text.bottom = rect_text.top + GetLyricTextHeight();
                    rect_translate = rect_text;
                    rect_translate.MoveToY(rect_text.bottom + line_space);
                }
                else
                {
                    rect_text.MoveToY(rect_text.top + stamp_height);
                    rect_text.bottom = rect_text.top + GetLyricTextHeight();
                }

                if (i == lyric_index && progress < 1000)		//绘制正在播放的歌词（处于逐渐过度到高亮过程中的歌词）
                {
                    //这里实现文本从非高亮缓慢变化到高亮效果
                    int last_time_span = time - lyric_i.time_start;     //当前播放的歌词已持续的时间
                    int fade_percent = last_time_span / 8;         //计算颜色高亮变化的百分比，除数越大则持续时间越长，10则为1秒
                    COLORREF text_color = CColorConvert::GetGradientColor(m_colors.color_text_2, m_colors.color_text, fade_percent);
                    //绘制歌词文本
                    SetFont(p_lyric_font);
                    if (theApp.m_lyric_setting_data.lyric_karaoke_disp)
                        DrawWindowText(rect_text, lyric_i.text.c_str(), m_colors.color_text, m_colors.color_text_2, progress, align, true);
                    else
                        DrawWindowText(rect_text, lyric_i.text.c_str(), text_color, text_color, progress, align, true);
                    //绘制翻译文本
                    if (!lyric_i.translate.empty() && theApp.m_lyric_setting_data.show_translate)
                    {
                        SetFont(m_lyric_tr_font);
                        DrawWindowText(rect_translate, lyric_i.translate.c_str(), text_color, text_color, progress, align, true);
                    }
                }
                else		//绘制非正在播放的歌词
                {
                    SetFont(p_lyric_font);
                    COLORREF text_color;
                    if (i == lyric_index - 1 || (i == lyric_index && progress == 1000))         // 绘制正在取消高亮的歌词（这里实现一句歌词颜色从高亮缓慢变化到非高亮效果），逐字歌词最后一句在此处取消高亮
                    {
                        int last_time_span = time - (lyric_i.time_start + lyric_i.time_span);   // 引入逐字歌词后上句歌词结束后时长不等于当前播放的歌词已持续的时间，此处应当使用上句歌词结束时间
                        int fade_percent = last_time_span / 20;         //计算颜色高亮变化的百分比，当持续时间为2000毫秒时为100%，即颜色缓慢变化的时间为2秒
                        text_color = CColorConvert::GetGradientColor(m_colors.color_text, m_colors.color_text_2, fade_percent);
                    }
                    else
                    {
                        text_color = m_colors.color_text_2;
                    }
                    //鼠标指向的歌词使用更亮的颜色，配合上面绘制的高亮背景
                    if (hovered)
                        text_color = m_colors.color_text_heighlight;
                    //绘制歌词文本
                    DrawWindowText(rect_text, lyric_i.text.c_str(), text_color, align, true);
                    //绘制翻译文本
                    if (!lyric_i.translate.empty() && theApp.m_lyric_setting_data.show_translate)
                    {
                        SetFont(m_lyric_tr_font);
                        DrawWindowText(rect_translate, lyric_i.translate.c_str(), text_color, align, true);
                    }
                }
            }
        }
        //记录每句歌词的位置，供点击歌词跳转播放和悬停高亮时做命中判断
        SetLyricLineRects(rects);
        lyric_rects_valid = true;
    }
    if (!lyric_rects_valid)     //本帧没有绘制多行歌词（没有歌词等情形），清空记录的位置
        ClearLyricLineRects();
    SetFont(pOldFont);
}

void CUIDrawer::DrawLyricTextSingleLine(CRect rect, int& flag, bool double_line, Alignment align, bool show_song_info)
{
    CFont* pOldFont = SetFont(m_lyric_font);

    if (CPlayerUIHelper::IsMidiLyric())
    {
        wstring current_lyric{ CPlayer::GetInstance().GetMidiLyric() };
        DrawWindowText(rect, current_lyric.c_str(), m_colors.color_text, Alignment::CENTER, false, true);
    }
    else if (CPlayer::GetInstance().m_Lyrics.IsEmpty())
    {
        //没有歌词时显示歌曲信息
        if (theApp.m_lyric_setting_data.show_song_info_if_lyric_not_exist || show_song_info)
        {
            CString song_info_str;
            const SongInfo& cur_song{ CPlayer::GetInstance().GetSafeCurrentSongInfo() };
            song_info_str.Format(_T("%s - %s"), cur_song.GetArtist().c_str(), cur_song.GetTitle().c_str());
            static CDrawCommon::ScrollInfo lyric_scroll_info;
            DrawScrollText(rect, song_info_str, m_colors.color_text, CPlayerUIHelper::GetScrollTextPixel(), theApp.m_lyric_setting_data.lyric_align != Alignment::LEFT, lyric_scroll_info);
        }
        //显示“当前歌曲没有歌词”
        else
        {
            static const wstring& no_lyric_info = theApp.m_str_table.LoadText(L"UI_LYRIC_NONE");
            DrawWindowText(rect, no_lyric_info.c_str(), m_colors.color_text_2, Alignment::CENTER);
        }
    }
    else
    {
        DrawAreaGuard guard(this, rect);
        CRect lyric_rect = rect;

        static const wstring& empty_lyric = theApp.m_str_table.LoadText(L"UI_LYRIC_EMPTY_LINE");
        const bool karaoke{ theApp.m_lyric_setting_data.lyric_karaoke_disp };
        const bool ignore_blank{ theApp.m_lyric_setting_data.donot_show_blank_lines};
        auto& now_lyrics{ CPlayer::GetInstance().m_Lyrics };
        CPlayTime time{ CPlayer::GetInstance().GetCurrentPosition() };
        CLyrics::Lyric current_lyric{ now_lyrics.GetLyric(time, false, ignore_blank, karaoke) };
        int progress{ now_lyrics.GetLyricProgress(time, ignore_blank, karaoke, [this](const wstring& str) { return GetTextExtent(str.c_str()).cx; }) };
        
        //当前歌词为空，且持续了超过了20秒
        bool no_lyric = (current_lyric.text.empty() && CPlayer::GetInstance().GetCurrentPosition() - current_lyric.time_start > 20000) || progress >= 1000;
        //当指定了show_song_info时，如果当前歌词为空，且持续了超过了20秒，则显示歌曲信息
        if (no_lyric && show_song_info)
        {
            //显示歌曲信息
            CString song_info_str;
            const SongInfo& cur_song{ CPlayer::GetInstance().GetSafeCurrentSongInfo() };
            song_info_str.Format(_T("%s - %s"), cur_song.GetArtist().c_str(), cur_song.GetTitle().c_str());
            static CDrawCommon::ScrollInfo lyric_scroll_info;
            DrawScrollText(rect, song_info_str, m_colors.color_text, CPlayerUIHelper::GetScrollTextPixel(), theApp.m_lyric_setting_data.lyric_align != Alignment::LEFT, lyric_scroll_info);
        }
        else
        {
            bool switch_flag{ flag > 5000 };
            switch_flag ^= (flag % 5000) > progress;
            flag = switch_flag ? 10000 + progress : progress;

            if (current_lyric.text.empty())
                current_lyric.text = empty_lyric;
            //双行显示歌词
            if (double_line && (current_lyric.translate.empty() || !theApp.m_lyric_setting_data.show_translate) && rect.Height() > static_cast<int>(GetLyricTextHeight() * 1.73))
            {
                wstring next_lyric_text;
                next_lyric_text = now_lyrics.GetLyric(time, true, ignore_blank, karaoke).text;
                if (next_lyric_text.empty())
                    next_lyric_text = empty_lyric;
                //这里实现文本从非高亮缓慢变化到高亮效果
                int last_time_span = time - current_lyric.time_start;     //当前播放的歌词已持续的时间
                int fade_percent = last_time_span / 8;         //计算颜色高亮变化的百分比，除数越大则持续时间越长，10则为1秒
                if (progress == 1000) fade_percent = 0;         // 进度为1000时当前歌词“已完成”不再高亮
                // 这里的fade_percent当合并空行开启时可能为负，在颜色渐变处规范取值，此处不再处理
                DrawLyricDoubleLine(lyric_rect, current_lyric.text.c_str(), next_lyric_text.c_str(), align, progress, switch_flag, fade_percent);
            }
            else
            {
                // AUTO时单行歌词居中显示
                if (align == Alignment::AUTO) align = Alignment::CENTER;
                // 单行歌词在这里显示翻译，同时更新歌词区域为单行有翻译时的位置
                if (theApp.m_lyric_setting_data.show_translate && !current_lyric.translate.empty() && rect.Height() > static_cast<int>(GetLyricTextHeight() * 1.73))
                {
                    lyric_rect.bottom = lyric_rect.top + rect.Height() / 2;
                    CRect translate_rect = lyric_rect;
                    translate_rect.MoveToY(lyric_rect.bottom);

                    SetFont(m_lyric_tr_font);
                    DrawWindowText(translate_rect, current_lyric.translate.c_str(), m_colors.color_text, m_colors.color_text, progress, align, true);
                }
                // 绘制单行歌词
                SetFont(m_lyric_font);
                if (theApp.m_lyric_setting_data.lyric_karaoke_disp)
                    DrawWindowText(lyric_rect, current_lyric.text.c_str(), m_colors.color_text, m_colors.color_text_2, progress, align, true);
                else if (0 < progress && progress < 1000)   // 仅高亮“正在进行”的歌词
                    DrawWindowText(lyric_rect, current_lyric.text.c_str(), m_colors.color_text, m_colors.color_text, progress, align, true);
                else
                    DrawWindowText(lyric_rect, current_lyric.text.c_str(), m_colors.color_text_2, m_colors.color_text_2, progress, align, true);
            }
        }
    }

    SetFont(pOldFont);
}

void CUIDrawer::DrawSpectrum(CRect rect, SpectrumCol col, bool draw_reflex /*= false*/, bool low_freq_in_center, bool fixed_width, Alignment alignment)
{
    int cols;		//要显示的频谱柱形的数量
    switch (col)
    {
    case CUIDrawer::SC_64:
        cols = 64;
        break;
    case CUIDrawer::SC_32:
        cols = 32;
        break;
    case CUIDrawer::SC_16:
        cols = 16;
        break;
    case CUIDrawer::SC_8:
        cols = 8;
        break;
    default:
        cols = SPECTRUM_COL;
        break;
    }
    int max_width{ rect.Width() };
    if (fixed_width)
    {
        if (col == SC_64)
        {
            max_width = DPI(280);
        }
    }
    double gap_width_double{ max_width * (SPECTRUM_COL / cols) / 168.0 };   //频谱柱形间隙宽度
    if (theApp.m_ui_data.full_screen && !m_for_cortana_lyric)
        gap_width_double *= CONSTVAL::FULL_SCREEN_ZOOM_FACTOR;
    int gap_width{ static_cast<int>(gap_width_double + 0.5) };		//这里加0.5用作将小数四舍五入处理
    int width = (max_width - (cols - 1) * gap_width) / (cols - 1);
    if (gap_width < 1)
        gap_width = 1;
    if (width < 1)
        width = 1;

    DrawAreaGuard guard(this, rect, true, fixed_width);
    DrawSpectrum(rect, width, gap_width, cols, m_colors.color_spectrum, draw_reflex, low_freq_in_center, alignment);
}

void CUIDrawer::DrawSpectrum(CRect rect, int col_width, int gap_width, int cols, COLORREF color, bool draw_reflex, bool low_freq_in_center, Alignment alignment, bool draw_peak, int sprctrum_height)
{
    CRect rc_spectrum_top = rect;
    if (draw_reflex)     //如果要绘制倒影，则倒影占总高度的1/3
        rc_spectrum_top.bottom = rect.top + (rect.Height() * 2 / 3);

    CRect rects[SPECTRUM_COL];
    rects[0] = rc_spectrum_top;
    rects[0].right = rects[0].left + col_width;

    //频谱的实际宽度
    int width_actrual{ col_width * cols + gap_width * (cols - 1) };
    //如果频谱的实际宽度小于矩形的宽度，则让根据alignment的值让频谱居中或右对齐显示
    if ((width_actrual < rect.Width() && alignment == Alignment::CENTER) || (width_actrual >= rect.Width() && theApp.m_app_setting_data.spectrum_low_freq_in_center))
        rects[0].MoveToX(rects[0].left + (rect.Width() - width_actrual) / 2);
    else if (width_actrual < rect.Width() && alignment == Alignment::RIGHT)
        rects[0].MoveToX(rects[0].left + (rect.Width() - width_actrual));

    for (int i{ 1 }; i < cols; i++)
    {
        rects[i] = rects[0];
        rects[i].left += (i * (col_width + gap_width));
        rects[i].right += (i * (col_width + gap_width));
    }
    for (int i{}; i < cols; i++)
    {
        int index;
        if (low_freq_in_center)
        {
            if (i < cols / 2)
                index = (-i + cols / 2) * 2 - 1;
            else
                index = (i - cols / 2) * 2;
        }
        else
        {
            index = i;
        }
        if (index >= cols)
            index = cols;
        if (index < 0)
            index = 0;
        float spetral_data = CPlayer::GetInstance().GetSpectralData()[index * (SPECTRUM_COL / cols)];
        float peak_data = CPlayer::GetInstance().GetSpectralPeakData()[index * (SPECTRUM_COL / cols)];

        CRect rect_tmp{ rects[i] };
        if (sprctrum_height <= 0)
            sprctrum_height = theApp.m_app_setting_data.sprctrum_height;
        int spetral_height = static_cast<int>(spetral_data * rects[0].Height() / 30 * sprctrum_height / 100);
        int peak_height = static_cast<int>(peak_data * rects[0].Height() / 30 * sprctrum_height / 100);
        if (spetral_height < 0 || CPlayer::GetInstance().IsError()) spetral_height = 0;		//如果播放出错，不显示频谱
        if (peak_height < 0 || CPlayer::GetInstance().IsError()) peak_height = 0;

        int peak_rect_height = max(theApp.DPIRound(1.1), gap_width / 2);        //顶端矩形的高度
        spetral_height += peak_rect_height;                                     //频谱至少和顶端矩形一样高
        peak_height += peak_rect_height;

        rect_tmp.top = rect_tmp.bottom - spetral_height;
        if (rect_tmp.top < rects[0].top) rect_tmp.top = rects[0].top;
        FillRect(rect_tmp, color, true);
        //绘制倒影
        if (draw_reflex)
        {
            CRect rc_invert = rect_tmp;
            rc_invert.bottom = rect_tmp.top + rect_tmp.Height() * 2 / 3;
            rc_invert.MoveToY(rect_tmp.bottom + gap_width);
            FillAlphaRect(rc_invert, color, 96, true);
        }

        if (draw_peak)
        {
            //绘制顶端
            CRect rect_peak{ rect_tmp };
            rect_peak.bottom = rect_tmp.bottom - peak_height - gap_width;
            rect_peak.top = rect_peak.bottom - peak_rect_height;
            FillRect(rect_peak, color, true);
            ////绘制顶端倒影
            //CRect rc_peak_invert = rect_peak;
            //rc_peak_invert.MoveToY(rc_invert.top + peak_height + theApp.DPIRound(1.1));
            //FillAlphaRect(rc_peak_invert, color, 96);
        }
    }

}

int CUIDrawer::DPI(int pixel)
{
    if (theApp.m_ui_data.full_screen && !m_for_cortana_lyric)
        return theApp.DPI(pixel * CONSTVAL::FULL_SCREEN_ZOOM_FACTOR);
    else
        return theApp.DPI(pixel);
}

void CUIDrawer::DrawLyricDoubleLine(CRect rect, LPCTSTR lyric, LPCTSTR next_lyric, Alignment align, int progress, bool switch_flag, int fade_percent)
{
    CFont* pOldFont = SetFont(m_lyric_font);

    CRect up_rect{ rect }, down_rect{ rect };       //上半部分和下半部分歌词的矩形区域
    up_rect.bottom = up_rect.top + (up_rect.Height() / 2);
    down_rect.top = down_rect.bottom - (down_rect.Height() / 2);

    // 对齐方式为AUTO时使用上左下右的卡拉OK对齐方式
    Alignment up_align{ Alignment::LEFT }, down_align{ Alignment::RIGHT };
    if (align != Alignment::AUTO)
        up_align = down_align = align;

    COLORREF color1, color2;
    if (theApp.m_lyric_setting_data.lyric_karaoke_disp)
    {
        color1 = m_colors.color_text;
        color2 = m_colors.color_text_2;
    }
    else
    {
        color1 = color2 = CColorConvert::GetGradientColor(m_colors.color_text_2, m_colors.color_text, fade_percent);
    }

    // 绘制当前歌词
    if (!switch_flag)
    {
        DrawWindowText(up_rect, lyric, color1, color2, progress, up_align);
        DrawWindowText(down_rect, next_lyric, m_colors.color_text_2, down_align);
    }
    else
    {
        DrawWindowText(up_rect, next_lyric, m_colors.color_text_2, up_align);
        DrawWindowText(down_rect, lyric, color1, color2, progress, down_align);
    }
    SetFont(pOldFont);
}

//歌词滚动查看：停止滚动多少毫秒后自动回到跟随当前播放行的状态（1分钟）
static const ULONGLONG LYRIC_SCROLL_RESTORE_TIME{ 60000 };
//歌词滚动速度：滚轮滚动一格时歌词移动的距离（相对一行歌词高度的百分比，300即3行）
static const int LYRIC_WHEEL_STEP_PERCENT{ 300 };

bool CUIDrawer::OnLyricMouseWheel(int delta)
{
    //只有多行歌词、并且有歌词时才支持滚动查看
    if (!g_lyric_area_multi_line || CPlayer::GetInstance().m_Lyrics.IsEmpty())
        return false;

    g_lyric_wheel_acc += delta;

    int step{ g_lyric_line_step_px > 0 ? g_lyric_line_step_px : DPI(24) };      //滚动一格移动一行歌词的高度
    step = step * LYRIC_WHEEL_STEP_PERCENT / 100;                              //按设定的速度比例放大每次滚动的距离
    int diff{ 0 };
    //zDelta为负表示滚轮向下滚动，即查看后面的歌词
    while (g_lyric_wheel_acc <= -WHEEL_DELTA)
    {
        diff += step;
        g_lyric_wheel_acc += WHEEL_DELTA;
    }
    //zDelta为正表示滚轮向上滚动，即查看前面的歌词
    while (g_lyric_wheel_acc >= WHEEL_DELTA)
    {
        diff -= step;
        g_lyric_wheel_acc -= WHEEL_DELTA;
    }

    if (diff == 0)
    {
        //滚动量还不足以移动一行时也标记为已处理，避免同一次滚轮落去调整音量
        g_lyric_wheel_time = GetTickCount64();
        return true;
    }

    //从跟随状态开始滚动时锚定当前正在播放的歌词行，使画面不再随播放进度跳动
    if (g_lyric_scroll_px == 0)
    {
        CPlayTime time{ CPlayer::GetInstance().GetCurrentPosition() };
        g_lyric_scroll_anchor_index = CPlayer::GetInstance().m_Lyrics.GetLyricIndex(time);
        g_lyric_scroll_song = CPlayer::GetInstance().GetSafeCurrentSongInfo().file_path;
    }

    g_lyric_scroll_px += diff;
    if (g_lyric_scroll_px < g_lyric_min_scroll) g_lyric_scroll_px = g_lyric_min_scroll;
    if (g_lyric_scroll_px > g_lyric_max_scroll) g_lyric_scroll_px = g_lyric_max_scroll;
    if (g_lyric_scroll_px == 0)
        g_lyric_scroll_anchor_index = -2;       //回到跟随状态时取消锚定
    g_lyric_scroll_time = GetTickCount64();
    g_lyric_wheel_time = GetTickCount64();
    return true;
}

bool CUIDrawer::OnLyricClick(CPoint point)
{
    if (CPlayer::GetInstance().m_Lyrics.IsEmpty())
        return false;
    if (!g_lyric_area_rect.PtInRect(point))
        return false;

    //找到鼠标点中的那一句歌词
    vector<CRect> line_rects{ GetLyricLineRects() };
    for (int k{}; k < static_cast<int>(line_rects.size()); k++)
    {
        const CRect& line_rect{ line_rects[k] };
        if (point.y >= line_rect.top && point.y < line_rect.bottom)
        {
            int index{ k - 1 };     //下标0是歌曲标题行，对应歌词序号-1
            if (index < 0 || index >= CPlayer::GetInstance().m_Lyrics.GetLyricCount())
                return false;
            int lyric_start{ CPlayer::GetInstance().m_Lyrics.GetLyric(index).time_start };
            if (lyric_start < 0)
                return false;
            CPlayer::GetInstance().SeekTo(lyric_start);
            //跳转后的一小段时间内修正用于显示的位置，避免歌词先闪回跳转前的那一句
            g_lyric_seek_target = lyric_start;
            g_lyric_seek_time = GetTickCount64();
            ResetLyricScroll();     //跳转后回到跟随当前播放行的状态
            return true;
        }
    }
    return false;
}

void CUIDrawer::ResetLyricScroll()
{
    g_lyric_scroll_px = 0;
    g_lyric_wheel_acc = 0;
    g_lyric_scroll_anchor_index = -2;
    g_lyric_scroll_time = 0;
}

void CUIDrawer::CheckLyricScrollTimeout()
{
    //超过1分钟没有滚动歌词时自动回到跟随当前播放行的状态
    if (g_lyric_scroll_px != 0 && g_lyric_scroll_time > 0 && GetTickCount64() - g_lyric_scroll_time > LYRIC_SCROLL_RESTORE_TIME)
        ResetLyricScroll();
}

