/*
 *  _____  _   _  _____  _  _  _     
 * |_   _|| | | |/  ___|| |(_)| |     Steam    
 *   | |  | |_| |\ `--. | | _ | |__     In-Home
 *   | |  |  _  | `--. \| || || '_ \      Streaming
 *  _| |_ | | | |/\__/ /| || || |_) |       Library
 *  \___/ \_| |_/\____/ |_||_||_.__/
 *
 * Copyright (c) 2022 Mariotaku <https://github.com/mariotaku>.
 * 
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 * 
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 *
 */
#include "sdl_hid_common.h"
#include "sdl_hid_utils.h"
#include "session/session_pri.h"

#include <stdio.h>
#include <string.h>

#define TRITON_FEATURE_REPORT_CONNECTION_STATE_ALT 0x0c
#define TRITON_FEATURE_REPORT_CONNECTION_STATE 0x0f
#define TRITON_CONNECTION_STATE_CONNECTED 0x02
#define TRITON_FEATURE_REPORT_PRIMARY 0x01
#define TRITON_FEATURE_REPORT_SECONDARY 0x02
#define VALVE_V1_FEATURE_REPORT 0x00
#define VALVE_V1_FEATURE_PAYLOAD_LEN 64
#define VALVE_V1_FEATURE_REPORT_LEN 65
#define VALVE_V1_CMD_GET_DIGITAL_MAPPINGS 0x82
#define VALVE_V1_CMD_GET_ATTRIBUTES_VALUES 0x83
#define VALVE_V1_CMD_GET_DEVICE_INFO 0xa1
#define VALVE_V1_CMD_GET_STRING_ATTRIBUTE 0xae
#define TRITON_FEATURE_REPORT_RETRIES 6
#define TRITON_FEATURE_REPORT_PRIMARY_READY_RETRIES TRITON_FEATURE_REPORT_RETRIES
#define TRITON_FEATURE_REPORT_PRIMARY_EXPOSED_STALLS 2
#define TRITON_FEATURE_REPORT_RETRY_DELAY_MS 2
#define TRITON_DONGLE_GET_WIRELESS_STATE 0xb4
#define TRITON_FEATURE_RESPONSE_LEN 63

typedef enum GetFeatureReportCommand {
    GetFeatureReportGetPowerLevel = 0x02,
    GetFeatureReportGetCaps = 0x04,
    GetFeatureReportGetSerial = 0x07,
} GetFeatureReportCommand;

/**
 * @see https://github.com/libsdl-org/SDL/blob/53dea9830964eee8b5c2a7ee0a65d6e268dc78a1/src/joystick/controller_type.h
 */
typedef enum EControllerType {
    k_ControllerTypeNone = -1,
    k_ControllerTypeUnknown = 0,

    // Steam Controllers
    k_ControllerTypeUnknownSteamController = 1,
    k_ControllerTypeSteamController = 2,
    k_ControllerTypeSteamControllerV2 = 3,

    // Other Controllers
    k_ControllerTypeUnknownNonSteamController = 30,
    k_ControllerTypeXBox360Controller = 31,
    k_ControllerTypeXBoxOneController = 32,
    k_ControllerTypePS3Controller = 33,
    k_ControllerTypePS4Controller = 34,
    k_ControllerTypeWiiController = 35,
    k_ControllerTypeAppleController = 36,
    k_ControllerTypeAndroidController = 37,
    k_ControllerTypeSwitchProController = 38,
    k_ControllerTypeSwitchJoyConLeft = 39,
    k_ControllerTypeSwitchJoyConRight = 40,
    k_ControllerTypeSwitchJoyConPair = 41,
    k_ControllerTypeSwitchInputOnlyController = 42,
    k_ControllerTypeMobileTouch = 43,
    k_ControllerTypeXInputSwitchController = 44,  // Client-side only, used to mark Switch-compatible controllers as not supporting Switch controller protocol
    k_ControllerTypePS5Controller = 45,
    k_ControllerTypeXboxEliteController = 46,
    k_ControllerTypeLastController, // Don't add game controllers below this enumeration - this enumeration can change value
} EControllerType;

typedef struct __attribute__((__packed__)) {
    bool valid;
    bool xinput;
    EControllerType controllerType: 32;
    int32_t playerIndex: 32;
    bool hid;
    uint8_t pad[9];
} DeviceFeatureReport;

_Static_assert(sizeof(DeviceFeatureReport) == 20, "");

bool IsXinputDevice(const SDL_JoystickGUID *guid);

bool IsHIDAPIDevice(const SDL_JoystickGUID *guid);

EControllerType InferControllerType(const SDL_JoystickGUID *guid);

static int GetSDLFeatureReport(IHS_HIDDevice *device, const uint8_t *reportNumber, size_t reportNumberLen,
                               IHS_Buffer *dest, size_t length);

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
static int WriteSyntheticTritonConnectionState(IHS_HIDDevice *device, const uint8_t reportId,
                                               IHS_Buffer *dest, size_t length, const char *reason);
