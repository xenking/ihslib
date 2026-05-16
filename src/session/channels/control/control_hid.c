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
#include "control_hid.h"
#include "session/channels/ch_control.h"
#include "session/session_pri.h"

#include "protobuf/pb_utils.h"

#include "hid/device.h"
#include "hid/manager.h"
#include "hid/provider.h"

#include "ihs_enumeration.h"
#include "ihs_thread.h"
#include "ihs_timer.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct HIDTelemetry {
    uint64_t lastTick;
    uint32_t messages;
    size_t bytes;
    uint32_t reports;
    uint32_t responses;
    uint32_t featureSendRequests;
    uint32_t featureGetRequests;
} HIDTelemetry;

static HIDTelemetry HIDTelemetryState;
static IHS_Mutex *HIDTelemetryLock;
static IHS_Session *HIDTelemetrySession;

static void HandleDeviceOpen(IHS_SessionChannel *channel, IHS_HIDManager *manager, const CHIDMessageToRemote *message);

static void HandleDeviceClose(IHS_SessionChannel *channel, IHS_HIDManager *manager, const CHIDMessageToRemote *message);

static void HandleDeviceWrite(IHS_SessionChannel *channel, IHS_HIDManager *manager, const CHIDMessageToRemote *message);

static void HandleDeviceRead(IHS_SessionChannel *channel, IHS_HIDManager *manager, const CHIDMessageToRemote *message);

static void HandleDeviceSendFeatureReport(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                          const CHIDMessageToRemote *message);

static void HandleDeviceGetFeatureReport(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                         const CHIDMessageToRemote *message);

static void HandleDeviceGetVendorString(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                        const CHIDMessageToRemote *message);

static void HandleDeviceGetProductString(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                         const CHIDMessageToRemote *message);

static void HandleDeviceGetSerialNumberString(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                              const CHIDMessageToRemote *message);

static void HandleDeviceStartInputReports(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                          const CHIDMessageToRemote *message);

static void HandleDeviceRequestFullReport(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                          const CHIDMessageToRemote *message);

static void HandleDeviceDisconnect(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                   const CHIDMessageToRemote *message);

static void InfoFromHID(CHIDDeviceInfo *info, const IHS_HIDDeviceInfo *hid);

static void SendRequestResponse(IHS_SessionChannel *channel, CHIDMessageFromRemote__RequestResponse *response);

static void SendRequestCodeResponse(IHS_SessionChannel *channel, uint32_t requestId, int result);

static bool ShouldUseGenericRemoteIdentity(uint32_t vendorId, uint32_t productId);

static uint32_t RemoteHIDProductId(uint32_t vendorId, uint32_t productId);

static bool IsValveTritonProduct(uint32_t productId);

static bool HIDDebugFlagEnabled(const char *envName, const char *path);

static void HIDTelemetryRecordSend(IHS_SessionChannel *channel, const CHIDMessageFromRemote *message,
                                   size_t messageSize);

static void HIDTelemetryRecordReceive(IHS_SessionChannel *channel, const CHIDMessageToRemote *message);

static IHS_Mutex *HIDTelemetryGetLock(void);

static void HIDTelemetryResetLocked(IHS_SessionChannel *channel, uint64_t now);

static void HIDTelemetryEnsureSessionLocked(IHS_SessionChannel *channel, uint64_t now);

static void HIDTelemetryMaybeLogLocked(IHS_SessionChannel *channel, uint64_t now);

void IHS_SessionChannelControlResetHIDTelemetry(IHS_SessionChannel *channel) {
    const uint64_t now = IHS_TimerNow();
    IHS_Mutex *lock = HIDTelemetryGetLock();
    IHS_MutexLock(lock);
    HIDTelemetryResetLocked(channel, now);
    IHS_MutexUnlock(lock);
}

