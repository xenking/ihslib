#include "steam_hid_common.h"
#include "steam_triton_constants.h"

#include "hid/device.h"
#include "ihslib/buffer.h"
#include "session/session_pri.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static IHS_HIDDevice *DeviceAlloc(const IHS_HIDDeviceClass *cls);
static void DeviceOpened(IHS_HIDDevice *device);
static void DeviceFree(IHS_HIDDevice *device);
static void DeviceClose(IHS_HIDDevice *device);
static int DeviceWrite(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen);
static int DeviceRead(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length, uint32_t timeoutMs);
static int DeviceSendFeatureReport(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen);
static int DeviceGetFeatureReport(IHS_HIDDevice *device, const uint8_t *reportNumber, size_t reportNumberLen,
                                  IHS_Buffer *dest, size_t length);
static int DeviceVendorString(IHS_HIDDevice *device, IHS_Buffer *dest);
static int DeviceProductString(IHS_HIDDevice *device, IHS_Buffer *dest);
static int DeviceSerialNumber(IHS_HIDDevice *device, IHS_Buffer *dest);
static int DeviceStartInputReports(IHS_HIDDevice *device, size_t length);
static int DeviceRequestFullReport(IHS_HIDDevice *device);
static int DeviceRequestDisconnect(IHS_HIDDevice *device, int method, const uint8_t *data, size_t dataLen);
static void DeviceReadWorker(void *context);
static void DeviceLoadPacingConfig(SteamHIDDevice *device);
static int DeviceSendLizardOff(SteamHIDDevice *device, const char *reason);
static void DeviceCopyReport(SteamHIDDevice *device, const uint8_t *report, size_t reportLen);
static bool DeviceQueueReportLocked(SteamHIDDevice *device, const uint8_t *report, size_t reportLen);
static bool DeviceSendLatestReportLocked(SteamHIDDevice *device, uint32_t now);
static bool DeviceShouldSendLatestLocked(SteamHIDDevice *device, uint32_t now, const uint8_t *report, size_t reportLen);
static bool DevicePacingActive(const SteamHIDDevice *device, uint32_t now);
static uint32_t DevicePacingIntervalMs(const SteamHIDDevice *device, uint32_t now);
static bool DeviceReportIsPaceableState(const uint8_t *report, size_t reportLen);
static bool DeviceReportIsValidState(const uint8_t *report, size_t reportLen);
static bool DeviceStateReportChangedSinceLastSend(const SteamHIDDevice *device,
                                                  const uint8_t *report, size_t reportLen);
static void DeviceCountReportLocked(SteamHIDDevice *device, const uint8_t *report, size_t reportLen);
static void DeviceLogTelemetryLocked(SteamHIDDevice *device, uint32_t now);
static uint32_t DeviceEnvUInt(const char *name, uint32_t fallback, uint32_t minValue, uint32_t maxValue);
static bool DeviceEnvBool(const char *name);
static const char *DeviceReportTypeName(uint8_t first);
static void BufferWriteCString(IHS_Buffer *dest, const char *s);

static const IHS_HIDDeviceClass DeviceClass = {
        .alloc = DeviceAlloc,
        .free = DeviceFree,
        .opened = DeviceOpened,
        .close = DeviceClose,
        .write = DeviceWrite,
        .read = DeviceRead,
        .sendFeatureReport = DeviceSendFeatureReport,
        .getFeatureReport = DeviceGetFeatureReport,
        .getVendorString = DeviceVendorString,
        .getProductString = DeviceProductString,
        .getSerialNumberString = DeviceSerialNumber,
        .startInputReports = DeviceStartInputReports,
        .requestFullReport = DeviceRequestFullReport,
        .requestDisconnect = DeviceRequestDisconnect,
};

