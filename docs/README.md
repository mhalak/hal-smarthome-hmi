# SmartHome HMI guides

[← Project home](../README.md)

## Start here

1. [Preview the panel or the house](getting-started.md) using synthetic data.
2. [Check available features](known_limitations.md) before choosing a build.
3. [Prepare MQTT telemetry](telemetry.md) and compare messages with the panel.
4. [Troubleshoot a symptom](troubleshooting.md) or [review recent changes](changelog.md).

## Explore the features

[Browse the synthetic screenshot gallery](screenshots.md)

| Guide | What you'll learn |
| --- | --- |
| [Energy](features/energy.md) | Read the power chart |
| [Water](features/water.md) | Check a Water reading |
| [Cabinet](features/cabinet.md) | Explore a branch |
| [Climate Lab](features/climate.md) | Compare floors in Home Assistant |

## Set up a test installation

- **Panel** — [Firmware layout](../hmi/README.md), [host renderer](../hmi/preview/README.md), [communication settings and backup](../hmi/docs/runbooks/live_mqtt.md).
- **Home Assistant** — [Synthetic site](../examples/site/README.md), [build and configuration](../ha/README.md), [deployment and rollback](../ha/docs/deployment.md).
- **Publisher** — [Energy v1](../hmi/docs/architecture/energy-update-contract.md) and [Water v1](../hmi/docs/architecture/water-update-contract.md).

## For contributors

Use [internal panel diagnostics](development/panel-diagnostics.md) while developing features. Start with the [architecture tour](architecture/README.md), then follow the [component interfaces](../hmi/docs/architecture/component-interfaces.md) and [firmware source map](../hmi/firmware/components/README.md). Check the [shared design resources](../shared/README.md) and [product boundaries](architecture/monorepo.md) before changing both products.

Use the [development agreement](../AGENTS.md) for tests and review. Report vulnerabilities through the [security policy](../SECURITY.md). Keep examples synthetic.
