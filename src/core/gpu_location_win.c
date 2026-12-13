/*
 * gpu_location_win.c - an adapter's PCI location from its LUID, through the display
 * kernel's user-mode calls (Gdi32.lib). Sources (Microsoft Learn, read 2026-11-28):
 * D3DKMTOpenAdapterFromLuid, D3DKMTQueryAdapterInfo with KMTQAITYPE_ADAPTERADDRESS
 * ("pPrivateDriverData points to a D3DKMT_ADAPTERADDRESS structure that contains
 * information about the physical location on the PCI bus of the adapter"),
 * D3DKMT_ADAPTERADDRESS (BusNumber, DeviceNumber, FunctionNumber), D3DKMTCloseAdapter.
 * The header is in the Windows SDK's `shared` folder (measured on the owner's machine).
 */
#include "core/gpu_adapters.h"

#include <windows.h>
#include <winternl.h> /* NTSTATUS, which d3dkmthk.h uses */
#include <d3dkmthk.h>

#include <string.h>

bool gpu_adapter_location(gpu_adapter *g)
{
    D3DKMT_OPENADAPTERFROMLUID open;
    D3DKMT_QUERYADAPTERINFO query;
    D3DKMT_ADAPTERADDRESS address;
    D3DKMT_CLOSEADAPTER close;
    NTSTATUS st;

    memset(&open, 0, sizeof open);
    open.AdapterLuid.LowPart = g->luid_low;
    open.AdapterLuid.HighPart = (LONG)g->luid_high;
    st = D3DKMTOpenAdapterFromLuid(&open);
    if (st < 0) { /* !NT_SUCCESS */
        g->location_status = (uint32_t)st;
        g->location_call = "D3DKMTOpenAdapterFromLuid";
        return false;
    }
    memset(&address, 0, sizeof address);
    memset(&query, 0, sizeof query);
    query.hAdapter = open.hAdapter;
    query.Type = KMTQAITYPE_ADAPTERADDRESS;
    query.pPrivateDriverData = &address;
    query.PrivateDriverDataSize = (UINT)sizeof address;
    st = D3DKMTQueryAdapterInfo(&query);
    memset(&close, 0, sizeof close);
    close.hAdapter = open.hAdapter;
    (void)D3DKMTCloseAdapter(&close); /* every successful open is closed */
    if (st < 0) {
        g->location_status = (uint32_t)st;
        g->location_call = "D3DKMTQueryAdapterInfo(KMTQAITYPE_ADAPTERADDRESS)";
        return false;
    }
    g->has_location = true;
    g->bus = address.BusNumber;
    g->device = address.DeviceNumber;
    g->function = address.FunctionNumber;
    return true;
}