static bool TritonFeatureCacheSlot(uint8_t reportId, size_t *slot);
static void TritonCacheFeatureReport(IHS_HIDDeviceSDL *sdl, const uint8_t *report, size_t reportLen);
static bool TritonWriteCachedFeatureReport(IHS_HIDDevice *device, uint8_t reportId, IHS_Buffer *dest, size_t length);
static bool TritonFeatureCacheMatchesLastRequest(const IHS_HIDDeviceSDL *sdl, size_t slot);
static int TritonReadRawFeatureReport(IHS_HIDDeviceSDL *sdl, const uint8_t *reportNumber, size_t reportNumberLen,
                                      uint8_t *report, size_t reportLen, int maxAttempts);
static bool TritonWriteSyntheticPrimaryFeatureReport(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length,
                                                     const char *reason);
static bool ValveV1WriteSyntheticFeatureReport(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length,
                                               const char *reason);
static bool TritonWriteDongleConnectedFeatureReport(IHS_HIDDevice *device, uint8_t reportId,
                                                    IHS_Buffer *dest, size_t length, const char *reason);
static void TritonFormatHexPreview(const uint8_t *data, size_t dataLen, char *dest, size_t destLen);
#endif

int IHS_HIDDeviceSDLGetFeatureReport(IHS_HIDDevice *device, const uint8_t *reportNumber, size_t reportNumberLen,
                                     IHS_Buffer *dest, size_t length) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    if (sdl->tritonNativeMode && sdl->rawHid != NULL) {
        uint8_t report[256];
        size_t reportLen = length;
        int rc;
        if (length == 0 || reportNumberLen == 0) {
            return -1;
        }
        if (IHS_HIDDeviceSDLIsNativeTritonChildInterface(sdl) &&
            reportNumber[0] == VALVE_V1_FEATURE_REPORT &&
            ValveV1WriteSyntheticFeatureReport(device, dest, length,
                                               "synthetic-child-v1")) {
            return 0;
        }
        if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(sdl) &&
            reportNumber[0] == TRITON_FEATURE_REPORT_PRIMARY) {
            /*
             * The virtual 28de:1205 "Steam Controller" child is the device
             * Steam opens for actual controller input. It still asks the child
             * for primary Triton controller-details reports (observed from
             * Win host logs as if7:r01:c83). If we return STALL here, Steam's
             * details worker never reaches SteamControllerInput=1 and input is
             * ignored even though webOS is sending reports.
             *
             * Sibling puck interfaces stay control-only. Only the synthetic
             * child answers cached primary requests.
             */
            if (IHS_HIDDeviceSDLIsNativeTritonChildInterface(sdl) &&
                TritonWriteSyntheticPrimaryFeatureReport(device, dest, length,
                                                         "synthetic-child-primary")) {
                return 0;
            }
            sdl->rawIoLogCount++;
            if (sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
                IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                 "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => -1 control-only",
                                 sdl->tritonInterfaceNumber, reportNumber[0], length);
            }
            return -1;
        }
        if (reportNumber[0] == TRITON_FEATURE_REPORT_SECONDARY &&
            IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(sdl) &&
            sdl->tritonLastFeatureRequestLen[TRITON_FEATURE_REPORT_SECONDARY] >= 2 &&
            sdl->tritonLastFeatureRequest[TRITON_FEATURE_REPORT_SECONDARY][1] == TRITON_DONGLE_GET_WIRELESS_STATE &&
            TritonWriteDongleConnectedFeatureReport(device, reportNumber[0], dest, length,
                                                    "synthetic-before-power-level-fallback")) {
            return 0;
        }
        if (reportNumber[0] == TRITON_FEATURE_REPORT_SECONDARY) {
            /*
             * Steam RemoteHID may issue a burst of identical Triton feature
             * GETs during receiver setup. A real USB receiver services those
             * from firmware quickly; on webOS hidraw each forwarded GET can
             * block long enough to starve the stream data channels. Cache the
             * first successful secondary response per command and replay it for
             * duplicate requests.
             *
             * Do not replay primary report 0x01. Steam's controller-details
             * worker relies on the real dongle's STALL/success sequence for
             * GET_DEVICE_INFO/GET_ATTRIBUTES/GET_STRING_ATTRIBUTE. Replaying a
             * stale primary response leaves the host on PID 0x1304 as a zombie.
             */
            if (TritonWriteCachedFeatureReport(device, reportNumber[0], dest, length)) {
                sdl->rawIoLogCount++;
                if (sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
                    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                     "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => cached total=%u",
                                     sdl->tritonInterfaceNumber, reportNumber[0], length, sdl->rawIoLogCount);
                }
                return 0;
            }
        }

        switch (reportNumber[0]) {
            case GetFeatureReportGetPowerLevel:
            case GetFeatureReportGetCaps:
            case GetFeatureReportGetSerial:
                /*
                 * These are Steam RemoteHID/Steam Link capability queries, not
                 * Triton hardware feature reports. Forwarding them to the SC2
                 * receiver returns -1 and leaves the host controller work item
                 * half-configured.
                 */
                return GetSDLFeatureReport(device, reportNumber, reportNumberLen, dest, length);
            case TRITON_FEATURE_REPORT_CONNECTION_STATE_ALT:
            case TRITON_FEATURE_REPORT_CONNECTION_STATE:
                return WriteSyntheticTritonConnectionState(device, reportNumber[0], dest, length, "synthetic");
            default:
                break;
        }

        if (dest->maxCapacity > 0 && reportLen > dest->maxCapacity) {
            reportLen = dest->maxCapacity;
        }
        if (reportLen > sizeof(report)) {
            reportLen = sizeof(report);
        }
        const bool isPrimaryReport = reportNumber[0] == TRITON_FEATURE_REPORT_PRIMARY;
        if (isPrimaryReport) {
            sdl->tritonPrimaryFeatureGetAttempts++;
            if (sdl->tritonPrimaryFeatureGetAttempts <= TRITON_FEATURE_REPORT_PRIMARY_EXPOSED_STALLS) {
                /*
                 * Prime the physical receiver immediately after SET_REPORT so
                 * webOS/hidraw does not miss the short-lived Triton response,
                 * but still expose native-looking STALLs to the host. The
                 * cached payload is returned only after the required external
                 * STALLs have been observed by Steam.
                 */
                if (!TritonFeatureCacheMatchesLastRequest(sdl, TRITON_FEATURE_REPORT_PRIMARY)) {
                    rc = TritonReadRawFeatureReport(sdl, reportNumber, reportNumberLen, report, reportLen,
                                                    TRITON_FEATURE_REPORT_PRIMARY_READY_RETRIES);
                    if (rc > 0) {
                        TritonCacheFeatureReport(sdl, report, (size_t) rc);
                    }
                }
                sdl->rawIoLogCount++;
                if (sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
                    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                     "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => -1 synthetic-exposed-stall attempt=%u/%u primed=%s total=%u",
                                     sdl->tritonInterfaceNumber, reportNumber[0], length,
                                     sdl->tritonPrimaryFeatureGetAttempts,
                                     TRITON_FEATURE_REPORT_PRIMARY_EXPOSED_STALLS,
                                     TritonFeatureCacheMatchesLastRequest(sdl, TRITON_FEATURE_REPORT_PRIMARY) ? "yes" : "no",
                                     sdl->rawIoLogCount);
                }
                return -1;
            }
            /*
             * The physical primary response captured through webOS can be
             * stale/device-local even after a successful raw readiness poll.
             * For controller-details commands we have native Deck/Windows
             * reference payloads; prefer those after exposing the native two
             * STALLs so Steam advances to F2/AE/ED instead of retrying 0x83
             * until the controller becomes zombie.
             */
            if (TritonWriteSyntheticPrimaryFeatureReport(device, dest, length,
                                                         "synthetic-primary-after-stalls")) {
                return 0;
            }
            if (TritonWriteCachedFeatureReport(device, reportNumber[0], dest, length)) {
                sdl->rawIoLogCount++;
                if (sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
                    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                     "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => cached-primary-after-stalls total=%u",
                                     sdl->tritonInterfaceNumber, reportNumber[0], length, sdl->rawIoLogCount);
                }
                return 0;
            }
        }
        /*
         * Do not hide native primary-report STALLs. The real Triton receiver
         * often answers a primary SET + repeated GET sequence as:
         *   GET 0x01 -> STALL, GET 0x01 -> STALL, GET 0x01 -> payload
         * Steam's controller-details state machine observes those failures and
         * then advances to the next command. webOS hidraw does not preserve
         * that multi-URB timing for us, so expose the initial STALLs without
         * touching the raw receiver, then run the normal short readiness poll
         * on the next host GET.
         */
        const int maxAttempts = isPrimaryReport ? TRITON_FEATURE_REPORT_PRIMARY_READY_RETRIES
                                                : TRITON_FEATURE_REPORT_RETRIES;
        rc = TritonReadRawFeatureReport(sdl, reportNumber, reportNumberLen, report, reportLen, maxAttempts);
        sdl->rawIoLogCount++;
        const size_t actualReportLen = rc > 0 ? (size_t) rc : 0;
        if (rc < 0 || sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
            char preview[96];
            TritonFormatHexPreview(report, actualReportLen, preview, sizeof(preview));
            IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => %d actual=%zu first=%02x %02x %02x %02x bytes=%s total=%u",
                             sdl->tritonInterfaceNumber, reportNumber[0], length, rc, actualReportLen,
                             rc > 0 ? report[0] : 0,
                             rc > 1 ? report[1] : 0,
                             rc > 2 ? report[2] : 0,
                             rc > 3 ? report[3] : 0,
                             preview,
                             sdl->rawIoLogCount);
        }
        if (rc < 0) {
            if (reportNumber[0] == TRITON_FEATURE_REPORT_CONNECTION_STATE_ALT ||
                reportNumber[0] == TRITON_FEATURE_REPORT_CONNECTION_STATE) {
                return WriteSyntheticTritonConnectionState(device, reportNumber[0], dest, length,
                                                          "synthetic-after-raw-fail");
            }
            if (reportNumber[0] == TRITON_FEATURE_REPORT_SECONDARY &&
                TritonWriteCachedFeatureReport(device, reportNumber[0], dest, length)) {
                IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                 "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => cached-after-raw-fail",
                                 sdl->tritonInterfaceNumber, reportNumber[0], length);
                return 0;
            }
            if (isPrimaryReport && TritonWriteSyntheticPrimaryFeatureReport(device, dest, length,
                                                                            "synthetic-primary-after-raw-fail")) {
                return 0;
            }
            return -1;
        }
        if (reportNumber[0] == TRITON_FEATURE_REPORT_SECONDARY &&
            IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(sdl) &&
            actualReportLen < 4 &&
            sdl->tritonLastFeatureRequestLen[TRITON_FEATURE_REPORT_SECONDARY] >= 2 &&
            sdl->tritonLastFeatureRequest[TRITON_FEATURE_REPORT_SECONDARY][1] == TRITON_DONGLE_GET_WIRELESS_STATE &&
            TritonWriteDongleConnectedFeatureReport(device, reportNumber[0], dest, length,
                                                    "synthetic-after-short-raw")) {
            return 0;
        }
        /*
         * The native SC2 receiver answers 64-byte FEATURE GET requests with a
         * 63-byte payload (usbmon: C Ci ... len=63). Forward the native length
         * unchanged; padding to 64 keeps Steam's controller-details worker in a
         * retry loop and leaves the puck as PID 0x1304/zombie.
         */
        TritonCacheFeatureReport(sdl, report, actualReportLen);
        IHS_BufferWriteMem(dest, 0, report, actualReportLen);
        return 0;
    }
