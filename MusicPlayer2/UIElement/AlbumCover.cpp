#include "stdafx.h"
#include "AlbumCover.h"
#include "AlbumCoverBigWnd.h"
#include "Player.h"

void UiElement::AlbumCover::Draw()
{
    CalculateRect();
    if (show_info)
        ui->DrawAlbumCoverWithInfo(rect);
    else
        ui->DrawAlbumCover(rect);
    Element::Draw();
}

void UiElement::AlbumCover::CalculateRect()
{
    Element::CalculateRect();
    CRect cover_rect{ rect };
    //如果强制专辑封面为正方形，则在这里计算新的矩形区域
    if (square)
    {
        int side{ min(rect.Width(), rect.Height()) };
        if (rect.Width() > rect.Height())
        {
            cover_rect.left = rect.left + (rect.Width() - side) / 2;
            cover_rect.right = cover_rect.left + side;
        }
        else if (rect.Width() < rect.Height())
        {
            cover_rect.top = rect.top + (rect.Height() - side) / 2;
            cover_rect.bottom = cover_rect.top + side;
        }
        rect = cover_rect;
    }
}

bool UiElement::AlbumCover::LButtonUp(CPoint point)
{
    //计算专辑封面实际显示的矩形区域（和DrawAlbumCoverWithInfo中的绘制区域保持一致）
    CRect cover_rect{ rect };
    if (show_info && ui != nullptr && !ui->IsDrawBackgroundAlpha())
        cover_rect.bottom -= ui->DPI(60);       //去掉底部的歌曲信息区域

    //点击专辑封面时显示封面大图
    if (cover_rect.PtInRect(point) != FALSE && CPlayer::GetInstance().AlbumCoverExist())
    {
        CAlbumCoverBigWnd::ShowOrClose(ui != nullptr ? ui->GetMainWindow() : nullptr);
        return true;
    }
    return false;
}
