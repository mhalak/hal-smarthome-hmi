#include "diagnostics_manager.h"
#include <cassert>

int main()
{
    auto *d=diagnostics_create();
    hmi_diag_status_t s{};
    hmi_diag_snapshot_t snap{};
    auto publish=[&](uint64_t t){
        s.uptime_ms=t;
        assert(diagnostics_publish_status(d,&s)==HMI_DIAG_OK);
        assert(diagnostics_snapshot(d,&snap)==HMI_DIAG_OK);
    };
    publish(0);
    assert(!snap.links.count);
    s.uptime_known=s.comm_known=true;
    s.transport=HMI_DIAG_MQTT;
    s.source=HMI_DIAG_SOURCE_NO_DATA;
    publish(0);
    assert(snap.links.count==3);
    publish(100);
    assert(snap.links.count==3 && snap.links.events[0].kind==HMI_LINK_WAITING);
    s.wifi_ready=s.mqtt_connected=true;s.source=HMI_DIAG_SOURCE_ALIVE;
    publish(1000);
    assert(snap.links.count==6 && snap.links.events[0].kind==HMI_LINK_UP);
    // The remote endpoint goes away while the station remains healthy.
    s.mqtt_connected=false;s.mqtt_loss_ms=1830;publish(2000);
    assert(snap.links.count==7 && snap.links.events[0].layer==HMI_LINK_BROKER);
    assert(snap.links.events[0].at_ms==1830);
    s.source=HMI_DIAG_SOURCE_LOST;publish(3000);
    assert(snap.links.events[0].layer==HMI_LINK_SOURCE);
    s.wifi_ready=false;s.wifi_reason=200;s.wifi_loss_ms=3510;publish(4000);
    assert(snap.links.events[0].detail==200 && snap.links.events[0].at_ms==3510);
    s.join_reason=201;publish(5000);publish(6000);
    assert(snap.links.count==10 && snap.links.events[0].detail==201);
    s.radio_restarts=1;publish(190000);
    assert(snap.links.events[0].kind==HMI_LINK_RESTART);
    s.wifi_ready=true;s.wifi_channel=8;publish(196000);
    assert(snap.links.events[0].kind==HMI_LINK_UP && snap.links.events[0].detail==8);
    assert(snap.links.events[0].duration_ms==192490);
    // A sub-second loss and recovery can fit inside one status period.
    s.wifi_loss_ms=196500;publish(197000);
    assert(snap.links.events[1].kind==HMI_LINK_DOWN);
    assert(snap.links.events[0].kind==HMI_LINK_UP && snap.links.events[0].duration_ms==500);
    for(unsigned i=0;i<60;i++){
        s.source=i%2?HMI_DIAG_SOURCE_LOST:HMI_DIAG_SOURCE_ALIVE;
        publish(198000+i*1000);
    }
    assert(snap.links.count==HMI_DIAG_LINK_CAP && snap.links.events[0].at_ms==257000);
    assert(snap.links.events[HMI_DIAG_LINK_CAP-1].at_ms==257000-(HMI_DIAG_LINK_CAP-1)*1000);
    diagnostics_destroy(d);
}