#endif
    return GetSDLFeatureReport(device, reportNumber, reportNumberLen, dest, length);
}

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
static bool TritonFeatureCacheSlot(uint8_t reportId, size_t *slot) {
    if (reportId != TRITON_FEATURE_REPORT_PRIMARY && reportId != TRITON_FEATURE_REPORT_SECONDARY) {
        return false;
    }
    *slot = reportId;
    return true;
}

static void TritonCacheFeatureReport(IHS_HIDDeviceSDL *sdl, const uint8_t *report, size_t reportLen) {
    size_t slot;
    if (reportLen == 0 || !TritonFeatureCacheSlot(report[0], &slot)) {
        return;
    }
    if (reportLen > sizeof(sdl->tritonFeatureCache[slot])) {
        reportLen = sizeof(sdl->tritonFeatureCache[slot]);
    }
    memcpy(sdl->tritonFeatureCache[slot], report, reportLen);
    sdl->tritonFeatureCacheLen[slot] = reportLen;
}

static bool TritonFeatureCacheMatchesLastRequest(const IHS_HIDDeviceSDL *sdl, size_t slot) {
    if (sdl->tritonFeatureCacheLen[slot] < 2 || sdl->tritonLastFeatureRequestLen[slot] < 2) {
        return false;
    }
    /*
     * Valve feature responses echo the command byte at payload[0], e.g.
     * SET 01 83... -> GET 01 => 01 83..., SET 02 b4... -> GET 02 => 02 b4...
     * Do not replay a stale cached response for a different command.
     */
    return sdl->tritonFeatureCache[slot][1] == sdl->tritonLastFeatureRequest[slot][1];
}

