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

#include "LensControlProtocol.h"
#include "LensControlLogging.h"
#include <cstring>
#include <cstdio>
#include <memory>
#include <thread>

namespace LensControl
{
    bool SendCommand(std::shared_ptr<Device> device, const char *command, int timeoutMs)
    {
        if (!device)
        {
            return LC_ERROR_NULL_POINTER;
        }

        if (!device->port || !device->port->IsOpen())
        {
            LC_DEBUG("SendCommand: device=%p, port=%p, isOpen=%d",
                     device.get(), device ? device->port.get() : nullptr,
                     device && device->port ? device->port->IsOpen() : 0);
            return false;
        }

        LC_DEBUG("SendCommand: Writing '%s'", command);
        if (!device->port->Write((const unsigned char *)command, strlen(command)))
        {
            LC_DEBUG("SendCommand: Write failed");
            return LC_ERROR_COMMUNICATION;
        }

        return true;
    }

    /* Message parsing helper functions */
    static void ParseHandshakeMessage(Device* device, const char *buffer)
    {
        char model[33];
        char uuid[41];
        char serial[33];
        int firmware;
        if (sscanf(buffer, "PINS:%32[^:]:%40[^:]:%32[^:]:%d#",
                   model, uuid, serial, &firmware) == 4)
        {
            // Store in device
            device->modelType = model;
            device->uuid = uuid;
            device->serial = serial;
            device->firmwareVersion = firmware;
            device->handshakePending = false;
        }

        device->handshakeCV.notify_one();
    }

    static void ParseLensStatusMessage(Device* device, const char *buffer)
    {
        char name[64];
        sscanf(buffer, "LS:%63[^:]:%d:%d:%d:%d:%d:%d#",
               name,
               &device->focalLength,
               &device->maxAperture,
               &device->minAperture,
               &device->aperture,
               &device->maxPosition,
               &device->position);
        device->name = name;
        device->statusCV.notify_one();
    }

    static void ParseErrorMessage(Device* device, const char *buffer)
    {
        (void)device;
        (void)buffer;
    }

    /* Background listener thread function for status messages */
    static void StatusListenerThreadFunc(Device* device)
    {
        char buffer[256];

        while(device->statusListenerRunning)
        {
            if (!device || !device->port)
            {
                LC_DEBUG("StatusListener: Port unavailable, exiting");
                device->statusListenerRunning = false;
                return;
            }

            if (!device->port->IsOpen())
            {
                LC_DEBUG("StatusListener: Port not open, exiting");
                device->statusListenerRunning = false;
                return;
            }

            if (device->port->Read((unsigned char *)buffer, 256, '#', 5000))
            {
                /* Parse different message types based on prefix */
                if (strstr(buffer, "PINS:") == buffer)
                {
                    /* Handshake message */
                    ParseHandshakeMessage(device, buffer);
                }
                else if (strstr(buffer, "LS:") == buffer)
                {
                    /* Lens status */
                    ParseLensStatusMessage(device, buffer);
                }
                else if (strstr(buffer, "LD#") == buffer)
                {
                    /* Fetch status */
                    device->port->Write((unsigned char*)(":LS#"), 4);
                }
                else if (strstr(buffer, "ERROR:") == buffer)
                {
                    /* Error message */
                    ParseErrorMessage(device, buffer);
                }
            }
        }

        LC_DEBUG("StatusListener: exiting");
    }

    void StartStatusListener(std::shared_ptr<Device> device)
    {
        if (!device)
        {
            return;
        }

        /* Stop any existing listener by setting the flag */
        device->statusListenerRunning = false;

        /* Wait for old thread to exit if it's still running */
        if(device->statusListenerThread.joinable()) {
            device->statusListenerThread.join();
        }

        /* Start new listener thread */
        device->statusListenerRunning = true;
        device->statusListenerThread = std::thread(StatusListenerThreadFunc, device.get());
        LC_DEBUG("StartStatusListener: Listener thread started");
    }

    void StopStatusListener(std::shared_ptr<Device> device)
    {
        if (!device)
        {
            return;
        }

        /* Signal listener thread to stop */
        device->statusListenerRunning = false;
        LC_DEBUG("StopStatusListener: Listener stop requested");

        /* Wait for the listener thread to actually exit */
        if(device->statusListenerThread.joinable()) {
            device->statusListenerThread.join();
            LC_DEBUG("StopStatusListener: Listener thread joined");
        }
    }
} /* namespace LensControl */
