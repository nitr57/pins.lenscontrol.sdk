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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

void PrintMenu()
{
    printf("\n=== Lens Control Control Menu ===\n");
    printf("1. Get device status\n");
    printf("2. Get device configuration\n");
    printf("3. Set device configuration\n");
    printf("4. Open device\n");
    printf("5. Close device\n");
    printf("6. Restart device\n");
    printf("7. Factory reset device\n");
    printf("8. Calibrate device\n");
    printf("10. Refresh and display all info\n");
    printf("11. Exit\n");
    printf("> ");
}

void DisplayStatus(int deviceId)
{
    LC_DEVICE_STATUS status;
    LC_ERROR_TYPE result = LCDeviceGetStatus(deviceId, &status);
    if (result == LC_SUCCESS)
    {
        printf("\n--- Device Status ---\n");
        printf("Connected: %s\n", status.connected ? "Yes" : "No");
        printf("Name: %s\n", status.name);
        printf("Focal Length: %d mm\n", status.focalLength);
        printf("Aperture: %d (min=%d, max=%d)\n", status.aperture, status.minAperture, status.maxAperture);
        printf("Focuser Position: %d (max=%d)\n", status.position, status.maxPosition);
    }
    else
    {
        printf("[FAIL] Failed to get status (Error: %d)\n", result);
    }
}

void DisplayConfig(int deviceId)
{
    LC_DEVICE_CONFIG config_v;
    LC_ERROR_TYPE result = LCDeviceGetConfig(deviceId, &config_v);
    if (result == LC_SUCCESS)
    {
        printf("\n--- Current Configuration ---\n");
        printf("Mask: 0x%X\n", config_v.mask);
        printf("Aperture: %d\n", config_v.aperture);
        printf("Position: %d\n", config_v.position);
    }
    else
    {
        printf("[FAIL] Failed to get config (Error: %d)\n", result);
    }
}

void SetConfigInteractive(int deviceId)
{
    LC_DEVICE_CONFIG curCfg;
    if (LCDeviceGetConfig(deviceId, &curCfg) != LC_SUCCESS)
    {
        printf("[FAIL] Could not read current configuration\n");
        return;
    }

    LC_DEVICE_CONFIG updates = {};
    unsigned int mask = 0;
    char input[128];

    printf("\nSet new configuration values (leave empty to keep current)\n");

    printf("Aperture (current: %d): ", curCfg.aperture);
    fflush(stdout);
    if (fgets(input, sizeof(input), stdin) && input[0] != '\n')
    {
        updates.aperture = atoi(input);
        mask |= MASK_LC_APERTURE;
    }

    printf("Position (current: %d): ", curCfg.position);
    fflush(stdout);
    if (fgets(input, sizeof(input), stdin) && input[0] != '\n')
    {
        updates.position = atoi(input);
        mask |= MASK_LC_POSITION;
    }

    /* Only aperture and position are configurable in the LensControl SDK */

    if (mask == 0)
    {
        printf("No changes provided; nothing to set.\n");
        return;
    }

    updates.mask = mask;
    LC_ERROR_TYPE r = LCDeviceSetConfig(deviceId, &updates);
    if (r == LC_SUCCESS)
    {
        printf("Configuration updated successfully.\n");
    }
    else
    {
        printf("Failed to set configuration (Error: %d)\n", r);
    }
}

void DisplayAllInfo(int deviceId)
{
    LC_VERSION version;
    LC_ERROR_TYPE result = LCDeviceGetVersion(deviceId, &version);
    if (result == LC_SUCCESS)
    {
        printf("\n=== Device Information ===\n");
        printf("Firmware: %u\n", version.firmware);
        printf("UUID: %s\n", version.uuid);
        printf("DeviceID: %s\n", version.serial);
    }
    else
    {
        printf("[FAIL] Failed to get version (Error: %d)\n", result);
        return;
    }

    DisplayStatus(deviceId);
    DisplayConfig(deviceId);
}

