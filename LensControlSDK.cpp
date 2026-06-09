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

#include "LensControlSDK.h"
#include "LensControlLogging.h"
#include "LensControlDevice.h"
#include "LensControlProtocol.h"
#include "LensControlSerialPort.h"
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <memory>
#include <string>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <cmath>
#include <cctype>
#include <mutex>
#ifdef __unix__
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <dirent.h>
#include <libudev.h>
#elif defined(_WIN32)
#include <windows.h>
#include <setupapi.h>
#include <devguid.h>
#pragma comment(lib, "setupapi.lib")
#endif

#define SDK_VERSION "1.0.2"

/* Handshake retry configuration */
#define HANDSHAKE_MAX_RETRIES 3
#define HANDSHAKE_RETRY_DELAY_MS 20
#define HANDSHAKE_TIMEOUT 800

/* Import internal implementation for use in public C API */
using namespace LensControl;

/* Helper function to send a command and wait for the response with timeout */
static bool SendAndWaitForReply(std::shared_ptr<LensControl::Device> device,
                                const char *command,
                                std::mutex &configMutex,
                                std::condition_variable &configCV,
                                std::atomic<bool> &configPending,
                                const char *timeoutMsg,
                                int timeoutMs = 200)
{
    {
        std::lock_guard<std::mutex> lock(configMutex);
        configPending = true;
    }

    if (!device->port->Write((const unsigned char *)command, strlen(command)))
    {
        LC_DEBUG("SendAndWaitForReply: Failed to send %s command", command);
        std::lock_guard<std::mutex> lock(configMutex);
        configPending = false;
        return false;
    }

    /* Wait for config to be received with specified timeout */
    {
        std::unique_lock<std::mutex> lock(configMutex);
        configCV.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                         [&configPending]() { return !configPending; });
        if (configPending)
        {
            LC_DEBUG("SendAndWaitForReply: Timeout waiting for %s (timeout=%dms)", timeoutMsg, timeoutMs);
            configPending = false;
            return false;
        }
    }

    return true;
}

/* Helper function to send a command and wait for the response with retry mechanism */
static bool SendAndWaitForReplyWithRetry(std::shared_ptr<LensControl::Device> device,
                                         const char *command,
                                         std::mutex &configMutex,
                                         std::condition_variable &configCV,
                                         std::atomic<bool> &configPending,
                                         const char *timeoutMsg,
                                         int timeoutMs = HANDSHAKE_TIMEOUT,
                                         int maxRetries = HANDSHAKE_MAX_RETRIES,
                                         int retryDelayMs = HANDSHAKE_RETRY_DELAY_MS)
{
    for (int attempt = 1; attempt <= maxRetries; ++attempt)
    {
        LC_DEBUG("SendAndWaitForReplyWithRetry: Attempt %d/%d for %s (timeout=%dms)", attempt, maxRetries, timeoutMsg, timeoutMs);

        if (SendAndWaitForReply(device, command, configMutex, configCV, configPending, timeoutMsg, timeoutMs))
        {
            LC_DEBUG("SendAndWaitForReplyWithRetry: Success on attempt %d for %s", attempt, timeoutMsg);
            return true;
        }

        if (attempt < maxRetries)
        {
            LC_DEBUG("SendAndWaitForReplyWithRetry: Failed on attempt %d, retrying after %d ms", attempt, retryDelayMs);
            std::this_thread::sleep_for(std::chrono::milliseconds(retryDelayMs));
        }
    }

    LC_DEBUG("SendAndWaitForReplyWithRetry: All %d attempts failed for %s", maxRetries, timeoutMsg);
    return false;
}

/* Structure for parallel device scanning */
struct ScanWorkerTask
{
    std::string portName;
    std::shared_ptr<LensControl::Device> device;
    bool isValid;

    ScanWorkerTask(const char *port) : portName(port), isValid(false) {}
};

