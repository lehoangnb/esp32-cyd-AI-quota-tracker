// Vector weather icons: drawn at render time in a 100x100 unit space scaled to the object size.
// One plain lv_obj per icon (no image data, no FS). W2.
#include "ui_icons.h"
#include "ui_internal.h"
#include "ui_theme.h"

#define COL_CLOUD       lv_color_hex(0xDCE3EE)
#define COL_CLOUD_RAIN  lv_color_hex(0xAEB8C9)
#define COL_CLOUD_DARK  lv_color_hex(0x6B778D)
#define COL_CLOUD_STORM lv_color_hex(0x7F8AA0)
#define COL_MOON        lv_color_hex(0xE6E9F2)
#define COL_FOG         lv_color_hex(0x94A3B8)
#define COL_SNOW        lv_color_hex(0xF1F5F9)

WxKind wx_kind(uint8_t c) {
  switch (c) {
    case 0:  return WX_CLEAR;
    case 1:  return WX_MOSTLY_CLEAR;
    case 2:  return WX_PARTLY;
    case 3:  return WX_OVERCAST;
    case 45: case 48: return WX_FOG;
    case 51: case 53: case 55: return WX_DRIZZLE;
    case 56: case 57: case 66: case 67: return WX_FREEZING;
    case 61: case 63: case 65: return WX_RAIN;
    case 71: case 73: case 75: case 77: case 85: case 86: return WX_SNOW;
    case 80: case 81: case 82: return WX_SHOWERS;
    case 95: case 96: case 99: return WX_THUNDER;
    default: return WX_UNKNOWN;
  }
}

const char* wx_text(uint8_t c) {
  switch (c) {
    case 0:  return tr("Clear sky", "Trời quang");
    case 1:  return tr("Mainly clear", "Ít mây");
    case 2:  return tr("Partly cloudy", "Mây rải rác");
    case 3:  return tr("Overcast", "Nhiều mây");
    case 45: return tr("Fog", "Sương mù");
    case 48: return tr("Rime fog", "Sương giá");
    case 51: return tr("Light drizzle", "Mưa phùn nhẹ");
    case 53: return tr("Drizzle", "Mưa phùn");
    case 55: return tr("Dense drizzle", "Mưa phùn dày");
    case 56: case 57: return tr("Freezing drizzle", "Mưa phùn lạnh");
    case 61: return tr("Light rain", "Mưa nhỏ");
    case 63: return tr("Rain", "Mưa");
    case 65: return tr("Heavy rain", "Mưa to");
    case 66: case 67: return tr("Freezing rain", "Mưa băng");
    case 71: return tr("Light snow", "Tuyết nhẹ");
    case 73: return tr("Snow", "Tuyết");
    case 75: return tr("Heavy snow", "Tuyết dày");
    case 77: return tr("Snow grains", "Hạt tuyết");
    case 80: return tr("Light showers", "Mưa rào nhẹ");
    case 81: return tr("Showers", "Mưa rào");
    case 82: return tr("Heavy showers", "Mưa rào to");
    case 85: case 86: return tr("Snow showers", "Mưa tuyết");
    case 95: return tr("Thunderstorm", "Dông");
    case 96: case 99: return tr("Storm + hail", "Dông, mưa đá");
    default: return tr("Unknown", "Không rõ");
  }
}

// ---------------------------------------------------------------------------------------------
namespace {
struct Pen {
  lv_draw_ctx_t* ctx;
  lv_coord_t x0, y0;
  int32_t sz;
  // transform for sub-drawings (cloud placement): unit -> unit
  int32_t ox = 0, oy = 0, s100 = 100;

  lv_coord_t X(int32_t u) const { return x0 + (lv_coord_t)(((ox + u * s100 / 100) * sz) / 100); }
  lv_coord_t Y(int32_t u) const { return y0 + (lv_coord_t)(((oy + u * s100 / 100) * sz) / 100); }
  lv_coord_t L(int32_t u) const { lv_coord_t v = (lv_coord_t)((u * s100 / 100) * sz / 100); return v < 1 ? 1 : v; }

