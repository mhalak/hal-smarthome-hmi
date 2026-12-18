#include "hmi_usb_import.h"
#include "driver/usb_serial_jtag.h"
#include <stdbool.h>

int hmi_usb_import_read(uint8_t *out,size_t capacity)
{
    /* Own RX for the lifetime of the live image. Never redirect the console,
     * echo bytes, or take over an already installed driver. */
    static bool installed;
    if(out)return installed?usb_serial_jtag_read_bytes(out,capacity,0):-1;
    if(!installed){
        usb_serial_jtag_driver_config_t config={.rx_buffer_size=2048,.tx_buffer_size=256};
        if(usb_serial_jtag_driver_install(&config)!=ESP_OK)return -1;
        installed=true;
    }
    uint8_t stale[128];
    int n=0;
    for(unsigned i=0;i<20;i++){
        n=usb_serial_jtag_read_bytes(stale,sizeof stale,0);
        if(n<=0)break;
    }
    volatile uint8_t *p=stale;
    for(size_t i=0;i<sizeof stale;i++)p[i]=0;
    return n==0?0:-1;
}
