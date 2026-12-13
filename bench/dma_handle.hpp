#pragma once
#include <android/hardware_buffer.h>
#include <cstring>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

// Receive our own AHB handle over a private socket pair. Gralloc may
// include extra metadata fds. Accept only one matching data allocation.
// This is a device-specific diagnostic, not a portable gralloc ABI.
inline int allocationFd(AHardwareBuffer* buffer,off_t minimum,off_t maximum) {
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets))
        throw std::runtime_error("socketpair");
    int rc = AHardwareBuffer_sendHandleToUnixSocket(buffer, sockets[0]);
    alignas(cmsghdr) char control[CMSG_SPACE(32*sizeof(int))]{};
    char payload[4096];
    iovec iov{payload, sizeof(payload)};
    msghdr message{};
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    auto n = rc ? -1 : recvmsg(sockets[1], &message, MSG_CMSG_CLOEXEC | MSG_DONTWAIT);
    ::close(sockets[0]);
    ::close(sockets[1]);
    if (n <= 0) throw std::runtime_error("AHB handle transfer failed");
    int match = -1, count = 0;
    for (auto* c = CMSG_FIRSTHDR(&message); c; c = CMSG_NXTHDR(&message, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) continue;
        for (size_t offset = 0; offset+sizeof(int) <= c->cmsg_len-CMSG_LEN(0); offset += sizeof(int)) {
            int fd;
            memcpy(&fd, CMSG_DATA(c)+offset, sizeof(fd));
            struct stat st{};
            if (fstat(fd, &st) == 0 && st.st_size >= minimum && st.st_size <= maximum && ++count == 1)
                match = fd;
            else
                ::close(fd);
        }
    }
    if (count != 1 || (message.msg_flags & (MSG_CTRUNC | MSG_TRUNC))) {
        if (match >= 0) ::close(match);
        throw std::runtime_error("no unique AHB data allocation");
    }
    return match;
}
