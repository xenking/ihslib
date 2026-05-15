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

#include "ihslib/buffer.h"
#include "ihslib/hid.h"

#include "sdl_hid_common.h"
#include "sdl_hid_utils.h"
#include "session/session_pri.h"

#include <SDL2/SDL.h>
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
#include <SDL2/SDL_hidapi.h>
#endif

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TRITON_MAX_RAW_REPORT_LEN 128
#define TRITON_INPUT_REPORT_ID 0x42
#define TRITON_FEATURE_REPORT_PRIMARY 0x01
#define TRITON_FEATURE_REPORT_SECONDARY 0x02
#define TRITON_WIRELESS_STATUS_X_REPORT_ID 0x46
#define TRITON_WIRELESS_STATUS_REPORT_ID 0x79
#define TRITON_WIRELESS_CONNECTED 0x02
#define TRITON_INITIAL_READ_TIMEOUT_MS 20
#define TRITON_EVENT_READ_TIMEOUT_MS 2
#define TRITON_MAX_DRAIN_REPORTS 16384
#define TRITON_CONTROL_END_OFFSET 30
#define TRITON_ANALOG_SEND_INTERVAL_MS 16
#define TRITON_TRIGGER_EPSILON 256
#define TRITON_AXIS_EPSILON 512
#define TRITON_PRESSURE_EPSILON 64
#define TRITON_TRIGGER_DEADZONE 12000
#define TRITON_STICK_DEADZONE 2000

#define VALVE_V1_REPORT_SIZE 64
#define VALVE_V1_REPORT_VERSION 0x0001
#define VALVE_V1_REPORT_STATE 0x01
#define VALVE_V1_REPORT_WIRELESS 0x03
#define VALVE_V1_WIRELESS_CONNECTED 0x02
#define VALVE_V1_STATE_PAYLOAD_SIZE 60
#define VALVE_V1_WIRELESS_PAYLOAD_SIZE 1
#define VALVE_V1_DPAD_AXIS 22000

#define TRITON_PID_PROTEUS_CONTROLLER 0x1302
#define TRITON_PID_NEREID_CONTROLLER 0x1303
#define TRITON_PID_PROTEUS_DONGLE 0x1304
#define TRITON_PID_NEREID_DONGLE 0x1305

#define TRITON_LBUTTON_A 0x00000001u
#define TRITON_LBUTTON_B 0x00000002u
#define TRITON_LBUTTON_X 0x00000004u
#define TRITON_LBUTTON_Y 0x00000008u
#define TRITON_HBUTTON_QAM 0x00000010u
#define TRITON_LBUTTON_R3 0x00000020u
#define TRITON_LBUTTON_VIEW 0x00000040u
#define TRITON_HBUTTON_R4 0x00000080u
#define TRITON_LBUTTON_R5 0x00000100u
#define TRITON_LBUTTON_R 0x00000200u
#define TRITON_LBUTTON_DPAD_DOWN 0x00000400u
#define TRITON_LBUTTON_DPAD_RIGHT 0x00000800u
#define TRITON_LBUTTON_DPAD_LEFT 0x00001000u
#define TRITON_LBUTTON_DPAD_UP 0x00002000u
#define TRITON_LBUTTON_MENU 0x00004000u
#define TRITON_LBUTTON_L3 0x00008000u
#define TRITON_LBUTTON_STEAM 0x00010000u
#define TRITON_HBUTTON_L4 0x00020000u
#define TRITON_LBUTTON_L5 0x00040000u
#define TRITON_LBUTTON_L 0x00080000u
#define TRITON_RIGHT_STICK_TOUCH 0x00100000u
#define TRITON_RIGHTPAD_FINGERDOWN 0x00200000u
#define TRITON_RIGHTPAD_CLICKED 0x00400000u
#define TRITON_RIGHT_TRIGGER_CLICK 0x00800000u
#define TRITON_LEFT_STICK_TOUCH 0x01000000u
#define TRITON_LEFTPAD_FINGERDOWN 0x02000000u
#define TRITON_LEFTPAD_CLICKED 0x04000000u
#define TRITON_LEFT_TRIGGER_CLICK 0x08000000u
#define TRITON_RIGHT_AUX_TOUCH 0x10000000u
#define TRITON_LEFT_AUX_TOUCH 0x20000000u
#define TRITON_REMOTE_TOUCH_MASK (TRITON_RIGHT_STICK_TOUCH | TRITON_RIGHTPAD_FINGERDOWN | \
                                  TRITON_RIGHTPAD_CLICKED | TRITON_LEFT_STICK_TOUCH | \
                                  TRITON_LEFTPAD_FINGERDOWN | TRITON_LEFTPAD_CLICKED | \
                                  TRITON_RIGHT_AUX_TOUCH | TRITON_LEFT_AUX_TOUCH)
#define TRITON_REMOTE_NOISY_BUTTON_MASK (TRITON_REMOTE_TOUCH_MASK | TRITON_RIGHT_TRIGGER_CLICK | \
                                         TRITON_LEFT_TRIGGER_CLICK)
#define TRITON_LEFT_TRIGGER_OFFSET 6
#define TRITON_RIGHT_TRIGGER_OFFSET 8
#define TRITON_LEFT_STICK_X_OFFSET 10
#define TRITON_LEFT_STICK_Y_OFFSET 12
#define TRITON_RIGHT_STICK_X_OFFSET 14
#define TRITON_RIGHT_STICK_Y_OFFSET 16
#define TRITON_LEFT_PAD_X_OFFSET 18
#define TRITON_LEFT_PAD_Y_OFFSET 20
#define TRITON_LEFT_PAD_PRESSURE_OFFSET 22
#define TRITON_RIGHT_PAD_X_OFFSET 24
#define TRITON_RIGHT_PAD_Y_OFFSET 26
#define TRITON_RIGHT_PAD_PRESSURE_OFFSET 28

#define STEAM_V1_RIGHT_TRIGGER_MASK 0x00000001ull
#define STEAM_V1_LEFT_TRIGGER_MASK 0x00000002ull
#define STEAM_V1_RIGHT_BUMPER_MASK 0x00000004ull
#define STEAM_V1_LEFT_BUMPER_MASK 0x00000008ull
#define STEAM_V1_BUTTON_Y_MASK 0x00000010ull
#define STEAM_V1_BUTTON_B_MASK 0x00000020ull
#define STEAM_V1_BUTTON_X_MASK 0x00000040ull
#define STEAM_V1_BUTTON_A_MASK 0x00000080ull
#define STEAM_V1_DPAD_UP_MASK 0x00000100ull
#define STEAM_V1_DPAD_RIGHT_MASK 0x00000200ull
#define STEAM_V1_DPAD_LEFT_MASK 0x00000400ull
#define STEAM_V1_DPAD_DOWN_MASK 0x00000800ull
#define STEAM_V1_BUTTON_SELECT_MASK 0x00001000ull
#define STEAM_V1_BUTTON_STEAM_MASK 0x00002000ull
#define STEAM_V1_BUTTON_START_MASK 0x00004000ull
#define STEAM_V1_BUTTON_BACK_LEFT_MASK 0x00008000ull
#define STEAM_V1_BUTTON_BACK_RIGHT_MASK 0x00010000ull
#define STEAM_V1_LEFTPAD_CLICKED_MASK 0x00020000ull
#define STEAM_V1_RIGHTPAD_CLICKED_MASK 0x00040000ull
#define STEAM_V1_LEFTPAD_FINGERDOWN_MASK 0x00080000ull
#define STEAM_V1_RIGHTPAD_FINGERDOWN_MASK 0x00100000ull
#define STEAM_V1_JOYSTICK_BUTTON_MASK 0x00400000ull
#define STEAM_V1_LEFTPAD_AND_JOYSTICK_MASK 0x00800000ull

static IHS_HIDDevice *DeviceAlloc(const struct IHS_HIDDeviceClass *cls);

static void DeviceOpened(IHS_HIDDevice *device);

static void DeviceFree(IHS_HIDDevice *device);

static void DeviceClose(IHS_HIDDevice *device);

static int DeviceRead(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length, uint32_t timeoutMs);

static int DeviceSendFeatureReport(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen);

static int DeviceVendorString(IHS_HIDDevice *device, IHS_Buffer *dest);

static int DeviceProductString(IHS_HIDDevice *device, IHS_Buffer *dest);

static int DeviceSerialNumber(IHS_HIDDevice *device, IHS_Buffer *dest);

static int DeviceStartInputReports(IHS_HIDDevice *device, size_t length);

static int DeviceRequestFullReport(IHS_HIDDevice *device);

static int DeviceRequestDisconnect(IHS_HIDDevice *device, int method, const uint8_t *data, size_t dataLen);

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
static bool DeviceIsValveTriton(SDL_Joystick *joystick, uint16_t *productId);

static uint16_t DeviceTritonRemoteProductId(uint16_t productId);

static void DeviceOpenRawHID(IHS_HIDProvider *provider, IHS_HIDDeviceSDL *device, SDL_Joystick *joystick);

static bool DeviceReadSDLTritonCachedReport(IHS_HIDDeviceSDL *device);

static bool DeviceReadLatestRawReport(IHS_HIDDeviceSDL *device, uint32_t timeoutMs);

static bool DeviceQueueCurrentRawReport(IHS_HIDDeviceSDL *device);

static bool DeviceUsesValveV1RemoteHID(const IHS_HIDDeviceSDL *device);

static bool DeviceIsTritonDongle(const IHS_HIDDeviceSDL *device);

static size_t DeviceTritonRemoteReportLength(const IHS_HIDDeviceSDL *device, size_t nativeReportLen);

static size_t DeviceSanitizeTritonRemoteReport(const uint8_t *src, size_t srcLen, uint8_t *dest, size_t destLen);

static void DeviceNeutralizeTritonRemoteReport(uint8_t *report, size_t reportLen);

static void DeviceTritonReportApplyDeadzones(uint8_t *report, size_t reportLen);

static void DeviceTritonReportSetButtons(uint8_t *report, size_t reportLen, uint32_t buttons);

static void DeviceTritonReportSetS16(uint8_t *report, size_t reportLen, size_t offset, int16_t value);

static void DeviceTritonReportSetU16(uint8_t *report, size_t reportLen, size_t offset, uint16_t value);

static bool DeviceTritonReportSetSDLButton(uint8_t *report, size_t reportLen, uint8_t button, bool pressed);

static bool DeviceTritonReportSetSDLAxis(uint8_t *report, size_t reportLen, uint8_t axis, int16_t value);

