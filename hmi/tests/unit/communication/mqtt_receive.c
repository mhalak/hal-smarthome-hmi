#include <assert.h>
#include "mqtt_receive.h"

int main(void)
{
    hmi_mqtt_rx_t a = {0}, b = {0};
    /* No bytes, no deadline. The first incomplete header starts the clock. */
    assert(hmi_mqtt_rx_progress(&a, 0, 0, 0));
    assert(hmi_mqtt_rx_progress(&a, 0, 1, 20000));
    assert(hmi_mqtt_rx_progress(&a, 1, 1, 20050));
    assert(hmi_mqtt_rx_progress(&a, 1, 6, 20080));
    assert(hmi_mqtt_rx_progress(&a, 6, 6, 23079));
    assert(!hmi_mqtt_rx_progress(&a, 6, 6, 23080));

    /* First read after reconnect replaces all state. Late data cannot
     * revive a timed-out message, even if it completes the packet. */
    assert(hmi_mqtt_rx_progress(&a, 0, 1024, 40000));
    assert(hmi_mqtt_rx_progress(&a, 1024, 2152, 40200));
    assert(hmi_mqtt_rx_progress(&a, 0, 4, 50000));
    assert(!hmi_mqtt_rx_progress(&a, 4, 10, 53000));

    /* Interleaved tasks, zero timestamp, trickle and total deadline. */
    assert(hmi_mqtt_rx_progress(&a, 0, 1, 0));
    for (unsigned i = 1; i < 5; ++i)
        assert(hmi_mqtt_rx_progress(&a, i, i + 1, 2000 * i));
    assert(hmi_mqtt_rx_progress(&b, 0, 1, 9000));
    assert(hmi_mqtt_rx_progress(&a, 5, 6, 9999));
    assert(!hmi_mqtt_rx_progress(&a, 6, 7, 10000));
    assert(hmi_mqtt_rx_progress(&b, 1, 2, 10000));

    /* Monotonic tick rollover. */
    assert(hmi_mqtt_rx_progress(&a, 0, 1, UINT32_MAX - 100));
    assert(hmi_mqtt_rx_progress(&a, 1, 1, 2898));
    assert(!hmi_mqtt_rx_progress(&a, 1, 1, 2899));
    return 0;
}
