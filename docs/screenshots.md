# SmartHome HMI screenshot gallery

[← Project home](../README.md) · [Guides](README.md) · [Run the previews](getting-started.md)

These are screenshots of the application running with synthetic inputs. Seven frames use the LVGL views at 800 × 480. The last image uses Climate Lab in a browser with the bundled example site. No installed system, private floor plan or live sensor data appears here.

## Energy

[Read the Energy guide](features/energy.md)

**Power and consumers.** Solar supplies the house and exports the surplus.

![Simulated 5 kW solar production, 2.5 kW house demand and 2.5 kW export](assets/screenshots/consumers_kw.png)

**Phase currents.** A separate scenario shows the current on each phase and the imbalance.

![Simulated phase readings with the A toggle selected](assets/screenshots/phases_amps.png)

**History.** A missing signal leaves a gap. The markers show when its quality changed.

![Simulated chart with offline and invalid intervals](assets/screenshots/history_events.png)

**Event detail.** Selecting the affected interval reveals a 47-second outage and recovery.

![Simulated House signal outage detail](assets/screenshots/history_detail.png)

## Water

[Read the Water guide](features/water.md)

The simulator includes sample filter life, service records, valve status and multiple detectors. See the [live contract](../hmi/docs/architecture/water-update-contract.md) for what the panel can receive today.

![Water simulator with filter states, leak detectors and maintenance log](assets/screenshots/water.png)

## Cabinet

[Follow the kitchen circuit](features/cabinet.md)

The bench inventory starts with 13 matches. Search for X150A to find the kettle.

![Cabinet simulator inventory before searching](assets/screenshots/cabinet.png)

One search result, one kitchen branch, two suspects. The coffee machine shares the meter.

![Selected kitchen load and branch details for meter M 1](assets/screenshots/kettle.png)

## Climate Lab

[Explore the current frontend and planned dashboards](features/climate.md)

The [example site](../examples/site/README.md) has three measured rooms on each floor. The first floor averages 0.7 °C warmer. This is the current Overview in demo mode.

![Climate Lab demo house and two floor averages](assets/screenshots/climate.png)

## Render sources

The panel views use the [host preview configuration](../hmi/preview/README.md) and simulator data at [8877dd2](https://github.com/mhalak/hal-smarthome-hmi/tree/8877dd24c9baef61620121801456cb9b3deb2920). The standard renderer produces the Energy frames. A temporary host harness also mounted the [Water](../hmi/firmware/components/application/water/water_overview.c) and [Cabinet](../hmi/firmware/components/application/cabinet/cabinet_overview.c) views and selected the example kitchen load. Climate Lab was built with `--site examples/site`.
