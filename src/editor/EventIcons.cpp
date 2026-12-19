#include <eg/editor/EventIcons.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace eg::editor {

namespace {

struct Painter {
    ImDrawList* drawList;
    ImVec2 origin;
    float scale;
    ImU32 color;

    ImVec2 At(const float x, const float y) const
    {
        return {origin.x + x * scale, origin.y + y * scale};
    }
    float Length(const float value) const { return value * scale; }
    float Thickness() const { return (std::max)(1.0F, scale); }
    void Line(const float x1, const float y1, const float x2, const float y2) const
    {
        drawList->AddLine(At(x1, y1), At(x2, y2), color, Thickness());
    }
    void Rect(const float x1, const float y1, const float x2, const float y2,
              const float rounding = 0.0F) const
    {
        drawList->AddRect(At(x1, y1), At(x2, y2), color, Length(rounding), 0, Thickness());
    }
    void RectFilled(const float x1, const float y1, const float x2, const float y2,
                    const float rounding = 0.0F) const
    {
        drawList->AddRectFilled(At(x1, y1), At(x2, y2), color, Length(rounding));
    }
    void Dot(const float x, const float y, const float radius) const
    {
        drawList->AddCircleFilled(At(x, y), Length(radius), color);
    }
    void ArrowHead(const float x, const float y, const float dx, const float dy) const
    {
        constexpr float size = 3.0F;
        const float length = (std::max)(0.001F, std::sqrt(dx * dx + dy * dy));
        const float ux = dx / length;
        const float uy = dy / length;
        const ImVec2 tip = At(x, y);
        const ImVec2 left = At(x - ux * size - uy * size * 0.7F, y - uy * size + ux * size * 0.7F);
        const ImVec2 right = At(x - ux * size + uy * size * 0.7F, y - uy * size - ux * size * 0.7F);
        drawList->AddTriangleFilled(tip, left, right, color);
    }
};

void DrawKeyboard(const Painter& painter)
{
    painter.Rect(1.0F, 3.5F, 15.0F, 12.5F, 2.0F);
    for (int row = 0; row < 3; ++row) {
        const float y = 5.6F + static_cast<float>(row) * 2.2F;
        const int count = row == 2 ? 5 : 4;
        const float startX = row == 2 ? 4.0F : 3.2F;
        for (int column = 0; column < count; ++column)
            painter.Dot(startX + static_cast<float>(column) * 2.2F, y, 0.6F);
    }
}

void DrawMouse(const Painter& painter)
{
    // A mouse from above: wide enough to read at text size, with the button
    // split and the wheel dot.
    painter.Rect(4.0F, 1.5F, 12.0F, 14.5F, 3.5F);
    painter.Line(8.0F, 1.5F, 8.0F, 6.5F);
    painter.Line(4.0F, 6.5F, 12.0F, 6.5F);
    painter.Dot(8.0F, 9.8F, 1.3F);
}

void DrawPosition(const Painter& painter)
{
    painter.Rect(2.5F, 2.5F, 13.5F, 13.5F, 1.5F);
    painter.Line(8.0F, 0.5F, 8.0F, 6.0F);
    painter.Line(8.0F, 10.0F, 8.0F, 15.5F);
    painter.Line(0.5F, 8.0F, 6.0F, 8.0F);
    painter.Line(10.0F, 8.0F, 15.5F, 8.0F);
    painter.Dot(8.0F, 8.0F, 1.2F);
}

void DrawCube(const Painter& painter)
{
    const ImVec2 top = painter.At(8.0F, 1.5F);
    const ImVec2 rightTop = painter.At(14.5F, 5.0F);
    const ImVec2 rightBottom = painter.At(14.5F, 11.0F);
    const ImVec2 bottom = painter.At(8.0F, 14.5F);
    const ImVec2 leftBottom = painter.At(1.5F, 11.0F);
    const ImVec2 leftTop = painter.At(1.5F, 5.0F);
    const ImVec2 center = painter.At(8.0F, 8.0F);
    painter.drawList->AddPolyline(
        std::array<ImVec2, 7>{top, rightTop, rightBottom, bottom, leftBottom, leftTop, top}.data(),
        7, painter.color, 0, painter.Thickness());
    painter.drawList->AddLine(center, top, painter.color, painter.Thickness());
    painter.drawList->AddLine(center, leftBottom, painter.color, painter.Thickness());
    painter.drawList->AddLine(center, rightBottom, painter.color, painter.Thickness());
}

void DrawBoundingBox(const Painter& painter)
{
    constexpr float step = 2.0F;
    constexpr float dash = 1.2F;
    for (float at = 1.5F; at < 14.5F; at += step) {
        const float end = (std::min)(at + dash, 14.5F);
        painter.Line(at, 2.5F, end, 2.5F);
        painter.Line(at, 13.5F, end, 13.5F);
        painter.Line(2.5F, at, 2.5F, end);
        painter.Line(13.5F, at, 13.5F, end);
    }
}

void DrawWidth(const Painter& painter)
{
    painter.Line(2.0F, 8.0F, 14.0F, 8.0F);
    painter.ArrowHead(14.0F, 8.0F, 1.0F, 0.0F);
    painter.ArrowHead(2.0F, 8.0F, -1.0F, 0.0F);
    painter.Line(2.0F, 5.0F, 2.0F, 11.0F);
    painter.Line(14.0F, 5.0F, 14.0F, 11.0F);
}

void DrawHeight(const Painter& painter)
{
    painter.Line(8.0F, 2.0F, 8.0F, 14.0F);
    painter.ArrowHead(8.0F, 14.0F, 0.0F, 1.0F);
    painter.ArrowHead(8.0F, 2.0F, 0.0F, -1.0F);
    painter.Line(5.0F, 2.0F, 11.0F, 2.0F);
    painter.Line(5.0F, 14.0F, 11.0F, 14.0F);
}

void DrawScale(const Painter& painter)
{
    painter.Line(3.0F, 13.0F, 13.0F, 3.0F);
    painter.Line(3.0F, 9.0F, 3.0F, 13.0F);
    painter.Line(7.0F, 13.0F, 3.0F, 13.0F);
    painter.Line(9.0F, 3.0F, 13.0F, 3.0F);
    painter.Line(13.0F, 7.0F, 13.0F, 3.0F);
    painter.ArrowHead(13.0F, 3.0F, 1.0F, -1.0F);
    painter.ArrowHead(3.0F, 13.0F, -1.0F, 1.0F);
}

void DrawRotation(const Painter& painter)
{
    // Open circular arrow: most of a circle plus a tangent arrowhead.
    painter.drawList->PathArcTo(painter.At(8.0F, 8.0F), painter.Length(5.5F), 0.6F, 5.3F, 24);
    painter.drawList->PathStroke(painter.color, 0, painter.Thickness());
    painter.ArrowHead(11.05F, 3.42F, 0.832F, 0.554F);
}

void DrawOpacity(const Painter& painter)
{
    // Circle with one filled half: an opacity/alpha symbol.
    painter.drawList->AddCircle(painter.At(8.0F, 8.0F), painter.Length(5.5F), painter.color, 0,
                               painter.Thickness());
    painter.drawList->PathArcTo(painter.At(8.0F, 8.0F), painter.Length(5.5F), 1.5707963F,
                                4.712389F, 16);
    painter.drawList->PathFillConvex(painter.color);
}

void DrawCollision(const Painter& painter)
{
    // Two overlapping boxes: a collision.
    painter.Rect(1.5F, 4.5F, 9.5F, 12.5F, 1.0F);
    painter.Rect(6.5F, 1.5F, 14.5F, 9.5F, 1.0F);
}

void DrawDistance(const Painter& painter)
{
    painter.Rect(1.5F, 6.0F, 5.5F, 10.0F, 1.0F);
    painter.Rect(10.5F, 6.0F, 14.5F, 10.0F, 1.0F);
    painter.Line(5.5F, 8.0F, 10.5F, 8.0F);
    painter.Dot(8.0F, 8.0F, 0.8F);
}

void DrawObject(const Painter& painter)
{
    painter.RectFilled(3.0F, 3.0F, 13.0F, 13.0F, 2.0F);
}

void DrawFunction(const Painter& painter)
{
    // Stylized f(x): a hooked stem and a crossbar.
    painter.Line(10.5F, 2.5F, 9.5F, 2.5F);
    painter.Line(9.5F, 2.5F, 7.0F, 13.5F);
    painter.Line(5.0F, 6.5F, 11.5F, 6.5F);
    painter.Line(4.0F, 10.5F, 9.0F, 10.5F);
}

void DrawConstant(const Painter& painter)
{
    painter.drawList->AddCircle(painter.At(8.0F, 8.0F), painter.Length(5.5F), painter.color,
                               painter.Thickness());
    painter.Dot(8.0F, 8.0F, 1.6F);
}

void DrawClock(const Painter& painter)
{
    painter.drawList->AddCircle(painter.At(8.0F, 8.0F), painter.Length(5.5F), painter.color,
                               painter.Thickness());
    painter.Line(8.0F, 8.0F, 8.0F, 4.5F);
    painter.Line(8.0F, 8.0F, 10.5F, 9.5F);
}

} // namespace

