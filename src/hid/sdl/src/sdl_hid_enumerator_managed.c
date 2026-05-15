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
#include "ihslib/hid/sdl.h"

#if IHS_HID_SDL_TARGET_ATLEAST(2, 0, 6)

#include <stddef.h>
#include <stdlib.h>
#include "sdl_hid_common.h"
#include "sdl_hid_utils.h"
#include "sdl_hid_enumerators.h"

#include "ihslib/enumeration.h"
#include "ihslib/hid.h"

static IHS_Enumeration *EnumerationAlloc(const IHS_EnumerationClass *cls, void *arg);

static size_t EnumerationCount(const IHS_Enumeration *enumeration);

static void EnumerationReset(IHS_Enumeration *enumeration);

static bool EnumerationEnded(const IHS_Enumeration *enumeration);

static void *EnumerationGet(const IHS_Enumeration *enumeration);

static void *EnumerationNext(IHS_Enumeration *enumeration);

static bool EnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info);

static int NextControllerIndex(int current, int count);

static bool IsDeviceValveTriton(int index);

static int DeviceVirtualInterfaceCount(int index);

const static IHS_HIDDeviceSDLEnumerationClass ManagedEnumerationClass = {
        .base = {
                .alloc = EnumerationAlloc,
                .free = (void (*)(IHS_Enumeration *)) free,
                .count = EnumerationCount,
                .reset = EnumerationReset,
                .ended = EnumerationEnded,
                .get = EnumerationGet,
                .next = EnumerationNext,
        },
        .getInfo = EnumerationGetInfo,
};

IHS_Enumeration *IHS_HIDDeviceSDLEnumerateManaged() {
    return IHS_EnumerationCreate((const IHS_EnumerationClass *) &ManagedEnumerationClass, NULL);
}

static IHS_Enumeration *EnumerationAlloc(const IHS_EnumerationClass *cls, void *arg) {
    (void) arg;
    GameControllerEnumeration *enumeration = calloc(1, sizeof(GameControllerEnumeration));
    enumeration->base.cls = cls;
    EnumerationReset((IHS_Enumeration *) enumeration);
    return (IHS_Enumeration *) enumeration;
}

static size_t EnumerationCount(const IHS_Enumeration *enumeration) {
    (void) enumeration;
    size_t count = 0;
    const GameControllerEnumeration *gce = (const GameControllerEnumeration *) enumeration;
    for (int i = 0, j = gce->joystickCount; i < j; i++) {
        if (SDL_IsGameController(i)) {
            count += (size_t) DeviceVirtualInterfaceCount(i);
        }
    }
    return count;
}

static void EnumerationReset(IHS_Enumeration *enumeration) {
    GameControllerEnumeration *gce = (GameControllerEnumeration *) enumeration;
    gce->joystickCount = SDL_NumJoysticks();
    gce->joystickIndex = NextControllerIndex(-1, gce->joystickCount);
    gce->virtualInterface = 0;
}

static bool EnumerationEnded(const IHS_Enumeration *enumeration) {
    const GameControllerEnumeration *gce = (const GameControllerEnumeration *) enumeration;
    return gce->joystickIndex >= gce->joystickCount;
}

static void *EnumerationGet(const IHS_Enumeration *enumeration) {
    const GameControllerEnumeration *gce = (const GameControllerEnumeration *) enumeration;
    if (gce->joystickIndex < gce->joystickCount) {
        return (void *) &gce->joystickIndex;
    }
    return NULL;
}

static void *EnumerationNext(IHS_Enumeration *enumeration) {
    GameControllerEnumeration *gce = (GameControllerEnumeration *) enumeration;
    if (gce->joystickIndex < gce->joystickCount &&
        gce->virtualInterface + 1 < DeviceVirtualInterfaceCount(gce->joystickIndex)) {
        gce->virtualInterface++;
    } else {
        gce->joystickIndex = NextControllerIndex(gce->joystickIndex, gce->joystickCount);
        gce->virtualInterface = 0;
    }
    return EnumerationGet(enumeration);
}

static bool EnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info) {
    GameControllerEnumeration *gce = (GameControllerEnumeration *) enumeration;
    int index = gce->joystickIndex;
    SDL_JoystickID instanceId = SDL_JoystickGetDeviceInstanceID(index);
    if (instanceId == -1) {
        return false;
    }
    if (IsDeviceValveTriton(index) && gce->virtualInterface < 5) {
        snprintf(gce->temp.path, sizeof(gce->temp.path), "sdl://%d/if%d",
                 instanceId, gce->virtualInterface + 2);
        snprintf(gce->temp.serial_number, sizeof(gce->temp.serial_number),
                 "ihs-triton-remote - %d", gce->virtualInterface);
        info->serial_number = gce->temp.serial_number;
        info->interface_number = gce->virtualInterface + 2;
    } else if (IsDeviceValveTriton(index)) {
        snprintf(gce->temp.path, sizeof(gce->temp.path), "sdl://%d/child", instanceId);
        gce->temp.serial_number[0] = '\0';
        strcpy(gce->temp.product_string, "Steam Controller");
        info->serial_number = gce->temp.serial_number;
        info->interface_number = IHS_SDL_STEAM_CONTROLLER_V1_INTERFACE;
    } else {
        snprintf(gce->temp.path, sizeof(gce->temp.path), "sdl://%d", instanceId);
    }
    if (!IsDeviceValveTriton(index) || gce->virtualInterface < 5) {
        const char *name = SDL_JoystickNameForIndex(index);
        if (name != NULL) {
            strncpy(gce->temp.product_string, name, 63);
            gce->temp.product_string[63] = '\0';
        } else {
            strcpy(gce->temp.product_string, "Generic Gamepad");
        }
    }
    info->vendor_id = SDL_JoystickGetDeviceVendor(index);
    info->product_id = SDL_JoystickGetDeviceProduct(index);
    info->product_version = SDL_JoystickGetDeviceProductVersion(index);
    if (IsDeviceValveTriton(index) && gce->virtualInterface >= 5) {
        /*
         * Native Steam Deck RemoteHID exposes the connected SC2-through-puck
         * child as a legacy V1 Steam Controller device, not as the Triton
         * controller PID. Host Steam then logs "Controller uses V1 HID
         * protocol" and accepts V1 state packets.
         */
        info->product_id = IHS_SDL_STEAM_CONTROLLER_V1_PRODUCT_ID;
        info->product_version = IHS_SDL_STEAM_CONTROLLER_V1_RELEASE;
    }
    info->path = gce->temp.path;
    info->product_string = gce->temp.product_string;
    return true;
}

static int NextControllerIndex(int current, int count) {
    if (current >= count) {
        return count;
    }
    int i = current + 1;
    while (!SDL_IsGameController(i) && i < count) {
        i++;
    }
    return i;
}

static bool IsDeviceValveTriton(int index) {
    uint16_t vendor = SDL_JoystickGetDeviceVendor(index);
    uint16_t product = SDL_JoystickGetDeviceProduct(index);
    if (vendor == 0 || product == 0) {
        SDL_JoystickGUID guid = SDL_JoystickGetDeviceGUID(index);
        IHS_HIDDeviceSDLGetJoystickGUIDInfo(&guid, &vendor, &product, NULL, NULL);
    }
    if (vendor != 0x28de) {
        return false;
    }
    switch (product) {
        case 0x1302:
        case 0x1303:
        case 0x1304:
        case 0x1305:
            return true;
        default:
            return false;
    }
}

static int DeviceVirtualInterfaceCount(int index) {
    return IsDeviceValveTriton(index) ? 6 : 1;
}

#endif
