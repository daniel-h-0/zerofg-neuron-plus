// Linux queue fixture. Android builds include the NDK's real header.
#pragma once
struct AHardwareBuffer {};
int AHardwareBuffer_sendHandleToUnixSocket(AHardwareBuffer *, int);
