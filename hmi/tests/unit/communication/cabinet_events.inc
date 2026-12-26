/* Synthetic panel and output only. Exercise the real session, registry and dispatcher. */
#define TARGET "R501", "S31/O1"
static void connect_panel(bool authorized)
{
    emit(MQTT_EVENT_DISCONNECTED, (esp_mqtt_event_t){0});
    assert(!view_ready && !cab_subscribed && !cab_authorized);
    ++now_ms;
    command_sub = gateway_sub = water_result_sub = 0;
    strcpy(config.net.mqtt_user, authorized ? CONFIG_HMI_PANEL_DEV_USER : "other");
    emit(MQTT_EVENT_CONNECTED, (esp_mqtt_event_t){0});
    assert(gateway_sub > 0 && (command_sub > 0) == authorized && (water_result_sub > 0) == authorized);
    other_topics();
    ack(gateway_sub, true);
    if (authorized) ack(water_result_sub, true);
    assert(!cab_subscribed && !view_ready);
}

static void measure(bool on)
{
    now_ms += 500;
    select_view(501);
    tick(true, true);
    const frame_t sample = reply(501, on);
    receive(&sample);
    expect(501, true, on);
}

static void ticket(uint8_t *p, unsigned serial)
{
    memset(p, 0, 24);
    memcpy(p, last.bytes + 4, 12);   /* session, revision, map */
    memcpy(p + 12, last.bytes + 20, 2);
    p[21] = (uint8_t)serial;
    p[22] = comm_cabinet_read(TARGET).on;
    p[23] = 1;
}

static void offer(unsigned serial)
{
    uint8_t p[24];
    ticket(p, serial);
    fragment(results, p, 24, 0, 24, false);
}

static void readonly_output(void)
{
    const comm_output_t out = comm_cabinet_read(TARGET);
    assert(out.known && out.read_only && !comm_cabinet_set(TARGET, !out.on, out.session));
    assert(!pending);
}

static void submit_one(bool on, comm_output_status_t expected)
{
    const comm_output_t out = comm_cabinet_read(TARGET);
    assert(out.status == expected && out.known && out.on != on && !out.read_only);
    assert(!comm_cabinet_set("R501", "S31/O2", on, out.session));
    assert(!comm_cabinet_set(TARGET, !on, out.session));
    assert(comm_cabinet_set(TARGET, on, out.session));
    assert(!comm_cabinet_set(TARGET, on, out.session));
    assert(pending == 1 && queued.msg_id == CAB_EVENT);
}

