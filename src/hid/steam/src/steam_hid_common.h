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
#define STEAM_HID_DEFAULT_STARTUP_HZ 60u
#define STEAM_HID_DEFAULT_STEADY_HZ 0u
#define STEAM_HID_DEFAULT_STARTUP_MS 8000u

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
    bool hostOutputSeen;
    size_t remoteReportLength;
    uint8_t latestReport[STEAM_HID_MAX_REPORT];
    size_t latestReportLen;
    uint8_t latestStateReport[STEAM_HID_MAX_REPORT];
    size_t latestStateReportLen;
    uint8_t lastSentStateReport[STEAM_HID_MAX_REPORT];
    size_t lastSentStateReportLen;
    bool lastSentStateReportValid;
    bool firstReportLogged;
    bool firstPacedReportSent;
    bool immediateMode;
    uint32_t startupHz;
    uint32_t steadyHz;
    uint32_t startupMs;
    uint32_t rawReportsThisSec;
    uint32_t rawStateReportsThisSec;
    uint32_t rawNonStateReportsThisSec;
    uint32_t remoteReportsThisSec;
    uint32_t remoteStateReportsThisSec;
    uint32_t remoteNonStateReportsThisSec;
    uint32_t droppedByPacingThisSec;
    uint32_t typeStateThisSec;
    uint32_t typeBatteryThisSec;
    uint32_t typeBleStateThisSec;
    uint32_t typeWirelessXThisSec;
    uint32_t typeWirelessThisSec;
    uint32_t typeOtherThisSec;
    uint32_t lastTelemetryTick;
    uint32_t lastSendTick;
    uint32_t startInputReportsTick;
    uint32_t lastLizardTick;
    uint32_t featureSendCount;
    uint32_t featureGetCount;
    uint32_t featureSendFailCount;
    uint32_t featureGetFailCount;
    bool countedActive;
} SteamHIDDevice;

typedef struct SteamHIDProvider {
    IHS_HIDProvider base;
    IHS_Mutex *lock;
    bool enabled;
    size_t activeOpenCount;
    SteamHIDCandidate activeCandidate;
    bool activeCandidateValid;
    size_t cachedConnectedCount;
    bool cachedConnectedCountValid;
    uint32_t connectedCacheTick;
    uint32_t lastConnectedCountLogTick;
} SteamHIDProvider;

void SteamHIDCopyWide(char *dest, size_t destLen, const wchar_t *src);
bool SteamHIDCandidateAllowed(const SteamHIDCandidate *candidate);
void SteamHIDCandidateFromSDL(SteamHIDCandidate *candidate, const struct SDL_hid_device_info *info);
bool SteamHIDProbeCandidate(SteamHIDCandidate *candidate, uint8_t *firstOut, size_t *lenOut);

IHS_Enumeration *SteamHIDEnumerate(SteamHIDProvider *provider);
IHS_Enumeration *SteamHIDEnumerateNoProbe(SteamHIDProvider *provider);
IHS_Enumeration *SteamHIDEnumerateCached(SteamHIDProvider *provider, const SteamHIDCandidate *candidate);
bool SteamHIDEnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info);

void SteamHIDProviderDeviceOpened(SteamHIDProvider *provider, const SteamHIDCandidate *candidate);
void SteamHIDProviderDeviceClosed(SteamHIDProvider *provider);

IHS_HIDDevice *SteamHIDDeviceCreate(SteamHIDProvider *provider, const SteamHIDCandidate *candidate);
