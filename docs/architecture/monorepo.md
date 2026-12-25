# Repository boundaries

## Current layout

This repository owns the panel firmware, host tools, reference artwork, communication contracts and the [display presence blueprint](../../ha/blueprints/hmi_display_presence.yaml). The HA frontend has an independent checkout and release schedule. Firmware builds and host verification must work with a clean public checkout and no access to private repositories.

The [design snapshot](../../shared/README.md) contains only reusable colors and temperature bands. Update the reviewed files and their lock together. A design update does not trigger deployment. Site-specific topics, layouts, credentials, backups and generated site artwork stay outside Git.

## History

[ADR-001](https://github.com/mhalak/hal-smarthome-hmi/blob/32831d7277a0a8f684c9e37d9b0b1d3cdfb5330a/docs/architecture/monorepo.md) describes the earlier shared repository. The original issue history and published commits remain available.
