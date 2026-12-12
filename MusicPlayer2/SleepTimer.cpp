#include "stdafx.h"
#include "MusicPlayer2.h"
#include "SleepTimer.h"

namespace
{
    //结束时刻。使用 GetTickCount64 这类单调递增的时间作为基准，
    //这样系统时间被改动（NTP 校时、手动改时间）也不会让定时器跑偏。
    ULONGLONG s_end_tick{};
    SleepTimer::Mode s_mode{ SleepTimer::Mode::None };
    int s_target_hour{};
    int s_target_minute{};

    std::wstring FormatRemaining(int seconds)
    {
        if (seconds < 0)
            seconds = 0;
        int hour{ seconds / 3600 };
        int minute{ (seconds % 3600) / 60 };
        int second{ seconds % 60 };
        wchar_t buff[32]{};
        if (hour > 0)
            swprintf_s(buff, L"%d:%02d:%02d", hour, minute, second);
        else
            swprintf_s(buff, L"%02d:%02d", minute, second);
        return buff;
    }
}

void SleepTimer::StartAfterMinutes(int minutes)
{
    if (minutes <= 0)
    {
        Cancel();
        return;
    }
    s_end_tick = ::GetTickCount64() + static_cast<ULONGLONG>(minutes) * 60000;
    s_mode = Mode::Duration;
}

void SleepTimer::StartAtTime(int hour, int minute)
{
    if (hour < 0) hour = 0;
    if (hour > 23) hour = 23;
    if (minute < 0) minute = 0;
    if (minute > 59) minute = 59;

    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    int now_seconds{ static_cast<int>(now.wHour) * 3600 + static_cast<int>(now.wMinute) * 60 + static_cast<int>(now.wSecond) };
    int target_seconds{ hour * 3600 + minute * 60 };
    int diff{ target_seconds - now_seconds };
    if (diff <= 0)      //指定的时刻今天已经过了，就定到明天
        diff += 24 * 3600;

    s_end_tick = ::GetTickCount64() + static_cast<ULONGLONG>(diff) * 1000;
    s_mode = Mode::AtTime;
    s_target_hour = hour;
    s_target_minute = minute;
}

void SleepTimer::Cancel()
{
    s_end_tick = 0;
    s_mode = Mode::None;
}

bool SleepTimer::IsActive()
{
    return s_end_tick != 0;
}

SleepTimer::Mode SleepTimer::GetMode()
{
    return s_mode;
}

int SleepTimer::GetRemainingSeconds()
{
    if (s_end_tick == 0)
        return -1;
    ULONGLONG now{ ::GetTickCount64() };
    if (now >= s_end_tick)
        return 0;
    return static_cast<int>((s_end_tick - now) / 1000);
}

bool SleepTimer::Tick()
{
    if (s_end_tick == 0)
        return false;
    if (::GetTickCount64() < s_end_tick)
        return false;
    //到点了：先结束定时，再由调用方处理播放状态
    Cancel();
    return true;
}

std::wstring SleepTimer::GetStatusText()
{
    if (!IsActive())
        return L"未启用";

    std::wstring remaining{ FormatRemaining(GetRemainingSeconds()) };
    if (s_mode == Mode::AtTime)
    {
        wchar_t buff[64]{};
        swprintf_s(buff, L"%02d:%02d 停止（剩余 %s）", s_target_hour, s_target_minute, remaining.c_str());
        return buff;
    }
    return L"剩余 " + remaining;
}

std::wstring SleepTimer::GetTooltipText()
{
    if (IsActive())
        return L"定时停止：" + GetStatusText() + L"（点击修改）";
    return L"定时停止播放";
}

void SleepTimer::GetTargetTime(int& hour, int& minute)
{
    hour = s_target_hour;
    minute = s_target_minute;
}

void SleepTimer::SetTargetTime(int hour, int minute)
{
    //按一天 24 小时回绕
    int total{ hour * 60 + minute };
    total %= 24 * 60;
    if (total < 0)
        total += 24 * 60;
    s_target_hour = total / 60;
    s_target_minute = total % 60;
}

void SleepTimer::GetDefaultTargetTime(int& hour, int& minute)
{
    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    int total{ static_cast<int>(now.wHour) * 60 + static_cast<int>(now.wMinute) + 60 };   //默认一小时后
    total = (total / 5) * 5;                                                            //取整到 5 分钟
    total %= 24 * 60;
    hour = total / 60;
    minute = total % 60;
}
