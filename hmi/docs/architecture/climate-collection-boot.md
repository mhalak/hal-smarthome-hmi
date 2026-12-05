# Shared climate schema and bench boot — #53 / #72

One trusted climate.zones v1 schema defines temperature (F32 C), humidity
(F32 %), measured setpoint (F32 C), valve feedback (BOOL), and required floor
TEXT metadata. These are telemetry fields, not commands. Heating and VRF
will consume the same zone collection. Bench and production have identical
field identities but distinct writer/read policy: only SIMULATOR can write
bench values, only TRANSPORT can write production values. Production schema
is defined, but no production instances, ranges or commissioning are enabled.

At bench startup, System Manager registers the fixed Energy simulator
entities before creating the Configuration Manager. The synthetic dynamic
reservation is handles 4..35, physical words 10000..11055, stride 33; fixed
Energy handles 1..3 reserved. These addresses are test-only, not a suggested
production assignment. Bench never starts real communication. The configured
record budget is 4096 bytes; actual NVS capacity and timing need on-board
validation. Dedicated namespace/key hmi_bench/climate_v1 is read through
I-STORAGE before the GUI starts. A verified absent record seeds two explicitly
synthetic zones at revision 1. An existing valid record is restored, not
overwritten. Corruption, incompatible schema, unavailable storage or failed
seed is logged as unavailable; no erase or reset. No repeated boot writes
for a valid record. The manager owns the record for the firmware lifetime.

Host test uses the real Configuration Manager and GMR with injected durable
storage. It verifies distinct producer rights, first boot, arbitrary manifest
replacement, stable identity after reboot, missing values on restore and no
overwrite of a corrupted record. Explorer discovers the registered climate
fields immediately without changes to its widget inventory. Production
startup is unchanged. Existing Heating/VRF visual demo scenarios remain
separate until the common collection query and shared view migration;
no claim that climate telemetry already flows through GMR to those views.
Next: bounded copied manifest/zone query under a lifecycle fence, common
climate reader and simulator publisher, safe explicit deployment reservation
and commissioning configuration. No physical flash or production change.