static void exercise_commands(void)
{
    uint8_t p[24], accepted[24];
    assert(commands == 0 && !pending);
    comm_cabinet_watch(TARGET);
    connect_panel(false);
    ack(feedback_id, true);
    measure(false);
    offer(1);
    readonly_output();

    /* A denied, missing, malformed, or old SUBACK cannot grant commands. */
    connect_panel(true);
    int prior = command_sub;
    ack(feedback_id, true);
    measure(false);
    offer(2);
    readonly_output();
    ack(command_sub, false);
    ack(command_sub, true);
    offer(3);
    readonly_output();
    connect_panel(true);
    ack(prior, true);
    assert(!cab_subscribed);
    emit(MQTT_EVENT_SUBSCRIBED, (esp_mqtt_event_t){.msg_id=command_sub, .data_len=2, .data="\0\0"});
    assert(!cab_subscribed);
    connect_panel(true);
    ack(command_sub, true);
    ack(feedback_id, false);
    assert(cab_subscribed && !cab_online());
    select_view(501);
    tick(false, false);
    assert(!comm_cabinet_set(TARGET, true, comm_cabinet_read(TARGET).session));

    connect_panel(true);
    ack(command_sub, true);
    assert(!cab_online());
    ack(feedback_id, true);
    measure(false);
    assert(cab_online());
    ticket(p, 4);
    fragment("hmi/other/cabinet/v1/result", p, 24, 0, 24, false);
    readonly_output();
    fragment(results, p, 24, 0, 7, true);
    fragment(NULL, p, 24, 7, 17, false);
    readonly_output();
    fragment(results, p, 23, 0, 23, false);
    readonly_output();
    p[8] ^= 1;
    fragment(results, p, 24, 0, 24, false);
    readonly_output();
    p[8] ^= 1;
    fragment(results, p, 24, 0, 9, false);
    readonly_output();
    fragment(NULL, p, 24, 9, 15, false);
    submit_one(true, OUTPUT_READY);
    assert(!commands);
    memcpy(accepted, p, 24);
    accepted[22] = 1;
    accepted[23] = 2;
    fragment(results, accepted, 24, 0, 24, false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_PENDING);
    deliver();
    emit(MQTT_USER_EVENT, queued);
    assert(commands == 1 && !memcmp(packet, accepted, 23) && packet[23] == 0);
    fragment(results, accepted, 24, 0, 24, true);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_PENDING);
    accepted[21] ^= 1;
    fragment(results, accepted, 24, 0, 24, false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_PENDING);
    accepted[21] ^= 1;
    fragment(results, accepted, 24, 0, 8, false);
    fragment(NULL, accepted, 24, 8, 16, false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_ACCEPTED);
    assert(!comm_cabinet_read(TARGET).on && !comm_cabinet_set(TARGET, true, comm_cabinet_read(TARGET).session));
    measure(false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_ACCEPTED);
    measure(true);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_OBSERVED);
    offer(4); /* A consumed offer cannot be reused even if its reported bit changes. */
    assert(comm_cabinet_read(TARGET).read_only && !comm_cabinet_set(TARGET, false, comm_cabinet_read(TARGET).session));

    /* Cut the link after the GUI queues OFF. Replay the old task wake-up and result. */
    offer(5);
    /* A fresh offer may arm the opposite action without clearing the last observation. */
    submit_one(false, OUTPUT_OBSERVED);
    const esp_mqtt_event_t stale = queued;
    pending = 0;
    const uint32_t previous = expect(501, true, true).session;
    const int old_id = command_sub;
    connect_panel(true);
    ack(old_id, true);
    assert(!cab_subscribed && !comm_cabinet_read(TARGET).known);
    ack(feedback_id, true);
    ack(command_sub, true);
    measure(true);
    assert(expect(501, true, true).session != previous);
    emit(MQTT_USER_EVENT, stale);
    fragment(results, accepted, 24, 0, 24, false);
    fragment(results, p, 24, 0, 24, false);
    assert(commands == 1 && comm_cabinet_read(TARGET).status == OUTPUT_READ_ONLY);
    offer(6);
    submit_one(false, OUTPUT_READY);
    deliver();
    assert(commands == 2 && packet[22] == 0 && packet[23] == 0);
    fragment(results, accepted, 24, 0, 24, false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_PENDING);
    memcpy(p, packet, 24);
    p[23] = 3;
    fragment(results, p, 24, 0, 24, false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_REJECTED);
    assert(comm_cabinet_read(TARGET).on);
    comm_cabinet_watch(NULL, NULL);
    comm_cabinet_watch(TARGET);
    offer(7);
    submit_one(false, OUTPUT_READY);
    now_ms += 750;
    deliver();
    assert(commands == 2 && comm_cabinet_read(TARGET).status == OUTPUT_REJECTED);
    comm_cabinet_watch(TARGET);
    measure(true);
    offer(8);
    submit_one(false, OUTPUT_READY);
    comm_cabinet_watch(NULL, NULL);
    deliver();
    assert(commands == 2 && comm_cabinet_read(TARGET).status == OUTPUT_UNMAPPED);

    /* A delayed reply to a view sampled before dispatch cannot confirm the write. */
    comm_cabinet_watch(TARGET);
    measure(true);
    now_ms += 500;
    select_view(501);
    tick(true, true);
    const frame_t before_command = reply(501, false);
    offer(9);
    submit_one(false, OUTPUT_READY);
    deliver();
    assert(commands == 3);
    memcpy(p, packet, 24);
    p[23] = 2;
    fragment(results, p, 24, 0, 24, false);
    now_ms += 130;
    receive(&before_command);
    assert(!comm_cabinet_read(TARGET).on);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_ACCEPTED);
    measure(false);
    assert(comm_cabinet_read(TARGET).status == OUTPUT_OBSERVED);
    comm_cabinet_watch(NULL, NULL);
    ++now_ms;
    select_view(0);
    tick(true, true);
    assert(!last.bytes[3] && commands == 3 && !pending);
    printf("CABINET_EVENTS_PASS fake_publishes=%u observed=2 rejected=1 stale_sends=0 duplicate_sends=0\n", commands);
}