static int TritonReadRawFeatureReport(IHS_HIDDeviceSDL *sdl, const uint8_t *reportNumber, size_t reportNumberLen,
                                      uint8_t *report, size_t reportLen, int maxAttempts) {
    int rc = -1;
    size_t prefixLen;

    for (int attempt = 0; attempt < maxAttempts; attempt++) {
        memset(report, 0, reportLen);
        prefixLen = reportNumberLen < reportLen ? reportNumberLen : reportLen;
        memcpy(report, reportNumber, prefixLen);
        rc = SDL_hid_get_feature_report(sdl->rawHid, report, reportLen);
        if (rc >= 0) {
            break;
        }
        if (reportNumber[0] != TRITON_FEATURE_REPORT_PRIMARY &&
            reportNumber[0] != TRITON_FEATURE_REPORT_SECONDARY) {
            break;
        }
        SDL_Delay(TRITON_FEATURE_REPORT_RETRY_DELAY_MS);
    }
    return rc;
}

static void TritonCopyBytes(uint8_t *dest, size_t destLen, const uint8_t *src, size_t srcLen) {
    if (srcLen > destLen) {
        srcLen = destLen;
    }
    memcpy(dest, src, srcLen);
}

static void TritonCopyString(uint8_t *dest, size_t destLen, size_t offset, const char *src, bool terminate) {
    size_t len;
    if (offset >= destLen) {
        return;
    }
    len = strlen(src);
    if (terminate) {
        len++;
    }
    if (len > destLen - offset) {
        len = destLen - offset;
    }
    memcpy(dest + offset, src, len);
}

