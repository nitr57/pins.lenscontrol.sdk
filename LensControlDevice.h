/* *******************************************************************************
 * MIT License
 *
 * Copyright (c) 2026 Nico Trost
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 * **************************************************************************** */

#ifndef LENS_CONTROL_DEVICE_H
#define LENS_CONTROL_DEVICE_H

#include "LensControlSerialPort.h"
#include "LensControlSDK.h"
#include <memory>
#include <string>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <chrono>
#include <condition_variable>

namespace LensControl
{
    /**
     * Device represents a Lens Control device with its current state.
     */
    struct Device
    {
        std::shared_ptr<SerialPort> port;
        std::string portName;
        std::string modelType;
        std::string uuid;
        std::string serial;
        int firmwareVersion = 0;

        // Status
        std::string name;
        int focalLength = 0;
        int maxAperture = 0;
        int minAperture = 0;
        int maxPosition = 0;

        // Config
        int aperture = 0;
        int position = 0;

        /* Config mutexes etc */
        std::mutex handshakeMutex;
        std::mutex statusMutex;
        std::condition_variable handshakeCV;
        std::condition_variable statusCV;
        std::atomic<bool> handshakePending{false};
        std::atomic<bool> statusPending{false};

        /* Listener thread state */
        std::atomic<bool> statusListenerRunning{false};
        std::atomic<bool> isOpen{false};
        std::thread statusListenerThread;

        /* Destructor: thread uses raw ptr so Device can never be destroyed from within
         * the thread itself. Safe to always join here. */
        ~Device() {
            statusListenerRunning = false;
            if(statusListenerThread.joinable()) {
                statusListenerThread.join();
            }
        }
    };

    /**
     * Global device registry mapping device IDs to Device objects.
     */
    extern std::map<int, std::shared_ptr<Device>> g_devices;

    /**
     * Global mutex protecting access to g_devices.
     */
    extern std::mutex g_globalMutex;

} /* namespace LensControl */

#endif /* LENS_CONTROL_DEVICE_H */
