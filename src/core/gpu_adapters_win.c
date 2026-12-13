/*
 * gpu_adapters_win.c - gpu_adapters.h on top of DXGI (dxgi.lib, dxguid.lib).
 * Sources (Microsoft Learn, read 2026-11-28): CreateDXGIFactory1, IDXGIFactory1::
 * EnumAdapters1, IDXGIAdapter1::GetDesc1, DXGI_ADAPTER_DESC1, DXGI_ADAPTER_FLAG.
 *
 * C concept: COM. DXGI hands out COM objects. In C, a COM object is a pointer to a struct
 * whose first member, lpVtbl, points to a table of function pointers, one per method; each
 * method takes the object itself as its first argument. With COBJMACROS defined before the
 * header, dxgi.h provides readable macros for that, so
 *     IDXGIFactory1_EnumAdapters1(factory, i, &adapter)
 * means factory->lpVtbl->EnumAdapters1(factory, i, &adapter), the C spelling of C++'s
 * factory->EnumAdapters1(i, &adapter). Every object we are given must be handed back with
 * its Release method once we are done, or it leaks.
 */
#define COBJMACROS
#include "core/gpu_adapters.h"

#include <windows.h>
#include <dxgi.h>

#include <string.h>

#include "core/text.h"

static void copy_name(gpu_adapter *g, const WCHAR *desc)
{
    char utf8[128 * 3 + 1];
    size_t wlen = wcsnlen(desc, 128); /* Description is WCHAR[128] and may fill it */
    int n = wlen > 0 ? WideCharToMultiByte(CP_UTF8, 0, desc, (int)wlen, utf8, (int)sizeof utf8, NULL, NULL) : 0;
    /* text from the driver: cleaned like all text from other software */
    g->name_cut = text_clean(g->name, sizeof g->name, utf8, n > 0 ? (size_t)n : 0u, GPU_NAME_MAX - 1u,
                             TEXT_KEEP_SPACES);
}

wp_status gpu_adapters_read(gpu_adapter_list *out)
{
    IDXGIFactory1 *factory = NULL;
    IDXGIAdapter1 *adapter = NULL;
    HRESULT hr;
    UINT i;

    memset(out, 0, sizeof *out);
    /* &IID_IDXGIFactory1 is the interface id (a GUID, from dxguid.lib): it tells DXGI which
     * kind of object we want back. */
    hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
    if (FAILED(hr)) {
        out->hresult = (uint32_t)hr;
        out->failed_call = "CreateDXGIFactory1";
        return WP_ERR_IO;
    }
    for (i = 0;; i++) {
        DXGI_ADAPTER_DESC1 d;
        gpu_adapter *g;
        hr = IDXGIFactory1_EnumAdapters1(factory, i, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) {
            break; /* "the index is out of range": every adapter has been listed */
        }
        if (FAILED(hr)) {
            out->hresult = (uint32_t)hr;
            out->failed_call = "IDXGIFactory1::EnumAdapters1";
            IDXGIFactory1_Release(factory);
            return WP_ERR_IO;
        }
        if (out->count == GPU_ADAPTER_MAX) {
            out->more = true;
            IDXGIAdapter1_Release(adapter);
            break;
        }
        hr = IDXGIAdapter1_GetDesc1(adapter, &d);
        IDXGIAdapter1_Release(adapter);
        if (FAILED(hr)) {
            out->hresult = (uint32_t)hr;
            out->failed_call = "IDXGIAdapter1::GetDesc1";
            IDXGIFactory1_Release(factory);
            return WP_ERR_IO;
        }
        g = &out->items[out->count++];
        copy_name(g, d.Description);
        g->vendor_id = d.VendorId;
        g->device_id = d.DeviceId;
        g->subsys_id = d.SubSysId;
        g->revision = d.Revision;
        g->luid_high = (uint32_t)d.AdapterLuid.HighPart;
        g->luid_low = d.AdapterLuid.LowPart;
        g->dedicated_video_bytes = d.DedicatedVideoMemory;
        g->dedicated_system_bytes = d.DedicatedSystemMemory;
        g->shared_system_bytes = d.SharedSystemMemory;
        g->flags = d.Flags;
        g->software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        if (!g->software) {
            (void)gpu_adapter_location(g); /* a failure is recorded in g */
        }
    }
    IDXGIFactory1_Release(factory);
    return WP_OK;
}