static bool ValveV1WriteSyntheticFeatureReport(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length,
                                               const char *reason) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    uint8_t report[VALVE_V1_FEATURE_REPORT_LEN];
    size_t reportLen = 0;
    const uint8_t *request = sdl->tritonLastFeatureRequest[VALVE_V1_FEATURE_REPORT];
    const size_t requestLen = sdl->tritonLastFeatureRequestLen[VALVE_V1_FEATURE_REPORT];

    if (requestLen < 2 || request[0] != VALVE_V1_FEATURE_REPORT) {
        return false;
    }

    memset(report, 0, sizeof(report));

    switch (request[1]) {
        case VALVE_V1_CMD_GET_ATTRIBUTES_VALUES: {
            /*
             * Native Deck usbmon for 28de:1205 child:
             *   SET 00 83
             *   GET 00 => 83 2d 01 05 12 00 00 02 00 00 00 00 ...
             *
             * usbmon control payload omits report-id because USB carries it in
             * setup.wValue. Steam RemoteHID consumes hidapi-style buffers, where
             * byte 0 is still the report-id slot. Keep report[0] == 0 and put
             * FeatureReportMsg.type (0x83) at byte 1; otherwise Steam sees
             * buf[1] == 0x2d and keeps retrying GET_ATTRIBUTES forever.
             */
            static const uint8_t nativeAttributes[2 + 45] = {
                0x83, 0x2d,
                0x01, 0x05, 0x12, 0x00, 0x00,
                0x02, 0x00, 0x00, 0x00, 0x00,
                0x0a, 0x2b, 0x12, 0xa9, 0x62,
                0x04, 0xb7, 0x61, 0x7c, 0x67,
                0x09, 0x2e, 0x00, 0x00, 0x00,
                0x0b, 0xa0, 0x0f, 0x00, 0x00,
            };
            report[0] = VALVE_V1_FEATURE_REPORT;
            TritonCopyBytes(report + 1, sizeof(report) - 1, nativeAttributes, sizeof(nativeAttributes));
            reportLen = sizeof(report);
            break;
        }
        case VALVE_V1_CMD_GET_DIGITAL_MAPPINGS:
            report[0] = VALVE_V1_FEATURE_REPORT;
            report[1] = request[1];
            report[2] = 1;
            report[3] = 0xff;
            reportLen = sizeof(report);
            break;
        case VALVE_V1_CMD_GET_STRING_ATTRIBUTE: {
            const uint8_t stringId = requestLen > 3 ? request[3] : 0;
            report[0] = VALVE_V1_FEATURE_REPORT;
            report[1] = request[1];
            report[2] = 20;
            report[3] = stringId;
            TritonCopyString(report, sizeof(report), 4,
                             stringId == 0 ? "SC2WEBOS1205" : "FVZZ41303DEC", true);
            reportLen = sizeof(report);
            break;
        }
        case VALVE_V1_CMD_GET_DEVICE_INFO:
            report[0] = VALVE_V1_FEATURE_REPORT;
            report[1] = request[1];
            report[2] = 8;
            report[3] = (uint8_t) (IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID & 0xffu);
            report[4] = (uint8_t) ((IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID >> 8u) & 0xffu);
            report[5] = (uint8_t) (IHS_SDL_STEAM_CONTROLLER_V1_RELEASE & 0xffu);
            report[6] = (uint8_t) ((IHS_SDL_STEAM_CONTROLLER_V1_RELEASE >> 8u) & 0xffu);
            reportLen = sizeof(report);
            break;
        default:
            return false;
    }

    /*
     * Return the hidapi buffer shape Steam expects: byte 0 is the report id
     * slot even for report 0; protocol metadata also carries report_number.
     */
    if (reportLen == 0) {
        return false;
    }
    if (reportLen > length) {
        return false;
    }
    if (dest->maxCapacity > 0 && reportLen > dest->maxCapacity) {
        return false;
    }

    IHS_BufferWriteMem(dest, 0, report, reportLen);
    sdl->rawIoLogCount++;
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                     "Native Triton V1 GetFeatureReport(if=%d report=0x%02x length=%zu) => %zu %s cmd=0x%02x req=%02x %02x %02x %02x payload=%02x %02x %02x %02x %02x total=%u",
                     sdl->tritonInterfaceNumber, VALVE_V1_FEATURE_REPORT, length, reportLen, reason,
                     request[1],
                     requestLen > 0 ? request[0] : 0,
                     requestLen > 1 ? request[1] : 0,
                     requestLen > 2 ? request[2] : 0,
                     requestLen > 3 ? request[3] : 0,
                     report[0], report[1], report[2], report[3], report[4], sdl->rawIoLogCount);
    return true;
}