  void circle(int32_t cx, int32_t cy, int32_t r, lv_color_t c) const {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = c;
    d.bg_opa = LV_OPA_COVER;
    lv_area_t a;
    lv_coord_t rr = L(r);
    a.x1 = X(cx) - rr; a.x2 = X(cx) + rr;
    a.y1 = Y(cy) - rr; a.y2 = Y(cy) + rr;
    lv_draw_rect(ctx, &d, &a);
  }
  void rrect(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t r, lv_color_t c) const {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = L(r);
    d.bg_color = c;
    d.bg_opa = LV_OPA_COVER;
    lv_area_t a;
    a.x1 = X(x1); a.x2 = X(x2); a.y1 = Y(y1); a.y2 = Y(y2);
    lv_draw_rect(ctx, &d, &a);
  }
  void line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t w, lv_color_t c) const {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = L(w);
    d.round_start = 1;
    d.round_end = 1;
    lv_point_t p1 = {X(x1), Y(y1)}, p2 = {X(x2), Y(y2)};
    lv_draw_line(ctx, &d, &p1, &p2);
  }
  void tri(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy, lv_color_t c) const {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.bg_opa = LV_OPA_COVER;
    lv_point_t p[3] = {{X(ax), Y(ay)}, {X(bx), Y(by)}, {X(cx), Y(cy)}};
    lv_draw_triangle(ctx, &d, p);
  }
};

void draw_sun(const Pen& p, int32_t cx, int32_t cy, int32_t r) {
  // 8 rays (unit vectors * 1000)
  static const int16_t V[8][2] = {{1000, 0}, {707, 707}, {0, 1000}, {-707, 707},
                                  {-1000, 0}, {-707, -707}, {0, -1000}, {707, -707}};
  const int32_t r1 = r + r * 45 / 100, r2 = r + r * 85 / 100;
  const int32_t w = r / 4 < 3 ? 3 : r / 4;
  for (auto& v : V)
    p.line(cx + v[0] * r1 / 1000, cy + v[1] * r1 / 1000, cx + v[0] * r2 / 1000, cy + v[1] * r2 / 1000, w, C_SUN);
  p.circle(cx, cy, r, C_SUN);
}

void draw_moon(const Pen& p, int32_t cx, int32_t cy, int32_t r) {
  lv_area_t occ;
  lv_coord_t rr = p.L(r * 85 / 100);
  lv_coord_t ocx = p.X(cx + r * 50 / 100), ocy = p.Y(cy - r * 40 / 100);
  occ.x1 = ocx - rr; occ.x2 = ocx + rr; occ.y1 = ocy - rr; occ.y2 = ocy + rr;
  lv_draw_mask_radius_param_t mp;
  lv_draw_mask_radius_init(&mp, &occ, LV_RADIUS_CIRCLE, true);
  int16_t id = lv_draw_mask_add(&mp, NULL);
  p.circle(cx, cy, r, COL_MOON);
  lv_draw_mask_free_param(&mp);
  lv_draw_mask_remove_id(id);
}

void draw_cloud(Pen p, int32_t ox, int32_t oy, int32_t s100, lv_color_t c) {
  p.ox = ox; p.oy = oy; p.s100 = s100;
  p.rrect(16, 50, 86, 78, 14, c);
  p.circle(35, 52, 16, c);
  p.circle(57, 43, 22, c);
  p.circle(76, 56, 13, c);
}

void draw_drops(const Pen& p, int n, int32_t len, int32_t w) {
  static const int16_t X[4] = {30, 48, 66, 39};
  static const int16_t Y[4] = {74, 78, 74, 88};
  for (int i = 0; i < n && i < 4; i++) p.line(X[i], Y[i], X[i] - len / 3, Y[i] + len, w, C_RAIN);
}