/* Worker thread function for testing a single device */
static void ScanWorkerThread(ScanWorkerTask &task)
{
    auto port = std::make_shared<SerialPort>();

    /* Use minimal retry for scanning - fail fast if port is busy */
    /* This prevents hanging when other apps are also scanning */
    /* Allow up to ~6 seconds for competing SDK scans to release the port.
     * Each competing scan holds a port for up to ~1s (handshake timeout).
     * With multiple SDKs scanning simultaneously, worst case is several
     * sequential 1s holds before we get a window. Workers run in parallel
     * so this does not multiply scan duration across ports. */
    port->SetRetryParams(120, 50);  /* 120 * 50ms = 6000ms total timeout, 50ms poll interval */

    if (!port->Open(task.portName.c_str()))
    {
        LC_DEBUG("ScanWorkerThread: Failed to open port %s (skipped, may be in use by another app)", task.portName.c_str());
        return;
    }

    auto tempDevice = std::make_shared<Device>();
    tempDevice->port = port;
    tempDevice->portName = task.portName;

    // Send HS to wake up device
    SendCommand(tempDevice, ":HS#", 200);

    // Start status listener thread
    StartStatusListener(tempDevice);

    // Perform handshake with retry mechanism (use full timeout for handshake reliability)
    if(SendAndWaitForReplyWithRetry(tempDevice, ":HS#", tempDevice->handshakeMutex, tempDevice->handshakeCV,
                                    tempDevice->handshakePending, "handshake"))
    {
        if (tempDevice->modelType != "LENSCONTROL")
        {
            LC_DEBUG("ScanWorkerThread: Wrong device type '%s' on %s (expected LENSCONTROL)",
                     tempDevice->modelType.c_str(), task.portName.c_str());
            StopStatusListener(tempDevice);
            port->Close();
        }
        else
        {
            LC_DEBUG("ScanWorkerThread: Valid LensControl device found on %s", task.portName.c_str());

            /* Stop listener */
            StopStatusListener(tempDevice);

            /* Valid device found - close port, will be reopened in LCOpen */
            port->Close();

            task.device = tempDevice;
            task.isValid = true;
        }
    }
    else
    {
        LC_DEBUG("ScanWorkerThread: No response from device on %s", task.portName.c_str());
        /* Not a valid device, stop listener and close port */
        StopStatusListener(tempDevice);
        port->Close();
    }
}

/* ============================================================================
 * PUBLIC SDK API IMPLEMENTATION
 * ============================================================================ */

