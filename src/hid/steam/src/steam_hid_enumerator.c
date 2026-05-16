#include "steam_hid_common.h"
#include "steam_triton_constants.h"

#include "ihs_enumeration.h"
#include "session/session_pri.h"

#include <stdlib.h>
#include <string.h>

#define STEAM_HID_MAX_CANDIDATES 32

typedef struct SteamHIDEnumeration {
    IHS_Enumeration base;
    SteamHIDProvider *provider;
    bool probe;
    bool cached;
    const char *source;
    SteamHIDCandidate candidates[STEAM_HID_MAX_CANDIDATES];
    size_t count;
    size_t index;
    struct {
        char path[STEAM_HID_MAX_PATH + sizeof(STEAM_HID_PATH_PREFIX)];
        char product[STEAM_HID_MAX_STRING];
        char serial[STEAM_HID_MAX_STRING];
    } temp;
} SteamHIDEnumeration;

typedef struct SteamHIDEnumerationConfig {
    SteamHIDProvider *provider;
    bool probe;
    bool cached;
    const char *source;
    SteamHIDCandidate candidate;
} SteamHIDEnumerationConfig;

static IHS_Enumeration *EnumerationAlloc(const IHS_EnumerationClass *cls, void *arg);
static void EnumerationFree(IHS_Enumeration *enumeration);
static size_t EnumerationCount(const IHS_Enumeration *enumeration);
static void EnumerationReset(IHS_Enumeration *enumeration);
static bool EnumerationEnded(const IHS_Enumeration *enumeration);
static void *EnumerationGet(const IHS_Enumeration *enumeration);
static void *EnumerationNext(IHS_Enumeration *enumeration);
static void EnumerationBuild(SteamHIDEnumeration *enumeration);
static void LogCandidate(SteamHIDEnumeration *enumeration, const SteamHIDCandidate *candidate, const char *reason);

static const IHS_EnumerationClass EnumerationClass = {
        .alloc = EnumerationAlloc,
        .free = EnumerationFree,
        .count = EnumerationCount,
        .reset = EnumerationReset,
        .ended = EnumerationEnded,
        .get = EnumerationGet,
        .next = EnumerationNext,
};

IHS_Enumeration *SteamHIDEnumerate(SteamHIDProvider *provider) {
    SteamHIDEnumerationConfig config = {
            .provider = provider,
            .probe = true,
            .source = "probe_initial",
    };
    return IHS_EnumerationCreate(&EnumerationClass, &config);
}

IHS_Enumeration *SteamHIDEnumerateNoProbe(SteamHIDProvider *provider) {
    SteamHIDEnumerationConfig config = {
            .provider = provider,
            .probe = false,
            .source = "no_probe_idle",
    };
    return IHS_EnumerationCreate(&EnumerationClass, &config);
}

IHS_Enumeration *SteamHIDEnumerateCached(SteamHIDProvider *provider, const SteamHIDCandidate *candidate) {
    SteamHIDEnumerationConfig config = {
            .provider = provider,
            .probe = false,
            .cached = true,
            .source = "active_cache",
    };
    if (candidate != NULL) {
        config.candidate = *candidate;
    }
    return IHS_EnumerationCreate(&EnumerationClass, &config);
}

bool SteamHIDEnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info) {
    SteamHIDEnumeration *steamEnum = (SteamHIDEnumeration *) enumeration;
    SteamHIDCandidate *candidate = EnumerationGet(enumeration);
    if (candidate == NULL) {
        return false;
    }
    snprintf(steamEnum->temp.path, sizeof(steamEnum->temp.path), "%s", candidate->remote_path);
    snprintf(steamEnum->temp.product, sizeof(steamEnum->temp.product), "%s",
             candidate->product[0] != '\0' ? candidate->product : "Steam Controller");
    snprintf(steamEnum->temp.serial, sizeof(steamEnum->temp.serial), "%s", candidate->serial);
    info->path = steamEnum->temp.path;
    info->product_string = steamEnum->temp.product;
    info->serial_number = steamEnum->temp.serial[0] != '\0' ? steamEnum->temp.serial : NULL;
    info->vendor_id = candidate->vendor_id;
    info->product_id = candidate->product_id;
    info->product_version = candidate->release_number;
    info->interface_number = candidate->interface_number;
    if (steamEnum->provider->base.manager != NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) steamEnum->provider), IHS_LogLevelInfo,
                       "SteamHID", "device info path=%s generic_gamepad=false generic_joystick=false",
                       info->path);
    }
    return true;
}

static IHS_Enumeration *EnumerationAlloc(const IHS_EnumerationClass *cls, void *arg) {
    const SteamHIDEnumerationConfig *config = arg;
    SteamHIDEnumeration *enumeration = calloc(1, sizeof(SteamHIDEnumeration));
    enumeration->base.cls = cls;
    enumeration->provider = config != NULL ? config->provider : NULL;
    enumeration->probe = config == NULL || config->probe;
    enumeration->cached = config != NULL && config->cached;
    enumeration->source = config != NULL && config->source != NULL ? config->source :
                          (enumeration->probe ? "probe_initial" : "no_probe_idle");
    if (enumeration->cached && config != NULL) {
        enumeration->candidates[0] = config->candidate;
        enumeration->candidates[0].selected = true;
        enumeration->count = 1;
        if (enumeration->provider != NULL && enumeration->provider->base.manager != NULL) {
            IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) enumeration->provider),
                           IHS_LogLevelInfo, "SteamHID", "enumerate source=%s count=1",
                           enumeration->source);
        }
        LogCandidate(enumeration, &enumeration->candidates[0], "selected reason=active_cache");
        EnumerationReset((IHS_Enumeration *) enumeration);
        return (IHS_Enumeration *) enumeration;
    }
    EnumerationBuild(enumeration);
    EnumerationReset((IHS_Enumeration *) enumeration);
    return (IHS_Enumeration *) enumeration;
}