static int16_t DeviceTritonAxisValueFromSDL2(uint8_t axis, int16_t value);

static bool DeviceTritonAxisOffsetFromSDL2(uint8_t axis, size_t *offset);

static void DeviceQueueTritonWirelessConnectReport(IHS_HIDDeviceSDL *device, uint8_t reportId);

static bool DeviceQueueTritonFullReport(IHS_HIDDeviceSDL *device, const uint8_t *report, size_t reportLen,
                                        const char *logPrefix);

static bool DeviceDebugFlagEnabled(const char *envName, const char *path);

static void DeviceQueueValveV1WirelessConnectReport(IHS_HIDDeviceSDL *device);

static bool DeviceQueueValveV1StateReport(IHS_HIDDeviceSDL *device);

static void DeviceBuildValveV1StateReport(IHS_HIDDeviceSDL *device, uint8_t report[VALVE_V1_REPORT_SIZE]);

static uint64_t DeviceTritonButtonsToValveV1(uint32_t buttons, int16_t leftTrigger, int16_t rightTrigger);

static uint8_t DeviceTritonTriggerToValveV1(int16_t value);

static int16_t DeviceTritonAxisToValveV1(int16_t value);

static uint32_t DeviceTritonReportButtons(const uint8_t *report, size_t reportLen);

static int16_t DeviceTritonReportS16(const uint8_t *report, size_t reportLen, size_t offset);

static uint16_t DeviceTritonReportU16(const uint8_t *report, size_t reportLen, size_t offset);

static bool DeviceTritonReportControlChanged(const uint8_t *previous, size_t previousLen,
                                             const uint8_t *current, size_t currentLen,
                                             bool *buttonsChanged, bool *analogChanged);

static bool DeviceQueueTritonPreparedReport(IHS_HIDDeviceSDL *device, const uint8_t *report, size_t reportLen,
                                            const char *logPrefix, bool force);

static void DeviceLogNativeDrop(IHS_HIDDeviceSDL *device, const char *reason, uint8_t sequence, uint32_t buttons);
#endif

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18) && defined(__GNUC__)
extern int SDL_SteamTritonGetLastInputReport(SDL_Joystick *joystick, uint8_t *data, int size) __attribute__((weak));
#endif

static const IHS_HIDDeviceClass DeviceClass = {
        .alloc = DeviceAlloc,
        .opened = DeviceOpened,
        .free = DeviceFree,
        .close = DeviceClose,
        .write = IHS_HIDDeviceSDLWrite,
        .read = DeviceRead,
        .sendFeatureReport = DeviceSendFeatureReport,
        .getFeatureReport = IHS_HIDDeviceSDLGetFeatureReport,
        .getVendorString = DeviceVendorString,
        .getProductString = DeviceProductString,
        .getSerialNumberString = DeviceSerialNumber,
        .startInputReports = DeviceStartInputReports,
        .requestFullReport = DeviceRequestFullReport,
        .requestDisconnect = DeviceRequestDisconnect,
};

IHS_HIDDevice *IHS_HIDDeviceSDLCreate(IHS_HIDProvider *provider, SDL_GameController *controller, bool managed,
                                      int tritonInterfaceNumber) {
    IHS_HIDDeviceSDL *device = (IHS_HIDDeviceSDL *) IHS_HIDDeviceCreate(&DeviceClass);
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(controller);
    device->controllerManaged = managed;
    device->instanceId = SDL_JoystickInstanceID(joystick);
    device->controller = controller;
    device->playerIndex = -1;
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    device->tritonInterfaceNumber = tritonInterfaceNumber;
#else
    (void) tritonInterfaceNumber;
#endif

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    DeviceOpenRawHID(provider, device, joystick);
#endif

#if !IHS_HID_SDL_TARGET_ATLEAST(2, 0, 9)
    device->hapticEffectId = -1;
    SDL_Haptic *haptic = SDL_HapticOpenFromJoystick(joystick);
    if (haptic != NULL) {
        unsigned int hapticBits = SDL_HapticQuery(haptic);
        if (hapticBits & SDL_HAPTIC_LEFTRIGHT) {
            device->haptic = haptic;
        } else {
            SDL_HapticClose(haptic);
        }
    } else {
        IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelWarn, "HID.SDL",
                       "Device haptic is not supported: %s", SDL_GetError());
    }
#endif
    return (IHS_HIDDevice *) device;
}

bool IHS_HIDDeviceIsSDL(const IHS_HIDDevice *device) {
    return device->cls == &DeviceClass;
}

static IHS_HIDDevice *DeviceAlloc(const IHS_HIDDeviceClass *cls) {
    IHS_HIDDeviceSDL *device = calloc(1, sizeof(IHS_HIDDeviceSDL));
    device->base.cls = cls;
    return (IHS_HIDDevice *) device;
}

static void DeviceOpened(IHS_HIDDevice *device) {
    IHS_HIDDeviceSDL *deviceSdl = (IHS_HIDDeviceSDL *) device;
    IHS_HIDReportSDLInit(&deviceSdl->states.previous);
    IHS_HIDReportSDLInit(&deviceSdl->states.current);
}

static void DeviceFree(IHS_HIDDevice *device) {
    free(device);
}

static void DeviceClose(IHS_HIDDevice *device) {
    IHS_HIDDeviceSDL *deviceSdl = (IHS_HIDDeviceSDL *) device;
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    if (deviceSdl->rawHid != NULL) {
        SDL_hid_close(deviceSdl->rawHid);
        deviceSdl->rawHid = NULL;
    }
#endif
#if !IHS_HID_SDL_TARGET_ATLEAST(2, 0, 9)
    if (deviceSdl->haptic != NULL) {
        if (deviceSdl->hapticEffectId != -1) {
            SDL_HapticDestroyEffect(deviceSdl->haptic, deviceSdl->hapticEffectId);
        }
        SDL_HapticClose(deviceSdl->haptic);
        deviceSdl->haptic = NULL;
    }
#endif

    if (deviceSdl->controllerManaged) {
        SDL_GameControllerClose(deviceSdl->controller);
        deviceSdl->controller = NULL;
    }
}

static int DeviceRead(IHS_HIDDevice *device, IHS_Buffer *dest, size_t length, uint32_t timeoutMs) {
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    if (sdl->tritonNativeMode) {
        uint8_t remoteReport[TRITON_MAX_RAW_REPORT_LEN];
        size_t reportLen;
        bool hasReport = DeviceReadLatestRawReport(sdl, timeoutMs);
        if (!hasReport && DeviceUsesValveV1RemoteHID(sdl) && sdl->currentRawReportLen > 0) {
            hasReport = true;
        }
        if (!hasReport) {
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton Read(timeout=%u length=%zu) => timeout/empty", timeoutMs, length);
            return 0;
        }

        if (DeviceUsesValveV1RemoteHID(sdl)) {
            uint8_t v1Report[VALVE_V1_REPORT_SIZE];
            size_t reportLen = sizeof(v1Report);
            if (reportLen > length) {
                reportLen = length;
            }
            DeviceBuildValveV1StateReport(sdl, v1Report);
            IHS_BufferWriteMem(dest, 0, v1Report, reportLen);
            sdl->readReportLogCount++;
            if (sdl->readReportLogCount <= 40 || sdl->readReportLogCount % 100 == 0) {
                IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                 "Native Triton V1 bridge Read(timeout=%u length=%zu) => len=%zu raw_report=0x%02x total=%u",
                                 timeoutMs, length, reportLen,
                                 sdl->currentRawReportLen > 0 ? sdl->currentRawReport[0] : 0,
                                 sdl->readReportLogCount);
            }
            return 0;
        }

        reportLen = DeviceSanitizeTritonRemoteReport(sdl->currentRawReport, sdl->currentRawReportLen,
                                                     remoteReport, sizeof(remoteReport));
        if (reportLen > length) {
            reportLen = length;
        }
        IHS_BufferWriteMem(dest, 0, remoteReport, reportLen);
        sdl->readReportLogCount++;
        if (sdl->readReportLogCount <= 40 || sdl->readReportLogCount % 100 == 0) {
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton Read(timeout=%u length=%zu) => len=%zu report=0x%02x total=%u",
                             timeoutMs, length, reportLen, reportLen > 0 ? sdl->currentRawReport[0] : 0,
                             sdl->readReportLogCount);
        }
        return 0;
    }
#endif
    (void) device;
    (void) timeoutMs;
    uint8_t *pointer = IHS_BufferPointerForAppend(dest, length);
    memset(pointer, 0, length);
    return (int) length;
}

static int DeviceSendFeatureReport(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen) {
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    if (sdl->tritonNativeMode && sdl->rawHid != NULL) {
        const bool isV1ChildFeatureReport = IHS_HIDDeviceSDLIsNativeTritonChildInterface(sdl) &&
                                            dataLen >= 2 && data[0] == 0x00;
        if (dataLen > 0 && data[0] < 3 && (data[0] > 0 || isV1ChildFeatureReport)) {
            size_t cacheLen = dataLen;
            if (cacheLen > sizeof(sdl->tritonLastFeatureRequest[data[0]])) {
                cacheLen = sizeof(sdl->tritonLastFeatureRequest[data[0]]);
            }
            memcpy(sdl->tritonLastFeatureRequest[data[0]], data, cacheLen);
            sdl->tritonLastFeatureRequestLen[data[0]] = cacheLen;
            if (data[0] == TRITON_FEATURE_REPORT_PRIMARY) {
                sdl->tritonPrimaryFeatureCommand = dataLen > 1 ? data[1] : 0;
                sdl->tritonPrimaryFeatureGetAttempts = 0;
                sdl->tritonFeatureCacheLen[TRITON_FEATURE_REPORT_PRIMARY] = 0;
            }
        }
        if (isV1ChildFeatureReport) {
            /*
             * Legacy Steam Controller PID 28de:1205 uses report ID 0 with the
             * feature command in byte 1 (SDL_hidapi_steam.c shape). The child
             * is synthetic; acknowledge setup commands locally and answer the
             * matching GET_REPORT from sdl_hid_feature_report.c.
             */
            sdl->rawIoLogCount++;
            if (sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
                IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                 "Native Triton V1 SendFeatureReport(if=%d len=%zu report=0x%02x cmd=0x%02x arg=0x%02x) => 0 synthetic-child",
                                 sdl->tritonInterfaceNumber, dataLen, data[0], data[1],
                                 dataLen > 2 ? data[2] : 0);
            }
            return 0;
        }
        if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(sdl) &&
            dataLen > 0 && data[0] == TRITON_FEATURE_REPORT_PRIMARY) {
            /*
             * A real SC2 receiver accepts several primary SET_REPORT setup
             * commands on sibling interfaces (observed: 0x87, 0xae). Those
             * interfaces don't have readable primary feature responses, but
             * returning failure here makes Steam mark the controller as a
             * zombie before controller details can finish. The 28de:1205 child
             * device is synthetic, so keep the request cached for the matching
             * GET_REPORT and answer it from sdl_hid_feature_report.c instead
             * of forwarding this SET_REPORT to the physical puck.
             */
            sdl->rawIoLogCount++;
            if (sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
                IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                 "Native Triton SendFeatureReport(if=%d len=%zu report=0x%02x cmd=0x%02x) => 0 control-only",
                                 sdl->tritonInterfaceNumber, dataLen, data[0],
                                 dataLen > 1 ? data[1] : 0);
            }
            return 0;
        }
        int rc = SDL_hid_send_feature_report(sdl->rawHid, data, dataLen);
        sdl->rawIoLogCount++;
        if (rc < 0 || sdl->rawIoLogCount <= 40 || sdl->rawIoLogCount % 100 == 0) {
            IHS_HIDDeviceLog(device, rc < 0 ? IHS_LogLevelWarn : IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton SendFeatureReport(if=%d len=%zu report=0x%02x cmd=0x%02x arg=0x%02x) => %d total=%u",
                             sdl->tritonInterfaceNumber, dataLen, dataLen > 0 ? data[0] : 0,
                             dataLen > 1 ? data[1] : 0, dataLen > 3 ? data[3] : 0, rc, sdl->rawIoLogCount);
        }
        return rc >= 0 ? 0 : -1;
    }