LCAPI LC_ERROR_TYPE LCGetSDKVersion(char *version)
{
    if (!version)
    {
        return LC_ERROR_NULL_POINTER;
    }

    strncpy(version, SDK_VERSION, LC_VERSION_LEN - 1);
    version[LC_VERSION_LEN - 1] = '\0';
    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceScan(int *number, int *ids)
{
    if (!number || !ids)
    {
        return LC_ERROR_NULL_POINTER;
    }

    std::lock_guard<std::mutex> lock(g_globalMutex);

    /* Preserve open devices: collect port names and IDs so they are not disturbed.
     * LCDeviceScan must not stop or overwrite devices that the caller has already
     * opened - doing so freezes the data visible through LCDeviceGetStatus. */
    std::map<std::string, std::pair<int, std::shared_ptr<Device>>> openDevicesByPort;
    std::set<int> openDeviceIds;
    for (auto &pair : g_devices)
    {
        auto &dev = pair.second;
        if (dev && dev->isOpen)
        {
            openDevicesByPort[dev->portName] = {pair.first, dev};
            openDeviceIds.insert(pair.first);
        }
    }

    /* Stop listener threads only on devices that are NOT currently open
     * (cleanup of stale / previously scanned but never connected entries). */
    for (auto it = g_devices.begin(); it != g_devices.end(); )
    {
        if (!it->second || !it->second->isOpen)
        {
            if (it->second)
                StopStatusListener(it->second);
            it = g_devices.erase(it);
        }
        else
        {
            ++it;
        }
    }

    int count = 0;

#ifdef __unix__
    /* Create udev context */
    struct udev *udev = udev_new();
    if (!udev)
    {
        return LC_ERROR_COMMUNICATION;
    }

    /* Create enumeration for tty devices */
    struct udev_enumerate *enumerate = udev_enumerate_new(udev);
    if (!enumerate)
    {
        udev_unref(udev);
        return LC_ERROR_COMMUNICATION;
    }

    /* Filter for tty subsystem */
    udev_enumerate_add_match_subsystem(enumerate, "tty");
    udev_enumerate_scan_devices(enumerate);

    struct udev_list_entry *devices = udev_enumerate_get_list_entry(enumerate);
    struct udev_list_entry *entry;

    /* Step 1: Collect all candidate CH340 devices */
    std::vector<std::string> candidatePorts;
    udev_list_entry_foreach(entry, devices)
    {
        const char *path = udev_list_entry_get_name(entry);
        struct udev_device *device = udev_device_new_from_syspath(udev, path);
        if (!device)
        {
            continue;
        }

        /* Get the parent USB device */
        struct udev_device *parent = udev_device_get_parent_with_subsystem_devtype(
            device, "usb", "usb_device");

        if (!parent)
        {
            udev_device_unref(device);
            continue;
        }

        /* Check VID and PID for CH340 (1a86:7523) */
        const char *vid = udev_device_get_sysattr_value(parent, "idVendor");
        const char *pid = udev_device_get_sysattr_value(parent, "idProduct");

        if (!vid || !pid)
        {
            udev_device_unref(device);
            continue;
        }

        if (strcmp(vid, "1a86") != 0 || strcmp(pid, "7523") != 0)
        {
            udev_device_unref(device);
            continue;
        }

        /* Get the device node (e.g., /dev/ttyUSB0) */
        const char *deviceNode = udev_device_get_devnode(device);
        if (deviceNode)
        {
            /* Skip ports already held by an open device */
            if (openDevicesByPort.count(deviceNode) == 0)
            {
                LC_DEBUG("Found CH340 device: %s", deviceNode);
                candidatePorts.push_back(std::string(deviceNode));
            }
            else
            {
                LC_DEBUG("Skipping already-open port: %s", deviceNode);
            }
        }

        udev_device_unref(device);
    }

    /* Step 2: Scan candidate devices in parallel */
    std::vector<ScanWorkerTask> tasks;
    std::vector<std::thread> workerThreads;

    for (const auto &port : candidatePorts)
    {
        if (count >= LC_MAX_NUM)
            break;
        tasks.emplace_back(port.c_str());
        count++;
    }

    /* Spawn worker threads for each candidate port */
    for (auto &task : tasks)
    {
        workerThreads.emplace_back(ScanWorkerThread, std::ref(task));
    }

    /* Wait for all threads to complete */
    for (auto &thread : workerThreads)
    {
        if (thread.joinable())
        {
            thread.join();
        }
    }

    /* Step 3: Collect valid devices */
    count = 0;

    /* First: re-include already-open devices so they remain visible in the
     * device list and keep their original IDs unchanged. */
    for (auto &entry : openDevicesByPort)
    {
        if (count >= LC_MAX_NUM)
            break;
        ids[count++] = entry.second.first;
    }

    /* Then: register newly discovered devices under unused IDs. */
    for (auto &task : tasks)
    {
        if (!task.isValid || count >= LC_MAX_NUM)
            continue;

        /* Find an ID not already occupied by an open device. */
        int newId = 0;
        while (openDeviceIds.count(newId) > 0 || g_devices.count(newId) > 0)
            newId++;

        g_devices[newId] = task.device;
        ids[count++] = newId;
    }

    /* Clean up udev resources */
    udev_enumerate_unref(enumerate);
    udev_unref(udev);
#elif defined(_WIN32)
    LC_DEBUG("LCDeviceScan: Enumerating serial ports on Windows");

    // Enumerate devices in the Ports class and look for USB devices with matching VID/PID
    HDEVINFO hDevInfo = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, NULL, NULL, DIGCF_PRESENT);
    if (hDevInfo == INVALID_HANDLE_VALUE)
    {
        LC_DEBUG("SetupDiGetClassDevs failed");
        *number = 0;
        return LC_SUCCESS;
    }

    /* Step 1: Collect all candidate CH340 ports */
    std::vector<std::string> candidatePorts;

    for (DWORD idx = 0; ; ++idx)
    {
        SP_DEVINFO_DATA devInfo;
        devInfo.cbSize = sizeof(devInfo);
        if (!SetupDiEnumDeviceInfo(hDevInfo, idx, &devInfo))
        {
            DWORD err = GetLastError();
            if (err == ERROR_NO_MORE_ITEMS)
                break;
            else
                continue;
        }

        // Try to get the device instance ID (contains VID/PID for USB-serial)
        char instanceId[512] = {0};
        if (!SetupDiGetDeviceInstanceIdA(hDevInfo, &devInfo, instanceId, (DWORD)sizeof(instanceId), NULL))
        {
            // ignore
        }

        // Look for VID_1A86 and PID_7523 in instance ID (case-insensitive)
        bool isTarget = false;
        if (instanceId[0])
        {
            std::string iid(instanceId);
            for (auto &c : iid) c = (char)toupper((unsigned char)c);
            if (iid.find("VID_1A86") != std::string::npos && iid.find("PID_7523") != std::string::npos)
            {
                isTarget = true;
            }
        }

        if (!isTarget)
            continue;

        // Try to extract COM port name. First try PortName from device registry, fallback to FriendlyName
        char portName[128] = {0};

        HKEY hKey = SetupDiOpenDevRegKey(hDevInfo, &devInfo, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (hKey != INVALID_HANDLE_VALUE)
        {
            DWORD type = 0;
            DWORD cb = (DWORD)sizeof(portName);
            if (RegQueryValueExA(hKey, "PortName", NULL, &type, (LPBYTE)portName, &cb) == ERROR_SUCCESS)
            {
                // portName now contains e.g. "COM3"
            }
            RegCloseKey(hKey);
        }

        if (!portName[0])
        {
            // Fallback: get friendly name and parse (e.g., "USB-SERIAL CH340 (COM3)")
            char friendly[256] = {0};
            if (SetupDiGetDeviceRegistryPropertyA(hDevInfo, &devInfo, SPDRP_FRIENDLYNAME, NULL, (PBYTE)friendly, (DWORD)sizeof(friendly), NULL))
            {
                char *p = strstr(friendly, "(COM");
                if (p)
                {
                    char *q = strchr(p, ')');
                    if (q && q > p)
                    {
                        size_t len = (size_t)(q - p - 1); // skip '(' and ')'
                        if (len < sizeof(portName))
                        {
                            // p points to "(COM3" so copy from p+1
                            strncpy(portName, p + 1, len);
                            portName[len] = '\0';
                        }
                    }
                }
            }
        }

        if (!portName[0])
            continue; // can't determine COM port

        LC_DEBUG("Found target device instance=%s port=%s", instanceId, portName);
        /* Skip ports already held by an open device */
        if (openDevicesByPort.count(std::string(portName)) == 0)
            candidatePorts.push_back(std::string(portName));
        else
            LC_DEBUG("Skipping already-open port: %s", portName);
    }

    SetupDiDestroyDeviceInfoList(hDevInfo);

    /* Step 2: Scan candidate devices in parallel */
    std::vector<ScanWorkerTask> tasks;
    std::vector<std::thread> workerThreads;

    for (const auto &port : candidatePorts)
    {
        if (count >= LC_MAX_NUM)
            break;
        tasks.emplace_back(port.c_str());
        count++;
    }

    /* Spawn worker threads for each candidate port */
    for (auto &task : tasks)
    {
        workerThreads.emplace_back(ScanWorkerThread, std::ref(task));
    }

    /* Wait for all threads to complete */
    for (auto &thread : workerThreads)
    {
        if (thread.joinable())
        {
            thread.join();
        }
    }

    /* Step 3: Collect valid devices */
    count = 0;

    /* First: re-include already-open devices so they remain visible in the
     * device list and keep their original IDs unchanged. */
    for (auto &entry : openDevicesByPort)
    {
        if (count >= LC_MAX_NUM)
            break;
        ids[count++] = entry.second.first;
    }

    /* Then: register newly discovered devices under unused IDs. */
    for (auto &task : tasks)
    {
        if (!task.isValid || count >= LC_MAX_NUM)
            continue;

        /* Find an ID not already occupied by an open device. */
        int newId = 0;
        while (openDeviceIds.count(newId) > 0 || g_devices.count(newId) > 0)
            newId++;

        g_devices[newId] = task.device;
        ids[count++] = newId;
    }
#endif

    *number = count;
    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceOpen(int id)
{
    std::lock_guard<std::mutex> lock(g_globalMutex);
    LC_DEBUG("LCDeviceOpen: Opening device id=%d", id);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        LC_ERROR("LCDeviceOpen: Device id=%d not found", id);
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;
    LC_DEBUG("LCDeviceOpen: Found device, portName=%s", device->portName.c_str());

    /* Create a new SerialPort instance if needed */
    if (!device->port)
    {
        LC_DEBUG("LCDeviceOpen: Creating new SerialPort instance");
        device->port = std::make_shared<SerialPort>();
    }

    /* Always update retry params before open - port may have been created during
     * scan with scan-phase params (60*50ms=3s). Open needs a longer budget to
     * outlast the full scan+open overlap window across all SDKs.
     * 20 * 500ms = 10 seconds total wait, polling every 50ms. */
    device->port->SetRetryParams(20, 500);

    LC_DEBUG("LCDeviceOpen: Attempting to open port %s", device->portName.c_str());
    if (!device->port->Open(device->portName.c_str()))
    {
        LC_ERROR("LCDeviceOpen: Failed to open port");
        return LC_ERROR_COMMUNICATION;
    }

    LC_DEBUG("LCDeviceOpen: Port opened successfully, performing handshake");

    // Send HS to wake up device
    SendCommand(device, ":HS#", 200);

    // Start status listener thread
    StartStatusListener(device);

    // Perform handshake with retry mechanism
    if(!SendAndWaitForReplyWithRetry(device, ":HS#", device->handshakeMutex, device->handshakeCV,
                                     device->handshakePending, "handshake"))
    {
        LC_ERROR("LCDeviceOpen: Handshake failed");
        device->port->Close();
        return LC_ERROR_COMMUNICATION;
    }

    // Fetch status
    if(!SendCommand(device, ":LS#"))
    {
        LC_ERROR("LCOpen: Failed to fetch status");
        return LC_ERROR_COMMUNICATION;
    }

    device->isOpen = true;
    LC_INFO("[OK] Device opened");
    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceClose(int id)
{
    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;

    StopStatusListener(device);

    if (device->port)
    {
        device->port->Close();
    }

    device->isOpen = false;
    LC_INFO("[OK] Device closed");
    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceGetSerial(int id, char *serial)
{
    if (!serial)
    {
        return LC_ERROR_NULL_POINTER;
    }

    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;
    strncpy(serial, device->serial.c_str(), LC_VERSION_LEN - 1);
    serial[LC_VERSION_LEN - 1] = '\0';

    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceGetConfig(int id, LC_DEVICE_CONFIG *config)
{
    if (!config)
    {
        return LC_ERROR_NULL_POINTER;
    }

    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;

    config->aperture = device->aperture;
    config->position = device->position;

    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceSetConfig(int id, LC_DEVICE_CONFIG *config)
{
    if (!config)
    {
        return LC_ERROR_NULL_POINTER;
    }

    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;

    if (config->mask & MASK_LC_APERTURE)
    {
        int aperture = std::max(device->maxAperture, config->aperture);
        if (aperture < device->maxAperture || aperture > device->minAperture)
        {
            return LC_ERROR_INVALID_PARAMETER;
        }

        // Send command
        char cmd[16];
        snprintf(cmd, sizeof(cmd), ":SA%d#", aperture);

        if (!SendCommand(device, cmd))
        {
            return LC_ERROR_COMMUNICATION;
        }

        device->aperture = aperture;
    }

    if(config->mask & MASK_LC_POSITION)
    {
        if(config->position < 0 || config->position > device->maxPosition)
        {
            return LC_ERROR_INVALID_PARAMETER;
        }

        // Send command
        char cmd[16];
        snprintf(cmd, sizeof(cmd), ":SP%d#", config->position);

        if (!SendCommand(device, cmd))
        {
            return LC_ERROR_COMMUNICATION;
        }

        device->position = config->position;
    }

    // Fetch status from device
    if (!SendCommand(device, ":LS#"))
    {
        return LC_ERROR_COMMUNICATION;
    }

    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceGetStatus(int id, LC_DEVICE_STATUS *status)
{
    if (!status)
    {
        return LC_ERROR_NULL_POINTER;
    }

    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;

    strncpy(status->name, device->name.c_str(), 64);
    status->focalLength = device->focalLength;
    status->maxAperture = device->maxAperture;
    status->minAperture = device->minAperture;
    status->maxPosition = device->maxPosition;
    status->aperture = device->aperture;
    status->position = device->position;

    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceRestart(int id)
{
    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;
    if (!device || !device->port || !device->port->IsOpen())
    {
        return LC_ERROR_INVALID_STATE;
    }

    /* Send factory reset command */
    if (!SendCommand(device, ":RD#"))
    {
        return LC_ERROR_COMMUNICATION;
    }

    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceCalibrate(int id)
{
    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;
    if (!device || !device->port || !device->port->IsOpen())
    {
        return LC_ERROR_INVALID_STATE;
    }

    /* Send calibration command */
    if (!SendCommand(device, ":CL#"))
    {
        return LC_ERROR_COMMUNICATION;
    }

    return LC_SUCCESS;
}

LCAPI LC_ERROR_TYPE LCDeviceGetVersion(int id, LC_VERSION *version)
{
    if (!version)
    {
        return LC_ERROR_NULL_POINTER;
    }

    std::lock_guard<std::mutex> lock(g_globalMutex);

    auto it = g_devices.find(id);
    if (it == g_devices.end())
    {
        return LC_ERROR_INVALID_ID;
    }

    auto device = it->second;
    version->firmware = device->firmwareVersion;

    // UUID
    strncpy(version->uuid, device->uuid.c_str(), 37);

    // Serial
    strncpy(version->serial, device->serial.c_str(), 9);

    return LC_SUCCESS;
}
