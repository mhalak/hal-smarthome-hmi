# Security policy

## Scope

This project can drive building equipment (HVAC, VRF, energy metering) from an ESP32 touch panel. For that reason:

- Unfinished behaviour that could control equipment is disabled and unreachable by default.
- Commissioning, manifest delivery and write paths need an explicitly installed authority; without one they stay silent.
- A successful flash only proves a write; any release needs cold-boot, display and touch checks on real hardware.

## Reporting a vulnerability

Please do not open a public issue for a security problem. Use the repository's private vulnerability reporting
(Security tab, "Report a vulnerability") when available; the maintainers will acknowledge reports there.

Include the affected component, version or commit, and a minimal way to reproduce. Never include real credentials,
network addresses or floor plans of a private installation.

## Supported versions

Only the latest commit on `main` is supported before v1.0.
