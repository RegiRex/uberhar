// Copyright 2024 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the license.txt file included.

#include "socket_manager.h"

namespace Network {
std::atomic<u32> SocketManager::count = 0;

void SocketManager::EnableSockets() {
    if (count++ == 0) {
    }
}

void SocketManager::DisableSockets() {
    if (--count == 0) {
    }
}
} // namespace Network