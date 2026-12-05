# Climate Lab — test installation

Use a Home Assistant instance you administer and explicitly authorize for testing. Confirm the target, artifact revision and scope before installing anything. Do not assume network addresses, paths or entity identifiers.

1. Build the selected revision from a clean checkout with `python tools/build_ha.py`. For evaluation use the synthetic example profile. Inspect the generated manifest and archive contents.
2. Back up the affected dashboard and resource configuration. Keep any real building geometry and bindings private. Home Assistant's `/local/` files may be served without authentication; never place private site data there. Stop if private data would be exposed.
3. Copy only `www/smarthome-climate.js` from the HA artifact into the HA configuration's `www/smarthome-ui/climate/` directory. Register a JavaScript module resource at `/local/smarthome-ui/climate/smarthome-climate.js?v=<revision>` using the instance's existing resource mechanism. Update only that resource on subsequent installations.
4. Create a separate Climate Lab dashboard using the generated `climate-dashboard.yaml`. Preserve existing custom geometry, zone and explicit entity bindings when updating. Never infer entity identifiers, overwrite unrelated dashboards or change automations, Recorder or climate settings.
5. Verify the Overview and configured floor tabs, map/label visibility, unavailable readings, history and time controls, layout on a narrow viewport and the absence of console errors. Confirm live and demo data stay separate. Use synthetic readings or verified local bindings and ensure the card remains read-only.
6. Record the revision, affected components and smoke-test results. If verification fails, revert only the affected resource and dashboard to the backed-up configuration. Never alter unrelated resources or HMI firmware.

A green build or merge does not authorize installation or equipment control. Keep live configuration, installation records, credentials and screenshots containing private data outside public issues and repositories.
