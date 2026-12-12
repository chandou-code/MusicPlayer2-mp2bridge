#pragma once
#include "UIElement/UIElement.h"
namespace UiElement
{
    //专辑封面
    class AlbumCover : public Element
    {
    public:
        bool square{};
        bool show_info{};
        virtual void Draw() override;
        virtual void CalculateRect() override;
        //点击专辑封面缩略图时显示封面大图
        virtual bool LButtonUp(CPoint point) override;
    };
}