#endif
    (void) device;
    (void) data;
    (void) dataLen;
    // Should return -1 according to official implementation
    return -1;
}

static int DeviceVendorString(IHS_HIDDevice *device, IHS_Buffer *dest) {
    (void) device;
    IHS_BufferWriteMem(dest, 0, (const unsigned char *) "", 1);
    return 0;
}

static int DeviceProductString(IHS_HIDDevice *device, IHS_Buffer *dest) {
    (void) device;
    IHS_BufferWriteMem(dest, 0, (const unsigned char *) "", 1);
    return 0;
}

static int DeviceSerialNumber(IHS_HIDDevice *device, IHS_Buffer *dest) {
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 14)
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    const char *serial = SDL_GameControllerGetSerial(sdl->controller);
    if (serial != NULL) {
        IHS_BufferWriteMem(dest, 0, (const unsigned char *) serial, strlen(serial));
    }
#endif
    IHS_BufferWriteMem(dest, 0, (const unsigned char *) "", 1);
    return 0;
}

static int DeviceStartInputReports(IHS_HIDDevice *device, size_t length) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    IHS_HIDDeviceLock(device);
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    sdl->inputReportsStarted = true;
    sdl->remoteReportLength = length;
    if (sdl->tritonNativeMode) {
        if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(sdl) &&
            !IHS_HIDDeviceSDLIsNativeTritonChildInterface(sdl)) {
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton StartInputReports(length=%zu if=%d) => control-only",
                             length, sdl->tritonInterfaceNumber);
            IHS_HIDDeviceUnlock(device);
            return 0;
        }
        IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                         "Native Triton StartInputReports(length=%zu if=%d)",
                         length, sdl->tritonInterfaceNumber);
        if (DeviceUsesValveV1RemoteHID(sdl)) {
            /*
             * Host Steam opens the synthetic 28de:1205 child as a legacy
             * Steam Controller and immediately polls hid_read from it while
             * CGetControllerInfoWorkItem is running. If the child is
             * feature-only, Steam logs "Read failure" and marks controller 15
             * zombie before it can accept puck reports. Queue the native V1
             * wireless/state reports here; user input is still sourced from
             * the Triton raw cache, not Xbox fallback.
             */
            DeviceQueueValveV1WirelessConnectReport(sdl);
            if (DeviceReadLatestRawReport(sdl, TRITON_INITIAL_READ_TIMEOUT_MS) &&
                sdl->currentRawReportLen > 0) {
                DeviceNeutralizeTritonRemoteReport(sdl->currentRawReport, sdl->currentRawReportLen);
                DeviceQueueValveV1StateReport(sdl);
            }
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton child StartInputReports(length=%zu if=%d) => native-v1",
                             length, sdl->tritonInterfaceNumber);
            IHS_HIDDeviceUnlock(device);
            return 0;
        } else if (DeviceIsTritonDongle(sdl)) {
            DeviceQueueTritonWirelessConnectReport(sdl, TRITON_WIRELESS_STATUS_X_REPORT_ID);
            DeviceQueueTritonWirelessConnectReport(sdl, TRITON_WIRELESS_STATUS_REPORT_ID);
        }
        if (DeviceReadLatestRawReport(sdl, TRITON_INITIAL_READ_TIMEOUT_MS)) {
            uint8_t remoteReport[TRITON_MAX_RAW_REPORT_LEN];
            size_t remoteReportLen = DeviceSanitizeTritonRemoteReport(sdl->currentRawReport, sdl->currentRawReportLen,
                                                                      remoteReport, sizeof(remoteReport));
            DeviceNeutralizeTritonRemoteReport(remoteReport, remoteReportLen);
            DeviceQueueTritonFullReport(sdl, remoteReport, remoteReportLen,
                                        "Native Triton initial neutral report");
            memcpy(sdl->previousRawReport, remoteReport, remoteReportLen);
            sdl->previousRawReportLen = remoteReportLen;
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton baseline neutral report len=%zu native_len=%zu report=0x%02x",
                             remoteReportLen, sdl->currentRawReportLen,
                             remoteReportLen > 0 ? remoteReport[0] : 0);
        }
        IHS_HIDDeviceUnlock(device);
        return 0;
    }
#endif
    (void) length;
    IHS_HIDDeviceReportAddFull(device, (const uint8_t *) &sdl->states.current, 48);
    sdl->states.previous = sdl->states.current;
    IHS_HIDDeviceUnlock(device);
    return 0;
}

static int DeviceRequestFullReport(IHS_HIDDevice *device) {
    IHS_HIDDeviceSDL *sdl = (IHS_HIDDeviceSDL *) device;
    IHS_HIDDeviceLock(device);
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    if (sdl->tritonNativeMode) {
        if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(sdl) &&
            !IHS_HIDDeviceSDLIsNativeTritonChildInterface(sdl)) {
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton RequestFullReport(if=%d) => control-only",
                             sdl->tritonInterfaceNumber);
            IHS_HIDDeviceUnlock(device);
            return 0;
        }
        if (!sdl->inputReportsStarted) {
            IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton RequestFullReport() before StartInputReports; ignoring");
            IHS_HIDDeviceUnlock(device);
            return 0;
        }
        DeviceReadLatestRawReport(sdl, TRITON_INITIAL_READ_TIMEOUT_MS);
        if (sdl->currentRawReportLen > 0) {
            uint8_t remoteReport[TRITON_MAX_RAW_REPORT_LEN];
            size_t remoteReportLen;
            if (DeviceUsesValveV1RemoteHID(sdl)) {
                DeviceQueueValveV1WirelessConnectReport(sdl);
                if (sdl->currentRawReportLen > 0) {
                    DeviceQueueValveV1StateReport(sdl);
                }
                IHS_HIDDeviceLog(device, IHS_LogLevelInfo, "HID.SDL",
                                 "Native Triton child RequestFullReport(if=%d) => native-v1",
                                 sdl->tritonInterfaceNumber);
                IHS_HIDDeviceUnlock(device);
                return 0;
            }
            if (DeviceIsTritonDongle(sdl)) {
                DeviceQueueTritonWirelessConnectReport(sdl, TRITON_WIRELESS_STATUS_X_REPORT_ID);
                DeviceQueueTritonWirelessConnectReport(sdl, TRITON_WIRELESS_STATUS_REPORT_ID);
            }
            remoteReportLen = DeviceSanitizeTritonRemoteReport(sdl->currentRawReport, sdl->currentRawReportLen,
                                                               remoteReport, sizeof(remoteReport));
            if (!DeviceQueueTritonFullReport(sdl, remoteReport, remoteReportLen,
                                             "Native Triton RequestFullReport")) {
                IHS_HIDDeviceUnlock(device);
                return 0;
            }
            memcpy(sdl->previousRawReport, remoteReport, remoteReportLen);
            sdl->previousRawReportLen = remoteReportLen;
        }
        IHS_HIDDeviceUnlock(device);
        return 0;
    }
#endif
    IHS_HIDDeviceReportAddFull(device, (const uint8_t *) &sdl->states.current, 48);
    sdl->states.previous = sdl->states.current;
    IHS_HIDDeviceUnlock(device);
    return 0;
}

static int DeviceRequestDisconnect(IHS_HIDDevice *device, int method, const uint8_t *data, size_t dataLen) {
    return 0;
}

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
bool IHS_HIDDeviceSDLIsNativeTriton(const IHS_HIDDeviceSDL *device) {
    return device != NULL && device->tritonNativeMode;
}

bool IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(const IHS_HIDDeviceSDL *device) {
    return IHS_HIDDeviceSDLIsNativeTriton(device) &&
           (device->tritonInterfaceNumber < 0 || device->tritonInterfaceNumber == 2);
}

bool IHS_HIDDeviceSDLIsNativeTritonChildInterface(const IHS_HIDDeviceSDL *device) {
    return IHS_HIDDeviceSDLIsNativeTriton(device) &&
           device->tritonInterfaceNumber == IHS_SDL_TRITON_CHILD_INTERFACE_NUMBER;
}

bool IHS_HIDDeviceSDLQueueNativeReport(IHS_HIDDeviceSDL *device) {
    if (!IHS_HIDDeviceSDLIsNativeTriton(device)) {
        return false;
    }
    if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(device) &&
        !IHS_HIDDeviceSDLIsNativeTritonChildInterface(device)) {
        return false;
    }
    if (!device->inputReportsStarted) {
        DeviceReadLatestRawReport(device, 0);
        return false;
    }
    DeviceReadLatestRawReport(device, TRITON_EVENT_READ_TIMEOUT_MS);
    return DeviceQueueCurrentRawReport(device);
}

