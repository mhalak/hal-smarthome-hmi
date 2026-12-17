# Inside SmartHome HMI

[← Guides](../README.md) · [V4 specification](../../hmi/docs/architecture/layered-software-architecture.md) · [Component contracts](../../hmi/docs/architecture/component-interfaces.md)

## Read the diagram

![Approved V4 layers from application through GMR, communication, graphics, platform services and BSP to the Waveshare board](../../hmi/docs/architecture/layered-software-architecture-v4.svg)

The diagram shows permitted interfaces. Read vertically across a shared boundary. Neighbours on the same row do not automatically depend on each other. The asterisks describe the original proposal. System Manager and Diagnostics now have implementations. A standalone History Service remains planned.

## Follow a reading

Suppose the publisher reports `grid_w = -1200`. The communication layer handles the MQTT packet. GMR is the firmware's shared registry for current values, metadata and quality. Energy reads a snapshot and shows 1.2 kW of export. The dashboard can do this without knowing the broker topic.

Water uses a dedicated GMR snapshot port. A complete replacement changes all the Water fields together. Its freshness clock is independent of Energy. The Energy chart keeps its own history, so an old point can remain visible after a current reading has expired.

| Question | Where to look |
| --- | --- |
| Who receives the packet? | [ESP MQTT driver](../../hmi/firmware/components/communication/esp/comm_mqtt_driver.c) |
| How can applications read values? | [GMR data API](../../hmi/firmware/components/gmr/include/gmr_data.h) |
| Where does Energy consume its snapshot? | [Energy live model](../../hmi/firmware/components/application/energy/energy_live.c) |
| Where does Water expire? | [Water snapshot storage](../../hmi/firmware/components/gmr/src/gmr_water.cpp) |
| Which pages are built and selected? | [GUI composition](../../hmi/firmware/components/application/gui_framework/product_ui.c) |

## Follow a tap

The board support package (BSP) and graphics adapter deliver touch events to LVGL. The GUI selects a page or opens a chart detail. LVGL renders the changed area through the display driver. Browsing the panel sends no equipment command.

## Follow a boot

Logger starts first, then Diagnostics, then System Manager coordinates the rest of startup. This lets early checkpoints survive a failure to reach the GUI within that boot. See [early diagnostics](../../hmi/docs/architecture/early-diagnostics.md) for the limits of persistence.

## Where the boundaries matter

- MQTT and Modbus RTU are alternative transport paths in V4. The live setup in this guide uses MQTT. There is no automatic failover.
- GMR has no dependency on the GUI or transport drivers. The [source map](../../hmi/firmware/components/README.md) describes the implementation and dependency checks.
- [Hardware readiness](../../hmi/docs/architecture/hardware-readiness-scope.md) records a milestone at a particular revision. Use the [current feature table](../known_limitations.md) for availability.
- [Climate Lab](../../ha/README.md) runs in Home Assistant. The [repository decision](monorepo.md) explains its independent build and deployment.