IHS_HIDDevice *SteamHIDDeviceCreate(SteamHIDProvider *provider, const SteamHIDCandidate *candidate) {
    SteamHIDDevice *device = (SteamHIDDevice *) IHS_HIDDeviceCreate(&DeviceClass);
    device->provider = provider;
    device->info = *candidate;
    device->ioLock = IHS_MutexCreate();
    device->handle = SDL_hid_open_path(candidate->backend_path, 0);
    if (device->handle == NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) provider), IHS_LogLevelWarn, "SteamHID",
                       "open backend failed path=%s err=%s", candidate->backend_path, SDL_GetError());
        DeviceFree((IHS_HIDDevice *) device);
        return NULL;
    }
    IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) provider), IHS_LogLevelInfo, "SteamHID",
                   "open backend=hidapi path=%s remote=%s vid=%04x pid=%04x iface=%d",
                   candidate->backend_path, candidate->remote_path, candidate->vendor_id,
                   candidate->product_id, candidate->interface_number);
    SteamHIDProviderDeviceOpened(provider, candidate);
    device->countedActive = true;
    DeviceSendLizardOff(device, "open");
    return (IHS_HIDDevice *) device;
}

static IHS_HIDDevice *DeviceAlloc(const IHS_HIDDeviceClass *cls) {
    SteamHIDDevice *device = calloc(1, sizeof(SteamHIDDevice));
    device->base.cls = cls;
    return (IHS_HIDDevice *) device;
}

static void DeviceOpened(IHS_HIDDevice *device) {
    (void) device;
}

static void DeviceFree(IHS_HIDDevice *device) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    if (steam->ioLock != NULL) {
        IHS_MutexDestroy(steam->ioLock);
        steam->ioLock = NULL;
    }
    free(device);
}

static void DeviceClose(IHS_HIDDevice *device) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    steam->running = false;
    if (steam->readThread != NULL) {
        IHS_ThreadJoin(steam->readThread);
        steam->readThread = NULL;
    }
    if (steam->handle != NULL) {
        SDL_hid_close(steam->handle);
        steam->handle = NULL;
    }
    if (steam->countedActive) {
        SteamHIDProviderDeviceClosed(steam->provider);
        steam->countedActive = false;
    }
}

static int DeviceWrite(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    IHS_MutexLock(steam->ioLock);
    int rc = SDL_hid_write(steam->handle, data, dataLen);
    IHS_MutexUnlock(steam->ioLock);
    if (rc >= 0) {
        IHS_HIDDeviceLock(device);
        steam->hostOutputSeen = true;
        IHS_HIDDeviceUnlock(device);
    }
    IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                     "write len=%zu first=%02x rc=%d", dataLen, dataLen > 0 ? data[0] : 0, rc);
    return rc >= 0 ? 0 : -1;
}

static int DeviceRead(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length, uint32_t timeoutMs) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    uint8_t report[STEAM_HID_MAX_REPORT];
    size_t readLen = length < sizeof(report) ? length : sizeof(report);
    IHS_MutexLock(steam->ioLock);
    int rc = SDL_hid_read_timeout(steam->handle, report, readLen, (int) timeoutMs);
    IHS_MutexUnlock(steam->ioLock);
    if (rc <= 0) {
        IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelVerbose, "SteamHID",
                         "read timeout_ms=%u requested_len=%zu rc=%d", timeoutMs, length, rc);
        return rc < 0 ? -1 : 0;
    }
    IHS_BufferWriteMem(dest, 0, report, (size_t) rc);
    DeviceCopyReport(steam, report, (size_t) rc);
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "SteamHID",
                     "read len=%d first=%02x", rc, report[0]);
    return 0;
}

static int DeviceSendFeatureReport(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    IHS_MutexLock(steam->ioLock);
    int rc = SDL_hid_send_feature_report(steam->handle, data, dataLen);
    IHS_MutexUnlock(steam->ioLock);
    steam->featureSendCount++;
    if (rc < 0) {
        steam->featureSendFailCount++;
    }
    IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                     "send feature report_id=%02x cmd=%02x len=%zu rc=%d total=%u fail_total=%u",
                     dataLen > 0 ? data[0] : 0, dataLen > 1 ? data[1] : 0, dataLen, rc,
                     steam->featureSendCount, steam->featureSendFailCount);
    return rc >= 0 ? 0 : -1;
}

