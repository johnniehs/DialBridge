#pragma once
// 本文件在极简表盘命名空间内引入。像素只写入当前刷新区域，不分配整屏图像。
#include "DialColors.h"

// 灰色与橙色扇面由图形库先画好，刻度和指针稍后才画。
// 只替换扇面内部的颜色，保留图形库在边缘生成的抗锯齿像素。
static void shadeScale(lv_event_t *event) {
  auto ctx = lv_event_get_draw_ctx(event);
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_target(event), &area);
  const int cx = area.x1 + 229, cy = area.y1 + 229;
  const int stride = lv_area_get_width(ctx->buf_area);
  const auto gray = lv_color_hex(0x283239).full, orange = lv_color_hex(0xb94b22).full;
  auto pixels = static_cast<lv_color_t *>(ctx->buf);
  for (int y = ctx->clip_area->y1; y <= ctx->clip_area->y2 && y <= cy + 115; ++y) {
    const int dy = y - cy;
    auto row = pixels + (y - ctx->buf_area->y1) * stride;
    for (int x = ctx->clip_area->x1; x <= ctx->clip_area->x2; ++x) {
      const int dx = x - cx;
      const unsigned ring = ((dx * dx + dy * dy) >> 8) - 96u;
      if (ring >= 112) continue;
      auto &p = row[x - ctx->buf_area->x1];
      if (p.full != gray && p.full != orange) continue;
      // 使用相对坐标，翻页时细小色阶纹理随表盘一起移动。
      const unsigned cell = ((y-area.y1)&3)*4 + ((x-area.x1)&3);
      p.full = dialColors[p.full == orange][ring][cell];
    }
  }
}

// 根据指针的实际包围框绘制。宽端平切，细端以小半圆结束。
// 只有尖端外侧少量像素需要开方，长边直接用垂直距离抗锯齿。
static void drawNeedle(lv_event_t *event) {
  auto ctx = lv_event_get_draw_ctx(event);
  lv_area_t box;
  lv_obj_get_coords(lv_event_get_target(event), &box);
  int x0 = box.x1 + ends[0].x, y0 = box.y1 + ends[0].y;
  const float dx = ends[1].x - ends[0].x, dy = ends[1].y - ends[0].y;
  const float length = sqrtf(dx*dx + dy*dy);
  if (length < 1.f) return;
  const float ux = dx/length, uy = dy/length, slope = 2.55f/length;
  auto pixels = static_cast<lv_color_t *>(ctx->buf);
  const int stride = lv_area_get_width(ctx->buf_area);
  for (int y = ctx->clip_area->y1; y <= ctx->clip_area->y2; ++y) {
    auto row = pixels + (y - ctx->buf_area->y1)*stride;
    for (int x = ctx->clip_area->x1; x <= ctx->clip_area->x2; ++x) {
      const float along = (x-x0)*ux + (y-y0)*uy;
      const float side = fabsf((x-x0)*uy - (y-y0)*ux);
      if (side >= 4.5f || along < -4.5f || along > length+2.f) continue;
      const float beyond = along - length;
      float alpha = beyond > 0 ? 1.95f - sqrtf(side*side+beyond*beyond)
                               : 4.5f - slope*std::max(0.f,along) - side;
      alpha = std::min(along+4.5f,alpha);
      if (alpha <= 0) continue;
      auto &p = row[x - ctx->buf_area->x1];
      p = lv_color_mix(lv_color_hex(0xff3b37),p,lv_opa_t(255*std::min(1.f,alpha)));
    }
  }
}

// 电量变化时更新底部进度弧的端点。
static float endX, endY;
// 只在车辆电量变化时更新前景色，灰色底轨与皮肤不受影响。
static lv_color_t chargeArcColor;


// 按投影判断像素处于弧线内还是端部。
// 仅处理屏幕底部的小矩形，时速更新不会主动重绘这里。
static void drawProgress(lv_event_t *event) {
  auto ctx = lv_event_get_draw_ctx(event);
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_target(event), &area);
  const int cx=area.x1+164, cy=area.y1-137;
  const int stride=lv_area_get_width(ctx->buf_area);
  auto pixels=static_cast<lv_color_t *>(ctx->buf);
  // 半径为二百一十四像素，起点位于左下方的一百三十八度。
  constexpr float sx=-159.033f, sy=143.194f;
  for(int y=ctx->clip_area->y1;y<=ctx->clip_area->y2;++y) {
    auto row=pixels+(y-ctx->buf_area->y1)*stride;
    int dy=y-cy;
    for(int x=ctx->clip_area->x1;x<=ctx->clip_area->x2;++x) {
      int dx=x-cx, r2=dx*dx+dy*dy;
      if(r2<210*210 || r2>218*218) continue;
      float distance;
      if(dx*sy<dy*sx)
        distance=sqrtf((dx-sx)*(dx-sx)+(dy-sy)*(dy-sy));
      else if(dx*endY>dy*endX)
        distance=sqrtf((dx-endX)*(dx-endX)+(dy-endY)*(dy-endY));
      else
        distance=fabsf(sqrtf(float(r2))-214.f);
      if(distance>=4.f)continue;
      auto &p=row[x-ctx->buf_area->x1];
      // 沿弧线边缘逐渐降低前景色权重，让边界平滑过渡到底轨。
      p=lv_color_mix(chargeArcColor,p,lv_opa_t(255*std::min(1.f,4.f-distance)));
    }
  }
}

// 一个控件内绘制三次同一字形，比另外创建三个文字控件节省内存。
// 字符起点与控件左边相差五个像素，计入字形自身的留白后，首个亮点落在中线。
static void drawUnit(lv_event_t *event) {
  auto ctx = lv_event_get_draw_ctx(event);
  lv_area_t box;
  lv_obj_get_coords(lv_event_get_target(event), &box);
  lv_draw_label_dsc_t style;
  lv_draw_label_dsc_init(&style);
  style.font = &lv_font_montserrat_22;
  style.color = lv_color_hex(0xe6e6e6);
  box.x1 += 5;
  box.y1 += (34 - style.font->line_height) / 2;
  lv_draw_label(ctx, &style, &box, "km/h", nullptr);
  ++box.x1;
  lv_draw_label(ctx, &style, &box, "km/h", nullptr);
  --box.x1;
  ++box.y1;
  lv_draw_label(ctx, &style, &box, "km/h", nullptr);
}
