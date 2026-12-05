#pragma once
#include "ui_internal.h"
#include "ui_theme.h"

// Same LVGL QR helper and white quiet zone as the System screen.
inline lv_obj_t* ui_login_qr(lv_obj_t* parent, lv_coord_t size) {
  lv_obj_t* qr=lv_qrcode_create(parent,size,lv_color_hex(0x0B1020),lv_color_white());
  lv_obj_set_style_border_color(qr,lv_color_white(),0);
  lv_obj_set_style_border_width(qr,5,0);
  lv_obj_set_style_radius(qr,4,0);
  lv_obj_clear_flag(qr,LV_OBJ_FLAG_CLICKABLE);
  return qr;
}
struct UiAuthPanel {
  lv_obj_t *box=nullptr, *label=nullptr, *qr=nullptr;
  char uri[96]="";
  bool compact=false;
};
inline void ui_auth_build(UiAuthPanel& panel,lv_obj_t* parent,lv_coord_t x,lv_coord_t y,
                          lv_coord_t width,lv_coord_t height,bool compact) {
  panel=UiAuthPanel(); panel.compact=compact;
  panel.box=lv_obj_create(parent); lv_obj_remove_style_all(panel.box);
  lv_obj_set_pos(panel.box,x,y); lv_obj_set_size(panel.box,width,height);
  lv_obj_set_style_bg_color(panel.box,C_CARD,0); lv_obj_set_style_bg_opa(panel.box,LV_OPA_COVER,0);
  lv_obj_clear_flag(panel.box,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
  panel.label=ui_label(panel.box,compact?FONT_20:FONT_28,C_TEXT,"Login in WebUI");
  lv_obj_set_width(panel.label,width); lv_label_set_long_mode(panel.label,LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(panel.label,LV_TEXT_ALIGN_CENTER,0);
  lv_obj_align(panel.label,LV_ALIGN_CENTER,0,0);
  panel.qr=ui_login_qr(panel.box,compact?70:96);
  lv_obj_align(panel.qr,LV_ALIGN_RIGHT_MID,-4,0);
  lv_obj_add_flag(panel.qr,LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(panel.box,LV_OBJ_FLAG_HIDDEN);
}
inline void ui_auth_update(UiAuthPanel& panel,Provider p) {
  const AuthInfoLite& a=g_ui.auth[p];
  bool device=g_ui.cfg.enabled[p] && g_ui.cfg.mode[p]==MODE_DEVICE;
  bool pending=device && a.state==AUTH_S_PENDING;
  bool login=device && (a.state==AUTH_S_NONE || a.state==AUTH_S_ERROR);
  if(!pending && !login) { lv_obj_add_flag(panel.box,LV_OBJ_FLAG_HIDDEN); return; }
  lv_obj_clear_flag(panel.box,LV_OBJ_FLAG_HIDDEN);
  const auto& l=g_ui.login;
  bool code=pending && l.slot==p && p==PROV_CODEX && l.user_code[0] && l.verification_uri[0];
  if(code) {
    lv_obj_set_width(panel.label,lv_obj_get_width(panel.box)-(panel.compact?78:106));
    lv_obj_align(panel.label,LV_ALIGN_LEFT_MID,0,0); ui_set_text(panel.label,l.user_code);
    if(strcmp(panel.uri,l.verification_uri)) {
      strlcpy(panel.uri,l.verification_uri,sizeof(panel.uri));
      lv_qrcode_update(panel.qr,panel.uri,strlen(panel.uri));
    }
    lv_obj_clear_flag(panel.qr,LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(panel.qr,LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(panel.label,lv_obj_get_width(panel.box));
    lv_obj_align(panel.label,LV_ALIGN_CENTER,0,0);
    ui_set_text(panel.label,login?"Login in WebUI":"Continue in WebUI");
  }
}