static int DeviceGetFeatureReport(IHS_HIDDevice *device, const uint8_t *reportNumber, size_t reportNumberLen,
                                  IHS_Buffer *dest, size_t length) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    uint8_t report[STEAM_HID_MAX_REPORT];
    size_t reportLen = length < sizeof(report) ? length : sizeof(report);
    int rc;
    memset(report, 0, sizeof(report));
    if (reportLen == 0 || reportNumberLen == 0) {
        return -1;
    }
    report[0] = reportNumber[0];
    IHS_MutexLock(steam->ioLock);
    rc = SDL_hid_get_feature_report(steam->handle, report, reportLen);
    IHS_MutexUnlock(steam->ioLock);
    steam->featureGetCount++;
    if (rc < 0) {
        steam->featureGetFailCount++;
    }
    IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                     "get feature report_id=%02x requested_len=%zu rc=%d cmd=%02x total=%u fail_total=%u",
                     reportNumber[0], length, rc, rc > 1 ? report[1] : 0,
                     steam->featureGetCount, steam->featureGetFailCount);
    if (rc <= 0) {
        return -1;
    }
    IHS_BufferWriteMem(dest, 0, report, (size_t) rc);
    return 0;
}

static int DeviceVendorString(IHS_HIDDevice *device, IHS_Buffer *dest) {
    (void) device;
    BufferWriteCString(dest, "Valve Software");
    return 0;
}

static int DeviceProductString(IHS_HIDDevice *device, IHS_Buffer *dest) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    BufferWriteCString(dest, steam->info.product[0] != '\0' ? steam->info.product : "Steam Controller");
    return 0;
}

static int DeviceSerialNumber(IHS_HIDDevice *device, IHS_Buffer *dest) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    BufferWriteCString(dest, steam->info.serial);
    return 0;
}

static int DeviceStartInputReports(IHS_HIDDevice *device, size_t length) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    steam->remoteReportLength = length;
    steam->inputStarted = true;
    steam->hostOutputSeen = false;
    steam->latestReportLen = 0;
    steam->latestStateReportLen = 0;
    steam->lastSentStateReportLen = 0;
    steam->lastSentStateReportValid = false;
    steam->firstReportLogged = false;
    steam->startInputReportsTick = SDL_GetTicks();
    steam->lastSendTick = 0;
    steam->lastTelemetryTick = steam->startInputReportsTick;
    steam->firstPacedReportSent = false;
    steam->rawReportsThisSec = 0;
    steam->rawStateReportsThisSec = 0;
    steam->rawNonStateReportsThisSec = 0;
    steam->remoteReportsThisSec = 0;
    steam->remoteStateReportsThisSec = 0;
    steam->remoteNonStateReportsThisSec = 0;
    steam->droppedByPacingThisSec = 0;
    steam->typeStateThisSec = 0;
    steam->typeBatteryThisSec = 0;
    steam->typeBleStateThisSec = 0;
    steam->typeWirelessXThisSec = 0;
    steam->typeWirelessThisSec = 0;
    steam->typeOtherThisSec = 0;
    DeviceLoadPacingConfig(steam);
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "SteamHID",
                     "DeviceStartInputReports steam:// length=%zu pacing startup_hz=%u steady_hz=%u startup_ms=%u immediate=%d",
                     length, steam->startupHz, steam->steadyHz, steam->startupMs, steam->immediateMode ? 1 : 0);
    if (steam->readThread == NULL) {
        steam->running = true;
        steam->lastLizardTick = 0;
        steam->readThread = IHS_ThreadCreate(DeviceReadWorker, "SteamHIDRead", steam);
    }
    return 0;
}

