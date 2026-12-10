# Energy snapshot fixtures

`v1/*.json` are shared by every producer and consumer of `smarthome.energy.snapshot/1`. Each file holds a transport payload (`snapshot`, or `null` when nothing was received), the consumer's clock (`now`) and config, and the `expect`ed display state.

- **Producer test:** given the fixture's source situation, emit exactly `snapshot`.
- **Consumer test:** given `snapshot`, `now` and `config`, reach exactly `expect`.
- The Python reference consumer (`tools/energy_contract.py`) is tested against these in `hmi/tests/unit/test_energy_contract.py`. The firmware consumer must run the same files before it is accepted.

`update_v1/*.json` are shared by every producer and consumer of `smarthome.energy.update/1`, the single live MQTT message ([contract](../../../hmi/docs/architecture/energy-update-contract.md)). Each holds the payload bytes (`payload`, `payload_hex` or `null`), its age, the source timeout and the `expect`ed display state. The Python reference consumer (`tools/energy_update.py`) is tested against them in `hmi/tests/unit/test_energy_update_contract.py`.

Do not edit an `expect` to make a consumer pass; change the contract first. Never add real readings or identifiers here.
