#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

long syscall(long number, ...);

enum { close_on_receive = 0x40000000 };

union control_space {
    char buffer[CMSG_SPACE(sizeof(int))];
    struct cmsghdr align;
};

long isolate_call(long number, long first, long second, long third)
{
    return syscall(number, first, second, third, 0L, 0L, 0L);
}

bool isolate_channel_send(int channel, int code, int descriptor)
{
    unsigned char byte = (unsigned char)code;
    struct iovec part = {.iov_base = &byte, .iov_len = 1};
    union control_space control;
    struct msghdr message = {.msg_iov = &part, .msg_iovlen = 1};
    memset(&control, 0, sizeof control);
    if (descriptor >= 0) {
        message.msg_control = control.buffer;
        message.msg_controllen = sizeof control.buffer;
        struct cmsghdr *header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(header), &descriptor, sizeof descriptor);
    }
    return sendmsg(channel, &message, 0) == 1;
}

static bool wait_readable(int channel, long time_limit_ms)
{
    struct pollfd ready = {channel, POLLIN, 0};
    int found = 0;
    do {
        found = poll(&ready, 1, (int)time_limit_ms);
    } while (found < 0 && errno == EINTR);
    if (found == 0) {
        errno = ETIMEDOUT;
    }
    return found == 1;
}

static int passed_descriptor(struct msghdr *message)
{
    int descriptor = -1;
    struct cmsghdr *header = CMSG_FIRSTHDR(message);
    if (header != NULL && header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS) {
        memcpy(&descriptor, CMSG_DATA(header), sizeof descriptor);
    }
    return descriptor;
}

bool isolate_channel_receive(int channel, long time_limit_ms, struct isolate_message *message)
{
    unsigned char byte = 0;
    struct iovec part = {.iov_base = &byte, .iov_len = 1};
    union control_space control;
    struct msghdr header = {.msg_iov = &part, .msg_iovlen = 1, .msg_control = control.buffer, .msg_controllen = sizeof control.buffer};
    *message = (struct isolate_message){0, -1, false};
    if (!wait_readable(channel, time_limit_ms)) {
        return false;
    }
    ssize_t count = recvmsg(channel, &header, close_on_receive);
    if (count < 0) {
        return false;
    }
    message->ended = count == 0;
    message->code = byte;
    message->descriptor = passed_descriptor(&header);
    return true;
}