bool IHS_HIDDeviceSDLQueueNativeButtonReport(IHS_HIDDeviceSDL *device, uint8_t button, bool pressed) {
    uint8_t remoteReport[TRITON_MAX_RAW_REPORT_LEN];
    size_t remoteReportLen;
    uint8_t sequence = 0;

    if (!IHS_HIDDeviceSDLIsNativeTriton(device)) {
        return false;
    }
    if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(device) &&
        !IHS_HIDDeviceSDLIsNativeTritonChildInterface(device)) {
        return false;
    }
    if (!device->inputReportsStarted) {
        DeviceReadLatestRawReport(device, 0);
        return false;
    }
    DeviceReadLatestRawReport(device, TRITON_EVENT_READ_TIMEOUT_MS);
    if (device->currentRawReportLen == 0) {
        return false;
    }

    remoteReportLen = DeviceSanitizeTritonRemoteReport(device->currentRawReport, device->currentRawReportLen,
                                                       remoteReport, sizeof(remoteReport));
    /*
     * SDL posts button DOWN/UP events from historical Triton reports, but the
     * SDL "last report" cache can already point at a newer raw packet by the
     * time we handle the event. Build the native 0x42 report from our last
     * sent state and patch exactly the SDL event bit. This keeps the wire
     * format native while preventing missed releases/sticky keys.
     */
    if (device->previousRawReportLen == remoteReportLen && remoteReportLen > 0 &&
        device->previousRawReport[0] == remoteReport[0]) {
        if (remoteReportLen > 1) {
            sequence = remoteReport[1];
        }
        memcpy(remoteReport, device->previousRawReport, remoteReportLen);
        if (remoteReportLen > 1) {
            remoteReport[1] = sequence;
        }
    } else {
        DeviceNeutralizeTritonRemoteReport(remoteReport, remoteReportLen);
    }

    if (!DeviceTritonReportSetSDLButton(remoteReport, remoteReportLen, button, pressed)) {
        DeviceLogNativeDrop(device, "unmapped-button-event", remoteReportLen > 1 ? remoteReport[1] : 0,
                            DeviceTritonReportButtons(remoteReport, remoteReportLen));
        return false;
    }

    DeviceTritonReportApplyDeadzones(remoteReport, remoteReportLen);
    if (DeviceUsesValveV1RemoteHID(device)) {
        memcpy(device->currentRawReport, remoteReport, remoteReportLen);
        device->currentRawReportLen = remoteReportLen;
        return DeviceQueueValveV1StateReport(device);
    }
    if (!DeviceQueueTritonPreparedReport(device, remoteReport, remoteReportLen,
                                         pressed ? "Native Triton button down report"
                                                 : "Native Triton button up report",
                                         true)) {
        return false;
    }
    if (pressed) {
        return true;
    }

    /*
     * Steam RemoteHID sometimes keeps a Triton button pressed until it sees one
     * more native state packet. Send a second native 0x42 release snapshot with
     * a fresh sequence byte; this is still the native Triton wire shape, not an
     * Xbox/V1 translation, and it mirrors the stick packet that clears stuck A.
     */
    if (remoteReportLen > 1) {
        remoteReport[1] = (uint8_t) (remoteReport[1] + 1);
    }
    DeviceQueueTritonPreparedReport(device, remoteReport, remoteReportLen,
                                    "Native Triton button up confirm report", true);
    return true;
}

bool IHS_HIDDeviceSDLQueueNativeAxisReport(IHS_HIDDeviceSDL *device, uint8_t axis, int16_t value) {
    uint8_t remoteReport[TRITON_MAX_RAW_REPORT_LEN];
    size_t remoteReportLen;
    uint8_t sequence = 0;
    size_t axisOffset = 0;
    int16_t nativeValue;
    if (!IHS_HIDDeviceSDLIsNativeTriton(device)) {
        return false;
    }
    if (!IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(device) &&
        !IHS_HIDDeviceSDLIsNativeTritonChildInterface(device)) {
        return false;
    }
    if (!device->inputReportsStarted) {
        DeviceReadLatestRawReport(device, 0);
        return false;
    }
    if (!DeviceTritonAxisOffsetFromSDL2(axis, &axisOffset)) {
        DeviceLogNativeDrop(device, "unmapped-axis-event", 0, 0);
        return false;
    }

    nativeValue = DeviceTritonAxisValueFromSDL2(axis, value);
    if (device->previousRawReportLen > axisOffset + 1 &&
        device->previousRawReport[0] == TRITON_INPUT_REPORT_ID &&
        DeviceTritonReportS16(device->previousRawReport, device->previousRawReportLen, axisOffset) == nativeValue) {
        return false;
    }

    DeviceReadLatestRawReport(device, TRITON_EVENT_READ_TIMEOUT_MS);
    if (device->currentRawReportLen == 0) {
        return false;
    }

    remoteReportLen = DeviceSanitizeTritonRemoteReport(device->currentRawReport, device->currentRawReportLen,
                                                       remoteReport, sizeof(remoteReport));
    if (device->previousRawReportLen == remoteReportLen && remoteReportLen > 0 &&
        device->previousRawReport[0] == remoteReport[0]) {
        if (remoteReportLen > 1) {
            sequence = remoteReport[1];
        }
        memcpy(remoteReport, device->previousRawReport, remoteReportLen);
        if (remoteReportLen > 1) {
            remoteReport[1] = sequence;
        }
    } else {
        DeviceNeutralizeTritonRemoteReport(remoteReport, remoteReportLen);
    }

    DeviceTritonReportSetS16(remoteReport, remoteReportLen, axisOffset, nativeValue);

    DeviceTritonReportApplyDeadzones(remoteReport, remoteReportLen);
    if (DeviceUsesValveV1RemoteHID(device)) {
        memcpy(device->currentRawReport, remoteReport, remoteReportLen);
        device->currentRawReportLen = remoteReportLen;
        return DeviceQueueValveV1StateReport(device);
    }
    return DeviceQueueTritonPreparedReport(device, remoteReport, remoteReportLen,
                                           "Native Triton axis event report", false);
}

static bool DeviceIsValveTriton(SDL_Joystick *joystick, uint16_t *productId) {
    uint16_t vendor = SDL_JoystickGetVendor(joystick);
    uint16_t product = SDL_JoystickGetProduct(joystick);
    if (vendor == 0 || product == 0) {
        SDL_JoystickGUID guid = SDL_JoystickGetGUID(joystick);
        IHS_HIDDeviceSDLGetJoystickGUIDInfo(&guid, &vendor, &product, NULL, NULL);
    }
    if (productId != NULL) {
        *productId = product;
    }
    if (vendor != 0x28de) {
        return false;
    }
    switch (product) {
        case TRITON_PID_PROTEUS_CONTROLLER:
        case TRITON_PID_NEREID_CONTROLLER:
        case TRITON_PID_PROTEUS_DONGLE:
        case TRITON_PID_NEREID_DONGLE:
            return true;
        default:
            return false;
    }
}

static uint16_t DeviceTritonRemoteProductId(uint16_t productId) {
    switch (productId) {
        case TRITON_PID_PROTEUS_DONGLE:
        case TRITON_PID_NEREID_DONGLE:
            return IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID;
        default:
            return productId;
    }
}

static void DeviceOpenRawHID(IHS_HIDProvider *provider, IHS_HIDDeviceSDL *device, SDL_Joystick *joystick) {
    uint16_t productId = 0;
    uint16_t childProductId;
    if (!DeviceIsValveTriton(joystick, &productId)) {
        return;
    }
    childProductId = DeviceTritonRemoteProductId(productId);
    if (device->tritonInterfaceNumber < 0) {
        device->tritonInterfaceNumber = 2;
    }

    const char *path = NULL;
#if SDL_VERSION_ATLEAST(2, 24, 0)
    path = SDL_JoystickPath(joystick);
#endif
    if (path == NULL || path[0] == '\0') {
        IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelWarn, "HID.SDL",
                       "Native Triton raw HID unavailable: missing joystick path product=0x%04x", productId);
        device->rawOpenFailedLogged = true;
        return;
    }

    SDL_hid_init();
    device->rawHid = SDL_hid_open_path(path, 0);
    if (device->rawHid == NULL) {
        IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelWarn, "HID.SDL",
                       "Native Triton raw HID open failed path=%s product=0x%04x err=%s",
                       path, productId, SDL_GetError());
        device->rawOpenFailedLogged = true;
        return;
    }

    device->tritonNativeMode = true;
    device->tritonProductId = device->tritonInterfaceNumber == IHS_SDL_TRITON_CHILD_INTERFACE_NUMBER
                              ? childProductId : productId;
    IHS_SessionLog(IHS_HIDProviderGetSession(provider), IHS_LogLevelInfo, "HID.SDL",
                   "Native Triton raw HID open path=%s physical=0x%04x advertised=0x%04x child=0x%04x if=%d",
                   path, productId, device->tritonProductId, childProductId, device->tritonInterfaceNumber);
}

static bool DeviceReadSDLTritonCachedReport(IHS_HIDDeviceSDL *device) {
#if defined(__GNUC__)
    SDL_Joystick *joystick;
    uint8_t report[TRITON_MAX_RAW_REPORT_LEN];
    int rc;
    size_t reportLen;

    if (SDL_SteamTritonGetLastInputReport == NULL || device->controller == NULL) {
        return false;
    }

    joystick = SDL_GameControllerGetJoystick(device->controller);
    if (joystick == NULL) {
        return false;
    }

    rc = SDL_SteamTritonGetLastInputReport(joystick, report, (int) sizeof(report));
    if (rc <= 0) {
        return false;
    }

    reportLen = (size_t) rc;
    if (reportLen > sizeof(device->currentRawReport)) {
        reportLen = sizeof(device->currentRawReport);
    }
    memcpy(device->currentRawReport, report, reportLen);
    device->currentRawReportLen = reportLen;
    return true;
#else
    (void) device;
    return false;
#endif
}

