/*
 * Native Steam / Valve Triton HID provider for RemoteHID raw forwarding.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "ihslib/hid.h"

IHS_HIDProvider *IHS_HIDProviderSteamCreate(void);

void IHS_HIDProviderSteamDestroy(IHS_HIDProvider *provider);

bool IHS_HIDProviderSteamSuppressesSDLDevice(uint16_t vendorId, uint16_t productId);

size_t IHS_HIDProviderSteamConnectedCount(IHS_HIDProvider *provider);
