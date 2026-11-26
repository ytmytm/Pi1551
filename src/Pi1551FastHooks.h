// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Pi1551.h"
#include "ROMs.h"
#include "tcbm_commands.h"

// Called only at instruction fetch boundaries. ROM resumes through its real
// epilogue/RTS; the pending JSR return address and TALK/LISTEN flags belong to ROM.
namespace Pi1551FastHooks {
bool Apply(Pi1551& drive, ROMs& roms, TCBM_Commands& commands, u8* ram);
}
