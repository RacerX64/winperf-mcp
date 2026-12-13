/* gpu_vendor_win.c - the table of vendor blocks (gpu_vendor.h). */
#include "core/gpu_vendor.h"

extern const gpu_vendor_ops gpu_vendor_nvml; /* nvml_win.c */

const gpu_vendor_ops *gpu_vendor_for(uint32_t pci_vendor)
{
    static const gpu_vendor_ops *const vendors[] = {&gpu_vendor_nvml};
    size_t i;
    for (i = 0; i < sizeof vendors / sizeof vendors[0]; i++) {
        if (vendors[i]->pci_vendor == pci_vendor) {
            return vendors[i];
        }
    }
    return NULL;
}
