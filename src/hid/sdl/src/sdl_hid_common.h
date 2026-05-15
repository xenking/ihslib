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

#pragma once

#include "ihslib/hid/sdl.h"

#include <stdint.h>
#include <stdbool.h>

#include <SDL2/SDL.h>
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
#include <SDL2/SDL_hidapi.h>
#endif

#include "hid/device.h"

#include "sdl_hid_report.h"
#include "hid/report.h"

#define IHS_SDL_TRITON_CHILD_INTERFACE_NUMBER 7
#define IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID 0x1205
#define IHS_SDL_STEAM_CONTROLLER_V1_RELEASE 0x0300
#define IHS_SDL_STEAM_CONTROLLER_V1_INTERFACE 2

typedef struct IHS_HIDDeviceSDL {
    IHS_HIDDevice base;
    /**
     * If true, the controller will be closed when the device is closed
     */
    bool controllerManaged;
    SDL_JoystickID instanceId;
    SDL_GameController *controller;
    int playerIndex;
    bool inputReportsStarted;
    size_t remoteReportLength;
#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
    SDL_hid_device *rawHid;
    bool tritonNativeMode;
    uint16_t tritonProductId;
    int tritonInterfaceNumber;
    uint32_t tritonV1PacketNum;
    bool rawReadFailedLogged;
    bool rawOpenFailedLogged;
    uint32_t nativeReportLogCount;
    uint32_t nativeReportDropCount;
    uint32_t readReportLogCount;
    uint32_t rawIoLogCount;
    uint32_t lastNativeReportTick;
    uint8_t currentRawReport[128];
    uint8_t previousRawReport[128];
    size_t currentRawReportLen;
    size_t previousRawReportLen;
    uint8_t tritonFeatureCache[3][256];
    size_t tritonFeatureCacheLen[3];
    uint8_t tritonLastFeatureRequest[3][64];
    size_t tritonLastFeatureRequestLen[3];
    uint8_t tritonPrimaryFeatureCommand;
    uint32_t tritonPrimaryFeatureGetAttempts;
#endif
#if !IHS_HID_SDL_TARGET_ATLEAST(2, 0, 9)
    SDL_Haptic *haptic;
    int hapticEffectId;
#endif
    struct {
        IHS_HIDStateSDL current;
        IHS_HIDStateSDL previous;
    } states;
} IHS_HIDDeviceSDL;

IHS_HIDDevice *IHS_HIDDeviceSDLCreate(IHS_HIDProvider *provider, SDL_GameController *controller, bool managed,
                                      int tritonInterfaceNumber);

bool IHS_HIDDeviceIsSDL(const IHS_HIDDevice *device);

int IHS_HIDDeviceSDLWrite(IHS_HIDDevice *device, const uint8_t *data, size_t dataLen);

int IHS_HIDDeviceSDLGetFeatureReport(IHS_HIDDevice *device, const uint8_t *reportNumber, size_t reportNumberLen,
                                     IHS_Buffer *dest, size_t length);

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 18)
bool IHS_HIDDeviceSDLIsNativeTriton(const IHS_HIDDeviceSDL *device);

bool IHS_HIDDeviceSDLIsNativeTritonPrimaryInterface(const IHS_HIDDeviceSDL *device);

bool IHS_HIDDeviceSDLIsNativeTritonChildInterface(const IHS_HIDDeviceSDL *device);

bool IHS_HIDDeviceSDLQueueNativeReport(IHS_HIDDeviceSDL *device);

bool IHS_HIDDeviceSDLQueueNativeButtonReport(IHS_HIDDeviceSDL *device, uint8_t button, bool pressed);

bool IHS_HIDDeviceSDLQueueNativeAxisReport(IHS_HIDDeviceSDL *device, uint8_t axis, int16_t value);
#endif

IHS_HIDManagedDevice *IHS_HIDManagerDeviceByJoystickID(IHS_HIDManager *manager, SDL_JoystickID joystickId);
