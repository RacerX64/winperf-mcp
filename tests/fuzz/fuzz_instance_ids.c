/*
 * fuzz_instance_ids.c - the fuzz target for ev_mask_instance_ids (src/core/eventlog_ids.c): event
 * message text written by other software, masked in place before anything else sees it.
 *
 * The input is the text, copied into a heap block of exactly its length (under AddressSanitizer
 * a read or write past it stops the run). It aborts when a rule breaks:
 *   - the result is never longer than the input;
 *   - masking the result again changes nothing (the mask is idempotent);
 *   - masking the same bytes twice gives the same answer.
 * Seeds: the shapes from the owner's survey and the unit tests.
 */
#include <stdlib.h>
#include <string.h>

#include "core/eventlog.h"
#include "fuzz/fuzz_target.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char *a, *b;
    size_t na, nb, nc;
    if (size == 0) return 0;
    a = malloc(size);
    b = malloc(size);
    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        return 0;
    }
    memcpy(a, data, size);
    memcpy(b, data, size);
    na = ev_mask_instance_ids(a, size);
    nb = ev_mask_instance_ids(b, size);
    if (na > size || na != nb || memcmp(a, b, na) != 0) abort();
    nc = ev_mask_instance_ids(b, nb);
    if (nc != na || memcmp(a, b, na) != 0) abort();
    free(a);
    free(b);
    return 0;
}

static const char *const seeds[] = {
    "Driver Management has concluded the process to add Service x for Device Instance ID "
    "PCI\\VEN_10DE&DEV_2803&SUBSYS_51731462&REV_A1\\4&22A14BB8&0&0008 with the following status: 0.",
    "The driver \\Driver\\WudfRd failed to load for the device HID\\VID_046D&PID_C52B&MI_02&Col01\\7&1a2b3c&0&0000.",
    "Device USB\\VID_0BDA&PID_8153\\00E04C680001 was configured.",
    "Device USBSTOR\\Disk&Ven_SanDisk&Prod_Ultra&Rev_1.00\\4C530001230814115184&0 was started.",
    "BTHLE\\Dev_aabbccddeeff\\8&2a4c5d6e&0&aabbccddeeff BTHENUM\\Dev_AABBCCDDEEFF\\7&1&0&BluetoothDevice_AABBCCDDEEFF",
    "BTHENUM\\{0000110b-0000-1000-8000-00805f9b34fb}_VID&0002004c_PID&2006\\7&abc&0&AABBCCDDEEFF_C00000000",
    "HKLM\\SYSTEM\\CurrentControlSet\\Enum\\USB\\VID_0BDA&PID_8153\\00E04C680001\\Device Parameters",
    "C:\\Windows\\System32\\drivers\\x.sys \\Device\\HarddiskVolume3\\a \\\\server\\share\\dir root\\cimv2\\Win32",
    "ID:usb\\vid_0bda&pid_8153\\00e04c680001\t[SWD\\MMDEVAPI\\{0.0.0.00000000}.{a1b2c3d4-0000-1111-2222-333344445555}]",
};

const size_t fuzz_seed_count = sizeof seeds / sizeof seeds[0];

size_t fuzz_seed(size_t i, const unsigned char **out)
{
    const char *s = seeds[i % fuzz_seed_count];
    *out = (const unsigned char *)s;
    return strlen(s);
}
