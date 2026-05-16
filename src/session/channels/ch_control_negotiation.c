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

#include <stdlib.h>
#include <stdio.h>

#include "ch_control.h"

#include "session/session_pri.h"

#include "protobuf/pb_utils.h"
#include "protobuf/discovery.pb-c.h"

static const int32_t IHS_DEFAULT_VIDEO_WIDTH = 3840;
static const int32_t IHS_DEFAULT_VIDEO_HEIGHT = 2160;
static const int32_t IHS_DEFAULT_MAX_BITRATE_KBPS = 60000;
static const uint32_t IHS_DEFAULT_REFRESH_NUMERATOR = 60000;
static const uint32_t IHS_DEFAULT_REFRESH_DENOMINATOR = 1000;

static void OnNegotiationInit(IHS_SessionChannel *channel, const CNegotiationInitMsg *message, uint16_t packetId);

static void OnNegotiationSetConfig(IHS_SessionChannel *channel, const CNegotiationSetConfigMsg *message,
                                   uint16_t packetId);

static void OnConnected(IHS_SessionChannel *channel);

void IHS_SessionChannelControlOnNegotiation(IHS_SessionChannel *channel, EStreamControlMessage type,
                                            IHS_Buffer *payload, const IHS_SessionPacketHeader *header) {
    switch (type) {
        case k_EStreamControlNegotiationInit: {
            CNegotiationInitMsg *message = IHS_UNPACK_BUFFER(cnegotiation_init_msg__unpack, payload);
            OnNegotiationInit(channel, message, header->packetId);
            cnegotiation_init_msg__free_unpacked(message, NULL);
            break;
        }
        case k_EStreamControlNegotiationSetConfig: {
            CNegotiationSetConfigMsg *message = IHS_UNPACK_BUFFER(cnegotiation_set_config_msg__unpack, payload);
            OnNegotiationSetConfig(channel, message, header->packetId);
            cnegotiation_set_config_msg__free_unpacked(message, NULL);
            break;
        }
        default: {
            abort();
        }
    }
}

