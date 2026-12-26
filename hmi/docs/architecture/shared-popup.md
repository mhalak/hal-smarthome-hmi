# Shared detail popup

Use [hmi_popup.h](../../firmware/components/application/gui_framework/hmi_popup.h)
from the LVGL thread. Create one instance per owning view and reuse it for all
of the view's items. The owner supplies data and severity colours. The framework
owns layout, touch interception, scrolling, closing and widget reuse.

```c
static hmi_popup_t popup;

/* Once during view creation */
hmi_popup_create(&popup, parent, NULL, product_ui_note_input);

/* On selection or a visible item's telemetry update */
const hmi_popup_config_t spec = {
    .title = "Storage",
    .status = "OK",
    .status_color = 0x65D2A7,
    .rows = {
        {.kind = HMI_POPUP_FIELD, .name = "Device", .value = "Local"},
        {.kind = HMI_POPUP_RANGE, .name = "Space used", .value = "6 / 10 GB",
         .percent = 60, .color = 0x65D2A7},
        {.kind = HMI_POPUP_SECONDARY, .name = "Free space", .value = "4 GB", .divider = true},
        {.kind = HMI_POPUP_NOTE, .value = "Last complete sample."}
    }
};
hmi_popup_show(&popup, &spec);
```

- A zero-initialised configuration holds up to ten rows. The first unused row ends the list. Set `name_width` for longer keys. All values in a popup share this offset.
- A range without a value string shows its percentage in the value column. With a value string, the percentage sits at the right edge. Use `NAN` for an unavailable ratio. A known zero shows 0.0%. The bar stops at 100% and the text can exceed 100%.
- The view chooses the threshold colours. A low tank level and a high used-life ratio can have different meanings. Avoid turning a missing sensor reading into a zero.
- Set `alert` and `alert_color` for a warning that stays visible in the header when the body scrolls. A modal covers its parent content area, leaving dashboard navigation reachable.
- Set `disabled_action` and `footer_hint` to show a service action that has no handler. Omit them to hide the footer.
- For two or three discrete commands set captions and colours in the commands array.
  A null handler disables only its own button. A different popup configuration
  removes all handlers. The owner checks command availability at dispatch.
- Strings are borrowed during the call only. The optional title font, instance and input hook must outlive the screen. Refresh only while `hmi_popup_visible(&popup)` is true. Call `hmi_popup_close(&popup)` before changing the selection and on page exit. An update of the current selection preserves scroll position.

Water uses this template for all eight pipe elements. See
[water_overview.c](../../firmware/components/application/water/water_overview.c)
for meter fields, filter ranges, softener percentages and unavailable readings.

Cabinet uses one instance for every diagram node. After creation it sets
`field_font` and `secondary_font` to fonts with additional Latin glyphs for
imported labels and warnings. Both pointers must remain valid for the screen
lifetime. Leave them null to retain the default Montserrat 16 and 14 styles.
