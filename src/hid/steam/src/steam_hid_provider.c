#include "steam_hid_common.h"
#include "steam_triton_constants.h"

#include "hid/provider.h"
#include "ihs_enumeration.h"
#include "session/session_pri.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define STEAM_HID_CONNECTED_COUNT_CACHE_MS 1000u

static IHS_HIDProvider *ProviderAlloc(const IHS_HIDProviderClass *cls);
static void ProviderFree(IHS_HIDProvider *provider);
static bool ProviderSupportsDevice(IHS_HIDProvider *provider, const char *path);
static IHS_HIDDevice *ProviderOpenDevice(IHS_HIDProvider *provider, const char *path);
static bool ProviderHasChange(IHS_HIDProvider *provider);
static IHS_Enumeration *ProviderEnumerate(IHS_HIDProvider *provider);
static void ProviderDeviceInfo(IHS_HIDProvider *provider, IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info);
static bool ProviderFindCandidate(SteamHIDProvider *provider, const char *remotePath, SteamHIDCandidate *candidate);
static bool ProviderGetActiveCandidate(SteamHIDProvider *provider, SteamHIDCandidate *candidate);

static const IHS_HIDProviderClass ProviderClass = {
        .alloc = ProviderAlloc,
        .free = ProviderFree,
        .supportsDevice = ProviderSupportsDevice,
        .openDevice = ProviderOpenDevice,
        .hasChange = ProviderHasChange,
        .enumerateDevices = ProviderEnumerate,
        .deviceInfo = ProviderDeviceInfo,
};

IHS_HIDProvider *IHS_HIDProviderSteamCreate(void) {
    SteamHIDProvider *provider = (SteamHIDProvider *) IHS_SessionHIDProviderCreate(&ProviderClass);
    provider->enabled = true;
    SDL_hid_init();
    return (IHS_HIDProvider *) provider;
}

void IHS_HIDProviderSteamDestroy(IHS_HIDProvider *provider) {
    IHS_SessionHIDProviderDestroy(provider);
}

bool IHS_HIDProviderSteamSuppressesSDLDevice(uint16_t vendorId, uint16_t productId) {
    return vendorId == STEAM_HID_VENDOR_VALVE && SteamTritonProduct(productId);
}

size_t IHS_HIDProviderSteamConnectedCount(IHS_HIDProvider *provider) {
    if (provider == NULL) {
        return 0;
    }
    SteamHIDProvider *steam = (SteamHIDProvider *) provider;
    uint32_t now = SDL_GetTicks();
    const char *source = "cached";
    size_t count;
    bool shouldLog;

    IHS_MutexLock(steam->lock);
    if (steam->activeOpenCount > 0) {
        count = steam->activeOpenCount;
        source = "active";
    } else if (steam->cachedConnectedCountValid &&
               (uint32_t) (now - steam->connectedCacheTick) < STEAM_HID_CONNECTED_COUNT_CACHE_MS) {
        count = steam->cachedConnectedCount;
    } else {
        IHS_MutexUnlock(steam->lock);
        /*
         * Idle UI count must mean "controller is online", not merely "receiver
         * is present".  A no-probe enumerate sees the SC2 puck even when the
         * controller is powered off, which made the UI report a phantom
         * gamepad and allowed a puck-only stream start.  Probing while idle is
         * safe enough and is cached; while a stream device is open we still use
         * activeOpenCount above to avoid stealing reports from the active
         * handle.
         */
        IHS_Enumeration *enumeration = SteamHIDEnumerate(steam);
        count = IHS_EnumerationCount(enumeration);
        IHS_EnumerationFree(enumeration);
        IHS_MutexLock(steam->lock);
        steam->cachedConnectedCount = count;
        steam->cachedConnectedCountValid = true;
        steam->connectedCacheTick = now;
        source = "probe";
    }
    shouldLog = provider->manager != NULL &&
                (steam->lastConnectedCountLogTick == 0 ||
                 (uint32_t) (now - steam->lastConnectedCountLogTick) >= STEAM_HID_CONNECTED_COUNT_CACHE_MS);
    if (shouldLog) {
        steam->lastConnectedCountLogTick = now;
    }
    size_t activeCount = steam->activeOpenCount;
    IHS_MutexUnlock(steam->lock);

    if (shouldLog) {
        IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelInfo, "SteamHID",
                       "connected count source=%s count=%zu active_open_count=%zu",
                       source, count, activeCount);
    }
    return count;
}

static IHS_HIDProvider *ProviderAlloc(const IHS_HIDProviderClass *cls) {
    SteamHIDProvider *provider = calloc(1, sizeof(SteamHIDProvider));
    provider->base.cls = cls;
    provider->lock = IHS_MutexCreate();
    return (IHS_HIDProvider *) provider;
}