static bool TritonWriteSyntheticPrimaryFeatureReport(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length,
                                                     const char *reason) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    uint8_t report[TRITON_FEATURE_RESPONSE_LEN];
    size_t reportLen = TRITON_FEATURE_RESPONSE_LEN;
    const uint8_t *request = sdl->tritonLastFeatureRequest[TRITON_FEATURE_REPORT_PRIMARY];
    const size_t requestLen = sdl->tritonLastFeatureRequestLen[TRITON_FEATURE_REPORT_PRIMARY];

    if (requestLen < 2 || request[0] != TRITON_FEATURE_REPORT_PRIMARY) {
        return false;
    }
    if (reportLen > length) {
        reportLen = length;
    }
    if (dest->maxCapacity > 0 && reportLen > dest->maxCapacity) {
        reportLen = dest->maxCapacity;
    }
    if (reportLen < 4) {
        return false;
    }

    memset(report, 0, sizeof(report));
    switch (request[1]) {
        case 0x83: {
            static const uint8_t getDeviceInfo[] = {
                0x01, 0x83, 0x19, 0x01, 0x02, 0x13, 0x00, 0x00,
                0x02, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x2e, 0xf9,
                0xd2, 0x68, 0x04, 0xff, 0x17, 0xfe, 0x69, 0x09,
                0x48, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            };
            TritonCopyBytes(report, sizeof(report), getDeviceInfo, sizeof(getDeviceInfo));
            if (IHS_HIDDeviceSDLIsNativeTritonChildInterface(sdl)) {
                report[4] = (uint8_t) (IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID & 0xffu);
                report[5] = (uint8_t) ((IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID >> 8u) & 0xffu);
            }
            break;
        }
        case 0xf2: {
            const uint8_t attribute = requestLen > 3 ? request[3] : 0;
            if (requestLen < 3 || request[2] != 0x01) {
                return false;
            }
            if (attribute == 0x00) {
                static const uint8_t attr0[] = {
                    0x01, 0xf2, 0x29, 0x00, 0xff, 0x17, 0xfe, 0x69,
                    0x48, 0x00, 0x00, 0x00, 0x65, 0x32, 0x35, 0x39,
                    0x64, 0x63, 0x36, 0x62, 0x63, 0x61, 0x62, 0x35,
                    0x00, 0x00, 0x00, 0x00,
                };
                TritonCopyBytes(report, sizeof(report), attr0, sizeof(attr0));
                TritonCopyString(report, sizeof(report), 28, "FXA9960500227", false);
            } else if (attribute == 0x01) {
                report[0] = 0x01;
                report[1] = 0xf2;
                report[2] = 0x22;
                report[3] = 0x01;
            } else if (attribute == 0x02) {
                static const uint8_t attr2[] = {
                    0x01, 0xf2, 0x09, 0x02, 0xa6, 0x9e, 0x00, 0x00, 0x00,
                };
                TritonCopyBytes(report, sizeof(report), attr2, sizeof(attr2));
            } else {
                return false;
            }
            break;
        }
        case 0xae: {
            const uint8_t stringId = requestLen > 3 ? request[3] : (requestLen > 2 ? request[2] : 0);
            report[0] = 0x01;
            report[1] = 0xae;
            report[2] = 0x14;
            report[3] = stringId;
            if (stringId == 0x01) {
                TritonCopyString(report, sizeof(report), 4, "FXA9960500227", true);
            } else if (stringId == 0x04) {
                TritonCopyString(report, sizeof(report), 4, "NA", true);
            } else {
                return false;
            }
            break;
        }
        case 0xed: {
            const uint8_t subCommand = requestLen > 2 ? request[2] : 0;
            if (subCommand == 0x18) {
                report[0] = 0x01;
                report[1] = 0xed;
                report[2] = 0x01;
                report[3] = 0x02;
            } else if (subCommand == 0x09) {
                static const uint8_t esbInfo[] = {
                    0x01, 0xed, 0x18, 0x8c, 0x72, 0x30, 0xcb, 0x4b,
                    0x13, 0xeb, 0xed, 0x46, 0x58, 0x42, 0x39, 0x39,
                    0x36, 0x30, 0x35, 0x30, 0x30, 0x32, 0x43, 0x44,
                };
                TritonCopyBytes(report, sizeof(report), esbInfo, sizeof(esbInfo));
            } else {
                return false;
            }
            break;
        }
        default:
            return false;
    }

    IHS_BufferWriteMem(dest, 0, report, reportLen);
    TritonCacheFeatureReport(sdl, report, reportLen);
    sdl->rawIoLogCount++;
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                     "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => %zu %s cmd=0x%02x req=%02x %02x %02x %02x first=%02x %02x %02x %02x total=%u",
                     sdl->tritonInterfaceNumber, TRITON_FEATURE_REPORT_PRIMARY, length, reportLen, reason,
                     request[1],
                     requestLen > 0 ? request[0] : 0,
                     requestLen > 1 ? request[1] : 0,
                     requestLen > 2 ? request[2] : 0,
                     requestLen > 3 ? request[3] : 0,
                     report[0], report[1], report[2], report[3], sdl->rawIoLogCount);
    return true;
}

