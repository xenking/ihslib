#include <assert.h>

#include "session/window.h"
#include "ihs_buffer_ext.h"

static void init_packet(IHS_SessionPacket *packet, IHS_SessionPacketType type, uint16_t packetId, int16_t fragmentId) {
    packet->header.type = type;
    packet->header.packetId = packetId;
    packet->header.fragmentId = fragmentId;
    packet->header.sendTimestamp = packetId;
    IHS_BufferInit(&packet->body, 16, 16);
    IHS_BufferAppendUInt8(&packet->body, (uint8_t) packetId);
}

static void test_reset_clears_stuck_fragments() {
    IHS_SessionPacketsWindow *window = IHS_SessionPacketsWindowCreate(8);
    IHS_SessionFrame frame;
    IHS_BufferInit(&frame.body, 16, 16);

    IHS_SessionPacket frag;
    init_packet(&frag, IHS_SessionPacketTypeUnreliableFrag, 10, 0);
    assert(IHS_SessionPacketsWindowAdd(window, &frag));
    assert(IHS_SessionPacketsWindowSize(window) == 1);
    assert(!IHS_SessionPacketsWindowPoll(window, &frame));

    IHS_SessionPacketsWindowReset(window);
    assert(IHS_SessionPacketsWindowSize(window) == 0);
    assert(IHS_SessionPacketsWindowAvailable(window) == 8);

    IHS_SessionPacket head;
    init_packet(&head, IHS_SessionPacketTypeUnreliable, 100, 0);
    assert(IHS_SessionPacketsWindowAdd(window, &head));
    assert(IHS_SessionPacketsWindowPoll(window, &frame));
    assert(frame.header.packetId == 100);
    assert(frame.body.size == 1);

    IHS_SessionPacketsWindowReleaseFrame(&frame);
    IHS_BufferClear(&frame.body, true);
    IHS_SessionPacketsWindowDestroy(window);
}

int main() {
    test_reset_clears_stuck_fragments();
    return 0;
}