static bool DeviceReadLatestRawReport(IHS_HIDDeviceSDL *device, uint32_t timeoutMs) {
    uint32_t buttons = 0;
    uint32_t totalLogCount;
    uint8_t sequence = 0;
    bool capped = false;
    int drained = 0;

    if (DeviceReadSDLTritonCachedReport(device)) {
        if (device->currentRawReportLen > 1) {
            sequence = device->currentRawReport[1];
        }
        if (device->currentRawReportLen > 5) {
            buttons = (uint32_t) device->currentRawReport[2] |
                      ((uint32_t) device->currentRawReport[3] << 8) |
                      ((uint32_t) device->currentRawReport[4] << 16) |
                      ((uint32_t) device->currentRawReport[5] << 24);
        }

        totalLogCount = device->nativeReportLogCount + device->nativeReportDropCount + device->readReportLogCount;
        if (totalLogCount < 5 || totalLogCount % 5000 == 0) {
            IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                             "Native Triton SDL-cache latest len=%zu report=0x%02x seq=%u buttons=0x%08x",
                             device->currentRawReportLen,
                             device->currentRawReportLen > 0 ? device->currentRawReport[0] : 0,
                             sequence, buttons);
        }
        return true;
    }

    if (device->rawHid == NULL) {
        return false;
    }

    uint8_t report[TRITON_MAX_RAW_REPORT_LEN];
    int rc = SDL_hid_read_timeout(device->rawHid, report, sizeof(report), (int) timeoutMs);
    if (rc < 0) {
        if (!device->rawReadFailedLogged) {
            IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                             "Native Triton raw read failed: %s", SDL_GetError());
            device->rawReadFailedLogged = true;
        }
        return device->currentRawReportLen > 0;
    }
    if (rc == 0) {
        return device->currentRawReportLen > 0;
    }

    for (;;) {
        size_t reportLen = (size_t) rc;
        if (reportLen > sizeof(device->currentRawReport)) {
            reportLen = sizeof(device->currentRawReport);
        }
        memcpy(device->currentRawReport, report, reportLen);
        device->currentRawReportLen = reportLen;
        drained++;

        if (drained >= TRITON_MAX_DRAIN_REPORTS) {
            capped = true;
            break;
        }

        rc = SDL_hid_read_timeout(device->rawHid, report, sizeof(report), 0);
        if (rc <= 0) {
            break;
        }
    }

    if (capped) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "Native Triton raw drain hit cap=%d; backlog may remain",
                         TRITON_MAX_DRAIN_REPORTS);
    } else if (rc < 0 && !device->rawReadFailedLogged) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "Native Triton raw drain failed after %d report(s): %s", drained, SDL_GetError());
        device->rawReadFailedLogged = true;
    }

    if (device->currentRawReportLen > 1) {
        sequence = device->currentRawReport[1];
    }
    if (device->currentRawReportLen > 5) {
        buttons = (uint32_t) device->currentRawReport[2] |
                  ((uint32_t) device->currentRawReport[3] << 8) |
                  ((uint32_t) device->currentRawReport[4] << 16) |
                  ((uint32_t) device->currentRawReport[5] << 24);
    }

    totalLogCount = device->nativeReportLogCount + device->nativeReportDropCount + device->readReportLogCount;
    if (totalLogCount < 5 || totalLogCount % 5000 == 0) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                         "Native Triton raw latest len=%zu report=0x%02x seq=%u buttons=0x%08x drained=%d capped=%d",
                         device->currentRawReportLen,
                         device->currentRawReportLen > 0 ? device->currentRawReport[0] : 0,
                         sequence, buttons, drained, capped ? 1 : 0);
    }
    return device->currentRawReportLen > 0;
}

static bool DeviceQueueCurrentRawReport(IHS_HIDDeviceSDL *device) {
    uint32_t buttons = 0;
    bool analogChanged = false;
    bool buttonsChanged = false;
    uint32_t now;
    uint8_t remoteReport[TRITON_MAX_RAW_REPORT_LEN];
    size_t remoteReportLen;
    uint8_t sequence = 0;
    uint32_t rawButtons = 0;

    if (device->currentRawReportLen == 0) {
        return false;
    }

    if (DeviceUsesValveV1RemoteHID(device)) {
        return DeviceQueueValveV1StateReport(device);
    }

    remoteReportLen = DeviceSanitizeTritonRemoteReport(device->currentRawReport, device->currentRawReportLen,
                                                       remoteReport, sizeof(remoteReport));
    if (device->remoteReportLength < remoteReportLen) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "Native Triton report len=%zu exceeds remote length=%zu; dropping",
                         remoteReportLen, device->remoteReportLength);
        return false;
    }

    if (device->currentRawReportLen > 1) {
        sequence = device->currentRawReport[1];
    }
    rawButtons = DeviceTritonReportButtons(device->currentRawReport, device->currentRawReportLen);
    buttons = DeviceTritonReportButtons(remoteReport, remoteReportLen);

    if (!DeviceTritonReportControlChanged(device->previousRawReport, device->previousRawReportLen,
                                          remoteReport, remoteReportLen,
                                          &buttonsChanged, &analogChanged)) {
        DeviceLogNativeDrop(device, "seq/imu/noise", sequence, buttons);
        return false;
    }

    now = SDL_GetTicks();
    if (!buttonsChanged && analogChanged && device->lastNativeReportTick != 0 &&
        (uint32_t) (now - device->lastNativeReportTick) < TRITON_ANALOG_SEND_INTERVAL_MS) {
        DeviceLogNativeDrop(device, "rate-limit", sequence, buttons);
        return false;
    }

    /*
     * Native Triton reports are already compact (~54 bytes). Send full native
     * reports, but only when controller-state bytes change. Raw 0x42 carries
     * seq+IMU after byte 29 at ~250Hz; forwarding those unchanged control
     * samples floods Steam RemoteHID and creates delayed playback.
     */
    if (!DeviceQueueTritonFullReport(device, remoteReport, remoteReportLen,
                                     "Native Triton queue report")) {
        return false;
    }
    memcpy(device->previousRawReport, remoteReport, remoteReportLen);
    device->previousRawReportLen = remoteReportLen;
    device->lastNativeReportTick = now;

    device->nativeReportLogCount++;
    if (device->nativeReportLogCount <= 12 || device->nativeReportLogCount % 1000 == 0) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                         "Native Triton queue report total=%u kind=full len=%zu report=0x%02x seq=%u buttons=0x%08x raw_buttons=0x%08x buttons_changed=%d analog_changed=%d",
                         device->nativeReportLogCount,
                         remoteReportLen, remoteReport[0],
                         sequence, buttons, rawButtons, buttonsChanged ? 1 : 0, analogChanged ? 1 : 0);
    }
    return true;
}

static bool DeviceQueueTritonPreparedReport(IHS_HIDDeviceSDL *device, const uint8_t *report, size_t reportLen,
                                            const char *logPrefix, bool force) {
    bool analogChanged = false;
    bool buttonsChanged = false;
    uint8_t sequence = reportLen > 1 ? report[1] : 0;
    uint32_t buttons = DeviceTritonReportButtons(report, reportLen);
    uint32_t now;
    bool changed = DeviceTritonReportControlChanged(device->previousRawReport, device->previousRawReportLen,
                                                    report, reportLen,
                                                    &buttonsChanged, &analogChanged);

    if (!changed && !force) {
        DeviceLogNativeDrop(device, "event-no-change", sequence, buttons);
        return false;
    }
    now = SDL_GetTicks();
    if (!force && !buttonsChanged && analogChanged && device->lastNativeReportTick != 0 &&
        (uint32_t) (now - device->lastNativeReportTick) < TRITON_ANALOG_SEND_INTERVAL_MS) {
        DeviceLogNativeDrop(device, "event-rate-limit", sequence, buttons);
        return false;
    }

    if (!DeviceQueueTritonFullReport(device, report, reportLen, logPrefix)) {
        return false;
    }
    memcpy(device->previousRawReport, report, reportLen);
    device->previousRawReportLen = reportLen;
    device->lastNativeReportTick = now;

    device->nativeReportLogCount++;
    if (device->nativeReportLogCount <= 40 || device->nativeReportLogCount % 100 == 0 ||
        buttonsChanged || force) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                         "%s total=%u len=%zu report=0x%02x seq=%u buttons=0x%08x buttons_changed=%d analog_changed=%d force=%d",
                         logPrefix, device->nativeReportLogCount, reportLen,
                         reportLen > 0 ? report[0] : 0, sequence, buttons,
                         buttonsChanged ? 1 : 0, analogChanged ? 1 : 0, force ? 1 : 0);
    }
    return true;
}

static bool DeviceUsesValveV1RemoteHID(const IHS_HIDDeviceSDL *device) {
    /*
     * Native Steam Deck RemoteHID advertises the SC2 receiver as five
     * 28de:1304 puck interfaces plus a sixth connected 28de:1205 legacy Steam
     * Controller child. The child answers V1 feature reports, but real input
     * flows on the puck primary interface.
     */
    return IHS_HIDDeviceSDLIsNativeTritonChildInterface(device);
}

static bool DeviceIsTritonDongle(const IHS_HIDDeviceSDL *device) {
    return device != NULL &&
           (device->tritonProductId == TRITON_PID_PROTEUS_DONGLE ||
            device->tritonProductId == TRITON_PID_NEREID_DONGLE);
}

static size_t DeviceTritonRemoteReportLength(const IHS_HIDDeviceSDL *device, size_t nativeReportLen) {
    /*
     * Steam accepted the SC2 USB/Neptune path only with the native 54-byte
     * Triton state report length. Padding to StartInputReports(73) makes the
     * host keep the device as a zombie dongle controller.
     */
    (void) device;
    return nativeReportLen;
}

static size_t DeviceSanitizeTritonRemoteReport(const uint8_t *src, size_t srcLen, uint8_t *dest, size_t destLen) {
    size_t reportLen = srcLen;
    uint32_t buttons;

    if (reportLen > destLen) {
        reportLen = destLen;
    }
    memcpy(dest, src, reportLen);
    if (reportLen <= 5 || dest[0] != TRITON_INPUT_REPORT_ID) {
        return reportLen;
    }

    buttons = DeviceTritonReportButtons(dest, reportLen);
    /*
     * Touch/pad bits and coordinates are noisy on the webOS receiver path and
     * flood RemoteHID with phantom mouse/touch input. Drop touchpads for now;
     * keep real buttons, dpad, sticks, and triggers stable.
     */
    buttons &= ~TRITON_REMOTE_TOUCH_MASK;
    DeviceTritonReportSetButtons(dest, reportLen, buttons);
    DeviceTritonReportSetS16(dest, reportLen, TRITON_LEFT_PAD_X_OFFSET, 0);
    DeviceTritonReportSetS16(dest, reportLen, TRITON_LEFT_PAD_Y_OFFSET, 0);
    DeviceTritonReportSetU16(dest, reportLen, TRITON_LEFT_PAD_PRESSURE_OFFSET, 0);
    DeviceTritonReportSetS16(dest, reportLen, TRITON_RIGHT_PAD_X_OFFSET, 0);
    DeviceTritonReportSetS16(dest, reportLen, TRITON_RIGHT_PAD_Y_OFFSET, 0);
    DeviceTritonReportSetU16(dest, reportLen, TRITON_RIGHT_PAD_PRESSURE_OFFSET, 0);
    DeviceTritonReportApplyDeadzones(dest, reportLen);
    return reportLen;
}