static void ProviderFree(IHS_HIDProvider *provider) {
    SteamHIDProvider *steam = (SteamHIDProvider *) provider;
    if (steam->lock != NULL) {
        IHS_MutexDestroy(steam->lock);
        steam->lock = NULL;
    }
    free(steam);
}

static bool ProviderSupportsDevice(IHS_HIDProvider *provider, const char *path) {
    (void) provider;
    return path != NULL && strncmp(path, STEAM_HID_PATH_PREFIX, strlen(STEAM_HID_PATH_PREFIX)) == 0;
}

static IHS_HIDDevice *ProviderOpenDevice(IHS_HIDProvider *provider, const char *path) {
    SteamHIDProvider *steam = (SteamHIDProvider *) provider;
    SteamHIDCandidate candidate;
    assert(ProviderSupportsDevice(provider, path));
    if (!ProviderFindCandidate(steam, path, &candidate)) {
        IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelWarn, "SteamHID",
                       "open path=%s failed: candidate not found", path);
        return NULL;
    }
    IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelInfo, "SteamHID",
                   "open path=%s vid=%04x pid=%04x iface=%d usage_page=%04x usage=%04x",
                   candidate.remote_path, candidate.vendor_id, candidate.product_id,
                   candidate.interface_number, candidate.usage_page, candidate.usage);
    return SteamHIDDeviceCreate(steam, &candidate);
}

static bool ProviderHasChange(IHS_HIDProvider *provider) {
    (void) provider;
    return false;
}

static IHS_Enumeration *ProviderEnumerate(IHS_HIDProvider *provider) {
    SteamHIDProvider *steam = (SteamHIDProvider *) provider;
    SteamHIDCandidate activeCandidate;
    if (ProviderGetActiveCandidate(steam, &activeCandidate)) {
        if (provider->manager != NULL) {
            IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelInfo, "SteamHID",
                           "backend=hidapi enabled=%d enumerate source=active_cache active_open_count=%zu",
                           steam->enabled ? 1 : 0, steam->activeOpenCount);
        }
        return SteamHIDEnumerateCached(steam, &activeCandidate);
    }
    if (provider->manager != NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelInfo, "SteamHID",
                       "backend=hidapi enabled=%d enumerate source=probe_initial", steam->enabled ? 1 : 0);
    }
    return SteamHIDEnumerate(steam);
}

static void ProviderDeviceInfo(IHS_HIDProvider *provider, IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info) {
    (void) provider;
    SteamHIDEnumerationGetInfo(enumeration, info);
}

static bool ProviderFindCandidate(SteamHIDProvider *provider, const char *remotePath, SteamHIDCandidate *candidate) {
    bool found = false;
    SteamHIDCandidate activeCandidate;
    if (ProviderGetActiveCandidate(provider, &activeCandidate)) {
        if (strcmp(activeCandidate.remote_path, remotePath) == 0) {
            *candidate = activeCandidate;
            return true;
        }
        IHS_Enumeration *noProbeEnumeration = SteamHIDEnumerateNoProbe(provider);
        for (IHS_EnumerationReset(noProbeEnumeration);
             !IHS_EnumerationEnded(noProbeEnumeration);
             IHS_EnumerationNext(noProbeEnumeration)) {
            SteamHIDCandidate *current = IHS_EnumerationGet(noProbeEnumeration);
            if (current != NULL && strcmp(current->remote_path, remotePath) == 0) {
                *candidate = *current;
                found = true;
                break;
            }
        }
        IHS_EnumerationFree(noProbeEnumeration);
        return found;
    }
    IHS_Enumeration *enumeration = SteamHIDEnumerate(provider);
    for (IHS_EnumerationReset(enumeration); !IHS_EnumerationEnded(enumeration); IHS_EnumerationNext(enumeration)) {
        SteamHIDCandidate *current = IHS_EnumerationGet(enumeration);
        if (current != NULL && strcmp(current->remote_path, remotePath) == 0) {
            *candidate = *current;
            found = true;
            break;
        }
    }
    IHS_EnumerationFree(enumeration);
    return found;
}

static bool ProviderGetActiveCandidate(SteamHIDProvider *provider, SteamHIDCandidate *candidate) {
    bool found = false;
    if (provider == NULL || candidate == NULL) {
        return false;
    }
    IHS_MutexLock(provider->lock);
    if (provider->activeOpenCount > 0 && provider->activeCandidateValid) {
        *candidate = provider->activeCandidate;
        found = true;
    }
    IHS_MutexUnlock(provider->lock);
    return found;
}