static void EnumerationFree(IHS_Enumeration *enumeration) {
    free(enumeration);
}

static size_t EnumerationCount(const IHS_Enumeration *enumeration) {
    const SteamHIDEnumeration *steamEnum = (const SteamHIDEnumeration *) enumeration;
    return steamEnum->count;
}

static void EnumerationReset(IHS_Enumeration *enumeration) {
    ((SteamHIDEnumeration *) enumeration)->index = 0;
}

static bool EnumerationEnded(const IHS_Enumeration *enumeration) {
    const SteamHIDEnumeration *steamEnum = (const SteamHIDEnumeration *) enumeration;
    return steamEnum->index >= steamEnum->count;
}

static void *EnumerationGet(const IHS_Enumeration *enumeration) {
    const SteamHIDEnumeration *steamEnum = (const SteamHIDEnumeration *) enumeration;
    if (steamEnum->index >= steamEnum->count) {
        return NULL;
    }
    return (void *) &steamEnum->candidates[steamEnum->index];
}

static void *EnumerationNext(IHS_Enumeration *enumeration) {
    SteamHIDEnumeration *steamEnum = (SteamHIDEnumeration *) enumeration;
    if (steamEnum->index < steamEnum->count) {
        steamEnum->index++;
    }
    return EnumerationGet(enumeration);
}

static void EnumerationBuild(SteamHIDEnumeration *enumeration) {
    struct SDL_hid_device_info *list;
    struct SDL_hid_device_info *item;
    SteamHIDCandidate accepted[STEAM_HID_MAX_CANDIDATES];
    size_t acceptedCount = 0;
    int selected = -1;

    SDL_hid_init();
    if (enumeration->provider != NULL && enumeration->provider->base.manager != NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) enumeration->provider),
                       IHS_LogLevelInfo, "SteamHID", "enumerate source=%s probe=%d",
                       enumeration->source, enumeration->probe ? 1 : 0);
    }
    list = SDL_hid_enumerate(STEAM_HID_VENDOR_VALVE, STEAM_HID_PID_TRITON_PROTEUS_DONGLE);
    for (item = list; item != NULL; item = item->next) {
        SteamHIDCandidate candidate;
        SteamHIDCandidateFromSDL(&candidate, item);
        LogCandidate(enumeration, &candidate, candidate.allowed ? "allowed" : "filtered");
        if (!candidate.allowed || acceptedCount >= STEAM_HID_MAX_CANDIDATES) {
            continue;
        }
        if (enumeration->probe && SteamHIDProbeCandidate(&candidate, NULL, NULL) && selected < 0) {
            selected = (int) acceptedCount;
        }
        accepted[acceptedCount++] = candidate;
    }
    SDL_hid_free_enumeration(list);

    if (acceptedCount == 0) {
        enumeration->count = 0;
        return;
    }
    if (selected < 0 && enumeration->probe) {
        if (enumeration->provider != NULL && enumeration->provider->base.manager != NULL) {
            IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) enumeration->provider),
                           IHS_LogLevelInfo, "SteamHID",
                           "no online Triton controller detected; receiver candidates=%zu", acceptedCount);
        }
        enumeration->count = 0;
        return;
    }
    if (selected < 0) {
        for (size_t i = 0; i < acceptedCount; ++i) {
            if (accepted[i].interface_number == 2) {
                selected = (int) i;
                break;
            }
        }
    }
    if (selected < 0) {
        selected = 0;
    }
    accepted[selected].selected = true;
    enumeration->candidates[0] = accepted[selected];
    enumeration->count = 1;
    if (enumeration->provider != NULL && enumeration->provider->base.manager != NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) enumeration->provider),
                       IHS_LogLevelInfo, "SteamHID", "enumerate source=%s count=1",
                       enumeration->source);
    }
    LogCandidate(enumeration, &enumeration->candidates[0],
                 enumeration->candidates[0].probed ? "selected reason=triton_payload_detected" :
                                                       "selected reason=no_probe_receiver_present");
}

static void LogCandidate(SteamHIDEnumeration *enumeration, const SteamHIDCandidate *candidate, const char *reason) {
    if (enumeration->provider == NULL || enumeration->provider->base.manager == NULL) {
        return;
    }
    IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) enumeration->provider), IHS_LogLevelInfo,
                   "SteamHID",
                   "candidate path=%s vid=%04x pid=%04x iface=%d usage_page=%04x usage=%04x product=%s serial=%s probed=%d first=%02x len=%zu %s",
                   candidate->backend_path, candidate->vendor_id, candidate->product_id,
                   candidate->interface_number, candidate->usage_page, candidate->usage,
                   candidate->product, candidate->serial, candidate->probed ? 1 : 0,
                   candidate->probe_first, candidate->probe_len, reason != NULL ? reason : "");
}
