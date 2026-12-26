LYNRA DISPLAY V6 - ESP-IDF 4.4.7 / PlatformIO

Copy main.c, st7735.c, st7735.h, lynra_display.c, lynra_display.h and
CMakeLists.txt into tft_test/src. Keep existing platformio.ini and sdkconfig.
V4/V5 SPI/GPIO/init/rotation and ASCII font table are unchanged.
The driver now renders the six Turkish accented uppercase glyphs.

Display module API:
  st7735_init(&config);                   // once
  lynra_display_set_layout(LYNRA_LAYOUT_1/2/3/4);
  lynra_display_config_field(index, &field_config); // zero-based index 0..3
  lynra_display_set_uint32(index, value); // or int32, float, bool, text
  lynra_display_set_color(index, 0xF800); // RGB565; does not clear value
  lynra_display_update(&state);          // cache standard data, render visible page
  lynra_display_show(LYNRA_SCREEN_CUSTOM); // switch using latest cached data
  lynra_display_show(LYNRA_SCREEN_STANDARD);
  lynra_display_set_rotation(0..3);       // call update after rotation
  lynra_display_clear_field_value(index); // displays -- on next render

Setters copy configuration/data and don't write SPI. Color changes redraw the
value only; no redraw for an unchanged displayed value and color.
Reconfiguring a field again clears its old value.
Wrong index/type is rejected. A missing value shows --; nonfinite float shows
ERR. A value that cannot fit at scale 1 shows OVF. Titles/units that do not
fit are shortened by whole characters and ellipsis. Units align bottom-right.
Layout 3: full-width field 0 above side-by-side fields 1 and 2.
Titles: 24 glyphs max; units: 12; text: 32. UTF-8 capacities expanded in
lynra_field_config_t; recompile all callers. ASCII + precomposed Turkish
letters (uppercase and lowercase, shown in uppercase); lowercase ASCII
uses the existing uppercase glyphs. No other Unicode or combining marks.
For direct UTF-8 drawing use st7735_draw_text, not st7735_draw_char.
Font scales 1..3, decimals 0..6. Bool displays ON/OFF.
Numeric values are not calculated, reset, or retained across power cycles
by the display. All calls from one display task; no internal timer.

Demo: policy, standard_seconds, custom_seconds in main.c control selection.
Default MIX: 1 second STANDARD + 2 seconds CUSTOM.
Layout changes every 6 seconds: 1, 2, 3, 4. Rotation every 24 seconds.
Field 3 alternates BOOL/TEXT depending on rotation, so both are tested.
Field 0 value is held two ticks, independently changes green/red.
For always standard/custom select DEMO_STANDARD or DEMO_CUSTOM.
All source files are UTF-8.

Validation: host GCC strict compilation of driver, display and demo (mock
headers); mock display tests over all 16 orientation/layout combinations,
type validation, caching, hidden updates, overflow, UTF-8 fitting,
right alignment and color-only redraw. Actual driver SPI mock verifies
one address window per Turkish glyph and upper/lower glyph mapping.
Actual ESP-IDF compilation and physical display verification remain to be done.
