#include "comm_link_stats.h"
#include <assert.h>

int main(void)
{
    comm_rx_stats_t rx = {0};
    comm_rx_reset(&rx);
    comm_rx_note(&rx, 0, true);
    assert(comm_rx_age(&rx, 1000) == -1 && comm_rx_take_peak(&rx) == -1);
    comm_rx_note(&rx, 0, false);
    assert(comm_rx_age(&rx, 0) == 0 && comm_rx_take_peak(&rx) == -1);
    comm_rx_note(&rx, 0, false);
    assert(comm_rx_take_peak(&rx) == 0);
    comm_rx_note(&rx, 2000, true);
    assert(comm_rx_age(&rx, 5000) == 5000);
    comm_rx_note(&rx, 7200, false);
    comm_rx_note(&rx, 7300, false);
    assert(comm_rx_take_peak(&rx) == 7200);
    assert(comm_rx_take_peak(&rx) == -1);
    assert(comm_rx_age(&rx, 8000) == 700);
    comm_rx_note(&rx, 7400, false);
    assert(comm_rx_take_peak(&rx) == 100);
    assert(comm_rx_age(&rx, 7000) == -1);
    assert(comm_rx_age(&rx, UINT64_MAX) == INT32_MAX);
    comm_rx_note(&rx, UINT64_MAX, false);
    assert(comm_rx_take_peak(&rx) == INT32_MAX);
    comm_rx_reset(&rx);
    comm_rx_note(&rx, 40, false);
    comm_rx_note(&rx, 50, false);
    comm_rx_reset(&rx);
    assert(comm_rx_age(&rx, 55) == -1 && comm_rx_take_peak(&rx) == -1);
    comm_rx_note(&rx, 5000, false);
    assert(comm_rx_take_peak(&rx) == -1);
    comm_link_history_t h = {0};
    comm_link_end(&h, false, false, 3000, -71, 0);
    assert(!h.ip_losses && !h.mqtt_losses);
    h.pending_errno = 104;
    comm_link_end(&h, false, true, 4900, -75, 0);
    assert(h.mqtt_losses == 1 && h.ip_losses == 0 && h.last_s == 4);
    assert(h.socket_errno == 104 && !h.pending_errno && h.rssi == -75 && !h.link_first);
    comm_link_end(&h, false, false, 5100, 0, 0);
    assert(h.mqtt_losses == 1 && h.last_s == 4 && h.socket_errno == 104);
    comm_link_end(&h, true, true, 8000, -72, 6);
    comm_link_end(&h, false, false, 8050, 0, 0);
    assert(h.ip_losses == 1 && h.mqtt_losses == 2 && h.last_s == 8);
    assert(h.link_first && h.wifi_reason == 6 && h.rssi == -72 && !h.socket_errno);
    comm_link_end(&h, true, false, 9900, 0, 0);
    assert(h.ip_losses == 2 && h.mqtt_losses == 2 && h.last_s == 8);
    assert(h.wifi_loss_ms==9900 && h.mqtt_loss_ms==8000);
    comm_link_end(&h,true,false,12000,-77,200);
    comm_link_end(&h,false,false,15200,0,201);
    assert(h.loss_reason==200 && h.join_reason==201 && h.wifi_loss_ms==12000);
    assert(h.mqtt_loss_ms==8000);
    return 0;
}
