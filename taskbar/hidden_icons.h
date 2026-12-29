// What the overflow arrow opens, with the icons that do not fit or are not wanted on the bar.
#pragma once
#include "panel.h"

class HiddenIcons : public Panel
{
public:
    void refresh() { update(); }

private:
    SIZE measure() override;
    void paint(Canvas& canvas) override;
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override;
    void closed() override;

    RECT cell(int position) const;
    int positionAt(POINT point) const;
    void setHover(int position);

    int columns_ = 1;
    std::vector<int> icons_; // positions in the tray's list
    int hover_ = -1, pressed_ = -1;
    POINT pressedAt_{};
    bool dragging_ = false;
};