void SteamHIDProviderDeviceOpened(SteamHIDProvider *provider, const SteamHIDCandidate *candidate) {
    if (provider == NULL) {
        return;
    }
    IHS_MutexLock(provider->lock);
    provider->activeOpenCount++;
    if (candidate != NULL) {
        provider->activeCandidate = *candidate;
        provider->activeCandidate.probed = false;
        provider->activeCandidate.probe_first = 0;
        provider->activeCandidate.probe_len = 0;
        provider->activeCandidateValid = true;
    }
    provider->cachedConnectedCount = provider->activeOpenCount;
    provider->cachedConnectedCountValid = true;
    provider->connectedCacheTick = SDL_GetTicks();
    IHS_MutexUnlock(provider->lock);
}

void SteamHIDProviderDeviceClosed(SteamHIDProvider *provider) {
    if (provider == NULL) {
        return;
    }
    IHS_MutexLock(provider->lock);
    if (provider->activeOpenCount > 0) {
        provider->activeOpenCount--;
    }
    if (provider->activeOpenCount == 0) {
        provider->activeCandidateValid = false;
        provider->cachedConnectedCountValid = false;
        provider->connectedCacheTick = 0;
    } else {
        provider->cachedConnectedCount = provider->activeOpenCount;
        provider->cachedConnectedCountValid = true;
        provider->connectedCacheTick = SDL_GetTicks();
    }
    IHS_MutexUnlock(provider->lock);
}

void SteamHIDCopyWide(char *dest, size_t destLen, const wchar_t *src) {
    size_t i;
    if (destLen == 0) {
        return;
    }
    dest[0] = '\0';
    if (src == NULL) {
        return;
    }
    for (i = 0; i + 1 < destLen && src[i] != 0; ++i) {
        wchar_t c = src[i];
        dest[i] = (c >= 32 && c < 127) ? (char) c : '?';
    }
    dest[i] = '\0';
}

bool SteamHIDCandidateAllowed(const SteamHIDCandidate *candidate) {
    if (candidate->vendor_id != STEAM_HID_VENDOR_VALVE || !SteamTritonProduct(candidate->product_id)) {
        return false;
    }
    if (candidate->usage_page == 0x0001 && (candidate->usage == 0x0002 || candidate->usage == 0x0006)) {
        return false;
    }
    return candidate->interface_number >= 2 || candidate->usage_page == 0 || candidate->usage_page >= 0xff00;
}

void SteamHIDCandidateFromSDL(SteamHIDCandidate *candidate, const struct SDL_hid_device_info *info) {
    memset(candidate, 0, sizeof(*candidate));
    if (info->path != NULL) {
        snprintf(candidate->backend_path, sizeof(candidate->backend_path), "%s", info->path);
    }
    snprintf(candidate->remote_path, sizeof(candidate->remote_path), "%s%s",
             STEAM_HID_PATH_PREFIX, candidate->backend_path);
    candidate->vendor_id = info->vendor_id;
    candidate->product_id = info->product_id;
    candidate->release_number = info->release_number;
    candidate->interface_number = info->interface_number;
    candidate->usage_page = info->usage_page;
    candidate->usage = info->usage;
    SteamHIDCopyWide(candidate->manufacturer, sizeof(candidate->manufacturer), info->manufacturer_string);
    SteamHIDCopyWide(candidate->product, sizeof(candidate->product), info->product_string);
    SteamHIDCopyWide(candidate->serial, sizeof(candidate->serial), info->serial_number);
    if (candidate->product[0] == '\0') {
        snprintf(candidate->product, sizeof(candidate->product), "Steam Controller");
    }
    candidate->allowed = SteamHIDCandidateAllowed(candidate);
}

bool SteamHIDProbeCandidate(SteamHIDCandidate *candidate, uint8_t *firstOut, size_t *lenOut) {
    bool ok = false;
    uint8_t report[STEAM_HID_MAX_REPORT];
    SDL_hid_device *handle;
    int rc;
    if (firstOut != NULL) {
        *firstOut = 0;
    }
    if (lenOut != NULL) {
        *lenOut = 0;
    }
    handle = SDL_hid_open_path(candidate->backend_path, 0);
    if (handle == NULL) {
        return false;
    }
    rc = SDL_hid_read_timeout(handle, report, sizeof(report), 25);
    if (rc > 0) {
        candidate->probed = true;
        candidate->probe_first = report[0];
        candidate->probe_len = (size_t) rc;
        if (firstOut != NULL) {
            *firstOut = report[0];
        }
        if (lenOut != NULL) {
            *lenOut = (size_t) rc;
        }
        ok = SteamTritonInputReportFirst(report[0]);
    }
    SDL_hid_close(handle);
    return ok;
}
