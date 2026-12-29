#pragma once

// What Wetware's installer needs done as the user and cannot do itself. Only in
// wethook.exe, because a Forge hook can only run a program from the payload.
//
// Both look at the Wetware.exe beside this program and at no other copy.
namespace cx::hook {

// Asks a running Wetware to end through the restart manager, and ends it when it
// does not answer. For an update and for an uninstall: Forge itself can only
// refuse while a program runs. 0 when none is left running.
int closeApp();

// Takes the value "Wetware" out of the user's Run key, which the app writes from
// its settings and the installer knows nothing about. One that starts another
// copy stays. 0 when there is nothing left to take out.
//
// Under CX_HOOK_ROOT the key is in the private hive <root>\registry.dat and the
// user's registry is not opened at all.
int autostartOff();

} // namespace cx::hook
