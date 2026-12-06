// LovyanGFX device for ESP32-3248S035 (CYD 3.5"): ST7796 320x480 on HSPI + XPT2046 or GT911.
// Owner: W2. Every board-specific constant can be overridden with a -D build flag (see below).
#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

// ---- Panel tuning (override via build_flags if colors/orientation look wrong) ----
// 80 MHz works because SCLK/MOSI/MISO/CS are the HSPI IOMUX pins (14/13/12/15): halves the
// full-frame transfer (480x320x2 B: ~61 ms @40 MHz -> ~31 ms). If the panel shows noise/garbage,
// build with -DLCD_SPI_FREQ_WRITE=40000000.
#ifndef LCD_SPI_FREQ_WRITE
#define LCD_SPI_FREQ_WRITE 80000000
#endif
#ifndef LCD_SPI_FREQ_READ
#define LCD_SPI_FREQ_READ 16000000
#endif
#ifndef LCD_INVERT
#define LCD_INVERT false         // set true if blacks look white
#endif
#ifndef LCD_RGB_ORDER
#define LCD_RGB_ORDER false      // set true if red/blue are swapped
#endif

// ---- Touch tuning ----
#ifndef TOUCH_OFFSET_ROTATION
#define TOUCH_OFFSET_ROTATION 2  // 0..7; 2 = 180° vs. the panel (this board mounts the touch layer inverted); unused with runtime calibration
#endif
// XPT2046 raw range (panel-native portrait axes). Runtime calibration (stored in NVS) overrides it.
#ifndef TOUCH_X_MIN
#define TOUCH_X_MIN 300
#endif
#ifndef TOUCH_X_MAX
#define TOUCH_X_MAX 3900
#endif
#ifndef TOUCH_Y_MIN
#define TOUCH_Y_MIN 300
#endif
#ifndef TOUCH_Y_MAX
#define TOUCH_Y_MAX 3900
#endif

class LGFX_CYD35 : public lgfx::LGFX_Device {
  lgfx::Panel_ST7796 _panel;
  lgfx::Bus_SPI      _bus;
  lgfx::Light_PWM    _light;
#if defined(TOUCH_CAPACITIVE) && TOUCH_CAPACITIVE
  lgfx::Touch_GT911  _touch;
#else
  lgfx::Touch_XPT2046 _touch;
#endif

public:
  LGFX_CYD35() {
    {
      auto cfg = _bus.config();
      cfg.spi_host    = SPI2_HOST;          // HSPI
      cfg.spi_mode    = 0;
      cfg.freq_write  = LCD_SPI_FREQ_WRITE;
      cfg.freq_read   = LCD_SPI_FREQ_READ;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = 14;
      cfg.pin_mosi    = 13;
      cfg.pin_miso    = 12;
      cfg.pin_dc      = 2;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs           = 15;
      cfg.pin_rst          = -1;            // tied to EN
      cfg.pin_busy         = -1;
      cfg.panel_width      = 320;
      cfg.panel_height     = 480;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.offset_rotation  = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable         = true;
      cfg.invert           = LCD_INVERT;
      cfg.rgb_order        = LCD_RGB_ORDER;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = true;          // XPT2046 shares HSPI on the resistive board
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl      = 27;
      cfg.invert      = false;
      cfg.freq        = 12000;
      cfg.pwm_channel = 7;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    {
      auto cfg = _touch.config();
#if defined(TOUCH_CAPACITIVE) && TOUCH_CAPACITIVE
      cfg.x_min           = 0;
      cfg.x_max           = 319;
      cfg.y_min           = 0;
      cfg.y_max           = 479;
      cfg.pin_int         = 21;
      cfg.pin_rst         = 25;
      cfg.bus_shared      = false;
      cfg.offset_rotation = TOUCH_OFFSET_ROTATION;
      cfg.i2c_port        = 1;              // I2C_NUM_1: keeps Arduino Wire (I2C0) free
      cfg.i2c_addr        = 0x5D;           // driver falls back to 0x14 automatically
      cfg.pin_sda         = 33;
      cfg.pin_scl         = 32;
      cfg.freq            = 400000;
#else
      cfg.x_min           = TOUCH_X_MIN;
      cfg.x_max           = TOUCH_X_MAX;
      cfg.y_min           = TOUCH_Y_MIN;
      cfg.y_max           = TOUCH_Y_MAX;
      cfg.pin_int         = 36;
      cfg.bus_shared      = true;
      cfg.offset_rotation = TOUCH_OFFSET_ROTATION;
      cfg.spi_host        = SPI2_HOST;
      cfg.freq            = 1000000;
      cfg.pin_sclk        = 14;
      cfg.pin_mosi        = 13;
      cfg.pin_miso        = 12;
      cfg.pin_cs          = 33;
#endif
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }
    setPanel(&_panel);
  }
};
