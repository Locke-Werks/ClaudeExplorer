#include "pause/system_state.h"

#include <cstring>

#include <powrprof.h>
#include <wtsapi32.h>

namespace cx::wet {
namespace {

// The documentation promises the callback right after the registration.
constexpr DWORD kDisplayWaitMs = 250;

bool isDisplayStatus(const POWERBROADCAST_SETTING* setting)
{
    return setting && setting->PowerSetting == GUID_SESSION_DISPLAY_STATUS &&
           setting->DataLength >= sizeof(DWORD);
}

DWORD valueOf(const POWERBROADCAST_SETTING& setting)
{
    DWORD value = 0;
    std::memcpy(&value, setting.Data, sizeof(value));
    return value;
}

struct Answer {
    HANDLE        arrived = nullptr;
    volatile LONG value   = PowerMonitorOn;
};

ULONG CALLBACK onDisplay(PVOID context, ULONG type, PVOID setting)
{
    const auto* status = static_cast<const POWERBROADCAST_SETTING*>(setting);
    if (type == PBT_POWERSETTINGCHANGE && isDisplayStatus(status)) {
        auto* answer = static_cast<Answer*>(context);
        InterlockedExchange(&answer->value, static_cast<LONG>(valueOf(*status)));
        SetEvent(answer->arrived);
    }
    return ERROR_SUCCESS;
}

} // namespace

bool SystemState::take(UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_WTSSESSION_CHANGE) {
        switch (wp) {
        case WTS_SESSION_LOCK:
            locked = true;
            return true;
        case WTS_SESSION_UNLOCK:
            locked = false;
            return true;
        case WTS_CONSOLE_CONNECT:
        case WTS_REMOTE_CONNECT:
            connected = true;
            return true;
        case WTS_CONSOLE_DISCONNECT:
        case WTS_REMOTE_DISCONNECT:
            connected = false;
            return true;
        default:
            return false;
        }
    }

    if (msg == WM_POWERBROADCAST) {
        switch (wp) {
        case PBT_APMSUSPEND:
            suspended = true;
            return true;
        case PBT_APMRESUMEAUTOMATIC:
        case PBT_APMRESUMESUSPEND:
            suspended = false;
            return true;
        case PBT_POWERSETTINGCHANGE: {
            const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
            if (!isDisplayStatus(setting))
                return false;
            displayOn = valueOf(*setting) != PowerMonitorOff;
            return true;
        }
        default:
            return false;
        }
    }
    return false;
}

void readSession(SystemState& state)
{
    LPWSTR buffer = nullptr;
    DWORD  bytes  = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSSessionInfoEx, &buffer, &bytes))
        return;
    if (buffer && bytes >= sizeof(WTSINFOEXW)) {
        const auto* info = reinterpret_cast<const WTSINFOEXW*>(buffer);
        if (info->Level == 1) {
            const WTSINFOEX_LEVEL1_W& session = info->Data.WTSInfoExLevel1;
            state.locked    = session.SessionFlags == WTS_SESSIONSTATE_LOCK;
            state.connected = session.SessionState != WTSDisconnected;
        }
    }
    WTSFreeMemory(buffer);
}

void readDisplay(SystemState& state)
{
    // The window's own registration reports the same value, but as a message that
    // the caller cannot pass on before start() has returned.
    //
    // Static, because nothing says that a late callback cannot come after the
    // registration is gone. One event for the life of the program.
    static Answer answer{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!answer.arrived)
        return;
    ResetEvent(answer.arrived);

    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS to{onDisplay, &answer};
    HPOWERNOTIFY                       registration = nullptr;
    if (PowerSettingRegisterNotification(&GUID_SESSION_DISPLAY_STATUS, DEVICE_NOTIFY_CALLBACK,
                                         reinterpret_cast<HANDLE>(&to),
                                         &registration) != ERROR_SUCCESS)
        return;
    if (WaitForSingleObject(answer.arrived, kDisplayWaitMs) == WAIT_OBJECT_0)
        state.displayOn = answer.value != PowerMonitorOff;
    PowerSettingUnregisterNotification(registration);
}

} // namespace cx::wet
