#pragma once
#include <string>

//定时停止播放（睡眠定时）：
//可以设定“N 分钟后停止”或“到某个时刻停止”。状态只保存在内存里，程序重启后失效。
//由主窗口的 1 秒定时器调用 Tick()，返回 true 表示刚刚到点，主窗口负责暂停播放。
namespace SleepTimer
{
    enum class Mode
    {
        None,       //未启用
        Duration,   //N 分钟后停止
        AtTime      //到指定时刻停止
    };

    void StartAfterMinutes(int minutes);        //从现在起 minutes 分钟后停止
    void StartAtTime(int hour, int minute);     //到下一个 hour:minute 停止（今天已过则为明天）
    void Cancel();

    bool IsActive();
    Mode GetMode();
    int GetRemainingSeconds();                  //剩余秒数，未启用时返回 -1
    bool Tick();                                //每秒调用一次，返回 true 表示刚刚到点（到点后定时自动结束）

    std::wstring GetStatusText();               //面板上显示的状态文本，如“剩余 12:34”
    std::wstring GetTooltipText();              //标题栏按钮的鼠标提示

    void GetTargetTime(int& hour, int& minute);           //“到指定时刻”当前选定的时刻
    void SetTargetTime(int hour, int minute);             //调整“到指定时刻”（可以跨天回绕）
    void GetDefaultTargetTime(int& hour, int& minute);    //“到指定时刻”的默认值（当前时间后一小时，取整到 5 分钟）
}
