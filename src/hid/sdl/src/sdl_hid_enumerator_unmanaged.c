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
#include <stddef.h>
#include <stdlib.h>

#include "sdl_hid_common.h"
#include "sdl_hid_utils.h"
#include "sdl_hid_enumerators.h"

#include "ihslib/enumeration.h"
#include "ihslib/hid.h"
#include "ihslib/hid/sdl.h"

typedef struct UnmanagedEnumerationAllocArg {
    const IHS_HIDProviderSDLDeviceList *list;
    void *listContext;
} UnmanagedEnumerationAllocArg;

typedef struct UnmanagedEnumeration {
    GameControllerEnumeration base;
    const IHS_HIDProviderSDLDeviceList *list;
    void *listContext;
} UnmanagedEnumeration;

static IHS_Enumeration *EnumerationAlloc(const IHS_EnumerationClass *cls, void *arg);

static size_t EnumerationCount(const IHS_Enumeration *enumeration);

static void EnumerationReset(IHS_Enumeration *enumeration);

static bool EnumerationEnded(const IHS_Enumeration *enumeration);

static void *EnumerationGet(const IHS_Enumeration *enumeration);

static void *EnumerationNext(IHS_Enumeration *enumeration);

static bool EnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info);

static bool IsControllerValveTriton(SDL_GameController *controller);

static int ControllerVirtualInterfaceCount(SDL_GameController *controller);

const static IHS_HIDDeviceSDLEnumerationClass UnmanagedEnumerationClass = {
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

IHS_Enumeration *IHS_HIDDeviceSDLEnumerateUnmanaged(const IHS_HIDProviderSDLDeviceList *list, void *listContext) {
    assert(list != NULL);
    assert(list->count != NULL);
    assert(list->index != NULL);
    assert(list->instanceId != NULL);
    assert(list->controller != NULL);
    UnmanagedEnumerationAllocArg arg = {.list = list, .listContext =listContext};
    return IHS_EnumerationCreate((const IHS_EnumerationClass *) &UnmanagedEnumerationClass, &arg);
}

static IHS_Enumeration *EnumerationAlloc(const IHS_EnumerationClass *cls, void *arg) {
    UnmanagedEnumeration *enumeration = calloc(1, sizeof(UnmanagedEnumeration));
    enumeration->base.base.cls = cls;
    UnmanagedEnumerationAllocArg *ua = arg;
    enumeration->list = ua->list;
    enumeration->listContext = ua->listContext;
    EnumerationReset((IHS_Enumeration *) enumeration);
    return (IHS_Enumeration *) enumeration;
}

static size_t EnumerationCount(const IHS_Enumeration *enumeration) {
    const UnmanagedEnumeration *ue = (const UnmanagedEnumeration *) enumeration;
    const GameControllerEnumeration *gce = (const GameControllerEnumeration *) enumeration;
    size_t count = 0;
    for (int i = 0; i < gce->joystickCount; ++i) {
        count += (size_t) ControllerVirtualInterfaceCount(ue->list->controller(i, ue->listContext));
    }
    return count;
}

static void EnumerationReset(IHS_Enumeration *enumeration) {
    GameControllerEnumeration *gce = (GameControllerEnumeration *) enumeration;
    UnmanagedEnumeration *ue = (UnmanagedEnumeration *) enumeration;
    gce->joystickIndex = 0;
    gce->joystickCount = ue->list->count(ue->listContext);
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
    UnmanagedEnumeration *ue = (UnmanagedEnumeration *) enumeration;
    if (gce->joystickIndex < gce->joystickCount &&
        gce->virtualInterface + 1 <
        ControllerVirtualInterfaceCount(ue->list->controller(gce->joystickIndex, ue->listContext))) {
        gce->virtualInterface++;
    } else {
        gce->joystickIndex++;
        gce->virtualInterface = 0;
    }
    return EnumerationGet(enumeration);
}

static bool EnumerationGetInfo(IHS_Enumeration *enumeration, IHS_HIDDeviceInfo *info) {
    UnmanagedEnumeration *ue = (UnmanagedEnumeration *) enumeration;
    GameControllerEnumeration *gce = (GameControllerEnumeration *) enumeration;
    SDL_GameController *controller = ue->list->controller(gce->joystickIndex, ue->listContext);
    if (controller == NULL) {
        return false;
    }
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(controller);
    SDL_JoystickID instanceId = SDL_JoystickInstanceID(joystick);
    if (IsControllerValveTriton(controller) && gce->virtualInterface < 5) {
        snprintf(gce->temp.path, sizeof(gce->temp.path), "sdl://%d/if%d",
                 instanceId, gce->virtualInterface + 2);
        snprintf(gce->temp.serial_number, sizeof(gce->temp.serial_number),
                 "ihs-triton-remote - %d", gce->virtualInterface);
        info->serial_number = gce->temp.serial_number;
        info->interface_number = gce->virtualInterface + 2;
    } else if (IsControllerValveTriton(controller)) {
        snprintf(gce->temp.path, sizeof(gce->temp.path), "sdl://%d/child", instanceId);
        gce->temp.serial_number[0] = '\0';
        strcpy(gce->temp.product_string, "Steam Controller");
        info->serial_number = gce->temp.serial_number;
        info->interface_number = IHS_SDL_STEAM_CONTROLLER_V1_INTERFACE;
    } else {
        snprintf(gce->temp.path, sizeof(gce->temp.path), "sdl://%d", instanceId);
    }
    if (!IsControllerValveTriton(controller) || gce->virtualInterface < 5) {
        const char *name = SDL_JoystickName(joystick);
        if (name != NULL) {
            strncpy(gce->temp.product_string, name, 63);
            gce->temp.product_string[63] = '\0';
        } else {
            strcpy(gce->temp.product_string, "Generic Gamepad");
        }
    }
    SDL_JoystickGUID guid = SDL_JoystickGetGUID(joystick);
    if (!IHS_HIDDeviceSDLGetJoystickGUIDInfo(&guid, &info->vendor_id, &info->product_id, &info->product_version,
                                             NULL)) {
        info->vendor_id = 0;
        info->product_id = 0;
        info->product_version = 0;
    }
    if (IsControllerValveTriton(controller) && gce->virtualInterface >= 5) {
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

static bool IsControllerValveTriton(SDL_GameController *controller) {
    if (controller == NULL) {
        return false;
    }
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(controller);
    Uint16 vendor = SDL_JoystickGetVendor(joystick);
    Uint16 product = SDL_JoystickGetProduct(joystick);
    if (vendor == 0 || product == 0) {
        SDL_JoystickGUID guid = SDL_JoystickGetGUID(joystick);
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

static int ControllerVirtualInterfaceCount(SDL_GameController *controller) {
    return IsControllerValveTriton(controller) ? 6 : 1;
}
