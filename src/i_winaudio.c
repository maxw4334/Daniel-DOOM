//
// Copyright(C) 2026 Daniel DOOM contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//   Windows audio session check.  Windows keeps a volume and mute
//   setting for every program (Settings > Sound > Volume mixer) and
//   remembers it by executable path.  If that is muted or at zero the
//   game mixes sound normally and nothing is heard, while other programs
//   (a browser, say) play fine.  This logs the session's state and the
//   device it plays on, and restores a muted or silent session of our
//   own process to full volume.  It never changes the device volume or
//   any other program.
//

#include "i_winaudio.h"

#ifdef _WIN32

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <stdio.h>

static void DeviceName(IMMDevice *device, char *buf, size_t len)
{
    IPropertyStore *props = NULL;
    PROPVARIANT name;

    snprintf(buf, len, "(unknown)");
    if (FAILED(IMMDevice_OpenPropertyStore(device, STGM_READ, &props)))
    {
        return;
    }
    PropVariantInit(&name);
    if (SUCCEEDED(IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName,
                                          &name))
     && name.vt == VT_LPWSTR)
    {
        WideCharToMultiByte(CP_UTF8, 0, name.pwszVal, -1, buf, (int) len,
                            NULL, NULL);
    }
    PropVariantClear(&name);
    IPropertyStore_Release(props);
}

// Look for our process's session on one device.  Returns 1 if found.
static int CheckDevice(IMMDevice *device, const char *devname, int fix)
{
    IAudioSessionManager2 *manager = NULL;
    IAudioSessionEnumerator *sessions = NULL;
    DWORD pid = GetCurrentProcessId();
    int count = 0, i, found = 0;

    if (FAILED(IMMDevice_Activate(device, &IID_IAudioSessionManager2,
                                  CLSCTX_ALL, NULL, (void **) &manager)))
    {
        return 0;
    }
    if (SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(manager,
                                                              &sessions)))
    {
        IAudioSessionEnumerator_GetCount(sessions, &count);
    }

    for (i = 0; i < count; ++i)
    {
        IAudioSessionControl *control = NULL;
        IAudioSessionControl2 *control2 = NULL;
        ISimpleAudioVolume *volume = NULL;
        DWORD session_pid = 0;
        AudioSessionState state = AudioSessionStateInactive;
        float level = -1.0f;
        BOOL mute = FALSE;

        if (FAILED(IAudioSessionEnumerator_GetSession(sessions, i, &control)))
        {
            continue;
        }
        if (SUCCEEDED(IAudioSessionControl_QueryInterface(control,
                          &IID_IAudioSessionControl2, (void **) &control2))
         && SUCCEEDED(IAudioSessionControl2_GetProcessId(control2,
                                                          &session_pid))
         && session_pid == pid)
        {
            found = 1;
            IAudioSessionControl_GetState(control, &state);
            if (SUCCEEDED(IAudioSessionControl_QueryInterface(control,
                              &IID_ISimpleAudioVolume, (void **) &volume)))
            {
                ISimpleAudioVolume_GetMasterVolume(volume, &level);
                ISimpleAudioVolume_GetMute(volume, &mute);
            }
            printf("I_WinAudio: our session on \"%s\": volume %d%%%s, %s\n",
                   devname, (int) (level * 100.0f + 0.5f),
                   mute ? ", MUTED" : "",
                   state == AudioSessionStateActive ? "playing" :
                   state == AudioSessionStateInactive ? "idle" : "expired");
            if (fix && volume != NULL && (mute || level < 0.05f))
            {
                ISimpleAudioVolume_SetMute(volume, FALSE, NULL);
                ISimpleAudioVolume_SetMasterVolume(volume, 1.0f, NULL);
                printf("I_WinAudio: Windows had this program %s in the volume "
                       "mixer; restored it to 100%%.\n",
                       mute ? "muted" : "turned down");
            }
        }
        if (volume != NULL)   ISimpleAudioVolume_Release(volume);
        if (control2 != NULL) IAudioSessionControl2_Release(control2);
        IAudioSessionControl_Release(control);
    }

    if (sessions != NULL) IAudioSessionEnumerator_Release(sessions);
    IAudioSessionManager2_Release(manager);
    return found;
}

void I_WinAudioCheck(int fix)
{
    IMMDeviceEnumerator *enumerator = NULL;
    IMMDevice *device = NULL;
    IMMDeviceCollection *devices = NULL;
    IAudioEndpointVolume *endpoint = NULL;
    HRESULT init;
    char name[256];
    LPWSTR default_id = NULL;
    UINT count = 0, i;
    int found = 0;

    init = CoInitializeEx(NULL, COINIT_MULTITHREADED);

    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                &IID_IMMDeviceEnumerator,
                                (void **) &enumerator)))
    {
        printf("I_WinAudio: could not query Windows audio devices\n");
        goto done;
    }

    // The default output device and its own volume (shared by every
    // program, so it is only reported, never changed).
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator,
                      eRender, eConsole, &device)))
    {
        float level = -1.0f;
        BOOL mute = FALSE;

        DeviceName(device, name, sizeof(name));
        IMMDevice_GetId(device, &default_id);
        if (SUCCEEDED(IMMDevice_Activate(device, &IID_IAudioEndpointVolume,
                                         CLSCTX_ALL, NULL,
                                         (void **) &endpoint)))
        {
            IAudioEndpointVolume_GetMasterVolumeLevelScalar(endpoint, &level);
            IAudioEndpointVolume_GetMute(endpoint, &mute);
            IAudioEndpointVolume_Release(endpoint);
        }
        printf("I_WinAudio: default output \"%s\": volume %d%%%s\n", name,
               (int) (level * 100.0f + 0.5f), mute ? ", MUTED" : "");
        IMMDevice_Release(device);
        device = NULL;
    }

    // Our session may be on a device other than the default if Windows
    // routes this program elsewhere (Settings > Sound > Volume mixer).
    if (SUCCEEDED(IMMDeviceEnumerator_EnumAudioEndpoints(enumerator, eRender,
                      DEVICE_STATE_ACTIVE, &devices)))
    {
        IMMDeviceCollection_GetCount(devices, &count);
        for (i = 0; i < count; ++i)
        {
            LPWSTR id = NULL;
            int is_default;

            if (FAILED(IMMDeviceCollection_Item(devices, i, &device)))
            {
                continue;
            }
            IMMDevice_GetId(device, &id);
            is_default = id != NULL && default_id != NULL
                      && wcscmp(id, default_id) == 0;
            DeviceName(device, name, sizeof(name));
            if (CheckDevice(device, name, fix))
            {
                found = 1;
                if (!is_default)
                {
                    printf("I_WinAudio: this program plays on \"%s\", which "
                           "is NOT the default output.  Change it in "
                           "Settings > System > Sound > Volume mixer.\n",
                           name);
                }
            }
            CoTaskMemFree(id);
            IMMDevice_Release(device);
            device = NULL;
        }
        IMMDeviceCollection_Release(devices);
    }

    if (!found)
    {
        printf("I_WinAudio: no audio session for this program yet\n");
    }

done:
    CoTaskMemFree(default_id);
    if (enumerator != NULL)
    {
        IMMDeviceEnumerator_Release(enumerator);
    }
    if (SUCCEEDED(init))
    {
        CoUninitialize();
    }
}

#else

void I_WinAudioCheck(int fix)
{
    (void) fix;
}

#endif
