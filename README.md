![SmartHome HMI by HAL Systems](docs/assets/banner.png)

# SmartHome HMI

**The kettle has some explaining to do.**

*Powered by HAL Systems.*

You walk past the electrical cabinet and see a two-kilowatt spike. Is the house importing power? Did the solar inverter go quiet? Or is somebody making tea?

SmartHome HMI puts a 7-inch touchscreen on the cabinet so you can follow power and water use and find your way around the wiring. Climate Lab already compares rooms and floors in Home Assistant. Heating, Cooling and Ventilation are planned as three paired dashboards, each available at the cabinet and in Home Assistant.

> [!WARNING]
> **Development preview.** Features and data contracts can change. Some screens use simulated data or require a specific build. Review the [current limits](docs/known_limitations.md) before connecting equipment. Start with the host previews. This repository does not provide a production-ready installation.

[Get started](docs/getting-started.md) · [All guides](docs/README.md) · [Troubleshooting](docs/troubleshooting.md) · [Architecture](docs/architecture/README.md)

## On the panel

[![Energy simulator showing solar production, grid export, house demand and consumers](docs/assets/screenshots/consumers_kw.png)](docs/features/energy.md)

*Rendered with the panel’s LVGL code and synthetic readings. Solar produces 5 kW. The house uses half and exports the rest.*

[See all simulated screens](docs/screenshots.md) · [Try the previews](docs/getting-started.md)

## What can it do?

<a name="feature-energy"></a>

<table>
  <tr>
    <td width="132" valign="middle"><a href="docs/features/energy.md"><img src="docs/assets/illustrations/energy.png" width="120" alt="A robot questions a steaming kettle"></a></td>
    <td valign="middle">
      <h3>Energy — The kettle has some explaining to do.</h3>
      <p>Follow power between the grid, solar panels, battery and house. Switch to phase currents or tap a gap in the chart to find out what the meter actually reported.</p>
      <p><a href="docs/features/energy.md">Read the power chart →</a></p>
    </td>
  </tr>
</table>

<a name="feature-water"></a>

<table>
  <tr>
    <td width="132" valign="middle"><a href="docs/features/water.md"><img src="docs/assets/illustrations/water.webp" width="120" alt="A robot shelters under a dripping tap"></a></td>
    <td valign="middle">
      <h3>Water — The drip has requested anonymity.</h3>
      <p>Read flow, consumption and leak status independently. A silent meter, a dry detector and a closed valve are three different claims.</p>
      <p><a href="docs/features/water.md">Check a Water reading →</a></p>
    </td>
  </tr>
</table>

<a name="feature-cabinet"></a>

<table>
  <tr>
    <td width="132" valign="middle"><a href="docs/features/cabinet.md"><img src="docs/assets/illustrations/cabinet-monster.webp" width="120" alt="A tiny robot tames a towering electrical cabinet with breaker teeth and cable tentacles using the touchscreen"></a></td>
    <td valign="middle">
      <h3>Cabinet — Tame the beast behind the door.</h3>
      <p>It has a hundred teeth, a thousand cable tentacles and one weakness. You can search it. Use the HMI to trace a circuit from a familiar appliance back to its breaker and meter.</p>
      <p><a href="docs/features/cabinet.md">Explore a branch →</a></p>
    </td>
  </tr>
</table>

<a name="feature-climate"></a>

<table>
  <tr>
    <td width="132" valign="middle"><a href="docs/features/climate.md"><img src="docs/assets/illustrations/climate.webp" width="120" alt="A robot between a warm upstairs and a cold downstairs"></a></td>
    <td valign="middle">
      <h3>Climate Lab — Upstairs has declared its own climate.</h3>
      <p>Compare floors in Home Assistant today. The plan pairs each Heating, Cooling and Ventilation dashboard on the panel with its own Home Assistant dashboard. Your slippers can stay on.</p>
      <p><a href="docs/features/climate.md">Compare floors in Home Assistant →</a></p>
    </td>
  </tr>
</table>

## Want to try it?

| I have… | Start here |
| --- | --- |
| A computer and five minutes of curiosity | [Render the panel on a host](docs/getting-started.md#preview-the-panel) |
| A Home Assistant test setup | [Try the synthetic house](docs/getting-started.md#try-climate-lab) |
| A Waveshare ESP32-S3-Touch-LCD-7 | [Firmware variants and panel checks](docs/getting-started.md#prepare-a-panel) |
| A broker and a telemetry publisher | [Connect Energy and Water](docs/telemetry.md) |
| Strong opinions about software layers | [Open the V4 diagram](docs/architecture/README.md) |

## What's changed?

[Development notes](docs/changelog.md) · [Merged changes](https://github.com/mhalak/hal-smarthome-hmi/pulls?q=is%3Apr+is%3Amerged) · [Open issues](https://github.com/mhalak/hal-smarthome-hmi/issues)

## The fine print

The [panel firmware](hmi/README.md) and [Home Assistant frontend](ha/README.md) are built and deployed independently. Keep private floor plans, topic maps, credentials and backups out of Git. See the [security policy](SECURITY.md) and [Apache 2.0 license](LICENSE).

### Who wrote all this?

Humans set the requirements and check the hardware. AI tools help with development, tests, illustrations and documentation. Neither dashboard needs an AI subscription to run. The robot in the pictures is still waiting for its first expense claim to clear.