static int DeviceRequestFullReport(IHS_HIDDevice *device) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    bool queued = false;
    bool queuedState = false;
    bool fallbackAny = false;
    bool noReport = false;
    size_t latestAnyLen;
    size_t latestStateLen;
    uint8_t latestAnyFirst;
    uint8_t latestStateFirst;
    bool stateValid;
    IHS_HIDDeviceLock(device);
    latestAnyLen = steam->latestReportLen;
    latestStateLen = steam->latestStateReportLen;
    latestAnyFirst = latestAnyLen > 0 ? steam->latestReport[0] : 0;
    latestStateFirst = latestStateLen > 0 ? steam->latestStateReport[0] : 0;
    stateValid = DeviceReportIsValidState(steam->latestStateReport, steam->latestStateReportLen);
    if (stateValid) {
        queued = DeviceQueueReportLocked(steam, steam->latestStateReport, steam->latestStateReportLen);
        queuedState = queued;
    } else if (steam->latestReportLen > 0) {
        queued = DeviceQueueReportLocked(steam, steam->latestReport, steam->latestReportLen);
        fallbackAny = queued;
    } else {
        noReport = true;
    }
    IHS_HIDDeviceUnlock(device);
    IHS_HIDDeviceLog(device, (fallbackAny || noReport || !queued) ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                     "request full state_len=%zu state_first=%02x state_valid=%d latest_any_len=%zu latest_any_first=%02x queued=%d queued_state=%d fallback_any=%d no_report=%d",
                     latestStateLen, latestStateFirst, stateValid ? 1 : 0,
                     latestAnyLen, latestAnyFirst, queued ? 1 : 0, queuedState ? 1 : 0,
                     fallbackAny ? 1 : 0, noReport ? 1 : 0);
    return 0;
}

static int DeviceRequestDisconnect(IHS_HIDDevice *device, int method, const uint8_t *data, size_t dataLen) {
    (void) data;
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "SteamHID",
                     "disconnect method=%d data_len=%zu", method, dataLen);
    return 0;
}

static void DeviceReadWorker(void *context) {
    SteamHIDDevice *steam = context;
    IHS_HIDDevice *base = (IHS_HIDDevice *) steam;
    uint8_t report[STEAM_HID_MAX_REPORT];
    while (steam->running) {
        uint32_t now = SDL_GetTicks();
        int rc;
        bool send = false;
        if (steam->lastLizardTick == 0 || (uint32_t) (now - steam->lastLizardTick) >= STEAM_HID_LIZARD_REFRESH_MS) {
            IHS_MutexLock(steam->ioLock);
            DeviceSendLizardOff(steam, steam->lastLizardTick == 0 ? "start" : "refresh");
            IHS_MutexUnlock(steam->ioLock);
            steam->lastLizardTick = now;
        }
        IHS_MutexLock(steam->ioLock);
        rc = SDL_hid_read_timeout(steam->handle, report, sizeof(report), 10);
        IHS_MutexUnlock(steam->ioLock);
        if (rc <= 0) {
            continue;
        }
        now = SDL_GetTicks();
        IHS_HIDDeviceLock(base);
        DeviceCopyReport(steam, report, (size_t) rc);
        DeviceCountReportLocked(steam, report, (size_t) rc);
        if (DeviceShouldSendLatestLocked(steam, now, report, (size_t) rc)) {
            send = DeviceSendLatestReportLocked(steam, now);
        } else {
            steam->droppedByPacingThisSec++;
        }
        DeviceLogTelemetryLocked(steam, now);
        IHS_HIDDeviceUnlock(base);
        if (send) {
            IHS_SessionHIDSendReport(IHS_HIDDeviceGetSession(base));
        }
    }
}