static void DeviceNeutralizeTritonRemoteReport(uint8_t *report, size_t reportLen) {
    if (reportLen <= TRITON_RIGHT_PAD_PRESSURE_OFFSET + 1 || report[0] != TRITON_INPUT_REPORT_ID) {
        return;
    }
    DeviceTritonReportSetButtons(report, reportLen, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_TRIGGER_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_TRIGGER_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_STICK_X_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_STICK_Y_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_STICK_X_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_STICK_Y_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_PAD_X_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_PAD_Y_OFFSET, 0);
    DeviceTritonReportSetU16(report, reportLen, TRITON_LEFT_PAD_PRESSURE_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_PAD_X_OFFSET, 0);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_PAD_Y_OFFSET, 0);
    DeviceTritonReportSetU16(report, reportLen, TRITON_RIGHT_PAD_PRESSURE_OFFSET, 0);
}

static int DeviceAbsInt(int value) {
    return value < 0 ? -value : value;
}

static void DeviceTritonReportApplyDeadzones(uint8_t *report, size_t reportLen) {
    uint32_t buttons;
    int16_t leftTrigger;
    int16_t rightTrigger;
    int16_t leftX;
    int16_t leftY;
    int16_t rightX;
    int16_t rightY;

    if (reportLen <= TRITON_RIGHT_STICK_Y_OFFSET + 1 || report[0] != TRITON_INPUT_REPORT_ID) {
        return;
    }

    buttons = DeviceTritonReportButtons(report, reportLen);
    buttons &= ~TRITON_REMOTE_TOUCH_MASK;

    leftTrigger = DeviceTritonReportS16(report, reportLen, TRITON_LEFT_TRIGGER_OFFSET);
    rightTrigger = DeviceTritonReportS16(report, reportLen, TRITON_RIGHT_TRIGGER_OFFSET);
    if (leftTrigger <= TRITON_TRIGGER_DEADZONE) {
        leftTrigger = 0;
        buttons &= ~TRITON_LEFT_TRIGGER_CLICK;
    }
    if (rightTrigger <= TRITON_TRIGGER_DEADZONE) {
        rightTrigger = 0;
        buttons &= ~TRITON_RIGHT_TRIGGER_CLICK;
    }
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_TRIGGER_OFFSET, leftTrigger);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_TRIGGER_OFFSET, rightTrigger);

    leftX = DeviceTritonReportS16(report, reportLen, TRITON_LEFT_STICK_X_OFFSET);
    leftY = DeviceTritonReportS16(report, reportLen, TRITON_LEFT_STICK_Y_OFFSET);
    rightX = DeviceTritonReportS16(report, reportLen, TRITON_RIGHT_STICK_X_OFFSET);
    rightY = DeviceTritonReportS16(report, reportLen, TRITON_RIGHT_STICK_Y_OFFSET);
    if (DeviceAbsInt(leftX) <= TRITON_STICK_DEADZONE) {
        leftX = 0;
    }
    if (DeviceAbsInt(leftY) <= TRITON_STICK_DEADZONE) {
        leftY = 0;
    }
    if (DeviceAbsInt(rightX) <= TRITON_STICK_DEADZONE) {
        rightX = 0;
    }
    if (DeviceAbsInt(rightY) <= TRITON_STICK_DEADZONE) {
        rightY = 0;
    }
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_STICK_X_OFFSET, leftX);
    DeviceTritonReportSetS16(report, reportLen, TRITON_LEFT_STICK_Y_OFFSET, leftY);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_STICK_X_OFFSET, rightX);
    DeviceTritonReportSetS16(report, reportLen, TRITON_RIGHT_STICK_Y_OFFSET, rightY);
    DeviceTritonReportSetButtons(report, reportLen, buttons);
}

static void DeviceTritonReportSetButtons(uint8_t *report, size_t reportLen, uint32_t buttons) {
    if (reportLen <= 5) {
        return;
    }
    report[2] = (uint8_t) (buttons & 0xffu);
    report[3] = (uint8_t) ((buttons >> 8u) & 0xffu);
    report[4] = (uint8_t) ((buttons >> 16u) & 0xffu);
    report[5] = (uint8_t) ((buttons >> 24u) & 0xffu);
}

static void DeviceTritonReportSetS16(uint8_t *report, size_t reportLen, size_t offset, int16_t value) {
    if (offset + 1 >= reportLen) {
        return;
    }
    report[offset] = (uint8_t) ((uint16_t) value & 0xffu);
    report[offset + 1] = (uint8_t) (((uint16_t) value >> 8u) & 0xffu);
}

static void DeviceTritonReportSetU16(uint8_t *report, size_t reportLen, size_t offset, uint16_t value) {
    if (offset + 1 >= reportLen) {
        return;
    }
    report[offset] = (uint8_t) (value & 0xffu);
    report[offset + 1] = (uint8_t) ((value >> 8u) & 0xffu);
}

static bool DeviceTritonReportSetSDLButton(uint8_t *report, size_t reportLen, uint8_t button, bool pressed) {
    uint32_t bit;
    uint32_t buttons;

    switch (button) {
        case SDL_CONTROLLER_BUTTON_A:
            bit = TRITON_LBUTTON_A;
            break;
        case SDL_CONTROLLER_BUTTON_B:
            bit = TRITON_LBUTTON_B;
            break;
        case SDL_CONTROLLER_BUTTON_X:
            bit = TRITON_LBUTTON_X;
            break;
        case SDL_CONTROLLER_BUTTON_Y:
            bit = TRITON_LBUTTON_Y;
            break;
        case SDL_CONTROLLER_BUTTON_BACK:
            bit = TRITON_LBUTTON_MENU;
            break;
        case SDL_CONTROLLER_BUTTON_GUIDE:
            bit = TRITON_LBUTTON_STEAM;
            break;
        case SDL_CONTROLLER_BUTTON_START:
            bit = TRITON_LBUTTON_VIEW;
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:
            bit = TRITON_LBUTTON_L3;
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
            bit = TRITON_LBUTTON_R3;
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            bit = TRITON_LBUTTON_L;
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            bit = TRITON_LBUTTON_R;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            bit = TRITON_LBUTTON_DPAD_UP;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            bit = TRITON_LBUTTON_DPAD_DOWN;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
            bit = TRITON_LBUTTON_DPAD_LEFT;
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
            bit = TRITON_LBUTTON_DPAD_RIGHT;
            break;
#if SDL_VERSION_ATLEAST(2, 0, 14)
        case SDL_CONTROLLER_BUTTON_MISC1:
            bit = TRITON_HBUTTON_QAM;
            break;
        case SDL_CONTROLLER_BUTTON_PADDLE1:
            bit = TRITON_HBUTTON_R4;
            break;
        case SDL_CONTROLLER_BUTTON_PADDLE2:
            bit = TRITON_HBUTTON_L4;
            break;
        case SDL_CONTROLLER_BUTTON_PADDLE3:
            bit = TRITON_LBUTTON_R5;
            break;
        case SDL_CONTROLLER_BUTTON_PADDLE4:
            bit = TRITON_LBUTTON_L5;
            break;
#endif
        default:
            return false;
    }

    buttons = DeviceTritonReportButtons(report, reportLen);
    buttons &= ~TRITON_REMOTE_NOISY_BUTTON_MASK;
    if (pressed) {
        buttons |= bit;
    } else {
        buttons &= ~bit;
    }
    DeviceTritonReportSetButtons(report, reportLen, buttons);
    return true;
}

static int16_t DeviceTritonAxisValueFromSDL2(uint8_t axis, int16_t value) {
    switch (axis) {
        case SDL_CONTROLLER_AXIS_LEFTY:
        case SDL_CONTROLLER_AXIS_RIGHTY:
            if (DeviceAbsInt(value) <= TRITON_STICK_DEADZONE) {
                return 0;
            }
            return (int16_t) -value;
        case SDL_CONTROLLER_AXIS_LEFTX:
        case SDL_CONTROLLER_AXIS_RIGHTX:
            if (DeviceAbsInt(value) <= TRITON_STICK_DEADZONE) {
                return 0;
            }
            return value;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
            /*
             * SDL2 controller trigger events are 0..32767 after GameController
             * remapping, while some backends may still emit SDL_JOYSTICK_AXIS_MIN
             * for rest. Triton native trigger fields are also 0..32767.
             */
            if (value <= 0 || value <= TRITON_TRIGGER_DEADZONE) {
                return 0;
            }
            return value;
        default:
            return 0;
    }
}

static bool DeviceTritonReportSetSDLAxis(uint8_t *report, size_t reportLen, uint8_t axis, int16_t value) {
    int16_t nativeValue = DeviceTritonAxisValueFromSDL2(axis, value);
    size_t offset;

    if (!DeviceTritonAxisOffsetFromSDL2(axis, &offset)) {
        return false;
    }
    DeviceTritonReportSetS16(report, reportLen, offset, nativeValue);
    return true;
}

static bool DeviceTritonAxisOffsetFromSDL2(uint8_t axis, size_t *offset) {
    switch (axis) {
        case SDL_CONTROLLER_AXIS_LEFTX:
            *offset = TRITON_LEFT_STICK_X_OFFSET;
            return true;
        case SDL_CONTROLLER_AXIS_LEFTY:
            *offset = TRITON_LEFT_STICK_Y_OFFSET;
            return true;
        case SDL_CONTROLLER_AXIS_RIGHTX:
            *offset = TRITON_RIGHT_STICK_X_OFFSET;
            return true;
        case SDL_CONTROLLER_AXIS_RIGHTY:
            *offset = TRITON_RIGHT_STICK_Y_OFFSET;
            return true;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
            *offset = TRITON_LEFT_TRIGGER_OFFSET;
            return true;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
            *offset = TRITON_RIGHT_TRIGGER_OFFSET;
            return true;
        default:
            return false;
    }
}

static void DeviceQueueTritonWirelessConnectReport(IHS_HIDDeviceSDL *device, uint8_t reportId) {
    uint8_t report[TRITON_MAX_RAW_REPORT_LEN];
    const size_t nativeLen = 2;
    size_t reportLen;

    if (device->remoteReportLength < nativeLen) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "Native Triton wireless-status report=0x%02x len=%zu exceeds remote length=%zu; dropping",
                         reportId, nativeLen, device->remoteReportLength);
        return;
    }

    reportLen = DeviceTritonRemoteReportLength(device, nativeLen);
    memset(report, 0, reportLen);
    report[0] = reportId;
    report[1] = TRITON_WIRELESS_CONNECTED;
    IHS_HIDDeviceReportAddFull(&device->base, report, reportLen);
    IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                     "Native Triton queue wireless-status report=0x%02x len=%zu native_len=%zu product=0x%04x",
                     reportId, reportLen, nativeLen, device->tritonProductId);
}

