#pragma once

#include <stdint.h>

#define STEAM_HID_VENDOR_VALVE 0x28de
#define STEAM_HID_PID_TRITON_PROTEUS 0x1302
#define STEAM_HID_PID_TRITON_NEREID 0x1303
#define STEAM_HID_PID_TRITON_PROTEUS_DONGLE 0x1304
#define STEAM_HID_PID_TRITON_NEREID_DONGLE 0x1305

#define STEAM_HID_FEATURE_REPORT_PRIMARY 0x01
#define STEAM_HID_FEATURE_REPORT_SECONDARY 0x02
#define STEAM_TRITON_INPUT_CONTROLLER_STATE 0x42
#define STEAM_TRITON_INPUT_BATTERY_STATUS 0x43
#define STEAM_TRITON_INPUT_CONTROLLER_STATE_BLE 0x45
#define STEAM_TRITON_INPUT_WIRELESS_STATUS_X 0x46
#define STEAM_TRITON_INPUT_WIRELESS_STATUS 0x79

static inline int SteamTritonProduct(uint16_t productId) {
    switch (productId) {
        case STEAM_HID_PID_TRITON_PROTEUS:
        case STEAM_HID_PID_TRITON_NEREID:
        case STEAM_HID_PID_TRITON_PROTEUS_DONGLE:
        case STEAM_HID_PID_TRITON_NEREID_DONGLE:
            return 1;
        default:
            return 0;
    }
}

static inline int SteamTritonInputReportFirst(uint8_t first) {
    switch (first) {
        case STEAM_TRITON_INPUT_CONTROLLER_STATE:
        case STEAM_TRITON_INPUT_BATTERY_STATUS:
        case STEAM_TRITON_INPUT_CONTROLLER_STATE_BLE:
        case STEAM_TRITON_INPUT_WIRELESS_STATUS_X:
        case STEAM_TRITON_INPUT_WIRELESS_STATUS:
            return 1;
        default:
            return 0;
    }
}