static bool TritonWriteDongleConnectedFeatureReport(IHS_HIDDevice *device, uint8_t reportId,
                                                    IHS_Buffer *dest, size_t length, const char *reason) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    uint8_t report[TRITON_FEATURE_RESPONSE_LEN];
    size_t reportLen = TRITON_FEATURE_RESPONSE_LEN;

    if (reportId != TRITON_FEATURE_REPORT_SECONDARY || length == 0) {
        return false;
    }
    if (reportLen > length) {
        reportLen = length;
    }
    if (dest->maxCapacity > 0 && reportLen > dest->maxCapacity) {
        reportLen = dest->maxCapacity;
    }
    if (reportLen < 4) {
        return false;
    }

    memset(report, 0, sizeof(report));
    report[0] = TRITON_FEATURE_REPORT_SECONDARY;
    report[1] = TRITON_DONGLE_GET_WIRELESS_STATE;
    report[2] = 0x01;
    report[3] = TRITON_CONNECTION_STATE_CONNECTED;
    IHS_BufferWriteMem(dest, 0, report, reportLen);
    TritonCacheFeatureReport(sdl, report, reportLen);
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                     "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => %s %zu byte(s) first=%02x %02x %02x %02x",
                     sdl->tritonInterfaceNumber, reportId, length, reason, reportLen,
                     report[0], report[1], report[2], report[3]);
    return true;
}

static void TritonFormatHexPreview(const uint8_t *data, size_t dataLen, char *dest, size_t destLen) {
    const size_t maxBytes = dataLen < 32 ? dataLen : 32;
    size_t pos = 0;

    if (destLen == 0) {
        return;
    }
    dest[0] = '\0';
    for (size_t i = 0; i < maxBytes && pos + 3 < destLen; i++) {
        int written = snprintf(dest + pos, destLen - pos, "%02x", data[i]);
        if (written <= 0) {
            break;
        }
        pos += (size_t) written;
    }
    if (dataLen > maxBytes && pos + 4 < destLen) {
        snprintf(dest + pos, destLen - pos, "...");
    }
}

static bool TritonWriteCachedFeatureReport(IHS_HIDDevice *device, uint8_t reportId, IHS_Buffer *dest, size_t length) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    size_t slot;
    uint8_t report[256];
    size_t reportLen;

    if (!TritonFeatureCacheSlot(reportId, &slot) || !TritonFeatureCacheMatchesLastRequest(sdl, slot)) {
        return false;
    }
    reportLen = sdl->tritonFeatureCacheLen[slot];
    if (length > 0 && reportLen > length) {
        reportLen = length;
    }
    if (reportLen > sizeof(report)) {
        reportLen = sizeof(report);
    }
    if (dest->maxCapacity > 0 && reportLen > dest->maxCapacity) {
        reportLen = dest->maxCapacity;
    }
    memset(report, 0, reportLen);
    memcpy(report, sdl->tritonFeatureCache[slot],
           sdl->tritonFeatureCacheLen[slot] < reportLen ? sdl->tritonFeatureCacheLen[slot] : reportLen);
    IHS_BufferWriteMem(dest, 0, report, reportLen);
    return true;
}

static int WriteSyntheticTritonConnectionState(IHS_HIDDevice *device, const uint8_t reportId,
                                               IHS_Buffer *dest, size_t length, const char *reason) {
    uint8_t report[256];
    size_t reportLen = length;
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;

    if (reportLen > sizeof(report)) {
        reportLen = sizeof(report);
    }
    if (dest->maxCapacity > 0 && reportLen > dest->maxCapacity) {
        reportLen = dest->maxCapacity;
    }
    if (reportLen == 0) {
        return -1;
    }

    memset(report, 0, reportLen);
    report[0] = reportId;
    if (reportLen > 1) {
        report[1] = TRITON_CONNECTION_STATE_CONNECTED;
    }
    IHS_BufferWriteMem(dest, 0, report, reportLen);
    sdl->rawIoLogCount++;
    IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                     "Native Triton GetFeatureReport(if=%d report=0x%02x length=%zu) => %s %zu byte(s) total=%u",
                     sdl->tritonInterfaceNumber, reportId, length, reason, reportLen, sdl->rawIoLogCount);
    return 0;
}
#endif

static int GetSDLFeatureReport(IHS_HIDDevice *device, const uint8_t *reportNumber, size_t reportNumberLen,
                               IHS_Buffer *dest, size_t length) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    if (reportNumberLen == 0) {
        return -1;
    }
    switch (reportNumber[0]) {
        case GetFeatureReportGetSerial: {
            IHS_BufferWriteMem(dest, 0, reportNumber, 1);
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 14)
            const char *serial = SDL_GameControllerGetSerial(sdl->controller);
            if (serial != NULL) {
                IHS_BufferWriteMem(dest, 1, (const uint8_t *) serial, strlen(serial) + 1);
            } else {
                IHS_BufferFillMem(dest, 1, 0, 1);
            }
#else
            // Write an empty string
            IHS_BufferFillMem(dest, 1, 0, 1);
#endif
            break;
        }
        case GetFeatureReportGetPowerLevel: {
            IHS_BufferWriteMem(dest, 0, reportNumber, 1);
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 4)
            SDL_Joystick *joystick = SDL_GameControllerGetJoystick(sdl->controller);
            uint8_t level = SDL_JoystickCurrentPowerLevel(joystick);
            IHS_BufferWriteMem(dest, 1, &level, 1);