static bool DeviceQueueTritonFullReport(IHS_HIDDeviceSDL *device, const uint8_t *report, size_t nativeReportLen,
                                        const char *logPrefix) {
    uint8_t padded[TRITON_MAX_RAW_REPORT_LEN];
    const uint8_t *wireReport = report;
    size_t reportLen;
    size_t wireReportLen = nativeReportLen;
    bool stripReportId;

    if (nativeReportLen == 0) {
        return false;
    }
    if (device->remoteReportLength < nativeReportLen) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "%s len=%zu exceeds remote length=%zu; dropping",
                         logPrefix, nativeReportLen, device->remoteReportLength);
        return false;
    }

    stripReportId = report[0] == TRITON_INPUT_REPORT_ID &&
                    DeviceDebugFlagEnabled("IHSPLAY_TRITON_STRIP_REPORT_ID",
                                           "/tmp/ihsplay-triton-strip-report-id");
    if (stripReportId && nativeReportLen > 1) {
        wireReport = report + 1;
        wireReportLen = nativeReportLen - 1;
    }

    reportLen = DeviceTritonRemoteReportLength(device, wireReportLen);
    if (reportLen > wireReportLen) {
        memset(padded, 0, reportLen);
        memcpy(padded, wireReport, wireReportLen);
        IHS_HIDDeviceReportAddFull(&device->base, padded, reportLen);
    } else {
        IHS_HIDDeviceReportAddFull(&device->base, wireReport, wireReportLen);
    }

    if (device->nativeReportLogCount <= 12 || device->nativeReportLogCount % 1000 == 0 ||
        strcmp(logPrefix, "Native Triton RequestFullReport") == 0) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                         "%s len=%zu native_len=%zu report=0x%02x strip_report_id=%d",
                         logPrefix, reportLen, nativeReportLen, report[0], stripReportId ? 1 : 0);
    }
    return true;
}

static bool DeviceDebugFlagEnabled(const char *envName, const char *path) {
    const char *env = getenv(envName);
    if (env != NULL && env[0] != '\0' && strcmp(env, "0") != 0 &&
        strcmp(env, "false") != 0 && strcmp(env, "no") != 0) {
        return true;
    }
    return access(path, F_OK) == 0;
}

static void DeviceWriteLE16(uint8_t *data, size_t offset, uint16_t value) {
    data[offset] = (uint8_t) (value & 0xffu);
    data[offset + 1] = (uint8_t) ((value >> 8u) & 0xffu);
}

static void DeviceWriteLE32(uint8_t *data, size_t offset, uint32_t value) {
    data[offset] = (uint8_t) (value & 0xffu);
    data[offset + 1] = (uint8_t) ((value >> 8u) & 0xffu);
    data[offset + 2] = (uint8_t) ((value >> 16u) & 0xffu);
    data[offset + 3] = (uint8_t) ((value >> 24u) & 0xffu);
}

static void DeviceWriteLE64(uint8_t *data, size_t offset, uint64_t value) {
    size_t i;
    for (i = 0; i < 8; ++i) {
        data[offset + i] = (uint8_t) ((value >> (i * 8u)) & 0xffu);
    }
}

static void DeviceQueueValveV1WirelessConnectReport(IHS_HIDDeviceSDL *device) {
    uint8_t report[VALVE_V1_REPORT_SIZE];

    if (device->remoteReportLength < sizeof(report)) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "Native Triton V1 connect report len=%zu exceeds remote length=%zu; dropping",
                         sizeof(report), device->remoteReportLength);
        return;
    }

    memset(report, 0, sizeof(report));
    DeviceWriteLE16(report, 0, VALVE_V1_REPORT_VERSION);
    report[2] = VALVE_V1_REPORT_WIRELESS;
    report[3] = VALVE_V1_WIRELESS_PAYLOAD_SIZE;
    report[4] = VALVE_V1_WIRELESS_CONNECTED;
    IHS_HIDDeviceReportAddFull(&device->base, report, sizeof(report));
    IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                     "Native Triton V1 bridge queue wireless-connect len=%zu product=0x%04x",
                     sizeof(report), device->tritonProductId);
}

static bool DeviceQueueValveV1StateReport(IHS_HIDDeviceSDL *device) {
    bool analogChanged = false;
    bool buttonsChanged = false;
    uint32_t buttons;
    uint8_t sequence = 0;
    uint8_t report[VALVE_V1_REPORT_SIZE];
    uint32_t now;

    if (device->currentRawReportLen == 0) {
        return false;
    }
    if (device->remoteReportLength < sizeof(report)) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelWarn, "HID.SDL",
                         "Native Triton V1 report len=%zu exceeds remote length=%zu; dropping",
                         sizeof(report), device->remoteReportLength);
        return false;
    }

    if (device->currentRawReportLen > 1) {
        sequence = device->currentRawReport[1];
    }
    buttons = DeviceTritonReportButtons(device->currentRawReport, device->currentRawReportLen);

    if (!DeviceTritonReportControlChanged(device->previousRawReport, device->previousRawReportLen,
                                          device->currentRawReport, device->currentRawReportLen,
                                          &buttonsChanged, &analogChanged)) {
        DeviceLogNativeDrop(device, "seq/imu/noise", sequence, buttons);
        return false;
    }

    now = SDL_GetTicks();
    if (!buttonsChanged && analogChanged && device->lastNativeReportTick != 0 &&
        (uint32_t) (now - device->lastNativeReportTick) < TRITON_ANALOG_SEND_INTERVAL_MS) {
        DeviceLogNativeDrop(device, "rate-limit", sequence, buttons);
        return false;
    }

    DeviceBuildValveV1StateReport(device, report);
    IHS_HIDDeviceReportAddFull(&device->base, report, sizeof(report));
    memcpy(device->previousRawReport, device->currentRawReport, device->currentRawReportLen);
    device->previousRawReportLen = device->currentRawReportLen;
    device->lastNativeReportTick = now;

    device->nativeReportLogCount++;
    if (device->nativeReportLogCount <= 40 || device->nativeReportLogCount % 100 == 0) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                         "Native Triton V1 bridge queue state total=%u len=%zu raw_len=%zu raw_report=0x%02x seq=%u buttons=0x%08x buttons_changed=%d analog_changed=%d",
                         device->nativeReportLogCount, sizeof(report), device->currentRawReportLen,
                         device->currentRawReport[0], sequence, buttons,
                         buttonsChanged ? 1 : 0, analogChanged ? 1 : 0);
    }
    return true;
}

static void DeviceBuildValveV1StateReport(IHS_HIDDeviceSDL *device, uint8_t report[VALVE_V1_REPORT_SIZE]) {
    const uint8_t *raw = device->currentRawReport;
    size_t rawLen = device->currentRawReportLen;
    uint32_t buttons = DeviceTritonReportButtons(raw, rawLen);
    int16_t leftTrigger = DeviceTritonReportS16(raw, rawLen, 6);
    int16_t rightTrigger = DeviceTritonReportS16(raw, rawLen, 8);
    uint64_t v1Buttons = DeviceTritonButtonsToValveV1(buttons, leftTrigger, rightTrigger);
    int16_t leftStickX = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 10));
    int16_t leftStickY = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 12));
    int16_t rightStickX = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 14));
    int16_t rightStickY = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 16));
    int16_t leftPadX = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 18));
    int16_t leftPadY = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 20));
    int16_t rightPadX = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 24));
    int16_t rightPadY = DeviceTritonAxisToValveV1(DeviceTritonReportS16(raw, rawLen, 26));
    int16_t v1LeftX = leftStickX;
    int16_t v1LeftY = leftStickY;
    int16_t v1RightX = rightStickX;
    int16_t v1RightY = rightStickY;
    int16_t accelX = DeviceTritonReportS16(raw, rawLen, 34);
    int16_t accelY = DeviceTritonReportS16(raw, rawLen, 36);
    int16_t accelZ = DeviceTritonReportS16(raw, rawLen, 38);
    int16_t gyroX = DeviceTritonReportS16(raw, rawLen, 40);
    int16_t gyroY = DeviceTritonReportS16(raw, rawLen, 42);
    int16_t gyroZ = DeviceTritonReportS16(raw, rawLen, 44);
    bool dpadPressed = (buttons & (TRITON_LBUTTON_DPAD_UP | TRITON_LBUTTON_DPAD_DOWN |
                                   TRITON_LBUTTON_DPAD_LEFT | TRITON_LBUTTON_DPAD_RIGHT)) != 0;

    /*
     * Steam Controller V1 reports multiplex left-stick and left-pad data through
     * sLeftPadX/Y. When LEFTPAD_FINGERDOWN is clear, SDL/Steam interprets the
     * same fields as the physical stick. DPad is derived from left-pad coords
     * crossing a ~10000 deadzone, not from the touch button bits alone.
     */
    if (dpadPressed) {
        int x = 0;
        int y = 0;
        if (buttons & TRITON_LBUTTON_DPAD_RIGHT) {
            x += VALVE_V1_DPAD_AXIS;
        }
        if (buttons & TRITON_LBUTTON_DPAD_LEFT) {
            x -= VALVE_V1_DPAD_AXIS;
        }
        if (buttons & TRITON_LBUTTON_DPAD_UP) {
            y += VALVE_V1_DPAD_AXIS;
        }
        if (buttons & TRITON_LBUTTON_DPAD_DOWN) {
            y -= VALVE_V1_DPAD_AXIS;
        }
        v1LeftX = (int16_t) x;
        v1LeftY = (int16_t) y;
        v1Buttons |= STEAM_V1_LEFTPAD_FINGERDOWN_MASK;
    } else if (buttons & (TRITON_LEFTPAD_FINGERDOWN | TRITON_LEFTPAD_CLICKED)) {
        v1LeftX = leftPadX;
        v1LeftY = leftPadY;
        v1Buttons |= STEAM_V1_LEFTPAD_FINGERDOWN_MASK;
    }

    if (buttons & (TRITON_RIGHTPAD_FINGERDOWN | TRITON_RIGHTPAD_CLICKED)) {
        v1RightX = rightPadX;
        v1RightY = rightPadY;
        v1Buttons |= STEAM_V1_RIGHTPAD_FINGERDOWN_MASK;
    }

    memset(report, 0, VALVE_V1_REPORT_SIZE);
    DeviceWriteLE16(report, 0, VALVE_V1_REPORT_VERSION);
    report[2] = VALVE_V1_REPORT_STATE;
    report[3] = VALVE_V1_STATE_PAYLOAD_SIZE;
    DeviceWriteLE32(report, 4, ++device->tritonV1PacketNum);
    DeviceWriteLE64(report, 8, v1Buttons);
    DeviceWriteLE16(report, 16, (uint16_t) v1LeftX);
    DeviceWriteLE16(report, 18, (uint16_t) v1LeftY);
    DeviceWriteLE16(report, 20, (uint16_t) v1RightX);
    DeviceWriteLE16(report, 22, (uint16_t) v1RightY);
    DeviceWriteLE16(report, 24, DeviceTritonTriggerToValveV1(leftTrigger));
    DeviceWriteLE16(report, 26, DeviceTritonTriggerToValveV1(rightTrigger));
    DeviceWriteLE16(report, 28, (uint16_t) accelX);
    DeviceWriteLE16(report, 30, (uint16_t) accelY);
    DeviceWriteLE16(report, 32, (uint16_t) accelZ);
    DeviceWriteLE16(report, 34, (uint16_t) gyroX);
    DeviceWriteLE16(report, 36, (uint16_t) gyroY);
    DeviceWriteLE16(report, 38, (uint16_t) gyroZ);
}

