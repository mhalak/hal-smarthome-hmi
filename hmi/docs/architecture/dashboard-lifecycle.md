# Dashboard lifecycle and navigation — #72

The GUI framework now owns a portable bounded dashboard registry
(hmi_dashboard.h). One fixed registry contains at most eight descriptors in
registration order. Each descriptor supplies a stable ID, context, required
create/activate callbacks and optional deactivate/update/dismiss-details
callbacks. IDs and contexts are borrowed for the GUI lifetime; all calls
occur on the LVGL thread (or under the adapter lock during startup).
Callbacks must not reenter the registry. No heap allocation, transport,
BSP or LVGL dependency in the lifecycle model.

Registration is allowed before startup only, rejects duplicate IDs and
capacity overflow. Start creates each dashboard once in order; a reported
failure latches FAILED (no partially initialized retry or activation).
Show deactivates the previous dashboard then activates the requested one;
showing the already active page is a no-op. Hide deactivates when opening
settings/shared-zone screens. Update dispatches only to the active dashboard,
with the UI tick (not a GMR sample timestamp). Dismiss-details dispatches
to the registered view callbacks, replacing hardcoded lists.

The existing product_ui uses this registry for its actual Energy, Water,
Heating, optional VRF, Cabinet and Diagnostics screens. Page order,
AUTO/MANUAL state machine, settings Apply/Cancel, zone screen, colors,
content and existing per-view timers are preserved. No new LVGL event
or transport task writes widgets. Startup returns a bool, and System Manager
checks it after releasing the adapter lock. Existing LVGL allocation/fatal
failure handling is not redesigned; lifecycle callbacks cannot detect all
vendor allocation errors. No screen recreation or teardown in this increment.

The current views still use their own presenter/render timers; future GMR
Explorer and Energy migrations can supply the common update callback.
The shared climate view uses the confirmed GMR inventory via the GUI-thread
poller (#23); see [shared climate consumer](climate-gmr-consumer.md). Cabinet's existing borrowed inventory/live
array lifetime remains immutable until replacement, on the LVGL thread.
This is the lifecycle/navigation increment, not a finished application
vertical slice or physical UI acceptance.

Host tests cover deterministic registration, create-once, activation order,
hide/return, active-only update, dismiss dispatch, capacity, invalid page
and latched creation failure. Both firmware builds verify integration;
800x480 display/touch/settings behavior remains the physical bench gate.