void IHS_SessionChannelControlOnHIDMsg(IHS_SessionChannel *channel, const CHIDMessageToRemote *message) {
    IHS_HIDManager *manager = channel->session->hidManager;
    HIDTelemetryRecordReceive(channel, message);
    switch (message->command_case) {
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_OPEN: {
            HandleDeviceOpen(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_CLOSE: {
            HandleDeviceClose(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_WRITE: {
            HandleDeviceWrite(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_READ: {
            HandleDeviceRead(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_SEND_FEATURE_REPORT: {
            HandleDeviceSendFeatureReport(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_GET_FEATURE_REPORT: {
            HandleDeviceGetFeatureReport(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_GET_VENDOR_STRING: {
            HandleDeviceGetVendorString(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_GET_PRODUCT_STRING: {
            HandleDeviceGetProductString(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_GET_SERIAL_NUMBER_STRING: {
            HandleDeviceGetSerialNumberString(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_START_INPUT_REPORTS: {
            HandleDeviceStartInputReports(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_REQUEST_FULL_REPORT: {
            HandleDeviceRequestFullReport(channel, manager, message);
            break;
        }
        case CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_DISCONNECT: {
            HandleDeviceDisconnect(channel, manager, message);
            break;
        }
        default: {
            break;
        }
    }
}

bool IHS_SessionChannelControlSendHIDMsg(IHS_SessionChannel *channel, const CHIDMessageFromRemote *message) {
    CRemoteHIDMsg wrapped = CREMOTE_HIDMSG__INIT;
    size_t messageSize = chidmessage_from_remote__get_packed_size(message);
    wrapped.has_data = true;
    wrapped.data.data = malloc(messageSize);
    wrapped.data.len = messageSize;
    chidmessage_from_remote__pack(message, wrapped.data.data);
    bool ret = IHS_SessionChannelControlSend(channel, k_EStreamControlRemoteHID, (const ProtobufCMessage *) &wrapped,
                                             IHS_PACKET_ID_NEXT);
    HIDTelemetryRecordSend(channel, message, messageSize);
    free(wrapped.data.data);
    return ret;
}

static void HIDTelemetryRecordSend(IHS_SessionChannel *channel, const CHIDMessageFromRemote *message,
                                   size_t messageSize) {
    const uint64_t now = IHS_TimerNow();
    IHS_Mutex *lock = HIDTelemetryGetLock();
    IHS_MutexLock(lock);
    HIDTelemetryEnsureSessionLocked(channel, now);
    HIDTelemetryState.messages++;
    HIDTelemetryState.bytes += messageSize;
    switch (message->command_case) {
        case CHIDMESSAGE_FROM_REMOTE__COMMAND_REPORTS:
            HIDTelemetryState.reports++;
            break;
        case CHIDMESSAGE_FROM_REMOTE__COMMAND_RESPONSE:
            HIDTelemetryState.responses++;
            break;
        default:
            break;
    }
    HIDTelemetryMaybeLogLocked(channel, now);
    IHS_MutexUnlock(lock);
}

static void HIDTelemetryRecordReceive(IHS_SessionChannel *channel, const CHIDMessageToRemote *message) {
    const uint64_t now = IHS_TimerNow();
    IHS_Mutex *lock = HIDTelemetryGetLock();
    IHS_MutexLock(lock);
    HIDTelemetryEnsureSessionLocked(channel, now);
    if (message->command_case == CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_SEND_FEATURE_REPORT) {
        HIDTelemetryState.featureSendRequests++;
    } else if (message->command_case == CHIDMESSAGE_TO_REMOTE__COMMAND_DEVICE_GET_FEATURE_REPORT) {
        HIDTelemetryState.featureGetRequests++;
    }
    HIDTelemetryMaybeLogLocked(channel, now);
    IHS_MutexUnlock(lock);
}

static IHS_Mutex *HIDTelemetryGetLock(void) {
    if (HIDTelemetryLock == NULL) {
        HIDTelemetryLock = IHS_MutexCreate();
    }
    return HIDTelemetryLock;
}

static void HIDTelemetryResetLocked(IHS_SessionChannel *channel, uint64_t now) {
    memset(&HIDTelemetryState, 0, sizeof(HIDTelemetryState));
    HIDTelemetryState.lastTick = now;
    HIDTelemetrySession = channel->session;
    IHS_SessionLog(channel->session, IHS_LogLevelDebug, "HID",
                   "RemoteHID telemetry reset for session=%p", (void *) channel->session);
}

static void HIDTelemetryEnsureSessionLocked(IHS_SessionChannel *channel, uint64_t now) {
    if (HIDTelemetrySession == channel->session) {
        return;
    }
    HIDTelemetryResetLocked(channel, now);
}

static void HIDTelemetryMaybeLogLocked(IHS_SessionChannel *channel, uint64_t now) {
    if (HIDTelemetryState.lastTick == 0) {
        HIDTelemetryState.lastTick = now;
        return;
    }
    if (now - HIDTelemetryState.lastTick < 1000) {
        return;
    }
    IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                   "RemoteHID telemetry messages_per_sec=%u bytes_per_sec=%zu reports_per_sec=%u responses_per_sec=%u feature_send_requests_per_sec=%u feature_get_requests_per_sec=%u",
                   HIDTelemetryState.messages, HIDTelemetryState.bytes, HIDTelemetryState.reports,
                   HIDTelemetryState.responses, HIDTelemetryState.featureSendRequests,
                   HIDTelemetryState.featureGetRequests);
    HIDTelemetryState.lastTick = now;
    HIDTelemetryState.messages = 0;
    HIDTelemetryState.bytes = 0;
    HIDTelemetryState.reports = 0;
    HIDTelemetryState.responses = 0;
    HIDTelemetryState.featureSendRequests = 0;
    HIDTelemetryState.featureGetRequests = 0;
}

bool IHS_SessionHIDNotifyDeviceChange(IHS_Session *session) {
    IHS_HIDManager *manager = session->hidManager;
    CHIDMessageFromRemote hidMessage = CHIDMESSAGE_FROM_REMOTE__INIT;
    CHIDMessageFromRemote__UpdateDeviceList updateDeviceList = CHIDMESSAGE_FROM_REMOTE__UPDATE_DEVICE_LIST__INIT;
    CHIDDeviceInfo *allDevices = NULL, **allDevicePointers = NULL;
    int numAllDevices = 0;

    IHS_SessionLog(session, IHS_LogLevelDebug, "HID", "Start enumerate device. Number of providers: %zu",
                   manager->providers.size);

    for (int pi = 0, ps = (int) manager->providers.size; pi < ps; pi++) {
        IHS_HIDProvider *provider = *((IHS_HIDProvider **) IHS_ArrayListGet(&manager->providers, pi));
        IHS_Enumeration *e = IHS_HIDProviderEnumerateDevices(provider);
        size_t numDevices = IHS_EnumerationCount(e);
        if (numDevices != 0) {
            allDevices = realloc(allDevices, (numAllDevices + numDevices) * sizeof(CHIDDeviceInfo));
            for (IHS_EnumerationReset(e); !IHS_EnumerationEnded(e); IHS_EnumerationNext(e)) {
                IHS_HIDDeviceInfo hid = { NULL };
                IHS_HIDProviderDeviceInfo(provider, e, &hid);
                InfoFromHID(&allDevices[numAllDevices], &hid);
                IHS_SessionLog(session, IHS_LogLevelInfo, "HID",
                               "Device found: path=%s physical=%04x:%04x advertised=%04x:%04x if=%d name=%s",
                               hid.path, hid.vendor_id, hid.product_id,
                               allDevices[numAllDevices].has_vendor_id ? allDevices[numAllDevices].vendor_id : 0,
                               allDevices[numAllDevices].has_product_id ? allDevices[numAllDevices].product_id : 0,
                               allDevices[numAllDevices].has_interface_number ?
                               allDevices[numAllDevices].interface_number : -1,
                               allDevices[numAllDevices].product_string);
                numAllDevices++;
            }
        }
        IHS_EnumerationFree(e);
    }

    allDevicePointers = calloc(numAllDevices, sizeof(CHIDDeviceInfo *));
    for (int di = 0; di < numAllDevices; di++) {
        allDevicePointers[di] = &allDevices[di];
    }
    updateDeviceList.n_devices = numAllDevices;
    updateDeviceList.devices = allDevicePointers;

    hidMessage.command_case = CHIDMESSAGE_FROM_REMOTE__COMMAND_UPDATE_DEVICE_LIST;
    hidMessage.update_device_list = &updateDeviceList;
    IHS_SessionChannel *channel = IHS_SessionChannelForType(session, IHS_SessionChannelTypeControl);
    bool ret = IHS_SessionChannelControlSendHIDMsg(channel, &hidMessage);
    if (allDevicePointers != NULL) {
        free(allDevicePointers);
    }
    if (allDevices != NULL) {
        for (int di = 0; di < numAllDevices; di++) {
            free(allDevices[di].manufacturer_string);
            free(allDevices[di].serial_number);
            free(allDevices[di].product_string);
            free(allDevices[di].path);
        }
        free(allDevices);
    }
    return ret;
}

bool IHS_SessionHIDSendReport(IHS_Session *session) {
    CHIDMessageFromRemote outMessage = CHIDMESSAGE_FROM_REMOTE__INIT;
    outMessage.command_case = CHIDMESSAGE_FROM_REMOTE__COMMAND_REPORTS;
    CHIDMessageFromRemote__DeviceInputReports reports = CHIDMESSAGE_FROM_REMOTE__DEVICE_INPUT_REPORTS__INIT;
    outMessage.reports = &reports;

    // Lock all devices to prevent new reports
    for (size_t i = 0, j = session->hidManager->devices.size; i < j; ++i) {
        IHS_HIDManagedDevice *device = IHS_ArrayListGet(&session->hidManager->devices, i);
        IHS_MutexLock(device->lock);
    }

    IHS_ArrayListClear(&session->hidManager->inputReports);
    for (size_t i = 0, j = session->hidManager->devices.size; i < j; ++i) {
        IHS_HIDManagedDevice *managed = IHS_ArrayListGet(&session->hidManager->devices, i);
        IHS_HIDDeviceReportMessage *report = IHS_HIDReportHolderGetMessage(&managed->reportHolder);
        if (report == NULL) {
            continue;
        }
        IHS_ArrayListAppend(&session->hidManager->inputReports, &report);
    }

    bool ret = false;
    if (session->hidManager->inputReports.size > 0) {
        reports.n_device_reports = session->hidManager->inputReports.size;
        reports.device_reports = (IHS_HIDDeviceReportMessage **) session->hidManager->inputReports.data;

        IHS_SessionChannel *channel = IHS_SessionChannelForType(session, IHS_SessionChannelTypeControl);
        ret = IHS_SessionChannelControlSendHIDMsg(channel, &outMessage);
        static size_t inputReportLogCount = 0;
        inputReportLogCount++;
        if (!ret || inputReportLogCount <= 20 || inputReportLogCount % 100 == 0) {
            const char *kind = "empty";
            size_t firstLen = 0;
            uint32_t firstDevice = 0;
            IHS_HIDDeviceReportMessage *firstDeviceReport =
                    session->hidManager->inputReports.size > 0
                            ? *(IHS_HIDDeviceReportMessage **) IHS_ArrayListGet(&session->hidManager->inputReports, 0)
                            : NULL;
            if (firstDeviceReport != NULL) {
                firstDevice = firstDeviceReport->device;
                if (firstDeviceReport->n_reports > 0) {
                    CHIDDeviceInputReport *firstReport = firstDeviceReport->reports[0];
                    if (firstReport->has_full_report) {
                        kind = "full";
                        firstLen = firstReport->full_report.len;
                    } else if (firstReport->has_delta_report) {
                        kind = "delta";
                        firstLen = firstReport->delta_report.len;
                    }
                }
            }
            IHS_SessionLog(session, IHS_LogLevelInfo, "HID",
                           "Send input reports devices=%zu ret=%d total=%zu first_device=%u first_kind=%s first_len=%zu",
                           session->hidManager->inputReports.size, ret, inputReportLogCount, firstDevice, kind,
                           firstLen);
        }
    }

    // Reset reports & unlock all devices
    for (size_t i = 0, j = session->hidManager->devices.size; i < j; ++i) {
        IHS_HIDManagedDevice *managed = IHS_ArrayListGet(&session->hidManager->devices, i);
        IHS_HIDReportHolderResetMessage(&managed->reportHolder);
        IHS_MutexUnlock(managed->lock);
    }
    return ret;
}

static void HandleDeviceOpen(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                             const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceOpen *cmd = message->device_open;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerOpenDevice(manager, cmd->info->path);
    if (managed == NULL) {
        SendRequestCodeResponse(channel, message->request_id, -1);
        IHS_SessionLog(channel->session, IHS_LogLevelDebug, "HID",
                       "Message %u: Open(path=%s, product_string=%s) => (nil)",
                       message->request_id, cmd->info->path, cmd->info->product_string);
        return;
    }
    // Send managed ID as result
    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, message->request_id);
    PROTOBUF_C_SET_VALUE(response, result, managed->id);
    SendRequestResponse(channel, &response);
    IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID", "Message %u: Open(path=%s, product_string=%s) => id=%u",
                   message->request_id, cmd->info->path, cmd->info->product_string, managed->id);
}

static void HandleDeviceClose(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                              const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceClose *cmd = message->device_close;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);
    IHS_SessionLog(channel->session, IHS_LogLevelDebug, "HID", "Message %u: Close(id=%u), found=%u",
                   message->request_id, cmd->device, managed != NULL);
    // If the device got closed on client side, it should be NULL here.
    if (managed != NULL) {
        IHS_HIDManagedDeviceClose(managed);
    }
}

static void HandleDeviceWrite(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                              const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceWrite *cmd = message->device_write;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);
    if (managed == NULL) {
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID", "Message %u: Write(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }
    int ret = IHS_HIDDeviceWrite(managed->device, cmd->data.data, cmd->data.len);
    static size_t writeLogCount = 0;
    writeLogCount++;
    if (ret != 0 || writeLogCount <= 40 || writeLogCount % 100 == 0) {
        IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                       "Message %u: Write(id=%u len=%zu report=0x%02x) => %d total=%zu",
                       message->request_id, cmd->device, cmd->data.len,
                       cmd->data.len > 0 ? cmd->data.data[0] : 0, ret, writeLogCount);
    }
}

static void HandleDeviceRead(IHS_SessionChannel *channel, IHS_HIDManager *manager, const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceRead *cmd = message->device_read;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);
    if (managed == NULL) {
        SendRequestCodeResponse(channel, message->request_id, -1);
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID", "Message %u: Read(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }
    IHS_Buffer str = IHS_BUFFER_INIT(cmd->length, 255);
    int result = IHS_HIDDeviceRead(managed->device, &str, cmd->length, cmd->timeout_ms);

    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, message->request_id);
    PROTOBUF_C_SET_VALUE(response, result, result == 0 ? (int32_t) str.size : result);
    if (result == 0) {
        response.has_data = true;
        response.data.data = IHS_BufferPointer(&str);
        response.data.len = str.size;
    }
    static size_t readLogCount = 0;
    readLogCount++;
    if (result != 0 || readLogCount <= 40 || readLogCount % 100 == 0) {
        IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                       "Message %u: Read(id=%u length=%u timeout=%d) => ret=%d, %zu byte(s) total=%zu",
                       message->request_id, cmd->device, cmd->length, cmd->timeout_ms, response.result,
                       response.data.len, readLogCount);
    }
    SendRequestResponse(channel, &response);
}

static void HandleDeviceSendFeatureReport(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                          const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceSendFeatureReport *cmd = message->device_send_feature_report;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);
    if (managed == NULL) {
        IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                       "Message %u: SendFeatureReport(id=%u) => (no device)", message->request_id, cmd->device);
        return;
    }
    int ret = IHS_HIDDeviceSendFeatureReport(managed->device, cmd->data.data, cmd->data.len);
    static size_t sendFeatureLogCount = 0;
    sendFeatureLogCount++;
    if (ret != 0 || sendFeatureLogCount <= 40 || sendFeatureLogCount % 100 == 0) {
        IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                       "Message %u: SendFeatureReport(id=%u len=%zu report=0x%02x) => %d total=%zu",
                       message->request_id, cmd->device, cmd->data.len,
                       cmd->data.len > 0 ? cmd->data.data[0] : 0, ret, sendFeatureLogCount);
    }
}

static void HandleDeviceGetFeatureReport(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                         const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceGetFeatureReport *cmd = message->device_get_feature_report;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        SendRequestCodeResponse(channel, message->request_id, -1);
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID",
                       "Message %u: GetFeatureReport(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }

    IHS_Buffer str = IHS_BUFFER_INIT(cmd->length, 255);
    int result = IHS_HIDDeviceGetFeatureReport(managed->device, cmd->report_number.data, cmd->report_number.len,
                                               &str, cmd->length);

    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, message->request_id);
    /*
     * Steam's hidapi callers use hid_get_feature_report() semantics: success
     * returns the number of bytes copied, not just 0. Returning 0 with a valid
     * data blob makes SDL's Steam controller ResetSteamController() fail
     * `buf[2] > res` and retry/mark the controller zombie.
     */
    PROTOBUF_C_SET_VALUE(response, result, result == 0 ? (int32_t) str.size : result);
    if (result == 0) {
        response.has_data = true;
        response.data.data = IHS_BufferPointer(&str);
        response.data.len = str.size;
    }
    SendRequestResponse(channel, &response);
    static size_t getFeatureLogCount = 0;
    getFeatureLogCount++;
    if (result != 0 || getFeatureLogCount <= 40 || getFeatureLogCount % 100 == 0) {
        IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                       "Message %u: GetFeatureReport(id=%u report=0x%02x length=%u) => ret=%d, %zu byte(s) total=%zu",
                       message->request_id, cmd->device,
                       cmd->report_number.len > 0 ? cmd->report_number.data[0] : 0, cmd->length,
                       response.result, response.data.len, getFeatureLogCount);
    }
    IHS_BufferClear(&str, true);
}

static void HandleDeviceGetVendorString(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                        const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceGetVendorString *cmd = message->device_get_vendor_string;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        SendRequestCodeResponse(channel, message->request_id, -1);
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID",
                       "Message %u: GetVendorString(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }

    IHS_Buffer str = IHS_BUFFER_INIT(0, 255);
    int result = IHS_HIDDeviceGetVendorString(managed->device, &str);

    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, message->request_id);
    PROTOBUF_C_SET_VALUE(response, result, result);
    response.has_data = true;
    response.data.data = IHS_BufferPointer(&str);
    response.data.len = str.size;
    SendRequestResponse(channel, &response);
    IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID", "Message %u: GetVendorString(id=%u) => \"%s\"",
                   message->request_id, cmd->device, IHS_BufferPointer(&str));
    IHS_BufferClear(&str, true);
}

static void HandleDeviceGetProductString(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                         const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceGetProductString *cmd = message->device_get_product_string;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        SendRequestCodeResponse(channel, message->request_id, -1);
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID",
                       "Message %u: GetProductString(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }

    IHS_Buffer str = IHS_BUFFER_INIT(0, 255);
    int result = IHS_HIDDeviceGetProductString(managed->device, &str);

    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, message->request_id);
    PROTOBUF_C_SET_VALUE(response, result, result);
    response.has_data = true;
    response.data.data = IHS_BufferPointer(&str);
    response.data.len = str.size;
    SendRequestResponse(channel, &response);
    IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID", "Message %u: GetProductString(id=%u) => \"%s\"",
                   message->request_id, cmd->device, IHS_BufferPointer(&str));
    IHS_BufferClear(&str, true);
}

static void HandleDeviceGetSerialNumberString(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                              const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceGetSerialNumberString *cmd = message->device_get_serial_number_string;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        SendRequestCodeResponse(channel, message->request_id, -1);
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID",
                       "Message %u: GetSerialNumberString(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }

    IHS_Buffer str = IHS_BUFFER_INIT(0, 255);
    int result = IHS_HIDDeviceGetSerialNumberString(managed->device, &str);

    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, message->request_id);
    PROTOBUF_C_SET_VALUE(response, result, result);
    response.has_data = true;
    response.data.data = IHS_BufferPointer(&str);
    response.data.len = str.size;
    SendRequestResponse(channel, &response);
    IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID", "Message %u: GetSerialNumberString(id=%u) => \"%s\"",
                   message->request_id, cmd->device, IHS_BufferPointer(&str));
    IHS_BufferClear(&str, true);
}

static void HandleDeviceStartInputReports(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                          const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceStartInputReports *cmd = message->device_start_input_reports;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID",
                       "Message %u: StartInputReports(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }

    IHS_HIDReportHolderSetReportLength(&managed->reportHolder, cmd->length);
    IHS_SessionLog(channel->session, IHS_LogLevelInfo, "HID",
                   "Message %u: StartInputReports(id=%u length=%u)", message->request_id, cmd->device, cmd->length);
    if (IHS_HIDDeviceStartInputReports(managed->device, cmd->length) == 0) {
        // Here we assume this managed has generated one full report, and send it right away.
        // This design may require change later...
        IHS_SessionHIDSendReport(channel->session);
    }
}

static void HandleDeviceRequestFullReport(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                          const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceRequestFullReport *cmd = message->device_request_full_report;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        IHS_SessionLog(channel->session, IHS_LogLevelVerbose, "HID",
                       "Message %u: RequestFullReport(id=%u) => (no device)",
                       message->request_id, cmd->device);
        return;
    }

    if (IHS_HIDDeviceRequestFullReport(managed->device) == 0) {
        // Here we assume this device has generated one full report, and send it right away.
        // This design may require change later...
        IHS_SessionHIDSendReport(channel->session);
    }
}

static void HandleDeviceDisconnect(IHS_SessionChannel *channel, IHS_HIDManager *manager,
                                   const CHIDMessageToRemote *message) {
    CHIDMessageToRemote__DeviceDisconnect *cmd = message->device_disconnect;
    IHS_HIDManagedDevice *managed = IHS_HIDManagerFindDeviceByID(manager, cmd->device);

    if (managed == NULL) {
        IHS_SessionLog(channel->session, IHS_LogLevelDebug, "HID",
                       "Message %u: Disconnect(id=%u) => (no device)", message->request_id, cmd->device);
        return;
    }

    IHS_HIDDeviceRequestDisconnect(managed->device, cmd->disconnectmethod, cmd->data.data, cmd->data.len);
}

static void SendRequestResponse(IHS_SessionChannel *channel, CHIDMessageFromRemote__RequestResponse *response) {
    CHIDMessageFromRemote outMessage = CHIDMESSAGE_FROM_REMOTE__INIT;
    outMessage.command_case = CHIDMESSAGE_FROM_REMOTE__COMMAND_RESPONSE;
    outMessage.response = response;
    IHS_SessionChannelControlSendHIDMsg(channel, &outMessage);
}

static void SendRequestCodeResponse(IHS_SessionChannel *channel, uint32_t requestId, int result) {
    CHIDMessageFromRemote__RequestResponse response = CHIDMESSAGE_FROM_REMOTE__REQUEST_RESPONSE__INIT;
    PROTOBUF_C_SET_VALUE(response, request_id, requestId);
    PROTOBUF_C_SET_VALUE(response, result, result);
    SendRequestResponse(channel, &response);
}

static bool ShouldUseGenericRemoteIdentity(uint32_t vendorId, uint32_t productId) {
    /*
     * Native Triton path is enabled: expose the real Valve VID/PID so Steam
     * host uses the Steam Controller 2 receiver protocol. Generic identity was
     * only a diagnostic fallback for the old synthetic SDL report path.
     */
    (void) vendorId;
    (void) productId;
    return false;
#if 0
    if (vendorId != 0x28de) {
        return false;
    }
    switch (productId) {
        case 0x1302:
        case 0x1303:
        case 0x1304:
        case 0x1305:
            return true;
        default:
            return false;
    }
#endif
}

static uint32_t RemoteHIDProductId(uint32_t vendorId, uint32_t productId) {
    if (vendorId != 0x28de) {
        return productId;
    }
    if (!HIDDebugFlagEnabled("IHSPLAY_TRITON_ADVERTISE_CHILD",
                             "/tmp/ihsplay-triton-advertise-child")) {
        return productId;
    }
    switch (productId) {
        case 0x1304:
            /*
             * Diagnostic fallback: expose the connected SC2 child PID instead
             * of the receiver. Native Windows captures show Steam normally
             * initializes the 0x1304 receiver, so this is not the default.
             */
            return 0x1302;
        case 0x1305:
            return 0x1303;
        default:
            return productId;
    }
}

static void InfoFromHID(CHIDDeviceInfo *info, const IHS_HIDDeviceInfo *hid) {
    uint32_t vendorId = hid->vendor_id;
    uint32_t physicalProductId = hid->product_id;
    uint32_t productId = RemoteHIDProductId(vendorId, physicalProductId);
    bool useGenericIdentity = ShouldUseGenericRemoteIdentity(vendorId, productId);
    bool nativeValveTriton = !useGenericIdentity && vendorId == 0x28de &&
                             IsValveTritonProduct(physicalProductId);
    bool nativeSteamProvider = hid->path != NULL && strstr(hid->path, "steam://") == hid->path;
    bool forceGenericInfo = HIDDebugFlagEnabled("IHSPLAY_TRITON_GENERIC_INFO",
                                                "/tmp/ihsplay-triton-generic-info");
    chiddevice_info__init(info);
    PROTOBUF_C_P_SET_VALUE(info, location, k_EDeviceLocationLocal);
    info->path = strdup(hid->path);
    if (useGenericIdentity) {
        info->product_string = strdup("IHS Virtual Gamepad");
    } else if (nativeSteamProvider) {
        info->product_string = strdup(hid->product_string != NULL ? hid->product_string : "Steam Controller");
    } else if (nativeValveTriton && (physicalProductId == 0x1304 || physicalProductId == 0x1305)) {
        info->product_string = strdup("Steam Controller Puck");
    } else if (nativeValveTriton && (physicalProductId == 0x1302 || physicalProductId == 0x1303 ||
                                     physicalProductId == 0x1205)) {
        info->product_string = strdup("Steam Controller");
    } else {
        info->product_string = strdup(hid->product_string);
    }
    if (hid->serial_number) {
        info->serial_number = strdup(hid->serial_number);
    }
    if (!useGenericIdentity && vendorId == 0x28de) {
        info->manufacturer_string = strdup("Valve Software");
        if (info->serial_number == NULL) {
            info->serial_number = strdup("ihs-triton-remote");
        }
    }
    /*
     * For Valve Triton/Steam Controller 2 we now expose the real identity and
     * let the SDL HID backend pass through native raw reports. The generic
     * identity is kept only as a disabled diagnostic fallback.
     */
    if (!useGenericIdentity && vendorId && productId) {
        PROTOBUF_C_P_SET_VALUE(info, vendor_id, vendorId);
        PROTOBUF_C_P_SET_VALUE(info, product_id, productId);
        PROTOBUF_C_P_SET_VALUE(info, release_number, hid->product_version);
        if (nativeSteamProvider) {
            PROTOBUF_C_P_SET_VALUE(info, interface_number, hid->interface_number);
        } else if (nativeValveTriton &&
            (physicalProductId == 0x1304 || physicalProductId == 0x1305 || physicalProductId == 0x1205)) {
            PROTOBUF_C_P_SET_VALUE(info, interface_number,
                                   hid->interface_number > 0 ? hid->interface_number : 2);
        }
    }
    if (!nativeValveTriton || forceGenericInfo) {
        PROTOBUF_C_P_SET_VALUE(info, usage_page, 1);
        PROTOBUF_C_P_SET_VALUE(info, usage, 5/*For SDL_GameController*/);
        PROTOBUF_C_P_SET_VALUE(info, is_generic_gamepad, true);
    }
    PROTOBUF_C_P_SET_VALUE(info, ostype, IHS_SteamOSTypeLinux);

    // Expect 0x8043ff
    IHS_HIDDeviceCaps capsBits = IHS_HID_CAP_ABXY | IHS_HID_CAP_DPAD | IHS_HID_CAP_LSTICK | IHS_HID_CAP_RSTICK |
                                 IHS_HID_CAP_STICKBTNS | IHS_HID_CAP_SHOULDERS | IHS_HID_CAP_TRIGGERS |
                                 IHS_HID_CAP_BACK | IHS_HID_CAP_START | IHS_HID_CAP_GUIDE | IHS_HID_CAP_MISC_1 |
                                 IHS_HID_CAP_XINPUT_OR_HIDAPI | IHS_HID_CAP_UNK_3 | IHS_HID_CAP_UNK_4;
    if (!nativeValveTriton || forceGenericInfo) {
        PROTOBUF_C_P_SET_VALUE(info, caps_bits, capsBits);
    }
}

static bool IsValveTritonProduct(uint32_t productId) {
    switch (productId) {
        case 0x1302:
        case 0x1303:
        case 0x1304:
        case 0x1305:
        case 0x1205:
            return true;
        default:
            return false;
    }
}

static bool HIDDebugFlagEnabled(const char *envName, const char *path) {
    const char *env = getenv(envName);
    if (env != NULL && env[0] != '\0' && strcmp(env, "0") != 0 &&
        strcmp(env, "false") != 0 && strcmp(env, "no") != 0) {
        return true;
    }
    return access(path, F_OK) == 0;
}