void DrawEventIcon(ImDrawList* drawList, const EventIcon icon, const ImVec2 topLeft,
                   const float size, const ImU32 color)
{
    if (drawList == nullptr || size <= 0.0F)
        return;
    const Painter painter{drawList, topLeft, size / 16.0F, color};
    switch (icon) {
    case EventIcon::Keyboard: DrawKeyboard(painter); break;
    case EventIcon::Mouse: DrawMouse(painter); break;
    case EventIcon::Position: DrawPosition(painter); break;
    case EventIcon::Cube3D: DrawCube(painter); break;
    case EventIcon::BoundingBox: DrawBoundingBox(painter); break;
    case EventIcon::Width: DrawWidth(painter); break;
    case EventIcon::Height: DrawHeight(painter); break;
    case EventIcon::Scale: DrawScale(painter); break;
    case EventIcon::Rotation: DrawRotation(painter); break;
    case EventIcon::Opacity: DrawOpacity(painter); break;
    case EventIcon::Collision: DrawCollision(painter); break;
    case EventIcon::Distance: DrawDistance(painter); break;
    case EventIcon::Object: DrawObject(painter); break;
    case EventIcon::Function: DrawFunction(painter); break;
    case EventIcon::Constant: DrawConstant(painter); break;
    case EventIcon::Clock: DrawClock(painter); break;
    default: break;
    }
}

} // namespace eg::editor