static void DeviceLoadPacingConfig(SteamHIDDevice *device) {
    device->startupHz = DeviceEnvUInt("IHSPLAY_STEAM_HID_STARTUP_HZ", STEAM_HID_DEFAULT_STARTUP_HZ, 0, 1000);
    device->steadyHz = DeviceEnvUInt("IHSPLAY_STEAM_HID_STEADY_HZ", STEAM_HID_DEFAULT_STEADY_HZ, 0, 1000);
    device->startupMs = DeviceEnvUInt("IHSPLAY_STEAM_HID_STARTUP_MS", STEAM_HID_DEFAULT_STARTUP_MS, 0, 60000);
    device->immediateMode = DeviceEnvBool("IHSPLAY_STEAM_HID_IMMEDIATE");
}

static int DeviceSendLizardOff(SteamHIDDevice *device, const char *reason) {
    uint8_t report[64];
    int rc;
    memset(report, 0, sizeof(report));
    report[0] = STEAM_HID_FEATURE_REPORT_PRIMARY;
    report[1] = 0x87;
    report[2] = 0x03;
    report[3] = 0x09;
    report[4] = 0x00;
    report[5] = 0x00;
    rc = device->handle != NULL ? SDL_hid_send_feature_report(device->handle, report, sizeof(report)) : -1;
    if (device->base.managed != NULL) {
        IHS_HIDDeviceLog((IHS_HIDDevice *) device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                         "lizard off sent reason=%s len=64 rc=%d bytes=01 87 03 09 00 00", reason, rc);
    } else if (device->provider != NULL && device->provider->base.manager != NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession((IHS_HIDProvider *) device->provider),
                       rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                       "lizard off sent reason=%s len=64 rc=%d bytes=01 87 03 09 00 00", reason, rc);
    }
    return rc;
}

static void DeviceCopyReport(SteamHIDDevice *device, const uint8_t *report, size_t reportLen) {
    size_t copyLen = reportLen;
    if (copyLen > sizeof(device->latestReport)) {
        copyLen = sizeof(device->latestReport);
    }
    memcpy(device->latestReport, report, copyLen);
    device->latestReportLen = copyLen;
    if (DeviceReportIsPaceableState(report, reportLen)) {
        size_t stateLen = reportLen;
        if (stateLen > sizeof(device->latestStateReport)) {
            stateLen = sizeof(device->latestStateReport);
        }
        memcpy(device->latestStateReport, report, stateLen);
        device->latestStateReportLen = stateLen;
    }
}

static bool DeviceQueueReportLocked(SteamHIDDevice *device, const uint8_t *report, size_t reportLen) {
    if (reportLen == 0 || device->remoteReportLength < reportLen) {
        IHS_HIDDeviceLog((IHS_HIDDevice *) device, IHS_LogLevelWarn, "SteamHID",
                         "input drop len=%zu remote_len=%zu first=%02x", reportLen,
                         device->remoteReportLength, reportLen > 0 ? report[0] : 0);
        return false;
    }
    IHS_HIDDeviceReportAddFull((IHS_HIDDevice *) device, report, reportLen);
    if (!device->firstReportLogged) {
        IHS_HIDDeviceLog((IHS_HIDDevice *) device, IHS_LogLevelInfo, "SteamHID",
                         "input first report len=%zu first=%02x type=%s paced=1",
                         reportLen, report[0], DeviceReportTypeName(report[0]));
        device->firstReportLogged = true;
    }
    return true;
}

static bool DeviceSendLatestReportLocked(SteamHIDDevice *device, uint32_t now) {
    if (device->latestReportLen == 0) {
        return false;
    }
    if (!DeviceQueueReportLocked(device, device->latestReport, device->latestReportLen)) {
        return false;
    }
    device->lastSendTick = now;
    device->firstPacedReportSent = true;
    device->remoteReportsThisSec++;
    if (DeviceReportIsPaceableState(device->latestReport, device->latestReportLen)) {
        device->remoteStateReportsThisSec++;
        memcpy(device->lastSentStateReport, device->latestReport, device->latestReportLen);
        device->lastSentStateReportLen = device->latestReportLen;
        device->lastSentStateReportValid = true;
    } else {
        device->remoteNonStateReportsThisSec++;
    }
    return true;
}