int main(int argc, char *argv[])
{
    printf("=== Lens Control Interactive Control ===\n\n");

    /* Get SDK version */
    char sdkVersion[32];
    LC_ERROR_TYPE result = LCGetSDKVersion(sdkVersion);
    if (result == LC_SUCCESS)
    {
        printf("SDK Version: %s\n\n", sdkVersion);
    }

    /* Scan for devices */
    printf("Scanning for Lens Control devices...\n");
    int deviceCount = 32;
    int deviceIds[32] = {0};

    result = LCDeviceScan(&deviceCount, deviceIds);
    if (result != LC_SUCCESS)
    {
        printf("[FAIL] Scan failed (Error: %d)\n", result);
        return 1;
    }

    printf("[OK] Found %d device(s)\n\n", deviceCount);

    if (deviceCount == 0)
    {
        printf("No Lens Control devices found. Please connect a device.\n");
        return 0;
    }

    /* List found devices */
    printf("Available devices:\n");
    for (int i = 0; i < deviceCount; i++)
    {
        printf("  [%d] Device ID: %d\n", i, deviceIds[i]);
    }
    printf("\n");

    /* Select device */
    int deviceId = deviceIds[0];
    if (deviceCount > 1)
    {
        printf("Enter device index to use (0-%d) [default: 0]: ", deviceCount - 1);
        char input[10];
        if (fgets(input, sizeof(input), stdin) != NULL)
        {
            int idx = atoi(input);
            if (idx >= 0 && idx < deviceCount)
            {
                deviceId = deviceIds[idx];
            }
        }
    }

    printf("Using device: %d\n\n", deviceId);

    /* Start with device closed; user may open via menu option 4 */
    bool deviceOpened = false;
    printf("Device is currently closed. Use menu option 4 to open it.\n\n");

    /* Interactive menu */
    char input[256];
    bool running = true;

    while (running)
    {
        PrintMenu();
        fflush(stdout);

        if (fgets(input, sizeof(input), stdin) == NULL)
        {
            break;
        }

        int choice = atoi(input);

        switch (choice)
        {
        case 1:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                DisplayStatus(deviceId);
            }
            break;

        case 2:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                DisplayConfig(deviceId);
            }
            break;

        case 3:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                SetConfigInteractive(deviceId);
            }
            break;

        case 4:
            if (deviceOpened)
            {
                printf("Device already open.\n");
            }
            else
            {
                printf("Opening device...\n");
                result = LCDeviceOpen(deviceId);
                if (result == LC_SUCCESS)
                {
                    deviceOpened = true;
                    printf("[OK] Device opened\n");
                }
                else
                {
                    printf("[FAIL] Failed to open device (Error: %d)\n", result);
                }
            }
            break;

        case 5:
            if (!deviceOpened)
            {
                printf("Device already closed.\n");
            }
            else
            {
                printf("Closing device...\n");
                result = LCDeviceClose(deviceId);
                if (result == LC_SUCCESS)
                {
                    deviceOpened = false;
                    printf("[OK] Device closed\n");
                }
                else
                {
                    printf("[FAIL] Failed to close device (Error: %d)\n", result);
                }
            }
            break;

        case 6:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                printf("Restarting device...\n");
                result = LCDeviceRestart(deviceId);
                if (result == LC_SUCCESS)
                {
                    printf("[OK] Restart command sent\n");
                }
                else
                {
                    printf("[FAIL] Failed to restart device (Error: %d)\n", result);
                }
            }
            break;

        case 8:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                printf("Calibrating device...\n");
                result = LCDeviceCalibrate(deviceId);
                if (result == LC_SUCCESS)
                {
                    printf("[OK] Calibration command sent\n");
                }
                else
                {
                    printf("[FAIL] Failed to send calibration (Error: %d)\n", result);
                }
            }
            break;

        case 7:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                printf("Factory reset will restore device to defaults. Are you sure? (y/N): ");
                fflush(stdout);
                char conf[8];
                if (fgets(conf, sizeof(conf), stdin) && (conf[0] == 'y' || conf[0] == 'Y'))
                {
                    printf("Performing factory reset...\n");
                    result = LCDeviceRestart(deviceId);
                    if (result == LC_SUCCESS)
                    {
                        printf("[OK] Factory reset command sent\n");
                    }
                    else
                    {
                        printf("[FAIL] Failed to factory reset device (Error: %d)\n", result);
                    }
                }
                else
                {
                    printf("Factory reset cancelled.\n");
                }
            }
            break;

        case 10:
            if (!deviceOpened)
            {
                printf("Device not opened. Use option 4 to open it first.\n");
            }
            else
            {
                DisplayAllInfo(deviceId);
            }
            break;

        case 11:
            running = false;
            break;

        default:
            printf("[FAIL] Unknown command\n");
            break;
        }
    }

    /* Close device if still open */
    if (deviceOpened)
    {
        printf("\nClosing device...\n");
        result = LCDeviceClose(deviceId);
        if (result == LC_SUCCESS)
        {
            printf("[OK] Device closed\n");
        }
        else
        {
            printf("[FAIL] Failed to close device (Error: %d)\n", result);
        }
    } else {
        printf("\nDevice was already closed.\n");
    }

    printf("\n=== Test Complete ===\n");
    return 0;
}