void draw_flakes(const Pen& p, int n) {
  static const int16_t X[4] = {32, 52, 70, 42};
  static const int16_t Y[4] = {78, 84, 78, 94};
  for (int i = 0; i < n && i < 4; i++) p.circle(X[i], Y[i], 5, COL_SNOW);
}

void draw_icon(const Pen& p, WxKind k, bool day) {
  switch (k) {
    case WX_CLEAR:
      if (day) draw_sun(p, 50, 50, 22);
      else draw_moon(p, 50, 50, 30);
      break;
    case WX_MOSTLY_CLEAR:
      if (day) draw_sun(p, 44, 42, 19);
      else draw_moon(p, 44, 42, 26);
      draw_cloud(p, 40, 44, 56, COL_CLOUD);
      break;
    case WX_PARTLY:
      if (day) draw_sun(p, 36, 34, 15);
      else draw_moon(p, 38, 34, 20);
      draw_cloud(p, 8, 10, 88, COL_CLOUD);
      break;
    case WX_OVERCAST:
      draw_cloud(p, 18, -14, 78, COL_CLOUD_DARK);
      draw_cloud(p, 0, 6, 92, COL_CLOUD);
      break;
    case WX_FOG:
      draw_cloud(p, 6, -12, 88, COL_FOG);
      p.line(18, 74, 82, 74, 5, COL_FOG);
      p.line(26, 84, 90, 84, 5, COL_FOG);
      p.line(12, 94, 70, 94, 5, COL_FOG);
      break;
    case WX_DRIZZLE:
      draw_cloud(p, 0, -12, 100, COL_CLOUD_RAIN);
      draw_drops(p, 4, 6, 5);
      break;
    case WX_RAIN:
      draw_cloud(p, 0, -12, 100, COL_CLOUD_RAIN);
      draw_drops(p, 3, 14, 5);
      break;
    case WX_SHOWERS:
      if (day) draw_sun(p, 30, 26, 13);
      draw_cloud(p, 4, -6, 94, COL_CLOUD_RAIN);
      draw_drops(p, 3, 12, 5);
      break;
    case WX_FREEZING:
      draw_cloud(p, 0, -12, 100, COL_CLOUD_RAIN);
      draw_drops(p, 1, 12, 5);
      draw_flakes(p, 3);
      break;
    case WX_SNOW:
      draw_cloud(p, 0, -12, 100, COL_CLOUD);
      draw_flakes(p, 4);
      break;
    case WX_THUNDER:
      draw_cloud(p, 0, -14, 100, COL_CLOUD_STORM);
      p.tri(62, 56, 38, 82, 58, 78, C_SUN);
      p.tri(46, 72, 66, 70, 42, 98, C_SUN);
      break;
    default:
      draw_cloud(p, 6, 0, 88, C_MUTED);
      break;
  }
}

void icon_draw_cb(lv_event_t* e) {
  lv_obj_t* obj = lv_event_get_target(e);
  uintptr_t ud = (uintptr_t)lv_obj_get_user_data(obj);
  Pen p;
  p.ctx = lv_event_get_draw_ctx(e);
  p.x0 = obj->coords.x1;
  p.y0 = obj->coords.y1;
  p.sz = lv_obj_get_width(obj);
  const bool valid = (ud >> 9) & 1;
  const bool day = (ud >> 8) & 1;
  draw_icon(p, valid ? wx_kind(ud & 0xFF) : WX_UNKNOWN, day);
}
}  // namespace

lv_obj_t* wx_icon_create(lv_obj_t* parent, lv_coord_t size) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, size, size);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_user_data(o, (void*)(uintptr_t)0);
  lv_obj_add_event_cb(o, icon_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  return o;
}

void wx_icon_set(lv_obj_t* icon, uint8_t code, bool is_day, bool valid) {
  if (!icon) return;
  uintptr_t ud = code | (is_day ? 1u << 8 : 0) | (valid ? 1u << 9 : 0);
  if ((uintptr_t)lv_obj_get_user_data(icon) == ud) return;
  lv_obj_set_user_data(icon, (void*)ud);
  lv_obj_invalidate(icon);
}
