#include "Icons.hpp"
#include <cmath>

namespace fr {

void drawIcon(ImDrawList *d, Icon icon, ImVec2 c, float s, ImU32 col,
              float st) {
  const float r = s * 0.42f;
  const float kPi = 3.14159265f;
  switch (icon) {
  case Icon::Logo: {
    d->AddTriangleFilled({c.x - r * 0.95f, c.y + r * 0.9f},
                         {c.x - r * 0.05f, c.y - r * 0.95f},
                         {c.x + r * 0.35f, c.y - r * 0.2f}, col);
    ImU32 sec = (col & 0x00FFFFFFu) | (ImU32(((col >> 24) & 0xFF) * 0.65f) << 24);
    d->AddQuadFilled({c.x - r * 0.2f, c.y + r * 0.9f},
                     {c.x + r * 0.45f, c.y - r * 0.35f},
                     {c.x + r * 0.98f, c.y + r * 0.7f},
                     {c.x + r * 0.72f, c.y + r * 0.9f}, sec);
    break;
  }
  case Icon::Cube:
  case Icon::Mesh: {
    ImVec2 pts[6];
    for (int i = 0; i < 6; ++i) {
      float a = i * (kPi / 3.f);
      pts[i] = {c.x + r * std::sin(a), c.y - r * std::cos(a)};
    }
    d->AddPolyline(pts, 6, col, ImDrawFlags_Closed, st);
    d->AddLine(c, pts[1], col, st * 0.9f);
    d->AddLine(c, pts[3], col, st * 0.9f);
    d->AddLine(c, pts[5], col, st * 0.9f);
    break;
  }
  case Icon::Sphere: {
    d->AddCircle(c, r, col, 16, st);
    d->AddEllipse(c, {r, r * 0.42f}, col, 0.f, 16, st * 0.85f);
    break;
  }
  case Icon::Light:
  case Icon::Sun: {
    d->AddCircleFilled(c, r * 0.38f, col, 12);
    for (int i = 0; i < 8; ++i) {
      float a = i * (kPi / 4.f);
      float dx = std::cos(a), dy = std::sin(a);
      d->AddLine({c.x + dx * r * 0.6f, c.y + dy * r * 0.6f},
                 {c.x + dx * r, c.y + dy * r}, col, st);
    }
    break;
  }
  case Icon::Physics: {
    d->AddRect({c.x - r * 0.85f, c.y - r * 0.85f},
               {c.x + r * 0.85f, c.y + r * 0.85f}, col, 2.f, 0, st);
    d->AddLine({c.x - r * 0.85f, c.y}, {c.x + r * 0.85f, c.y}, col, st * 0.7f);
    d->AddLine({c.x, c.y - r * 0.85f}, {c.x, c.y + r * 0.85f}, col, st * 0.7f);
    break;
  }
  case Icon::Trigger: {
    // Dashed box
    float x0 = c.x - r * 0.85f, x1 = c.x + r * 0.85f;
    float y0 = c.y - r * 0.85f, y1 = c.y + r * 0.85f;
    float seg = r * 0.45f;
    d->AddLine({x0, y0}, {x0 + seg, y0}, col, st);
    d->AddLine({x1 - seg, y0}, {x1, y0}, col, st);
    d->AddLine({x0, y1}, {x0 + seg, y1}, col, st);
    d->AddLine({x1 - seg, y1}, {x1, y1}, col, st);
    d->AddLine({x0, y0}, {x0, y0 + seg}, col, st);
    d->AddLine({x0, y1 - seg}, {x0, y1}, col, st);
    d->AddLine({x1, y0}, {x1, y0 + seg}, col, st);
    d->AddLine({x1, y1 - seg}, {x1, y1}, col, st);
    d->AddCircleFilled(c, r * 0.22f, col, 8);
    break;
  }
  case Icon::Character: {
    d->AddCircle({c.x, c.y - r * 0.48f}, r * 0.32f, col, 12, st);
    d->AddLine({c.x - r * 0.55f, c.y + r * 0.8f},
               {c.x - r * 0.45f, c.y + r * 0.15f}, col, st);
    d->AddLine({c.x + r * 0.55f, c.y + r * 0.8f},
               {c.x + r * 0.45f, c.y + r * 0.15f}, col, st);
    d->AddLine({c.x - r * 0.45f, c.y + r * 0.15f},
               {c.x + r * 0.45f, c.y + r * 0.15f}, col, st);
    break;
  }
  case Icon::Script: {
    // Angle brackets </>
    d->AddLine({c.x - r * 0.35f, c.y - r * 0.5f},
               {c.x - r * 0.9f, c.y}, col, st);
    d->AddLine({c.x - r * 0.9f, c.y},
               {c.x - r * 0.35f, c.y + r * 0.5f}, col, st);
    d->AddLine({c.x + r * 0.35f, c.y - r * 0.5f},
               {c.x + r * 0.9f, c.y}, col, st);
    d->AddLine({c.x + r * 0.9f, c.y},
               {c.x + r * 0.35f, c.y + r * 0.5f}, col, st);
    d->AddLine({c.x + r * 0.15f, c.y - r * 0.65f},
               {c.x - r * 0.15f, c.y + r * 0.65f}, col, st * 0.9f);
    break;
  }
  case Icon::Transform: {
    d->AddLine({c.x - r * 0.6f, c.y + r * 0.5f},
               {c.x + r * 0.85f, c.y + r * 0.5f}, col, st);
    d->AddLine({c.x - r * 0.6f, c.y + r * 0.5f},
               {c.x - r * 0.6f, c.y - r * 0.85f}, col, st);
    d->AddLine({c.x - r * 0.6f, c.y + r * 0.5f},
               {c.x + r * 0.35f, c.y - r * 0.35f}, col, st);
    d->AddCircleFilled({c.x - r * 0.6f, c.y + r * 0.5f}, st * 1.1f, col);
    break;
  }
  case Icon::Camera: {
    d->AddRect({c.x - r * 0.9f, c.y - r * 0.5f},
               {c.x + r * 0.35f, c.y + r * 0.5f}, col, 1.5f, 0, st);
    ImVec2 tri[] = {{c.x + r * 0.35f, c.y - r * 0.18f},
                    {c.x + r * 0.95f, c.y - r * 0.48f},
                    {c.x + r * 0.95f, c.y + r * 0.48f},
                    {c.x + r * 0.35f, c.y + r * 0.18f}};
    d->AddPolyline(tri, 4, col, ImDrawFlags_Closed, st);
    break;
  }
  case Icon::Folder:
  case Icon::FolderOpen: {
    ImVec2 pts[] = {{c.x - r * 0.92f, c.y - r * 0.68f},
                    {c.x - r * 0.22f, c.y - r * 0.68f},
                    {c.x - r * 0.02f, c.y - r * 0.42f},
                    {c.x + r * 0.92f, c.y - r * 0.42f},
                    {c.x + r * 0.92f, c.y + r * 0.68f},
                    {c.x - r * 0.92f, c.y + r * 0.68f}};
    if (icon == Icon::FolderOpen) {
      d->AddPolyline(pts, 6, col, ImDrawFlags_Closed, st);
      d->AddLine({c.x - r * 0.92f, c.y - r * 0.1f},
                 {c.x + r * 0.92f, c.y - r * 0.1f}, col, st * 0.85f);
    } else {
      d->AddConvexPolyFilled(pts, 6, col);
    }
    break;
  }
  case Icon::Image: {
    d->AddRect({c.x - r * 0.88f, c.y - r * 0.72f},
               {c.x + r * 0.88f, c.y + r * 0.72f}, col, 1.5f, 0, st);
    d->AddCircleFilled({c.x - r * 0.35f, c.y - r * 0.22f}, r * 0.18f, col, 8);
    ImVec2 m[] = {{c.x - r * 0.72f, c.y + r * 0.55f},
                  {c.x - r * 0.1f, c.y + r * 0.0f},
                  {c.x + r * 0.25f, c.y + r * 0.32f},
                  {c.x + r * 0.55f, c.y - r * 0.08f},
                  {c.x + r * 0.76f, c.y + r * 0.55f}};
    d->AddPolyline(m, 5, col, 0, st);
    break;
  }
  case Icon::Audio: {
    d->AddLine({c.x - r * 0.65f, c.y - r * 0.25f},
               {c.x - r * 0.65f, c.y + r * 0.25f}, col, st);
    d->AddLine({c.x - r * 0.22f, c.y - r * 0.75f},
               {c.x - r * 0.22f, c.y + r * 0.75f}, col, st);
    d->AddLine({c.x + r * 0.22f, c.y - r * 0.48f},
               {c.x + r * 0.22f, c.y + r * 0.48f}, col, st);
    d->AddLine({c.x + r * 0.65f, c.y - r * 0.82f},
               {c.x + r * 0.65f, c.y + r * 0.82f}, col, st);
    break;
  }
  case Icon::Font: {
    d->AddLine({c.x - r * 0.7f, c.y - r * 0.72f},
               {c.x + r * 0.7f, c.y - r * 0.72f}, col, st * 1.15f);
    d->AddLine({c.x, c.y - r * 0.72f}, {c.x, c.y + r * 0.8f}, col, st * 1.15f);
    d->AddLine({c.x - r * 0.35f, c.y + r * 0.8f},
               {c.x + r * 0.35f, c.y + r * 0.8f}, col, st);
    break;
  }
  case Icon::Project: {
    d->AddRect({c.x - r * 0.82f, c.y - r * 0.88f},
               {c.x + r * 0.82f, c.y + r * 0.88f}, col, 2.f, 0, st);
    d->AddTriangleFilled({c.x - r * 0.45f, c.y + r * 0.45f},
                         {c.x, c.y - r * 0.45f},
                         {c.x + r * 0.45f, c.y + r * 0.45f}, col);
    break;
  }
  case Icon::File: {
    ImVec2 pts[] = {{c.x - r * 0.68f, c.y - r * 0.88f},
                    {c.x + r * 0.25f, c.y - r * 0.88f},
                    {c.x + r * 0.68f, c.y - r * 0.45f},
                    {c.x + r * 0.68f, c.y + r * 0.88f},
                    {c.x - r * 0.68f, c.y + r * 0.88f}};
    d->AddPolyline(pts, 5, col, ImDrawFlags_Closed, st);
    d->AddLine({c.x + r * 0.25f, c.y - r * 0.88f},
               {c.x + r * 0.25f, c.y - r * 0.45f}, col, st * 0.85f);
    d->AddLine({c.x + r * 0.25f, c.y - r * 0.45f},
               {c.x + r * 0.68f, c.y - r * 0.45f}, col, st * 0.85f);
    break;
  }
  case Icon::Play: {
    d->AddTriangleFilled({c.x - r * 0.55f, c.y - r * 0.78f},
                         {c.x - r * 0.55f, c.y + r * 0.78f},
                         {c.x + r * 0.78f, c.y}, col);
    break;
  }
  case Icon::Pause: {
    d->AddRectFilled({c.x - r * 0.62f, c.y - r * 0.72f},
                     {c.x - r * 0.16f, c.y + r * 0.72f}, col, 1.f);
    d->AddRectFilled({c.x + r * 0.16f, c.y - r * 0.72f},
                     {c.x + r * 0.62f, c.y + r * 0.72f}, col, 1.f);
    break;
  }
  case Icon::Step: {
    d->AddTriangleFilled({c.x - r * 0.72f, c.y - r * 0.68f},
                         {c.x - r * 0.72f, c.y + r * 0.68f},
                         {c.x + r * 0.26f, c.y}, col);
    d->AddRectFilled({c.x + r * 0.36f, c.y - r * 0.68f},
                     {c.x + r * 0.68f, c.y + r * 0.68f}, col, 1.f);
    break;
  }
  case Icon::Stop: {
    d->AddRectFilled({c.x - r * 0.66f, c.y - r * 0.66f},
                     {c.x + r * 0.66f, c.y + r * 0.66f}, col, 1.5f);
    break;
  }
  case Icon::Move: {
    d->AddLine({c.x - r * 0.85f, c.y}, {c.x + r * 0.85f, c.y}, col, st);
    d->AddLine({c.x, c.y - r * 0.85f}, {c.x, c.y + r * 0.85f}, col, st);
    float a = r * 0.32f;
    d->AddTriangleFilled({c.x, c.y - r}, {c.x - a, c.y - r + a * 1.15f},
                         {c.x + a, c.y - r + a * 1.15f}, col);
    d->AddTriangleFilled({c.x, c.y + r}, {c.x - a, c.y + r - a * 1.15f},
                         {c.x + a, c.y + r - a * 1.15f}, col);
    d->AddTriangleFilled({c.x - r, c.y}, {c.x - r + a * 1.15f, c.y - a},
                         {c.x - r + a * 1.15f, c.y + a}, col);
    d->AddTriangleFilled({c.x + r, c.y}, {c.x + r - a * 1.15f, c.y - a},
                         {c.x + r - a * 1.15f, c.y + a}, col);
    break;
  }
  case Icon::Rotate: {
    d->PathArcTo(c, r * 0.78f, -kPi * 0.75f, kPi * 0.8f, 16);
    d->PathStroke(col, 0, st);
    float ax = c.x + std::cos(-kPi * 0.75f) * r * 0.78f;
    float ay = c.y + std::sin(-kPi * 0.75f) * r * 0.78f;
    d->AddTriangleFilled({ax - r * 0.1f, ay - r * 0.35f},
                         {ax - r * 0.25f, ay + r * 0.22f},
                         {ax + r * 0.32f, ay + r * 0.08f}, col);
    break;
  }
  case Icon::Scale: {
    d->AddRect({c.x - r * 0.82f, c.y - r * 0.2f},
               {c.x - r * 0.05f, c.y + r * 0.82f}, col, 1.f, 0, st);
    d->AddLine({c.x - r * 0.05f, c.y - r * 0.1f},
               {c.x + r * 0.8f, c.y - r * 0.8f}, col, st);
    d->AddLine({c.x + r * 0.25f, c.y - r * 0.8f},
               {c.x + r * 0.8f, c.y - r * 0.8f}, col, st);
    d->AddLine({c.x + r * 0.8f, c.y - r * 0.25f},
               {c.x + r * 0.8f, c.y - r * 0.8f}, col, st);
    break;
  }
  case Icon::Local: {
    d->AddRect({c.x - r * 0.52f, c.y - r * 0.52f},
               {c.x + r * 0.52f, c.y + r * 0.52f}, col, 1.f, 0, st);
    d->AddLine({c.x, c.y}, {c.x + r * 0.9f, c.y - r * 0.3f}, col, st);
    d->AddLine({c.x, c.y}, {c.x - r * 0.15f, c.y - r * 0.9f}, col, st);
    break;
  }
  case Icon::World: {
    d->AddCircle(c, r * 0.86f, col, 16, st);
    d->AddEllipse(c, {r * 0.38f, r * 0.86f}, col, 0.f, 12, st * 0.8f);
    d->AddLine({c.x - r * 0.84f, c.y}, {c.x + r * 0.84f, c.y}, col, st * 0.8f);
    break;
  }
  case Icon::Magnet: {
    d->PathArcTo({c.x, c.y - r * 0.05f}, r * 0.65f, 0.f, kPi, 12);
    d->PathStroke(col, 0, st * 1.25f);
    d->AddLine({c.x - r * 0.65f, c.y - r * 0.72f},
               {c.x - r * 0.65f, c.y - r * 0.05f}, col, st * 1.25f);
    d->AddLine({c.x + r * 0.65f, c.y - r * 0.72f},
               {c.x + r * 0.65f, c.y - r * 0.05f}, col, st * 1.25f);
    break;
  }
  case Icon::Grid: {
    float e = r * 0.82f;
    for (int i = -1; i <= 1; ++i) {
      float t = i * e * 0.85f;
      d->AddLine({c.x - e, c.y + t}, {c.x + e, c.y + t}, col, st * 0.85f);
      d->AddLine({c.x + t, c.y - e}, {c.x + t, c.y + e}, col, st * 0.85f);
    }
    break;
  }
  case Icon::BoxOutline: {
    d->AddRect({c.x - r * 0.82f, c.y - r * 0.82f},
               {c.x + r * 0.82f, c.y + r * 0.82f}, col, 1.f, 0, st);
    d->AddCircleFilled({c.x - r * 0.82f, c.y - r * 0.82f}, st, col);
    d->AddCircleFilled({c.x + r * 0.82f, c.y + r * 0.82f}, st, col);
    break;
  }
  case Icon::Eye:
  case Icon::EyeOff: {
    d->AddBezierQuadratic({c.x - r * 0.95f, c.y}, {c.x, c.y - r * 0.95f},
                          {c.x + r * 0.95f, c.y}, col, st);
    d->AddBezierQuadratic({c.x - r * 0.95f, c.y}, {c.x, c.y + r * 0.95f},
                          {c.x + r * 0.95f, c.y}, col, st);
    d->AddCircleFilled(c, r * 0.28f, col, 10);
    if (icon == Icon::EyeOff)
      d->AddLine({c.x - r * 0.85f, c.y + r * 0.72f},
                 {c.x + r * 0.85f, c.y - r * 0.72f}, col, st * 1.15f);
    break;
  }
  case Icon::Lock:
  case Icon::Unlock: {
    d->AddRect({c.x - r * 0.65f, c.y - r * 0.08f},
               {c.x + r * 0.65f, c.y + r * 0.82f}, col, 1.5f, 0, st);
    float offset = icon == Icon::Unlock ? r * 0.35f : 0.f;
    d->PathArcTo({c.x - offset * 0.4f, c.y - r * 0.15f}, r * 0.42f, kPi,
                 2.f * kPi, 10);
    d->PathStroke(col, 0, st);
    break;
  }
  case Icon::Pin: {
    d->AddCircle({c.x, c.y - r * 0.38f}, r * 0.36f, col, 10, st);
    d->AddLine({c.x, c.y - r * 0.02f}, {c.x, c.y + r * 0.85f}, col, st);
    d->AddLine({c.x - r * 0.48f, c.y + r * 0.18f},
               {c.x + r * 0.48f, c.y + r * 0.18f}, col, st);
    break;
  }
  case Icon::Search: {
    ImVec2 cc{c.x - r * 0.15f, c.y - r * 0.15f};
    d->AddCircle(cc, r * 0.56f, col, 14, st);
    d->AddLine({cc.x + r * 0.39f, cc.y + r * 0.39f},
               {c.x + r * 0.88f, c.y + r * 0.88f}, col, st * 1.2f);
    break;
  }
  case Icon::Plus: {
    d->AddLine({c.x - r * 0.72f, c.y}, {c.x + r * 0.72f, c.y}, col, st * 1.1f);
    d->AddLine({c.x, c.y - r * 0.72f}, {c.x, c.y + r * 0.72f}, col, st * 1.1f);
    break;
  }
  case Icon::Minus: {
    d->AddLine({c.x - r * 0.72f, c.y}, {c.x + r * 0.72f, c.y}, col, st * 1.1f);
    break;
  }
  case Icon::Trash: {
    d->AddLine({c.x - r * 0.75f, c.y - r * 0.48f},
               {c.x + r * 0.75f, c.y - r * 0.48f}, col, st);
    d->AddLine({c.x - r * 0.25f, c.y - r * 0.78f},
               {c.x + r * 0.25f, c.y - r * 0.78f}, col, st);
    d->AddRect({c.x - r * 0.58f, c.y - r * 0.48f},
               {c.x + r * 0.58f, c.y + r * 0.82f}, col, 1.f, 0, st);
    d->AddLine({c.x - r * 0.2f, c.y - r * 0.16f},
               {c.x - r * 0.2f, c.y + r * 0.52f}, col, st * 0.85f);
    d->AddLine({c.x + r * 0.2f, c.y - r * 0.16f},
               {c.x + r * 0.2f, c.y + r * 0.52f}, col, st * 0.85f);
    break;
  }
  case Icon::Copy: {
    d->AddRect({c.x - r * 0.3f, c.y - r * 0.3f},
               {c.x + r * 0.78f, c.y + r * 0.82f}, col, 1.5f, 0, st);
    d->AddLine({c.x - r * 0.76f, c.y - r * 0.78f},
               {c.x + r * 0.26f, c.y - r * 0.78f}, col, st);
    d->AddLine({c.x - r * 0.76f, c.y - r * 0.78f},
               {c.x - r * 0.76f, c.y + r * 0.26f}, col, st);
    break;
  }
  case Icon::Paste: {
    d->AddRect({c.x - r * 0.65f, c.y - r * 0.55f},
               {c.x + r * 0.65f, c.y + r * 0.85f}, col, 1.5f, 0, st);
    d->AddRectFilled({c.x - r * 0.35f, c.y - r * 0.82f},
                     {c.x + r * 0.35f, c.y - r * 0.38f}, col, 1.f);
    break;
  }
  case Icon::Reset: {
    d->PathArcTo(c, r * 0.74f, -kPi * 0.5f, kPi * 1.1f, 16);
    d->PathStroke(col, 0, st);
    d->AddTriangleFilled({c.x, c.y - r * 0.74f - r * 0.3f},
                         {c.x, c.y - r * 0.74f + r * 0.3f},
                         {c.x - r * 0.45f, c.y - r * 0.74f}, col);
    break;
  }
  case Icon::Edit: {
    d->AddLine({c.x - r * 0.68f, c.y + r * 0.7f},
               {c.x + r * 0.55f, c.y - r * 0.55f}, col, st * 1.4f);
    d->AddLine({c.x - r * 0.82f, c.y + r * 0.82f},
               {c.x - r * 0.38f, c.y + r * 0.72f}, col, st);
    break;
  }
  case Icon::Settings: {
    d->AddCircle(c, r * 0.35f, col, 12, st);
    d->AddCircle(c, r * 0.68f, col, 12, st * 0.9f);
    for (int i = 0; i < 6; ++i) {
      float a = i * (kPi / 3.f);
      d->AddLine({c.x + std::cos(a) * r * 0.68f, c.y + std::sin(a) * r * 0.68f},
                 {c.x + std::cos(a) * r * 0.95f, c.y + std::sin(a) * r * 0.95f},
                 col, st * 1.35f);
    }
    break;
  }
  case Icon::Save: {
    d->AddRect({c.x - r * 0.78f, c.y - r * 0.78f},
               {c.x + r * 0.78f, c.y + r * 0.78f}, col, 1.5f, 0, st);
    d->AddRect({c.x - r * 0.4f, c.y - r * 0.78f},
               {c.x + r * 0.35f, c.y - r * 0.22f}, col, 0.f, 0, st * 0.85f);
    d->AddRect({c.x - r * 0.46f, c.y + r * 0.14f},
               {c.x + r * 0.46f, c.y + r * 0.78f}, col, 0.f, 0, st * 0.85f);
    break;
  }
  case Icon::Build: {
    d->AddRect({c.x - r * 0.78f, c.y - r * 0.1f},
               {c.x + r * 0.78f, c.y + r * 0.8f}, col, 1.5f, 0, st);
    d->AddLine({c.x, c.y - r * 0.88f}, {c.x, c.y + r * 0.22f}, col, st);
    d->AddLine({c.x - r * 0.38f, c.y - r * 0.12f}, {c.x, c.y + r * 0.26f}, col,
               st);
    d->AddLine({c.x + r * 0.38f, c.y - r * 0.12f}, {c.x, c.y + r * 0.26f}, col,
               st);
    break;
  }
  case Icon::Refresh: {
    d->PathArcTo(c, r * 0.72f, -kPi * 0.8f, kPi * 0.7f, 14);
    d->PathStroke(col, 0, st);
    float a = kPi * 0.7f;
    ImVec2 p{c.x + std::cos(a) * r * 0.72f, c.y + std::sin(a) * r * 0.72f};
    d->AddTriangleFilled({p.x - r * 0.25f, p.y - r * 0.22f},
                         {p.x + r * 0.22f, p.y - r * 0.15f},
                         {p.x + r * 0.05f, p.y + r * 0.3f}, col);
    break;
  }
  case Icon::Back: {
    d->AddLine({c.x + r * 0.45f, c.y - r * 0.65f},
               {c.x - r * 0.4f, c.y}, col, st * 1.15f);
    d->AddLine({c.x - r * 0.4f, c.y},
               {c.x + r * 0.45f, c.y + r * 0.65f}, col, st * 1.15f);
    break;
  }
  case Icon::Forward: {
    d->AddLine({c.x - r * 0.45f, c.y - r * 0.65f},
               {c.x + r * 0.4f, c.y}, col, st * 1.15f);
    d->AddLine({c.x + r * 0.4f, c.y},
               {c.x - r * 0.45f, c.y + r * 0.65f}, col, st * 1.15f);
    break;
  }
  case Icon::Up: {
    d->AddLine({c.x - r * 0.62f, c.y + r * 0.32f},
               {c.x, c.y - r * 0.42f}, col, st * 1.15f);
    d->AddLine({c.x, c.y - r * 0.42f},
               {c.x + r * 0.62f, c.y + r * 0.32f}, col, st * 1.15f);
    break;
  }
  case Icon::ListView: {
    for (int i = -1; i <= 1; ++i) {
      float y = c.y + i * r * 0.56f;
      d->AddRectFilled({c.x - r * 0.85f, y - st * 0.6f},
                       {c.x - r * 0.55f, y + st * 0.6f}, col);
      d->AddLine({c.x - r * 0.28f, y}, {c.x + r * 0.85f, y}, col, st);
    }
    break;
  }
  case Icon::GridView: {
    float g = r * 0.16f;
    d->AddRectFilled({c.x - r * 0.8f, c.y - r * 0.8f}, {c.x - g, c.y - g}, col, 1.f);
    d->AddRectFilled({c.x + g, c.y - r * 0.8f}, {c.x + r * 0.8f, c.y - g}, col, 1.f);
    d->AddRectFilled({c.x - r * 0.8f, c.y + g}, {c.x - g, c.y + r * 0.8f}, col, 1.f);
    d->AddRectFilled({c.x + g, c.y + g}, {c.x + r * 0.8f, c.y + r * 0.8f}, col, 1.f);
    break;
  }
  case Icon::ExternalLink: {
    d->AddRect({c.x - r * 0.78f, c.y - r * 0.28f},
               {c.x + r * 0.28f, c.y + r * 0.78f}, col, 1.f, 0, st);
    d->AddLine({c.x - r * 0.15f, c.y + r * 0.15f},
               {c.x + r * 0.78f, c.y - r * 0.78f}, col, st);
    d->AddLine({c.x + r * 0.18f, c.y - r * 0.78f},
               {c.x + r * 0.78f, c.y - r * 0.78f}, col, st);
    d->AddLine({c.x + r * 0.78f, c.y - r * 0.18f},
               {c.x + r * 0.78f, c.y - r * 0.78f}, col, st);
    break;
  }
  case Icon::Info: {
    d->AddCircle(c, r * 0.86f, col, 14, st);
    d->AddCircleFilled({c.x, c.y - r * 0.34f}, st * 0.75f, col);
    d->AddLine({c.x, c.y - r * 0.04f}, {c.x, c.y + r * 0.46f}, col, st * 1.1f);
    break;
  }
  case Icon::Warning: {
    d->AddTriangle({c.x, c.y - r * 0.88f}, {c.x - r * 0.92f, c.y + r * 0.78f},
                   {c.x + r * 0.92f, c.y + r * 0.78f}, col, st);
    d->AddLine({c.x, c.y - r * 0.26f}, {c.x, c.y + r * 0.26f}, col, st * 1.1f);
    d->AddCircleFilled({c.x, c.y + r * 0.52f}, st * 0.7f, col);
    break;
  }
  case Icon::Error: {
    d->AddCircle(c, r * 0.86f, col, 14, st);
    d->AddLine({c.x - r * 0.38f, c.y - r * 0.38f},
               {c.x + r * 0.38f, c.y + r * 0.38f}, col, st * 1.1f);
    d->AddLine({c.x + r * 0.38f, c.y - r * 0.38f},
               {c.x - r * 0.38f, c.y + r * 0.38f}, col, st * 1.1f);
    break;
  }
  case Icon::Terminal: {
    d->AddRect({c.x - r * 0.88f, c.y - r * 0.72f},
               {c.x + r * 0.88f, c.y + r * 0.72f}, col, 1.5f, 0, st);
    d->AddLine({c.x - r * 0.52f, c.y - r * 0.28f},
               {c.x - r * 0.14f, c.y}, col, st);
    d->AddLine({c.x - r * 0.14f, c.y},
               {c.x - r * 0.52f, c.y + r * 0.28f}, col, st);
    d->AddLine({c.x + r * 0.08f, c.y + r * 0.28f},
               {c.x + r * 0.55f, c.y + r * 0.28f}, col, st);
    break;
  }
  case Icon::Vulkan: {
    d->AddTriangleFilled({c.x - r * 0.78f, c.y - r * 0.72f},
                         {c.x, c.y + r * 0.82f},
                         {c.x + r * 0.78f, c.y - r * 0.72f}, col);
    break;
  }
  case Icon::Maximize: {
    float e = r * 0.76f;
    d->AddRect({c.x - e, c.y - e}, {c.x + e, c.y + e}, col, 1.f, 0, st);
    d->AddLine({c.x - e, c.y - e * 0.4f}, {c.x + e, c.y - e * 0.4f}, col, st);
    break;
  }
  case Icon::Restore: {
    float e = r * 0.56f;
    d->AddRect({c.x - e * 1.15f, c.y - e * 0.45f},
               {c.x + e * 0.55f, c.y + e * 1.2f}, col, 1.f, 0, st);
    d->AddLine({c.x - e * 0.45f, c.y - e * 1.1f},
               {c.x + e * 1.15f, c.y - e * 1.1f}, col, st);
    d->AddLine({c.x + e * 1.15f, c.y - e * 1.1f},
               {c.x + e * 1.15f, c.y + e * 0.55f}, col, st);
    break;
  }
  case Icon::ChevronRight: {
    d->AddLine({c.x - r * 0.28f, c.y - r * 0.55f},
               {c.x + r * 0.36f, c.y}, col, st);
    d->AddLine({c.x + r * 0.36f, c.y},
               {c.x - r * 0.28f, c.y + r * 0.55f}, col, st);
    break;
  }
  case Icon::ChevronDown: {
    d->AddLine({c.x - r * 0.55f, c.y - r * 0.26f},
               {c.x, c.y + r * 0.34f}, col, st);
    d->AddLine({c.x, c.y + r * 0.34f},
               {c.x + r * 0.55f, c.y - r * 0.26f}, col, st);
    break;
  }
  case Icon::More: {
    d->AddCircleFilled({c.x, c.y - r * 0.6f}, r * 0.17f, col);
    d->AddCircleFilled(c, r * 0.17f, col);
    d->AddCircleFilled({c.x, c.y + r * 0.6f}, r * 0.17f, col);
    break;
  }
  case Icon::Check: {
    d->AddLine({c.x - r * 0.68f, c.y + r * 0.04f},
               {c.x - r * 0.16f, c.y + r * 0.56f}, col, st * 1.25f);
    d->AddLine({c.x - r * 0.16f, c.y + r * 0.56f},
               {c.x + r * 0.72f, c.y - r * 0.52f}, col, st * 1.25f);
    break;
  }
  case Icon::Close: {
    d->AddLine({c.x - r * 0.6f, c.y - r * 0.6f},
               {c.x + r * 0.6f, c.y + r * 0.6f}, col, st * 1.1f);
    d->AddLine({c.x + r * 0.6f, c.y - r * 0.6f},
               {c.x - r * 0.6f, c.y + r * 0.6f}, col, st * 1.1f);
    break;
  }
  case Icon::Link: {
    d->AddRect({c.x - r * 0.88f, c.y - r * 0.36f},
               {c.x + r * 0.1f, c.y + r * 0.36f}, col, r * 0.36f, 0, st);
    d->AddRect({c.x - r * 0.1f, c.y - r * 0.36f},
               {c.x + r * 0.88f, c.y + r * 0.36f}, col, r * 0.36f, 0, st);
    break;
  }
  case Icon::Unlink: {
    d->AddLine({c.x - r * 0.75f, c.y + r * 0.65f},
               {c.x + r * 0.75f, c.y - r * 0.65f}, col, st);
    d->AddRect({c.x - r * 0.88f, c.y - r * 0.32f},
               {c.x - r * 0.15f, c.y + r * 0.32f}, col, r * 0.28f, 0, st);
    d->AddRect({c.x + r * 0.15f, c.y - r * 0.32f},
               {c.x + r * 0.88f, c.y + r * 0.32f}, col, r * 0.28f, 0, st);
    break;
  }
  case Icon::Layers: {
    ImVec2 top[] = {{c.x, c.y - r * 0.78f}, {c.x + r * 0.88f, c.y - r * 0.26f},
                    {c.x, c.y + r * 0.22f}, {c.x - r * 0.88f, c.y - r * 0.26f}};
    d->AddPolyline(top, 4, col, ImDrawFlags_Closed, st);
    d->AddLine({c.x - r * 0.85f, c.y + r * 0.26f}, {c.x, c.y + r * 0.76f}, col, st);
    d->AddLine({c.x, c.y + r * 0.76f}, {c.x + r * 0.85f, c.y + r * 0.26f}, col, st);
    break;
  }
  case Icon::Tag: {
    ImVec2 pts[] = {{c.x - r * 0.82f, c.y - r * 0.76f},
                    {c.x + r * 0.08f, c.y - r * 0.76f},
                    {c.x + r * 0.86f, c.y + r * 0.02f},
                    {c.x + r * 0.02f, c.y + r * 0.86f},
                    {c.x - r * 0.82f, c.y + r * 0.02f}};
    d->AddPolyline(pts, 5, col, ImDrawFlags_Closed, st);
    d->AddCircleFilled({c.x - r * 0.36f, c.y - r * 0.32f}, r * 0.16f, col);
    break;
  }
  case Icon::Clear: {
    d->AddLine({c.x - r * 0.78f, c.y - r * 0.48f},
               {c.x + r * 0.78f, c.y - r * 0.48f}, col, st);
    d->AddLine({c.x - r * 0.78f, c.y}, {c.x + r * 0.42f, c.y}, col, st);
    d->AddLine({c.x - r * 0.78f, c.y + r * 0.48f},
               {c.x + r * 0.08f, c.y + r * 0.48f}, col, st);
    d->AddLine({c.x + r * 0.35f, c.y + r * 0.25f},
               {c.x + r * 0.82f, c.y + r * 0.72f}, col, st);
    d->AddLine({c.x + r * 0.82f, c.y + r * 0.25f},
               {c.x + r * 0.35f, c.y + r * 0.72f}, col, st);
    break;
  }
  case Icon::Focus: {
    float e = r * 0.82f, l = r * 0.38f;
    d->AddLine({c.x - e, c.y - e}, {c.x - e + l, c.y - e}, col, st);
    d->AddLine({c.x - e, c.y - e}, {c.x - e, c.y - e + l}, col, st);
    d->AddLine({c.x + e, c.y - e}, {c.x + e - l, c.y - e}, col, st);
    d->AddLine({c.x + e, c.y - e}, {c.x + e, c.y - e + l}, col, st);
    d->AddLine({c.x - e, c.y + e}, {c.x - e + l, c.y + e}, col, st);
    d->AddLine({c.x - e, c.y + e}, {c.x - e, c.y + e - l}, col, st);
    d->AddLine({c.x + e, c.y + e}, {c.x + e - l, c.y + e}, col, st);
    d->AddLine({c.x + e, c.y + e}, {c.x + e, c.y + e - l}, col, st);
    d->AddCircleFilled(c, r * 0.2f, col, 8);
    break;
  }
  case Icon::Download: {
    d->AddLine({c.x, c.y - r * 0.8f}, {c.x, c.y + r * 0.32f}, col, st);
    d->AddLine({c.x - r * 0.42f, c.y - r * 0.08f}, {c.x, c.y + r * 0.36f}, col,
               st);
    d->AddLine({c.x + r * 0.42f, c.y - r * 0.08f}, {c.x, c.y + r * 0.36f}, col,
               st);
    d->AddLine({c.x - r * 0.72f, c.y + r * 0.74f},
               {c.x + r * 0.72f, c.y + r * 0.74f}, col, st);
    break;
  }
  }
}

bool iconButton(const char *id, Icon icon, float size, ImU32 iconColor,
                bool active, const char *tooltip) {
  ImGui::PushID(id);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, 0});
  if (active) {
    ImVec4 ac = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
    ImGui::PushStyleColor(ImGuiCol_Button, {ac.x, ac.y, ac.z, 0.24f});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, {ac.x, ac.y, ac.z, 0.34f});
    ImGui::PushStyleColor(ImGuiCol_Border, {ac.x, ac.y, ac.z, 0.65f});
  } else {
    ImGui::PushStyleColor(ImGuiCol_Button, {0, 0, 0, 0});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
    ImGui::PushStyleColor(ImGuiCol_Border, {0, 0, 0, 0});
  }
  bool clicked = ImGui::Button("##ibtn", {size, size});
  ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  drawIcon(ImGui::GetWindowDrawList(), icon,
           {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f}, size * 0.64f, iconColor);
  ImGui::PopStyleColor(3);
  ImGui::PopStyleVar();
  if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    ImGui::SetTooltip("%s", tooltip);
  ImGui::PopID();
  return clicked;
}

} // namespace fr
