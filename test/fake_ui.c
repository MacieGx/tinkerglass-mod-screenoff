/* A stand-in for DJI's UI library: the same exported names, a state machine that behaves as the real
 * one where the mod looks. -DNO_LIGHT leaves the light's switch out, -DNO_HOOK the state change.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stddef.h>

typedef struct idle { void (**vmt)(struct idle *, int); int state, reasons, away; } idle;

int fake_sent[64], fake_nsent, fake_connected;

#ifdef NO_HOOK
static
#endif
void DuPowerManagementIdleManager_OnSetState(idle *i, int s) { i->state = s; }

void (*__vmt_DuPowerManagementIdleManager[])(idle *, int) = { DuPowerManagementIdleManager_OnSetState };
idle DuPowerManagementgIdleManager = { __vmt_DuPowerManagementIdleManager, 0, 0, 0 };
int MxPowerManagementIdleManager_OnGetState(idle *i) { return i->state; }
int MxPowerManagementIdleManager_Busy(idle *i) { return i->reasons > 0; }

int DuOSDgCommonStatus, __vmt_DuOSDCommonStatus;
int DuOSDCommonStatus_OnGetIsUavConnectedProp(void *o) { (void)o; return fake_connected; }
int DeviceSYSModegProximity, __vmt_DeviceSYSModeProximity;
int DeviceSYSModeProximity_OnGetAway(void *o) { (void)o; return DuPowerManagementgIdleManager.away; }

int DeviceDisplaygBackLightControl, __vmt_DeviceDisplayBackLightControl;
static void send(int mode) { if (fake_nsent < 64) fake_sent[fake_nsent++] = mode; }
#ifndef NO_LIGHT
void DeviceDisplayBackLightControl_OnSetMode(void *o, int mode) { (void)o; send(mode); }
#endif

void *EwGetAutoObject(void *global, void *cls) { (void)cls; return global; }

/* what DJI's UI does */
void fake_state(int s) { idle *i = &DuPowerManagementgIdleManager; i->vmt[0](i, s); }
void fake_away(int away)
{
    idle *i = &DuPowerManagementgIdleManager;
    i->away = away;
    if (away ? i->state <= 1 : i->state == 4) fake_state(away ? 4 : 0);
    send(away ? 2 : 3);
}
