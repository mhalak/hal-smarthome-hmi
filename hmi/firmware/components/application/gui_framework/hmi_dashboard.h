#ifndef HMI_DASHBOARD_H
#define HMI_DASHBOARD_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { HMI_DASHBOARD_MAX=8,HMI_DASHBOARD_NONE=HMI_DASHBOARD_MAX };
typedef enum { HMI_DASHBOARD_REGISTERING=0,HMI_DASHBOARD_READY,HMI_DASHBOARD_FAILED } hmi_dashboard_state_t;
typedef struct {
    const char *id;
    void *context;
    bool (*create)(void *);
    void (*activate)(void *);
    void (*deactivate)(void *);
    void (*update)(void *,uint32_t ui_tick_ms);
    void (*dismiss_details)(void *);
} hmi_dashboard_t;
typedef struct {
    hmi_dashboard_t items[HMI_DASHBOARD_MAX];
    size_t count,active;
    hmi_dashboard_state_t state;
} hmi_dashboard_registry_t;
/* GUI thread only, caller-owned fixed storage. IDs and contexts must outlive
 * the registry. Callbacks must not reenter it. Initialize once before use;
 * a partial creation failure is latched for the lifetime of the GUI.
 * No allocation, widget, transport or clock dependencies in this model. */
void hmi_dashboard_init(hmi_dashboard_registry_t *r);
bool hmi_dashboard_register(hmi_dashboard_registry_t *r,const hmi_dashboard_t *d);
bool hmi_dashboard_start(hmi_dashboard_registry_t *r);
bool hmi_dashboard_show(hmi_dashboard_registry_t *r,size_t page);
void hmi_dashboard_hide(hmi_dashboard_registry_t *r);
void hmi_dashboard_update(hmi_dashboard_registry_t *r,uint32_t ui_tick_ms);
void hmi_dashboard_dismiss_details(hmi_dashboard_registry_t *r);
size_t hmi_dashboard_count(const hmi_dashboard_registry_t *r);
size_t hmi_dashboard_active(const hmi_dashboard_registry_t *r);
const char *hmi_dashboard_id(const hmi_dashboard_registry_t *r,size_t page);
hmi_dashboard_state_t hmi_dashboard_state(const hmi_dashboard_registry_t *r);
#ifdef __cplusplus
}
#endif
#endif