static bool DeviceShouldSendLatestLocked(SteamHIDDevice *device, uint32_t now,
                                         const uint8_t *report, size_t reportLen) {
    if (device->immediateMode) {
        return true;
    }
    if (!DeviceReportIsPaceableState(report, reportLen)) {
        return true;
    }
    if (!device->hostOutputSeen) {
        return true;
    }
    if (!DevicePacingActive(device, now)) {
        return true;
    }
    if (DeviceStateReportChangedSinceLastSend(device, report, reportLen)) {
        return true;
    }
    if (!device->firstPacedReportSent && reportLen > 0 && SteamTritonInputReportFirst(report[0])) {
        return true;
    }
    if (device->lastSendTick == 0) {
        return true;
    }
    return (uint32_t) (now - device->lastSendTick) >= DevicePacingIntervalMs(device, now);
}

static bool DevicePacingActive(const SteamHIDDevice *device, uint32_t now) {
    uint32_t elapsed = (uint32_t) (now - device->startInputReportsTick);
    uint32_t hz = elapsed < device->startupMs ? device->startupHz : device->steadyHz;
    return hz > 0;
}

static uint32_t DevicePacingIntervalMs(const SteamHIDDevice *device, uint32_t now) {
    uint32_t elapsed = (uint32_t) (now - device->startInputReportsTick);
    uint32_t hz = elapsed < device->startupMs ? device->startupHz : device->steadyHz;
    if (hz == 0) {
        return 0;
    }
    uint32_t interval = 1000u / hz;
    return interval > 0 ? interval : 1;
}

static bool DeviceReportIsPaceableState(const uint8_t *report, size_t reportLen) {
    return DeviceReportIsValidState(report, reportLen);
}

static bool DeviceReportIsValidState(const uint8_t *report, size_t reportLen) {
    return report != NULL && reportLen == 54 && report[0] == STEAM_TRITON_INPUT_CONTROLLER_STATE;
}

static bool DeviceStateReportChangedSinceLastSend(const SteamHIDDevice *device,
                                                  const uint8_t *report, size_t reportLen) {
    if (!DeviceReportIsPaceableState(report, reportLen)) {
        return false;
    }
    if (!device->lastSentStateReportValid || device->lastSentStateReportLen != reportLen) {
        return true;
    }
    return memcmp(device->lastSentStateReport, report, reportLen) != 0;
}

static void DeviceCountReportLocked(SteamHIDDevice *device, const uint8_t *report, size_t reportLen) {
    device->rawReportsThisSec++;
    if (DeviceReportIsPaceableState(report, reportLen)) {
        device->rawStateReportsThisSec++;
    } else {
        device->rawNonStateReportsThisSec++;
    }
    if (reportLen == 0) {
        device->typeOtherThisSec++;
        return;
    }
    switch (report[0]) {
        case STEAM_TRITON_INPUT_CONTROLLER_STATE:
            device->typeStateThisSec++;
            break;
        case STEAM_TRITON_INPUT_BATTERY_STATUS:
            device->typeBatteryThisSec++;
            break;
        case STEAM_TRITON_INPUT_CONTROLLER_STATE_BLE:
            device->typeBleStateThisSec++;
            break;
        case STEAM_TRITON_INPUT_WIRELESS_STATUS_X:
            device->typeWirelessXThisSec++;
            break;
        case STEAM_TRITON_INPUT_WIRELESS_STATUS:
            device->typeWirelessThisSec++;
            break;
        default:
            device->typeOtherThisSec++;
            break;
    }
}

