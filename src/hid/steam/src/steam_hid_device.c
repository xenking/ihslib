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
static int DeviceSendLizardOff(SteamHIDDevice *device, const char *reason);
static void DeviceCopyReport(SteamHIDDevice *device, const uint8_t *report, size_t reportLen);
static bool DeviceQueueReportLocked(SteamHIDDevice *device, const uint8_t *report, size_t reportLen);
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
}

static int DeviceWrite(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    IHS_MutexLock(steam->ioLock);
    int rc = SDL_hid_write(steam->handle, data, dataLen);
    IHS_MutexUnlock(steam->ioLock);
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
    IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                     "send feature len=%zu report_id=%02x cmd=%02x rc=%d",
                     dataLen, dataLen > 0 ? data[0] : 0, dataLen > 1 ? data[1] : 0, rc);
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
    IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "SteamHID",
                     "get feature report_id=%02x requested_len=%zu rc=%d cmd=%02x",
                     reportNumber[0], length, rc, rc > 1 ? report[1] : 0);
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
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "SteamHID",
                     "DeviceStartInputReports steam:// length=%zu", length);
    if (steam->readThread == NULL) {
        steam->running = true;
        steam->lastRateTick = SDL_GetTicks();
        steam->lastLizardTick = 0;
        steam->readThread = IHS_ThreadCreate(DeviceReadWorker, "SteamHIDRead", steam);
    }
    return 0;
}

static int DeviceRequestFullReport(IHS_HIDDevice *device) {
    SteamHIDDevice *steam = (SteamHIDDevice *) device;
    bool queued = false;
    IHS_HIDDeviceLock(device);
    if (steam->latestReportLen > 0) {
        queued = DeviceQueueReportLocked(steam, steam->latestReport, steam->latestReportLen);
    }
    IHS_HIDDeviceUnlock(device);
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "SteamHID",
                     "request full latest_len=%zu queued=%d", steam->latestReportLen, queued ? 1 : 0);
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
        IHS_HIDDeviceLock(base);
        if (DeviceQueueReportLocked(steam, report, (size_t) rc)) {
            DeviceCopyReport(steam, report, (size_t) rc);
        }
        IHS_HIDDeviceUnlock(base);
        IHS_SessionHIDSendReport(IHS_HIDDeviceGetSession(base));
    }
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
    if (reportLen > sizeof(device->latestReport)) {
        reportLen = sizeof(device->latestReport);
    }
    memcpy(device->latestReport, report, reportLen);
    device->latestReportLen = reportLen;
}

static bool DeviceQueueReportLocked(SteamHIDDevice *device, const uint8_t *report, size_t reportLen) {
    uint32_t now;
    if (reportLen == 0 || device->remoteReportLength < reportLen) {
        IHS_HIDDeviceLog((IHS_HIDDevice *) device, IHS_LogLevelWarn, "SteamHID",
                         "input drop len=%zu remote_len=%zu first=%02x", reportLen,
                         device->remoteReportLength, reportLen > 0 ? report[0] : 0);
        return false;
    }
    IHS_HIDDeviceReportAddFull((IHS_HIDDevice *) device, report, reportLen);
    device->reportCount++;
    now = SDL_GetTicks();
    if (!device->firstReportLogged) {
        IHS_HIDDeviceLog((IHS_HIDDevice *) device, IHS_LogLevelInfo, "SteamHID",
                         "input first report len=%zu first=%02x type=%s",
                         reportLen, report[0], SteamTritonInputReportFirst(report[0]) ? "triton" : "other");
        device->firstReportLogged = 1;
    }
    if (device->lastRateTick == 0 || (uint32_t) (now - device->lastRateTick) >= 1000u) {
        IHS_HIDDeviceLog((IHS_HIDDevice *) device, IHS_LogLevelInfo, "SteamHID",
                         "input rate reports_per_sec=%u last_len=%zu last_first=%02x",
                         device->reportCount, reportLen, report[0]);
        device->reportCount = 0;
        device->lastRateTick = now;
    }
    return true;
}

static void BufferWriteCString(IHS_Buffer *dest, const char *s) {
    if (s == NULL) {
        s = "";
    }
    IHS_BufferWriteMem(dest, 0, (const unsigned char *) s, strlen(s) + 1);
}
