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

#ifndef LENS_CONTROL_SDK_H
#define LENS_CONTROL_SDK_H

#ifdef __cplusplus
extern "C"
{
#endif

#ifdef _WINDOWS
#define LCAPI __declspec(dllexport)
#else
#define LCAPI
#endif

#define LC_MAX_NUM 32               /* Maximum device numbers supported by this SDK */
#define LC_NAME_LEN 64              /* Buffer length for name strings */
#define LC_VERSION_LEN 32           /* Buffer length for version strings */
#define LC_UUID_LEN 37              /* Buffer length for UUID */

    typedef enum _LC_ERROR_TYPE
    {
        LC_SUCCESS = 0,             /* Success */
        LC_ERROR_INVALID_ID,        /* Device ID is invalid */
        LC_ERROR_INVALID_PARAMETER, /* One or more parameters are invalid */
        LC_ERROR_INVALID_STATE,     /* Device is not in correct state for specific API call */
        LC_ERROR_COMMUNICATION,     /* Data communication error such as device has been removed from USB port */
        LC_ERROR_NULL_POINTER,      /* Caller passes null-pointer parameter which is not expected */
    } LC_ERROR_TYPE;

/*
 * Used by LCDeviceSetConfig() to indicate which field wants to be set
 */
#define MASK_LC_APERTURE 0x1
#define MASK_LC_POSITION 0x2
#define MASK_LC_ALL      0x3

    typedef struct _LC_VERSION
    {
        unsigned int firmware;          /* Device firmware version */
        char uuid[LC_UUID_LEN];         /* Unique identifier */
        char serial[LC_VERSION_LEN];    /* Device ID */
    } LC_VERSION;

    typedef struct _LC_DEVICE_CONFIG
    {
        unsigned int mask;              /* Used by LCDeviceSetConfig() to indicate which field wants to be set */
        int aperture;                   /* Aperture */
        int position;                   /* Position */
    } LC_DEVICE_CONFIG;

    typedef struct _LC_DEVICE_STATUS
    {
        int connected;              /* Connection state (0 = no lens connected) */
        char name[LC_NAME_LEN];     /* Name of the lens */
        int focalLength;            /* Current focal length */
        int maxAperture;            /* Maximum aperture */
        int minAperture;            /* Minimum aperture */
        int aperture;               /* Current aperture */
        int maxPosition;            /* Maximum focuser position */
        int position;               /* Current position */
    } LC_DEVICE_STATUS;

    /* Device scanning and management */
    LCAPI LC_ERROR_TYPE LCDeviceScan(int *number, int *ids);
    LCAPI LC_ERROR_TYPE LCDeviceOpen(int id);
    LCAPI LC_ERROR_TYPE LCDeviceClose(int id);
    LCAPI LC_ERROR_TYPE LCDeviceGetSerial(int id, char *serial);

    /* Configuration */
    LCAPI LC_ERROR_TYPE LCDeviceGetConfig(int id, LC_DEVICE_CONFIG *config);
    LCAPI LC_ERROR_TYPE LCDeviceSetConfig(int id, LC_DEVICE_CONFIG *config);

    /* Status and information */
    LCAPI LC_ERROR_TYPE LCDeviceGetStatus(int id, LC_DEVICE_STATUS *status);
    LCAPI LC_ERROR_TYPE LCDeviceGetVersion(int id, LC_VERSION *version);

    /* Utility */
    LCAPI LC_ERROR_TYPE LCDeviceRestart(int id);
    LCAPI LC_ERROR_TYPE LCDeviceCalibrate(int id);
    LCAPI LC_ERROR_TYPE LCGetSDKVersion(char *version);

#ifdef __cplusplus
}
#endif

#endif /* LENS_CONTROL_SDK_H */