static void OnNegotiationInit(IHS_SessionChannel *channel, const CNegotiationInitMsg *message, uint16_t packetId) {
    IHS_SessionConfig ihsConf = {
            .enableAudio = true,
            .enableHevc = false,
            .enableHdr = false,
            .maxBitrateKbps = IHS_DEFAULT_MAX_BITRATE_KBPS,
            .quality = k_EStreamQualityBeautiful,
            .audioChannels = 2,
            .videoWidth = IHS_DEFAULT_VIDEO_WIDTH,
            .videoHeight = IHS_DEFAULT_VIDEO_HEIGHT,
            .maxFramerateNumerator = IHS_DEFAULT_REFRESH_NUMERATOR,
            .maxFramerateDenominator = IHS_DEFAULT_REFRESH_DENOMINATOR,
    };

    IHS_Session *session = channel->session;
    if (session->callbacks.session && session->callbacks.session->configuring) {
        session->callbacks.session->configuring(session, &ihsConf, session->callbackContexts.session);
    }

    EStreamAudioCodec audioCodec = k_EStreamAudioCodecNone;
    EStreamVideoCodec videoCodec = k_EStreamVideoCodecNone;
    if (ihsConf.enableAudio) {
        for (int i = 0; i < message->n_supported_audio_codecs; i++) {
            EStreamAudioCodec codec = message->supported_audio_codecs[i];
            if (codec == k_EStreamAudioCodecOpus) {
                audioCodec = codec;
            }
        }
    }
    if (ihsConf.enableHevc) {
        for (int i = 0; i < message->n_supported_video_codecs; i++) {
            EStreamVideoCodec codec = message->supported_video_codecs[i];
            if (codec == k_EStreamVideoCodecHEVC) {
                videoCodec = codec;
                break;
            }
        }
    }
    if (videoCodec == IHS_StreamVideoCodecNone) {
        for (int i = 0; i < message->n_supported_video_codecs; i++) {
            EStreamVideoCodec codec = message->supported_video_codecs[i];
            if (codec == k_EStreamVideoCodecH264) {
                videoCodec = codec;
                break;
            }
        }
    }

    CNegotiatedConfig config = CNEGOTIATED_CONFIG__INIT;
    PROTOBUF_C_SET_VALUE(config, reliable_data, false);

    config.has_selected_audio_codec = audioCodec != k_EStreamAudioCodecNone;
    config.selected_audio_codec = audioCodec;

    config.has_selected_video_codec = videoCodec != k_EStreamVideoCodecNone;
    config.selected_video_codec = videoCodec;

    CStreamVideoMode availableVideoMode = CSTREAM_VIDEO_MODE__INIT;
    availableVideoMode.width = ihsConf.videoWidth;
    availableVideoMode.height = ihsConf.videoHeight;
    PROTOBUF_C_SET_VALUE(availableVideoMode, refresh_rate_numerator, ihsConf.maxFramerateNumerator);
    PROTOBUF_C_SET_VALUE(availableVideoMode, refresh_rate_denominator, ihsConf.maxFramerateDenominator);

    CStreamVideoMode *availableVideoModes[] = {&availableVideoMode};
    config.n_available_video_modes = 1;
    config.available_video_modes = availableVideoModes;

    PROTOBUF_C_SET_VALUE(config, enable_remote_hid, 0);

    CStreamingClientConfig clientConfig = CSTREAMING_CLIENT_CONFIG__INIT;

    PROTOBUF_C_SET_VALUE(clientConfig, maximum_resolution_x, ihsConf.videoWidth);
    PROTOBUF_C_SET_VALUE(clientConfig, maximum_resolution_y, ihsConf.videoHeight);
    PROTOBUF_C_SET_VALUE(clientConfig, enable_hardware_decoding, true);
    PROTOBUF_C_SET_VALUE(clientConfig, enable_performance_overlay, true);
    if (ihsConf.enableAudio) {
        PROTOBUF_C_SET_VALUE(clientConfig, audio_channels, ihsConf.audioChannels);
        PROTOBUF_C_SET_VALUE(clientConfig, enable_audio_streaming, true);
    }
    PROTOBUF_C_SET_VALUE(clientConfig, enable_video_streaming, true);
    PROTOBUF_C_SET_VALUE(clientConfig, maximum_framerate_numerator, ihsConf.maxFramerateNumerator);
    PROTOBUF_C_SET_VALUE(clientConfig, maximum_framerate_denominator, ihsConf.maxFramerateDenominator);
    PROTOBUF_C_SET_VALUE(clientConfig, quality, ihsConf.quality);
    const uint32_t negotiatedBitrate = ihsConf.maxBitrateKbps;
    const uint32_t negotiatedBurst = negotiatedBitrate * 3;
    PROTOBUF_C_SET_VALUE(clientConfig, maximum_bitrate_kbps, (int32_t) negotiatedBitrate);
    if (ihsConf.enableHevc) {
        PROTOBUF_C_SET_VALUE(clientConfig, enable_video_hevc, true);
    }
    IHS_SessionLog(session, IHS_LogLevelInfo, "Negotiation",
                   "Client caps max=%dx%d@%.02f bitrate=%d quality=%d hevc=%d hdr=%d",
                   ihsConf.videoWidth, ihsConf.videoHeight,
                   (float) ihsConf.maxFramerateNumerator / (float) ihsConf.maxFramerateDenominator,
                   ihsConf.maxBitrateKbps, ihsConf.quality, ihsConf.enableHevc, ihsConf.enableHdr);

    clientConfig.controller_overlay_hotkey = "auto";

    CStreamingClientCaps clientCaps = CSTREAMING_CLIENT_CAPS__INIT;

    clientCaps.system_info = ihsConf.enableHdr ?
                             "\"SystemInfo\"\n{\n\t\"OSType\"\t\t\"-197\"\n\t\"CPUID\"\t\t\"ARM\"\n"
                             "\t\"CPUGhz\"\t\t\"0.000000\"\n\t\"PhysicalCPUCount\"\t\"1\"\n"
                             "\t\"LogicalCPUCount\"\t\"1\"\n\t\"SystemRAM\"\t\t\"263\"\n"
                             "\t\"VideoVendorID\"\t\"0\"\n\t\"VideoDeviceID\"\t\"0\"\n"
                             "\t\"VideoRevision\"\t\"0\"\n\t\"VideoRAM\"\t\t\"0\"\n"
                             "\t\"VideoDisplayX\"\t\"3840\"\n\t\"VideoDisplayY\"\t\"2160\"\n"
                             "\t\"VideoDisplayNameID\"\t\"IHSPLAY-HDR\"\n}\n" :
                             "\"SystemInfo\"\n{\n\t\"OSType\"\t\t\"-197\"\n\t\"CPUID\"\t\t\"ARM\"\n"
                             "\t\"CPUGhz\"\t\t\"0.000000\"\n\t\"PhysicalCPUCount\"\t\"1\"\n"
                             "\t\"LogicalCPUCount\"\t\"1\"\n\t\"SystemRAM\"\t\t\"263\"\n"
                             "\t\"VideoVendorID\"\t\"0\"\n\t\"VideoDeviceID\"\t\"0\"\n"
                             "\t\"VideoRevision\"\t\"0\"\n\t\"VideoRAM\"\t\t\"0\"\n"
                             "\t\"VideoDisplayX\"\t\"3840\"\n\t\"VideoDisplayY\"\t\"2160\"\n"
                             "\t\"VideoDisplayNameID\"\t\"IHSPLAY-SDR\"\n}\n";
    PROTOBUF_C_SET_VALUE(clientCaps, system_can_suspend, true);
    PROTOBUF_C_SET_VALUE(clientCaps, maximum_decode_bitrate_kbps, (int32_t) negotiatedBitrate);
    PROTOBUF_C_SET_VALUE(clientCaps, maximum_burst_bitrate_kbps, (int32_t) negotiatedBurst);
    if (ihsConf.enableHevc) {
        PROTOBUF_C_SET_VALUE(clientCaps, supports_video_hevc, true);
    }
    PROTOBUF_C_SET_VALUE(clientCaps, form_factor, k_EStreamDeviceFormFactorTV);

    CNegotiationSetConfigMsg response = CNEGOTIATION_SET_CONFIG_MSG__INIT;
    response.config = &config;
    response.streaming_client_config = &clientConfig;
    response.streaming_client_caps = &clientCaps;

    IHS_SessionChannelControlSend(channel, k_EStreamControlNegotiationSetConfig,
                                  (const ProtobufCMessage *) &response, IHS_PACKET_ID_NEXT);
}

static void OnNegotiationSetConfig(IHS_SessionChannel *channel, const CNegotiationSetConfigMsg *message,
                                   uint16_t packetId) {
    CNegotiationCompleteMsg response = CNEGOTIATION_COMPLETE_MSG__INIT;
    IHS_SessionChannelControlSend(channel, k_EStreamControlNegotiationComplete,
                                  (const ProtobufCMessage *) &response, IHS_PACKET_ID_NEXT);
    OnConnected(channel);
}

static void OnConnected(IHS_SessionChannel *channel) {
    IHS_SessionChannelControlStartHeartbeat(channel);
    IHS_Session *session = channel->session;
    if (session->callbacks.session && session->callbacks.session->connected) {
        session->callbacks.session->connected(session, session->callbackContexts.session);
    }

}