static uint64_t DeviceTritonButtonsToValveV1(uint32_t buttons, int16_t leftTrigger, int16_t rightTrigger) {
    uint64_t v1 = 0;
    uint8_t leftTrigger8 = DeviceTritonTriggerToValveV1(leftTrigger);
    uint8_t rightTrigger8 = DeviceTritonTriggerToValveV1(rightTrigger);

    /*
     * ValveControllerStatePacket_t overlays trigger analog bytes into button
     * union bytes 3 and 4. SDL strips these bytes from ulButtons after parsing.
     */
    v1 |= (uint64_t) leftTrigger8 << 24u;
    v1 |= (uint64_t) rightTrigger8 << 32u;

    if (buttons & TRITON_LBUTTON_A) {
        v1 |= STEAM_V1_BUTTON_A_MASK;
    }
    if (buttons & TRITON_LBUTTON_B) {
        v1 |= STEAM_V1_BUTTON_B_MASK;
    }
    if (buttons & TRITON_LBUTTON_X) {
        v1 |= STEAM_V1_BUTTON_X_MASK;
    }
    if (buttons & TRITON_LBUTTON_Y) {
        v1 |= STEAM_V1_BUTTON_Y_MASK;
    }
    if (buttons & TRITON_LBUTTON_L) {
        v1 |= STEAM_V1_LEFT_BUMPER_MASK;
    }
    if (buttons & TRITON_LBUTTON_R) {
        v1 |= STEAM_V1_RIGHT_BUMPER_MASK;
    }
    if (buttons & TRITON_LBUTTON_DPAD_UP) {
        v1 |= STEAM_V1_DPAD_UP_MASK;
    }
    if (buttons & TRITON_LBUTTON_DPAD_RIGHT) {
        v1 |= STEAM_V1_DPAD_RIGHT_MASK;
    }
    if (buttons & TRITON_LBUTTON_DPAD_LEFT) {
        v1 |= STEAM_V1_DPAD_LEFT_MASK;
    }
    if (buttons & TRITON_LBUTTON_DPAD_DOWN) {
        v1 |= STEAM_V1_DPAD_DOWN_MASK;
    }
    if (buttons & TRITON_LBUTTON_VIEW) {
        v1 |= STEAM_V1_BUTTON_SELECT_MASK;
    }
    if (buttons & TRITON_LBUTTON_MENU) {
        v1 |= STEAM_V1_BUTTON_START_MASK;
    }
    if (buttons & (TRITON_LBUTTON_STEAM | TRITON_HBUTTON_QAM)) {
        v1 |= STEAM_V1_BUTTON_STEAM_MASK;
    }
    if (buttons & TRITON_LBUTTON_L3) {
        v1 |= STEAM_V1_JOYSTICK_BUTTON_MASK;
    }
    if (buttons & (TRITON_HBUTTON_L4 | TRITON_LBUTTON_L5)) {
        v1 |= STEAM_V1_BUTTON_BACK_LEFT_MASK;
    }
    if (buttons & (TRITON_HBUTTON_R4 | TRITON_LBUTTON_R5)) {
        v1 |= STEAM_V1_BUTTON_BACK_RIGHT_MASK;
    }
    if (buttons & TRITON_LEFTPAD_CLICKED) {
        v1 |= STEAM_V1_LEFTPAD_CLICKED_MASK;
    }
    if (buttons & TRITON_RIGHTPAD_CLICKED) {
        v1 |= STEAM_V1_RIGHTPAD_CLICKED_MASK;
    }
    if (buttons & TRITON_RIGHTPAD_FINGERDOWN) {
        v1 |= STEAM_V1_RIGHTPAD_FINGERDOWN_MASK;
    }
    if (buttons & TRITON_LEFTPAD_FINGERDOWN) {
        v1 |= STEAM_V1_LEFTPAD_FINGERDOWN_MASK;
    }
    if ((buttons & TRITON_LEFT_TRIGGER_CLICK) || leftTrigger > TRITON_TRIGGER_DEADZONE) {
        v1 |= STEAM_V1_LEFT_TRIGGER_MASK;
    }
    if ((buttons & TRITON_RIGHT_TRIGGER_CLICK) || rightTrigger > TRITON_TRIGGER_DEADZONE) {
        v1 |= STEAM_V1_RIGHT_TRIGGER_MASK;
    }
    return v1;
}

static uint8_t DeviceTritonTriggerToValveV1(int16_t value) {
    if (value <= 0) {
        return 0;
    }
    if (value >= 32767) {
        return 255;
    }
    return (uint8_t) (((uint32_t) value * 255u) / 32767u);
}

static int16_t DeviceTritonAxisToValveV1(int16_t value) {
    return value;
}

static uint32_t DeviceTritonReportButtons(const uint8_t *report, size_t reportLen) {
    if (reportLen <= 5) {
        return 0;
    }
    return (uint32_t) report[2] |
           ((uint32_t) report[3] << 8) |
           ((uint32_t) report[4] << 16) |
           ((uint32_t) report[5] << 24);
}

static int16_t DeviceTritonReportS16(const uint8_t *report, size_t reportLen, size_t offset) {
    if (offset + 1 >= reportLen) {
        return 0;
    }
    return (int16_t) ((uint16_t) report[offset] | ((uint16_t) report[offset + 1] << 8));
}

static uint16_t DeviceTritonReportU16(const uint8_t *report, size_t reportLen, size_t offset) {
    if (offset + 1 >= reportLen) {
        return 0;
    }
    return (uint16_t) report[offset] | ((uint16_t) report[offset + 1] << 8);
}

static bool DeviceTritonAbsDiffExceeds(int a, int b, int epsilon) {
    int diff = a - b;
    if (diff < 0) {
        diff = -diff;
    }
    return diff > epsilon;
}

static bool DeviceTritonReportControlChanged(const uint8_t *previous, size_t previousLen,
                                             const uint8_t *current, size_t currentLen,
                                             bool *buttonsChanged, bool *analogChanged) {
    static const struct {
        size_t offset;
        int epsilon;
        bool unsignedValue;
    } fields[] = {
            {6, TRITON_TRIGGER_EPSILON, false},
            {8, TRITON_TRIGGER_EPSILON, false},
            {10, TRITON_AXIS_EPSILON, false},
            {12, TRITON_AXIS_EPSILON, false},
            {14, TRITON_AXIS_EPSILON, false},
            {16, TRITON_AXIS_EPSILON, false},
    };
    size_t i;
    uint32_t previousButtons;
    uint32_t currentButtons;

    if (buttonsChanged != NULL) {
        *buttonsChanged = false;
    }
    if (analogChanged != NULL) {
        *analogChanged = false;
    }

    if (currentLen == 0) {
        return false;
    }
    if (previousLen == 0 || previousLen != currentLen) {
        if (buttonsChanged != NULL) {
            *buttonsChanged = true;
        }
        return true;
    }
    if (previous[0] != current[0]) {
        if (buttonsChanged != NULL) {
            *buttonsChanged = true;
        }
        return true;
    }

    previousButtons = DeviceTritonReportButtons(previous, previousLen);
    currentButtons = DeviceTritonReportButtons(current, currentLen);
    if (previousButtons != currentButtons) {
        if (buttonsChanged != NULL) {
            *buttonsChanged = true;
        }
        return true;
    }

    if (currentLen < TRITON_CONTROL_END_OFFSET || previousLen < TRITON_CONTROL_END_OFFSET) {
        size_t compareLen = currentLen < previousLen ? currentLen : previousLen;
        if (compareLen > 2 && memcmp(previous + 2, current + 2, compareLen - 2) != 0) {
            if (analogChanged != NULL) {
                *analogChanged = true;
            }
            return true;
        }
        return false;
    }

    for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        int previousValue = fields[i].unsignedValue
                            ? (int) DeviceTritonReportU16(previous, previousLen, fields[i].offset)
                            : (int) DeviceTritonReportS16(previous, previousLen, fields[i].offset);
        int currentValue = fields[i].unsignedValue
                           ? (int) DeviceTritonReportU16(current, currentLen, fields[i].offset)
                           : (int) DeviceTritonReportS16(current, currentLen, fields[i].offset);
        if (DeviceTritonAbsDiffExceeds(previousValue, currentValue, fields[i].epsilon)) {
            if (analogChanged != NULL) {
                *analogChanged = true;
            }
            return true;
        }
    }

    return false;
}

static void DeviceLogNativeDrop(IHS_HIDDeviceSDL *device, const char *reason, uint8_t sequence, uint32_t buttons) {
    device->nativeReportDropCount++;
    if (device->nativeReportDropCount <= 4 || device->nativeReportDropCount % 10000 == 0) {
        IHS_HIDDeviceLog(&device->base, IHS_LogLevelInfo, "HID.SDL",
                         "Native Triton drop report total=%u reason=%s len=%zu report=0x%02x seq=%u buttons=0x%08x",
                         device->nativeReportDropCount, reason,
                         device->currentRawReportLen,
                         device->currentRawReportLen > 0 ? device->currentRawReport[0] : 0,
                         sequence, buttons);
    }
}
#endif