static void DeviceLogTelemetryLocked(SteamHIDDevice *device, uint32_t now) {
    if (device->lastTelemetryTick != 0 && (uint32_t) (now - device->lastTelemetryTick) < 1000u) {
        return;
    }
    const uint8_t first = device->latestReportLen > 0 ? device->latestReport[0] : 0;
    IHS_HIDDeviceLog((IHS_HIDDevice *) device, IHS_LogLevelInfo, "SteamHID",
                     "input rate raw_reports_read_per_sec=%u raw_state_per_sec=%u raw_nonstate_per_sec=%u remote_reports_sent_per_sec=%u remote_state_per_sec=%u remote_nonstate_per_sec=%u dropped_by_pacing_per_sec=%u latest_len=%zu latest_first=%02x latest_type=%s non_state_counts battery=%u ble_state=%u wireless_x=%u wireless=%u other=%u state=%u interval_ms=%u mode=%s host_output_seen=%d",
                     device->rawReportsThisSec, device->rawStateReportsThisSec, device->rawNonStateReportsThisSec,
                     device->remoteReportsThisSec, device->remoteStateReportsThisSec,
                     device->remoteNonStateReportsThisSec, device->droppedByPacingThisSec,
                     device->latestReportLen, first, device->latestReportLen > 0 ? DeviceReportTypeName(first) : "none",
                     device->typeBatteryThisSec, device->typeBleStateThisSec, device->typeWirelessXThisSec,
                     device->typeWirelessThisSec, device->typeOtherThisSec, device->typeStateThisSec,
                     DevicePacingIntervalMs(device, now),
                     DevicePacingActive(device, now)
                     ? ((uint32_t) (now - device->startInputReportsTick) < device->startupMs ? "startup" : "steady")
                     : "immediate",
                     device->hostOutputSeen ? 1 : 0);
    device->rawReportsThisSec = 0;
    device->rawStateReportsThisSec = 0;
    device->rawNonStateReportsThisSec = 0;
    device->remoteReportsThisSec = 0;
    device->remoteStateReportsThisSec = 0;
    device->remoteNonStateReportsThisSec = 0;
    device->droppedByPacingThisSec = 0;
    device->typeStateThisSec = 0;
    device->typeBatteryThisSec = 0;
    device->typeBleStateThisSec = 0;
    device->typeWirelessXThisSec = 0;
    device->typeWirelessThisSec = 0;
    device->typeOtherThisSec = 0;
    device->lastTelemetryTick = now;
}

static uint32_t DeviceEnvUInt(const char *name, uint32_t fallback, uint32_t minValue, uint32_t maxValue) {
    const char *value = getenv(name);
    if (value == NULL || value[0] == '\0') {
        return fallback;
    }
    char *end = NULL;
    unsigned long parsed = strtoul(value, &end, 10);
    if (end == value) {
        return fallback;
    }
    if (parsed < minValue) {
        return minValue;
    }
    if (parsed > maxValue) {
        return maxValue;
    }
    return (uint32_t) parsed;
}

static bool DeviceEnvBool(const char *name) {
    const char *value = getenv(name);
    return value != NULL && value[0] != '\0' && strcmp(value, "0") != 0 &&
           strcmp(value, "false") != 0 && strcmp(value, "FALSE") != 0 &&
           strcmp(value, "no") != 0 && strcmp(value, "NO") != 0 &&
           strcmp(value, "off") != 0 && strcmp(value, "OFF") != 0;
}

static const char *DeviceReportTypeName(uint8_t first) {
    switch (first) {
        case STEAM_TRITON_INPUT_CONTROLLER_STATE:
            return "controller_state";
        case STEAM_TRITON_INPUT_BATTERY_STATUS:
            return "battery_status";
        case STEAM_TRITON_INPUT_CONTROLLER_STATE_BLE:
            return "controller_state_ble";
        case STEAM_TRITON_INPUT_WIRELESS_STATUS_X:
            return "wireless_status_x";
        case STEAM_TRITON_INPUT_WIRELESS_STATUS:
            return "wireless_status";
        default:
            return "other";
    }
}

static void BufferWriteCString(IHS_Buffer *dest, const char *s) {
    if (s == NULL) {
        s = "";
    }
    IHS_BufferWriteMem(dest, 0, (const unsigned char *) s, strlen(s) + 1);
}
