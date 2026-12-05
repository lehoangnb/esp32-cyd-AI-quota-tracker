// Open-Meteo weather fetcher (CONTRACT §5). Times requested as unix epoch (timeformat=unixtime).
#include "fetchers.h"
#include "http_util.h"
#include "net.h"
#include "config.h"

bool weather_fetch() {
  float lat, lon;
  bool imperial;
  {
    StateGuard g;
    const AppConfig& c = config_get();
    lat = c.lat; lon = c.lon; imperial = c.imperial;
  }
  char url[512];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day,weather_code,"
           "wind_speed_10m,wind_direction_10m,pressure_msl,uv_index"
           "&hourly=temperature_2m,precipitation_probability,weather_code"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,sunrise,sunset"
           "&timezone=auto&forecast_days=5&forecast_hours=24&timeformat=unixtime%s",
           lat, lon, imperial ? "&temperature_unit=fahrenheit&wind_speed_unit=mph" : "");

  JsonDocument filter;
  filter["current"] = true;
  filter["hourly"] = true;
  filter["daily"] = true;
  JsonDocument doc;
  char err[48];
  int code = https_get_json(url, nullptr, 0, doc, filter, err, sizeof(err));
  if (code != 200 || !doc["current"].is<JsonObjectConst>()) {
    if (code == 200) strlcpy(err, "bad response", sizeof(err));
    log_w("weather: %s", err);
    StateGuard g;
    strlcpy(g_state.weather.error, err, sizeof(g_state.weather.error));
    g_state.rev_weather++;
    return false;
  }

  JsonObjectConst cur = doc["current"];
  JsonObjectConst hr = doc["hourly"];
  JsonObjectConst dy = doc["daily"];
  uint32_t now = net_now();

  StateGuard g;
  WeatherData& w = g_state.weather;
  w.temp     = json_float(cur["temperature_2m"], NAN);
  w.feels    = json_float(cur["apparent_temperature"], NAN);
  w.hum      = (uint8_t)json_float(cur["relative_humidity_2m"], 0);
  w.is_day   = json_float(cur["is_day"], 1) != 0;
  w.code     = (uint8_t)json_float(cur["weather_code"], 0);
  w.wind     = json_float(cur["wind_speed_10m"], NAN);
  w.wind_dir = (uint16_t)json_float(cur["wind_direction_10m"], 0);
  w.pressure = json_float(cur["pressure_msl"], NAN);
  w.uv       = json_float(cur["uv_index"], NAN);

  JsonArrayConst ht = hr["time"], htemp = hr["temperature_2m"], hpop = hr["precipitation_probability"],
                 hcode = hr["weather_code"];
  uint8_t n = 0;
  for (size_t i = 0; i < ht.size() && n < WX_HOURLY_N; i++, n++) {
    WxHourly& h = w.hourly[n];
    h.t    = json_u32(ht[i]);
    h.temp = json_float(htemp[i], NAN);
    h.pop  = (uint8_t)json_float(hpop[i], 0);
    h.code = (uint8_t)json_float(hcode[i], 0);
  }
  w.hourly_n = n;

  JsonArrayConst dt = dy["time"];
  n = 0;
  for (size_t i = 0; i < dt.size() && n < WX_DAILY_N; i++, n++) {
    WxDaily& d = w.daily[n];
    d.t       = json_u32(dt[i]);
    d.code    = (uint8_t)json_float(dy["weather_code"][i], 0);
    d.tmax    = json_float(dy["temperature_2m_max"][i], NAN);
    d.tmin    = json_float(dy["temperature_2m_min"][i], NAN);
    d.pop     = (uint8_t)json_float(dy["precipitation_probability_max"][i], 0);
    d.sunrise = json_u32(dy["sunrise"][i]);
    d.sunset  = json_u32(dy["sunset"][i]);
  }
  w.daily_n = n;

  w.ok = true;
  w.error[0] = 0;
  w.updated = now ? now : (uint32_t)time(nullptr);
  g_state.rev_weather++;
  log_i("weather ok: %.1f code=%u", w.temp, w.code);
  return true;
}
