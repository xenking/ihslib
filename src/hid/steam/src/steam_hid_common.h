#pragma once

#include "ihslib/hid.h"
#include "ihslib/hid/steam.h"
#include "ihs_thread.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_hidapi.h>

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <wchar.h>

#define STEAM_HID_PATH_PREFIX "steam://hidapi/"
#define STEAM_HID_MAX_PATH 512
#define STEAM_HID_MAX_STRING 128
#define STEAM_HID_MAX_REPORT 256
#define STEAM_HID_LIZARD_REFRESH_MS 3000u

struct SteamHIDProvider;

typedef struct SteamHIDCandidate {
    char backend_path[STEAM_HID_MAX_PATH];
    char remote_path[STEAM_HID_MAX_PATH + sizeof(STEAM_HID_PATH_PREFIX)];
    uint16_t vendor_id;
    uint16_t product_id;
    uint16_t release_number;
    int interface_number;
    uint16_t usage_page;
    uint16_t usage;
    char manufacturer[STEAM_HID_MAX_STRING];
    char product[STEAM_HID_MAX_STRING];
    char serial[STEAM_HID_MAX_STRING];
    bool selected;
    bool allowed;
    bool probed;
    uint8_t probe_first;
    size_t probe_len;
} SteamHIDCandidate;

typedef struct SteamHIDDevice {
    IHS_HIDDevice base;
    struct SteamHIDProvider *provider;
    SteamHIDCandidate info;
    SDL_hid_device *handle;
    IHS_Mutex *ioLock;
    IHS_Thread *readThread;
    bool running;
    bool inputStarted;
    size_t remoteReportLength;
    uint8_t latestReport[STEAM_HID_MAX_REPORT];
    size_t latestReportLen;
    uint32_t firstReportLogged;
    uint32_t reportCount;
    uint32_t lastRateTick;
    uint32_t lastLizardTick;
} SteamHIDDevice;

typedef struct SteamHIDProvider {
    IHS_HIDProvider base;
    bool enabled;
} SteamHIDProvider;

void SteamHIDCopyWide(char *dest, size_t destLen, const wchar_t *src);
bool SteamHIDCandidateAllowed(const SteamHIDCandidate *candidate);
void SteamHIDCandidateFromSDL(SteamHIDCandidate *candidate, const struct SDL_hid_device_info *info);
bool SteamHIDProbeCandidate(SteamHIDCandidate *candidate, uint8_t *firstOut, size_t *lenOut);

IHS_Enumeration *SteamHIDEnumerate(SteamHIDProvider *provider);
bool SteamHIDEnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info);

IHS_HIDDevice *SteamHIDDeviceCreate(SteamHIDProvider *provider, const SteamHIDCandidate *candidate);
