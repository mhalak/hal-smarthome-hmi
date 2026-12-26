#ifndef HMI_STORAGE_PORT_H
#define HMI_STORAGE_PORT_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* API bound, not a guarantee of flash capacity. The application must budget
 * the actual partition and record size. Names are 1..15 ASCII alnum/_ bytes. */
enum { HMI_STORAGE_MAX_RECORD_BYTES=65536 };
typedef enum {
    HMI_STORAGE_OK=0,HMI_STORAGE_NOT_FOUND,HMI_STORAGE_BUFFER_TOO_SMALL,
    HMI_STORAGE_BAD_ARGUMENT,HMI_STORAGE_BAD_RECORD,HMI_STORAGE_UNAVAILABLE,
    HMI_STORAGE_COMMIT_UNKNOWN
} hmi_storage_result_t;
typedef struct {
    void *context;
    hmi_storage_result_t (*read)(void *context,const char *ns,const char *key,
                                 uint8_t *out,size_t cap,size_t *written);
    hmi_storage_result_t (*commit)(void *context,const char *ns,const char *key,
                                   const uint8_t *data,size_t size);
} hmi_storage_port_t;
/* Task context; caller serializes access to a record. Output bytes are usable
 * only on OK; *written changes on OK or BUFFER_TOO_SMALL only. NULL/0 sizes.
 * No deletes, format, credential access, or multi-record atomicity. */
hmi_storage_result_t hmi_storage_read(const hmi_storage_port_t *port,const char *ns,
                                     const char *key,uint8_t *out,size_t cap,size_t *written);
/* Commit a complete nonempty blob. COMMIT_UNKNOWN means the persistent state
 * must be re-read/reconciled; it is NOT a guarantee that the old record survived.
 * Caller's version/integrity and recovery policy is independent of this port. */
hmi_storage_result_t hmi_storage_commit(const hmi_storage_port_t *port,const char *ns,
                                       const char *key,const uint8_t *data,size_t size);
/* ESP-IDF NVS provider (no initialization or I/O until operation). */
const hmi_storage_port_t *hmi_storage_nvs(void);
/* Dedicated communication partition; never touches default NVS. */
const hmi_storage_port_t *hmi_storage_comm_nvs(void);
/* Dedicated energy history partition; never touches settings. It holds only
 * rebuildable chart data, so it is erased if NVS cannot mount it. */
const hmi_storage_port_t *hmi_storage_history_nvs(void);
/* Retry a history read without any erase or write capability. */
const hmi_storage_port_t *hmi_storage_history_probe_nvs(void);
/* Optional boot-only mapping, owned by the BSP for the display lifetime. */
const uint8_t *hmi_storage_cabinet_map(size_t *length);
#ifdef __cplusplus
}
#endif
#endif