#else
            // Write an empty string
            IHS_BufferFillMem(dest, 1, SDL_JOYSTICK_POWER_UNKNOWN, 1);
#endif
            break;
        }
        case GetFeatureReportGetCaps: {
            int playerIndex = -1;
            SDL_JoystickGUID guid = SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(sdl->controller));

            bool xinput = IsXinputDevice(&guid);
            bool hid = IsHIDAPIDevice(&guid);
            EControllerType controllerType = k_ControllerTypeUnknownNonSteamController;
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 9)
            playerIndex = SDL_GameControllerGetPlayerIndex(sdl->controller);
#else
            playerIndex = sdl->playerIndex;
#endif
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
            if (sdl->tritonNativeMode) {
                xinput = false;
                hid = true;
                controllerType = k_ControllerTypeSteamControllerV2;
            } else
#endif
            if (xinput) {
                controllerType = k_ControllerTypeXBoxOneController;
            } else if (!xinput) {
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 12)
                switch (SDL_GameControllerGetType(sdl->controller)) {
                    case SDL_CONTROLLER_TYPE_XBOX360:
                        controllerType = k_ControllerTypeXBox360Controller;
                        break;
                    case SDL_CONTROLLER_TYPE_XBOXONE:
                        controllerType = k_ControllerTypeXBoxOneController;
                        break;
                    case SDL_CONTROLLER_TYPE_PS3:
                        controllerType = k_ControllerTypePS3Controller;
                        break;
                    case SDL_CONTROLLER_TYPE_PS4:
                        controllerType = k_ControllerTypePS4Controller;
                        break;
                    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
                        controllerType = k_ControllerTypeSwitchProController;
                        break;
                    case SDL_CONTROLLER_TYPE_VIRTUAL:
                        controllerType = k_ControllerTypeMobileTouch;
                        break;
                    case SDL_CONTROLLER_TYPE_PS5:
                        controllerType = k_ControllerTypePS5Controller;
                        break;
#if SDL_VERSION_ATLEAST(2, 0, 16)
                    case SDL_CONTROLLER_TYPE_AMAZON_LUNA:
                        controllerType = k_ControllerTypeXBoxOneController;
                        break;
                    case SDL_CONTROLLER_TYPE_GOOGLE_STADIA:
                        controllerType = k_ControllerTypeUnknownNonSteamController;
                        break;
#endif
#if SDL_VERSION_ATLEAST(2, 24, 0)
                    case SDL_CONTROLLER_TYPE_NVIDIA_SHIELD:
                        controllerType = k_ControllerTypeXBoxOneController;
                        break;
                    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
                        controllerType = k_ControllerTypeSwitchJoyConLeft;
                        break;
                    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
                        controllerType = k_ControllerTypeSwitchJoyConRight;
                        break;
                    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
                        controllerType = k_ControllerTypeSwitchJoyConPair;
                        break;
#endif
                    default:
                        controllerType = k_ControllerTypeUnknownNonSteamController;
                        break;
                }
#else
                controllerType = InferControllerType(&guid);
#endif
            }
            DeviceFeatureReport report = {
                    .valid = true,
                    .xinput = xinput,
                    .playerIndex = playerIndex,
                    .controllerType = controllerType,
                    .hid = hid,
            };
            IHS_BufferWriteMem(dest, 0, reportNumber, 1);
            IHS_BufferWriteMem(dest, 1, (const unsigned char *) &report, 20);
            break;
        }
        default: {
            // Write an empty array
            IHS_BufferFillMem(dest, 1, 0, 1);
            return 0;
        }
    }
    return 0;
}

bool IsXinputDevice(const SDL_JoystickGUID *guid) {
    return guid->data[14] == 'x';
}

bool IsHIDAPIDevice(const SDL_JoystickGUID *guid) {
    return guid->data[14] == 'h';
}

enum UsbVendorId {
    UsbVendorIdMicrosoft = 0x045e,
    UsbVendorIdSony = 0x054c,
    UsbVendorIdNintendo = 0x057e,
    UsbVendorIdValve = 0x28de,
};

EControllerType InferControllerType(const SDL_JoystickGUID *guid) {
    uint16_t vendorId, productId;
    if (!IHS_HIDDeviceSDLGetJoystickGUIDInfo(guid, &vendorId, &productId, NULL, NULL)) {
        return k_ControllerTypeUnknownNonSteamController;
    }
    switch (vendorId) {
        case UsbVendorIdMicrosoft: {
            return k_ControllerTypeXBoxOneController;
        }
        case UsbVendorIdSony: {
            return k_ControllerTypePS4Controller;
        }
        case UsbVendorIdNintendo: {
            return k_ControllerTypeXInputSwitchController;
        }
        case UsbVendorIdValve: {
            return k_ControllerTypeSteamController;
        }
        default: {
            return k_ControllerTypeUnknownNonSteamController;
        }
    }
}
