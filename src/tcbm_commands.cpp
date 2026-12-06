// Pi1551 - TCBM browser-mode command handler
// Copyright(C) 2024-2026 Maciej Witkowiak
//
// This file is part of Pi1551.
//
// Pi1551 is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Pi1551 is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Pi1551. If not, see <http://www.gnu.org/licenses/>.

#include "tcbm_commands.h"
#include "Pi1551Oled.h"

#include "cbm_diskimage.h"
#include "tcbm_bus.h"
#include "m6523.h"
#include "DiskImage.h"
#include "FileBrowser.h"
#include "Petscii.h"
#include "options.h"

extern Options options;

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <algorithm>

// TCBM layer-2 handshake (Kernal / standard mode):
//   https://www.pagetable.com/?p=1324
//   docs/tcbm2sd/tcbm2sd.ino — tcbm_read_cmd_block, tcbm_read_data,
//                                tcbm_write_data, send_data_stream (fast)

namespace
{
    constexpr u8 CMD_LISTEN   = 0x20;
    constexpr u8 CMD_UNLISTEN = 0x3F;
    constexpr u8 CMD_TALK     = 0x40;
    constexpr u8 CMD_UNTALK   = 0x5F;

    constexpr u8 SEC_OPEN     = 0xF0;
    constexpr u8 SEC_CLOSE    = 0xE0;
    constexpr u8 SEC_SECOND   = 0x60;
    constexpr u8 SEC_FAST     = 0x70;

    const char* RoleToString(Commands_Base::DeviceRole role)
    {
        switch (role)
        {
            case Commands_Base::DEVICE_ROLE_LISTEN: return "LIST";
            case Commands_Base::DEVICE_ROLE_TALK:   return "TALK";
            default:                                return "PASS";
        }
    }

}

int  TCBM_Commands::debugWriteStep = 0;
char TCBM_Commands::debugWriteBuffer[64] = { 0 };
char TCBM_Commands::debugLines[DEBUG_LINE_CAPACITY][DEBUG_LINE_LENGTH] = { { 0 } };
int  TCBM_Commands::debugLineCount = 0;
char TCBM_Commands::debugHistory[DEBUG_LINE_CAPACITY][DEBUG_LINE_LENGTH] = { { 0 } };
int  TCBM_Commands::debugHistoryCount = 0;
char TCBM_Commands::lastTimeoutMessage[DEBUG_LINE_LENGTH] = { 0 };

TCBM_Commands::TCBM_Commands()
{
    deviceID = 8;
    ResetStateMachine();
}

void TCBM_Commands::Initialise()
{
    SetHeaderVersion();
    PrepareBrowseIdleBus();
}

void TCBM_Commands::Reset(void)
{
    Commands_Base::Reset();
    ResetStateMachine();
    PrepareBrowseIdleBus();
}

void TCBM_Commands::SimulateIECBegin(void)
{
    ClearPendingImageSelection();
    SetHeaderVersion();
    ResetStateMachine();

    TCBM_Bus::SetDataInput();
    TCBM_Bus::ReadBrowseMode();
    TCBM_Bus::SetStatus(0);
    TCBM_Bus::AssertACK();
}

Commands_Base::UpdateAction TCBM_Commands::SimulateIECUpdate(void)
{
    if (TCBM_Bus::IsReset())
    {
        do
        {
            TCBM_Bus::ReadBrowseMode();
            TCBM_Bus::WaitMicroSeconds(100);
        }
        while (TCBM_Bus::IsReset());
        TCBM_Bus::WaitMicroSeconds(20);
        ResetStateMachine();
        PrepareBrowseIdleBus();
        if (!Pi1551Oled::Enabled()) ExitQuasiMountIfActive();
        return RESET;
    }

    // Honor pending POP_DIR requested by ROM traps before any further processing
    if (pendingPopDir)
    {
        pendingPopDir = false;
        return POP_DIR;
    }

    updateAction = NONE;

    if (selectedImageName[0] != 0) updateAction = IMAGE_SELECTED;

    // Refresh bus snapshot each tick so we see host changes even when idle
    TCBM_Bus::ReadBrowseMode();

    switch (tcbmState)
    {
        case TCBM_STATE_IDLE:
        {
            u8 commandCode = ReadTCBMCommandByte();
            if (commandCode == TCBM_CODE_COMMAND)
            {
                u8 dataByte;
                if (ReadTCBMDataByteBlocking(dataByte))
                    HandleIdleCommand(dataByte);
            }
            else if (commandCode == TCBM_CODE_SECOND || commandCode == TCBM_CODE_RECV)
            {
                u8 discard;
                ReadTCBMDataByteBlocking(discard);
            }
            else if (selectedImageName[0] != 0)
            {
                updateAction = IMAGE_SELECTED;
            }
            break;
        }

        case TCBM_STATE_OPEN:
            ServiceOpenState();
            break;

        case TCBM_STATE_LOAD:
            ServiceLoadState();
            break;

        case TCBM_STATE_SAVE:
            ServiceSaveState();
            break;

        case TCBM_STATE_DIR:
            ServiceDirectoryState();
            break;

		case TCBM_STATE_FASTLOAD:
			ServiceFastLoadState();
			break;

		case TCBM_STATE_FASTDIR:
			ServiceFastDirectoryState();
			break;

		case TCBM_STATE_FAST_BLOCKREAD:
			ServiceFastBlockReadState();
			break;

		case TCBM_STATE_FAST_BLOCKWRITE:
			ServiceFastBlockWriteState();
			break;
    }

    // Check for disk image selection after state machine processing
    // (CD command may have set selectedImageName during state processing)
    if (selectedImageName[0] != 0) updateAction = IMAGE_SELECTED;

    if (options.DisplayTCBMDebug())
        UpdateDebugOverlay();
    return updateAction;
}

const char* TCBM_Commands::GetStateName() const
{
    switch (tcbmState)
    {
        case TCBM_STATE_IDLE: return "IDLE";
        case TCBM_STATE_OPEN: return "OPEN";
        case TCBM_STATE_LOAD: return "LOAD";
        case TCBM_STATE_SAVE: return "SAVE";
		case TCBM_STATE_DIR:  return statusActive ? "STATUS" : "DIR";
		case TCBM_STATE_FASTLOAD: return "FAST LOAD";
		case TCBM_STATE_FASTDIR:  return statusActive ? "FAST STAT" : "FAST DIR";
		case TCBM_STATE_FAST_BLOCKREAD:  return "FAST BR";
		case TCBM_STATE_FAST_BLOCKWRITE: return "FAST BW";
        default:              return "?";
    }
}

const char* const* TCBM_Commands::GetDebugLines(int& lineCount) const
{
    static const char* linePtrs[DEBUG_LINE_CAPACITY];
    for (int i = 0; i < debugLineCount; ++i)
        linePtrs[i] = debugLines[i];
    lineCount = debugLineCount;
    return linePtrs;
}

void TCBM_Commands::RefreshDebugOverlay()
{
    UpdateDebugOverlay();
}

void TCBM_Commands::AbortBlockingTransfer(const char* reason)
{
    if (reason && reason[0] != '\0')
        PushDebugLine("ABORT: %s", reason);
    ResetStateMachine();
    PrepareBrowseIdleBus();
}

void TCBM_Commands::ResetStateMachine()
{
    lastFastWriteByte = 0;
    fastWriteFinalPending = false;
    tcbmState        = TCBM_STATE_IDLE;
    deviceRole       = DEVICE_ROLE_PASSIVE;
    secondaryAddress = 0;
    activeChannel    = 0;
    statusActive     = false;
    directoryActive  = false;
    pendingPopDir    = false;
    captureOutput    = false;
    captureChannel   = 0;
    captureLength    = 0;
    for (unsigned i=0;i<16;++i) directoryStreams[i].clear();
    debugWriteStep   = 0;
    debugWriteBuffer[0] = '\0';
    lastTimeoutMessage[0] = '\0';
    debugHistoryCount = 0;
	fastCtx.initialised = false;
	fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
	fastCtx.status = TCBM_STATUS_OK;
	fastRequest.type = FAST_REQ_NONE;
	fastRequest.track = 0;
	fastRequest.sector = 0;
	fastRequest.blockCount = 0;
	fastRequest.filename[0] = '\0';
	blockIoBytesRemaining = 0;
	cbm_image_block_io_end();
	for (int i = 0; i < 16; ++i)
		channels[i].command[0] = '\0';
	ClearDebugOverlay();
	SetDebugLine(0, "TCBM idle (%s)", RoleToString(deviceRole));
}

void TCBM_Commands::ClearDebugOverlay()
{
    for (int i = 0; i < DEBUG_LINE_CAPACITY; ++i)
        debugLines[i][0] = '\0';
    debugLineCount = 0;
}

void TCBM_Commands::PushDebugLine(const char* fmt, ...)
{
    if (DEBUG_LINE_CAPACITY == 0)
        return;

    if (debugHistoryCount < DEBUG_LINE_CAPACITY)
        ++debugHistoryCount;

    for (int i = debugHistoryCount - 1; i > 0; --i)
        std::strncpy(debugHistory[i], debugHistory[i - 1], DEBUG_LINE_LENGTH);

    va_list args;
    va_start(args, fmt);
    std::vsnprintf(debugHistory[0], DEBUG_LINE_LENGTH, fmt, args);
    va_end(args);
}

void TCBM_Commands::SetDebugLine(int index, const char* fmt, ...)
{
    if (index < 0 || index >= DEBUG_LINE_CAPACITY)
        return;

    va_list args;
    va_start(args, fmt);
    std::vsnprintf(debugLines[index], DEBUG_LINE_LENGTH, fmt, args);
    va_end(args);

    if (index + 1 > debugLineCount)
        debugLineCount = index + 1;
}

void TCBM_Commands::UpdateDebugOverlay()
{
    TCBM_Bus::ReadBrowseMode();
    ClearDebugOverlay();

    SetDebugLine(0, "STATE:%-6s ROLE:%-4s DEV:%d SEC:%02u", GetStateName(), RoleToString(deviceRole), deviceID, secondaryAddress);

    bool dav = TCBM_Bus::IsDAVAsserted();
    bool ack = TCBM_Bus::GetPI_ACK();
    u8   status = TCBM_Bus::GetPI_Status();
    u8   dio    = TCBM_Bus::GetPI_Data();
    SetDebugLine(1, "BUS  DAV:%d ACK:%d ST:$%02X DIO:$%02X", dav ? 1 : 0, ack ? 1 : 0, status & 0x03, dio);

    SetDebugLine(2, "IMG:%u CBM:%u REQ:%u",
        static_cast<unsigned>(mountedImagePath[0] != '\0'),
        static_cast<unsigned>(cbm_image_is_mounted()),
        static_cast<unsigned>(fastRequest.type));

    if (debugWriteStep > 0 && debugWriteBuffer[0] != '\0')
        SetDebugLine(3, "WRITE[%d] %s", debugWriteStep, debugWriteBuffer);

    if (lastTimeoutMessage[0] != '\0')
        SetDebugLine(4, "%s", lastTimeoutMessage);

    const Channel& channel0 = channels[0];
    if (channel0.command[0] != '\0')
        SetDebugLine(5, "CH0 CMD: %s", reinterpret_cast<const char*>(channel0.command));

    if (channels[15].command[0] != '\0')
        SetDebugLine(6, "CMD CH15: %s", reinterpret_cast<const char*>(channels[15].command));

    if (statusActive)
        SetDebugLine(7, "STATUS: %s", errorMessage);

    if (directoryActive)
    {
        const Channel& dirChannel = channels[secondaryAddress];
        SetDebugLine(8, "DIR   size:%u sent:%u", dirChannel.cursor, dirChannel.bytesSent);
    }

    if (channels[secondaryAddress].open)
    {
        const Channel& ch = channels[secondaryAddress];
        if (IsCbmImageModeActive())
        {
            SetDebugLine(9, "FILE  pos:%lu cbm",
                static_cast<unsigned long>(GetCbmImageChannelPosition(secondaryAddress)));
        }
        else
        {
            FSIZE_t pos = f_tell(const_cast<FIL*>(&ch.file));
            SetDebugLine(9, "FILE  pos:%lu size:%lu",
                static_cast<unsigned long>(pos), static_cast<unsigned long>(ch.fileSize));
        }
    }
    else if (lastOpenPath[0] != '\0')
        SetDebugLine(9, "OPEN: %s", lastOpenPath);

    int lineIndex = debugLineCount;
    for (int i = 0; i < debugHistoryCount && lineIndex < DEBUG_LINE_CAPACITY; ++i, ++lineIndex)
        SetDebugLine(lineIndex, "%s", debugHistory[i]);
}

void TCBM_Commands::NoteTimeout(const char* what)
{
    std::snprintf(lastTimeoutMessage, DEBUG_LINE_LENGTH, "TIMEOUT waiting for %s", what);
}

bool TCBM_Commands::WaitForDAVState(bool asserted, const char* stage, u32 timeoutUs)
{
    u32 waited = 0;
    while ((TCBM_Bus::IsDAVAsserted() ? true : false) != asserted)
    {
        if (TCBM_Bus::IsReset())
            return false;

        if (waited >= timeoutUs)
        {
            NoteTimeout(stage);
            return false;
        }

        TCBM_Bus::ReadBrowseMode();
        TCBM_Bus::WaitMicroSeconds(POLL_DELAY_US);
        waited += POLL_DELAY_US;
    }

    TCBM_Bus::ReadBrowseMode();
    return true;
}

u8 TCBM_Commands::ReadTCBMCommandByte()
{
    TCBM_Bus::ReadBrowseMode();
    if (!TCBM_Bus::IsDAVAsserted())
    {
        if (fastWriteFinalPending)
        {
            fastWriteFinalPending = false;
            TCBM_Bus::SetStatus(TCBM_STATUS_OK);
        }
        return 0;
    }

    TCBM_Bus::ReadBrowseMode();
    u8 first = TCBM_Bus::GetPI_Data();
    TCBM_Bus::ReadBrowseMode();
    u8 second = TCBM_Bus::GetPI_Data();

    if (first != second)
        return 0;

    // Keep EOI/error visible until the host samples the final ACK and
    // progresses. An unchanged payload must not start a command handshake.
    if (fastWriteFinalPending)
    {
        if (second == lastFastWriteByte)
            return 0;
        fastWriteFinalPending = false;
        TCBM_Bus::SetStatus(TCBM_STATUS_OK);
    }

    if (!(second & 0x80))
        return 0;

    if (second != TCBM_CODE_COMMAND && second != TCBM_CODE_SECOND &&
        second != TCBM_CODE_RECV    && second != TCBM_CODE_SEND)
        return 0;

    TCBM_Bus::ReleaseACK();
    TCBM_Bus::ReadBrowseMode();
    return second;
}

// tcbm_read_cmd_block() — pagetable send/receive step 1: wait DAV=1, stable
// TCBM code on DIO; pagetable step 2: release ACK (accept code).
bool TCBM_Commands::ReadTCBMCommandByteBlocking(u8& value)
{
    if (!WaitForDAVState(true, "DAV=1 (command)"))
        return false;

    for (unsigned attempt = 0; attempt < MAX_COMMAND_STABLE_ATTEMPTS; ++attempt)
    {
        if (TCBM_Bus::IsReset())
            return false;

        TCBM_Bus::ReadBrowseMode();
        u8 first = TCBM_Bus::GetPI_Data();
        TCBM_Bus::ReadBrowseMode();
        u8 second = TCBM_Bus::GetPI_Data();

        if (first == second && (second & 0x80) &&
            (second == TCBM_CODE_COMMAND || second == TCBM_CODE_SECOND ||
             second == TCBM_CODE_RECV    || second == TCBM_CODE_SEND))
        {
            TCBM_Bus::ReleaseACK();
            TCBM_Bus::ReadBrowseMode();
            value = second;
            return true;
        }

        if (!WaitForDAVState(true, "DAV=1 (stable command)"))
            return false;
    }

    return false;
}

// tcbm_read_data() — controller sends a byte to the device (pagetable
// "Sending Bytes" steps 4-9): wait DAV=0, read DIO, set ST, ACK=1,
// wait DAV=1, clear ST; leaves bus at step-0 idle (DAV=1, ACK=1).
bool TCBM_Commands::ReadTCBMDataByteBlocking(u8& value, u8 status)
{
    if (!WaitForDAVState(false, "DAV=0 (data ready)"))
        return false;

    TCBM_Bus::ReadBrowseMode();
    value = TCBM_Bus::GetPI_Data();

	TCBM_Bus::SetStatus(status);
	TCBM_Bus::AssertACK();

	if (!WaitForDAVState(true, "DAV=1 (data ack)"))
	{
		TCBM_Bus::SetStatus(TCBM_STATUS_OK);
		return false;
	}

	TCBM_Bus::SetStatus(TCBM_STATUS_OK);
	TCBM_Bus::ReadBrowseMode();
	return true;
}

void TCBM_Commands::HandleIdleCommand(u8 commandByte)
{
    switch (commandByte)
    {
        case CMD_LISTEN:
        {
            deviceRole = DEVICE_ROLE_LISTEN;

            u8 command;
            if (!ReadTCBMCommandByteBlocking(command) || command != TCBM_CODE_SECOND)
                return;

            u8 secondary;
            if (!ReadTCBMDataByteBlocking(secondary))
                return;

            HandleListenSecondary(secondary);
            break;
        }

        case CMD_UNLISTEN:
            deviceRole = DEVICE_ROLE_PASSIVE;
            tcbmState = TCBM_STATE_IDLE;
            break;

        case CMD_TALK:
        {
            deviceRole = DEVICE_ROLE_TALK;

            u8 command;
            if (!ReadTCBMCommandByteBlocking(command) || command != TCBM_CODE_SECOND)
                return;

            u8 secondary;
            if (!ReadTCBMDataByteBlocking(secondary))
                return;

            HandleTalkSecondary(secondary);
            break;
        }

        case CMD_UNTALK:
            deviceRole = DEVICE_ROLE_PASSIVE;
            tcbmState = TCBM_STATE_IDLE;
            break;

        default:
            PushDebugLine("Unhandled CMD byte $%02X", commandByte);
            break;
    }
}

void TCBM_Commands::HandleListenSecondary(u8 secondaryByte)
{
    u8 channel = secondaryByte & 0x0F;
    secondaryAddress = channel;
    activeChannel = channel;

    switch (secondaryByte & 0xF0)
    {
        case SEC_OPEN:
            EnterOpenState(channel);
            break;

        case SEC_CLOSE:
            if (channel == 15 && tcbmState == TCBM_STATE_OPEN && channels[15].cursor > 0)
                FinaliseOpenState(15);
            else
                { CloseFile(channel); directoryStreams[channel].clear(); }
            tcbmState = TCBM_STATE_IDLE;
            deviceRole = DEVICE_ROLE_PASSIVE;
            break;

        case SEC_SECOND:
            if (channel == 15)
            {
                EnterOpenState(15);
            }
            else if (channel == 1)
            {
                if (!channels[1].command[0])
                    std::memcpy(channels[1].command, channels[0].command, sizeof(channels[1].command));
				PrepareSaveChannel(1);
            }
            else if (channel == 0)
            {
				// CBM LOAD is prepared on TALK+SECOND, not LISTEN+SECOND (tcbm2sd.ino).
				PushDebugLine("LISTEN ch0 (defer load to TALK)");
            }
            else
            {
				PrepareSaveChannel(channel);
            }
            break;

        default:
            PushDebugLine("Unhandled LISTEN secondary $%02X", secondaryByte);
            break;
    }
}

void TCBM_Commands::HandleTalkSecondary(u8 secondaryByte)
{
    u8 channel = secondaryByte & 0x0F;
    secondaryAddress = channel;
    activeChannel = channel;

	Channel& ch = channels[channel];
	bool fastMode = (secondaryByte & 0xf0) == SEC_FAST;
	if (fastMode && channel != 15)
		AbortStaleTransferKeepFastRequest(channel);
	const Tcbm2sdProtocol::TalkDecision decision =
		Tcbm2sdProtocol::DecodeTalkSecondary(secondaryByte,
			fastRequest.type != FAST_REQ_NONE, ch.command[0], ch.open);
	switch (decision.transfer)
	{
		case Tcbm2sdProtocol::TALK_TRANSFER_STATUS:
			PrepareStatusResponse(fastMode);
			break;
		case Tcbm2sdProtocol::TALK_TRANSFER_PENDING_U0:
			PrepareLoadChannel(channel, true);
			break;
		case Tcbm2sdProtocol::TALK_TRANSFER_DIRECTORY:
			PrepareDirectoryResponse(channel, fastMode);
			break;
		case Tcbm2sdProtocol::TALK_TRANSFER_FILE:
			PrepareLoadChannel(channel, fastMode);
			break;
		case Tcbm2sdProtocol::TALK_TRANSFER_ERROR:
			PushDebugLine("TALK ch %u with no open file", channel);
			Error(ERROR_62_FILE_NOT_FOUND);
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			break;
		default:
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			break;
	}
}

void TCBM_Commands::EnterOpenState(u8 channel)
{
    directoryStreams[channel].clear();
    Channel& ch = channels[channel];
    ch.Close();
    ch.cursor = 0;
    ch.bytesSent = 0;
    std::memset(ch.buffer, 0, sizeof(ch.buffer));
    std::memset(ch.command, 0, sizeof(ch.command));
    tcbmState = TCBM_STATE_OPEN;
    activeChannel = channel;
    PushDebugLine("OPEN channel %u", channel);
}

void TCBM_Commands::FinaliseOpenState(u8 channel)
{
    Channel& ch = channels[channel];

    // Command-channel payloads can be binary; ProcessCommand handles text only.
    if(channel!=15) {
        ch.cursor=Tcbm2sdProtocol::DosTextLength(ch.buffer,ch.cursor);
        while(ch.cursor && ch.buffer[ch.cursor-1]==13)--ch.cursor;
    }

	if (channel == 15 && HandleU0Command(ch))
	{
		ch.cursor = 0;
		ch.bytesSent = 0;
		bool startedFastTransfer = PreparePendingFastTransfer(0);
		if (!startedFastTransfer && fastRequest.type != FAST_REQ_NONE)
			channels[0].command[0] = '\0';
		if (!startedFastTransfer)
		{
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
		}
		return;
	}

    size_t copyLen = std::min<size_t>(ch.cursor, sizeof(ch.command) - 1);
    std::memcpy(ch.command, ch.buffer, copyLen);
    ch.command[copyLen] = '\0';

    if (channel == 15)
    {
        channels[15].cursor = static_cast<u32>(copyLen);
        ProcessCommand();
        channels[15].cursor = 0;
    }

    ch.cursor = 0;
    ch.bytesSent = 0;
    PushDebugLine("OPEN text: %s", reinterpret_cast<const char*>(ch.command));
    if (channel!=15 && channel!=0 && ch.command[0]!='$') {
        secondaryAddress=channel; OpenFile();
    }
}

bool TCBM_Commands::PrepareLoadChannel(u8 channel, bool fastMode)
{
	secondaryAddress = channel;
	Channel& ch = channels[channel];

	if (fastMode && fastRequest.type != FAST_REQ_FILENAME
		&& (cbm_image_is_mounted() || mountedImagePath[0] != '\0'))
	{
		EnsureCbmImageModeFromMounted();
	}

	if (fastMode)
	{
		if (fastRequest.type == FAST_REQ_FILENAME)
		{
			ApplyPendingFastFilename(channel);
			if (!cbm_image_is_mounted())
				EnsureCbmImageModeFromMounted();
			PushDebugLine("FAST pending name ch:%u image:%u mounted:%u cmd:%s",
				channel,
				static_cast<unsigned>(mountedImagePath[0] != '\0'),
				static_cast<unsigned>(cbm_image_is_mounted()),
				reinterpret_cast<const char*>(ch.command));

			if (cbm_image_is_mounted())
			{
				if (ch.open)
					ch.Close();
				CloseCbmImageChannel(channel);
				OpenCbmImageFile(channel);

				if (!ch.open)
				{
					PushDebugLine("FAST image open FAIL ch:%u cmd:%s",
						channel, reinterpret_cast<const char*>(ch.command));
					PrepareFastLoadError(channel);
					return true;
				}

				fastRequest.type = FAST_REQ_NONE;
				ch.bytesSent = 0;
				statusActive = false;
				directoryActive = false;
				fastCtx.initialised = false;
				fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
				fastCtx.status = TCBM_STATUS_OK;
				tcbmState = TCBM_STATE_FASTLOAD;
				deviceRole = DEVICE_ROLE_TALK;
				PushDebugLine("FAST LOAD image OK ch:%u size:%u cmd:%s",
					channel, ch.fileSize, reinterpret_cast<const char*>(ch.command));
				return true;
			}
			// Browser mode: U0 supplied the filename, but there is no mounted
			// CBM image. Continue through the ordinary FatFS OpenFile path below.
			fastRequest.type = FAST_REQ_NONE;
			PushDebugLine("FAST pending name from browser");
		}
		else if (fastRequest.type == FAST_REQ_TRACK_SECTOR)
		{
			if (!cbm_image_is_mounted() && !EnsureCbmImageModeFromMounted())
			{
				PushDebugLine("FAST LOAD TS no image");
				Error(ERROR_74_DRlVE_NOT_READY);
				PrepareFastLoadError(channel);
				return true;
			}

			if (ch.open)
				ch.Close();
			CloseCbmImageChannel(channel);

			u32 fileSize = 0;
			if (!cbm_image_open_ts(channel, fastRequest.track, fastRequest.sector, fileSize))
			{
				Error(ERROR_62_FILE_NOT_FOUND);
				PrepareFastLoadError(channel);
				return true;
			}

			u8 track = fastRequest.track;
			u8 sector = fastRequest.sector;
			fastRequest.type = FAST_REQ_NONE;

			ch.open = true;
            ch.imageFile = true;
            ch.imageChannel = channel;
			ch.cursor = 0;
			ch.bytesSent = 0;
			ch.fileSize = fileSize;
			statusActive = false;
			directoryActive = false;
			fastCtx.initialised = false;
			fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
			fastCtx.status = TCBM_STATUS_OK;
			tcbmState = TCBM_STATE_FASTLOAD;
			deviceRole = DEVICE_ROLE_TALK;
			PushDebugLine("FAST LOAD TS %u/%u", track, sector);
			return true;
		}
		else if (fastRequest.type == FAST_REQ_BLOCK_READ)
		{
			if (!PrepareFastBlockRead())
			{
				PrepareFastLoadError(channel);
				return true;
			}
			return true;
		}
		else if (fastRequest.type == FAST_REQ_BLOCK_WRITE)
		{
			if (!PrepareFastBlockWrite())
			{
				PrepareFastLoadError(channel);
				return true;
			}
			return true;
		}
	}

	if (!ch.open) OpenFile();

	if (!ch.open)
	{
		Error(ERROR_62_FILE_NOT_FOUND);
		ch.cursor = 0;
		ch.bytesSent = 0;
		ch.fileSize = 0;
		statusActive = false;
		directoryActive = false;
		if (fastMode)
		{
			PrepareFastLoadError(channel);
			PushDebugLine("FAST LOAD error channel %u", channel);
			return true;
		}
		else
		{
			tcbmState = TCBM_STATE_LOAD;
			deviceRole = DEVICE_ROLE_TALK;
			if (lastOpenPath[0] != '\0')
				PushDebugLine("LOAD fail: %s", lastOpenPath);
			else
				PushDebugLine("LOAD fail ch %u cmd:%s", channel, reinterpret_cast<const char*>(ch.command));
		}
		return true;
	}

	ch.bytesSent = 0;
	statusActive = false;
	directoryActive = false;
	if (ch.open)
	{
		if (IsCbmImageModeActive())
			ch.fileSize = GetCbmImageChannelFileSize(channel);
		else
		{
			ch.fileSize = static_cast<u32>(f_size(&ch.file));
			// Preserve the position across TALK/UNTALK for INPUT# and GET#.
		}
	}
	if (fastMode)
	{
		fastCtx.initialised = false;
		fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
		fastCtx.status = TCBM_STATUS_OK;
		tcbmState = TCBM_STATE_FASTLOAD;
		fastRequest.type = FAST_REQ_NONE;
		deviceRole = DEVICE_ROLE_TALK;
		PushDebugLine("FAST LOAD channel %u", channel);
	}
	else
	{
		tcbmState = TCBM_STATE_LOAD;
		deviceRole = DEVICE_ROLE_TALK;
		PushDebugLine("LOAD channel %u", channel);
	}
	return true;
}

bool TCBM_Commands::PrepareSaveChannel(u8 channel)
{
    secondaryAddress = channel;
    Channel& ch = channels[channel];

    ch.bytesSent = 0;
    if (!ch.open) OpenFile();
    if (!ch.open)
    {
		ch.cursor = 0;
		ch.bytesSent = 0;
		ch.fileSize = 0;
		statusActive = false;
		directoryActive = false;
		tcbmState = TCBM_STATE_SAVE;
		PushDebugLine("SAVE error channel %u", channel);
		return false;
    }

    tcbmState = TCBM_STATE_SAVE;
    statusActive = false;
    directoryActive = false;
    PushDebugLine("SAVE channel %u", channel);
    return true;
}

void TCBM_Commands::PrepareDirectoryResponse(u8 channel, bool fastMode)
{
    Channel& ch = channels[channel];
	if (fastMode && (cbm_image_is_mounted() || mountedImagePath[0] != '\0'))
		EnsureCbmImageModeFromMounted();
    if(directoryStreams[channel].empty()) {
        ch.cursor=0;ch.bytesSent=0;
        captureOutput=true;captureChannel=channel;
        Channel saved=channels[0];
        Commands_Base::LoadDirectory(ch.command);
        if(channel!=0)channels[0]=saved;
        captureOutput=false;
        ch.cursor=directoryStreams[channel].size();
        ch.bytesSent=0;
        ch.fileSize=ch.cursor;ch.filInfo.fsize=ch.cursor;
    }
    directoryActive = true;
    statusActive = false;

	if (fastMode)
	{
		fastCtx.initialised = false;
		fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
		fastCtx.status = TCBM_STATUS_OK;
		tcbmState = TCBM_STATE_FASTDIR;
		deviceRole = DEVICE_ROLE_TALK;
		fastRequest.type = FAST_REQ_NONE;
		PushDebugLine("FAST DIR prepared channel %u bytes:%u", channel, ch.cursor);
	}
	else
	{
		tcbmState = TCBM_STATE_DIR;
		PushDebugLine("DIR prepared channel %u bytes:%u", channel, ch.cursor);
	}
}

void TCBM_Commands::PrepareStatusResponse(bool fastMode)
{
    Channel& ch = channels[15];
    std::size_t len = std::strlen(errorMessage);
    len = std::min(len, sizeof(ch.buffer) - 1);
    std::memcpy(ch.buffer, errorMessage, len);
    ch.buffer[len] = '\0';
    ch.cursor = static_cast<u32>(len);
    ch.bytesSent = 0;
    statusActive = true;
    directoryActive = false;
	if (fastMode)
	{
		fastCtx.initialised = false;
		fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
		fastCtx.status = TCBM_STATUS_OK;
		tcbmState = TCBM_STATE_FASTDIR;
		fastRequest.type = FAST_REQ_NONE;
		PushDebugLine("FAST STATUS prepared (len %u)", ch.cursor);
	}
	else
	{
		tcbmState = TCBM_STATE_DIR;
		PushDebugLine("STATUS prepared (len %u)", ch.cursor);
	}
}

// tcbm_reset_bus() — pagetable step 0 / between-byte idle.
void TCBM_Commands::PrepareBrowseIdleBus()

{
	TCBM_Bus::SetDataInput();
	TCBM_Bus::ReadBrowseMode();
	TCBM_Bus::SetStatus(fastWriteFinalPending ? fastCtx.status : TCBM_STATUS_OK);
	TCBM_Bus::AssertACK();
	TCBM_Bus::ForceDevFromDeviceId(deviceID);
	SetDebugLine(0, "TCBM idle (%s)", RoleToString(deviceRole));
}

void TCBM_Commands::AppendCommandByte(Channel& channel, u8 byte)
{
    if (channel.cursor < sizeof(channel.buffer))
        channel.buffer[channel.cursor++] = byte;
}

bool TCBM_Commands::HandleU0Command(Channel& channel)
{
	const bool inImage = cbm_image_is_mounted() || mountedImagePath[0] != '\0';
	const Tcbm2sdProtocol::FastRequest parsed =
		Tcbm2sdProtocol::ParseU0(channel.buffer, channel.cursor, inImage);

	if (parsed.type == Tcbm2sdProtocol::FAST_REQUEST_NONE)
		return false;

	fastRequest.type = FAST_REQ_NONE;
	if (parsed.type == Tcbm2sdProtocol::FAST_REQUEST_INVALID)
	{
		Error(ERROR_30_SYNTAX_ERROR);
		return true;
	}

	if (parsed.type == Tcbm2sdProtocol::FAST_REQUEST_SET_DEVICE)
	{
		SetDeviceId(parsed.device);
		Error(ERROR_00_OK);
		PushDebugLine("U0> set device %u", parsed.device);
		return true;
	}

	fastRequest.track = parsed.track;
	fastRequest.sector = parsed.sector;
	fastRequest.blockCount = parsed.blockCount;
	std::memcpy(fastRequest.filename, parsed.filename, sizeof(fastRequest.filename));
	Error(ERROR_00_OK);

	switch (parsed.type)
	{
		case Tcbm2sdProtocol::FAST_REQUEST_FILENAME:
			fastRequest.type = FAST_REQ_FILENAME;
			PushDebugLine("U0 $1f filename [%s]", fastRequest.filename);
			break;
		case Tcbm2sdProtocol::FAST_REQUEST_TRACK_SECTOR:
			fastRequest.type = FAST_REQ_TRACK_SECTOR;
			PushDebugLine("U0 $3f T/S %u/%u", fastRequest.track, fastRequest.sector);
			break;
		case Tcbm2sdProtocol::FAST_REQUEST_BLOCK_READ:
			fastRequest.type = FAST_REQ_BLOCK_READ;
			PushDebugLine("U0 fast block read %u/%u count %u", fastRequest.track, fastRequest.sector, fastRequest.blockCount);
			break;
		case Tcbm2sdProtocol::FAST_REQUEST_BLOCK_WRITE:
			fastRequest.type = FAST_REQ_BLOCK_WRITE;
			PushDebugLine("U0 fast block write %u/%u count %u", fastRequest.track, fastRequest.sector, fastRequest.blockCount);
			break;
		default:
			Error(ERROR_30_SYNTAX_ERROR);
			break;
	}
	return true;
}

void TCBM_Commands::ApplyPendingFastFilename(u8 channel)
{
	if (fastRequest.type != FAST_REQ_FILENAME)
		return;

	Channel& ch = channels[channel];
	ch.Close();
	std::memset(ch.command, 0, sizeof(ch.command));

	if (fastRequest.filename[0] == '\0')
		return;

	ch.command[0] = '0';
	ch.command[1] = ':';
	size_t out = 2;
	for (size_t i = 0; out + 1 < sizeof(ch.command) && fastRequest.filename[i]; ++i)
		ch.command[out++] = static_cast<u8>(fastRequest.filename[i]);
	ch.command[out] = '\0';
	ch.open = false;
}

void TCBM_Commands::PrepareFastLoadError(u8 channel)
{
	Channel& ch = channels[channel];
	ch.open = false;
	ch.cursor = 0;
	ch.bytesSent = 0;
	ch.fileSize = 0;
	statusActive = false;
	directoryActive = false;
	fastCtx.initialised = false;
	fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
	fastCtx.status = TCBM_STATUS_SEND;
	tcbmState = TCBM_STATE_FASTLOAD;
	deviceRole = DEVICE_ROLE_TALK;
	fastRequest.type = FAST_REQ_NONE;
}

void TCBM_Commands::ReleaseTransferChannel(u8 channel)
{
    directoryStreams[channel].clear();
	Channel& ch = channels[channel];
	if (IsCbmImageModeActive())
		CloseCbmImageChannel(channel);
	ch.Close();
	ch.command[0] = '\0';
	ch.cursor = 0;
	ch.bytesSent = 0;
	ch.fileSize = 0;
	directoryActive = false;
	statusActive = false;
	fastRequest.type = FAST_REQ_NONE;
}

void TCBM_Commands::AbortStaleTransferKeepFastRequest(u8 channel)
{
	Channel& ch = channels[channel];
	if (IsCbmImageModeActive())
		CloseCbmImageChannel(channel);
	if (ch.open)
		ch.Close();
	ch.cursor = 0;
	ch.bytesSent = 0;
	ch.fileSize = 0;
	directoryActive = false;
	statusActive = false;
	fastCtx.initialised = false;
	fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
	fastCtx.status = TCBM_STATUS_OK;
	if (tcbmState != TCBM_STATE_IDLE && tcbmState != TCBM_STATE_OPEN)
	{
		tcbmState = TCBM_STATE_IDLE;
		deviceRole = DEVICE_ROLE_PASSIVE;
	}
}

void TCBM_Commands::FinaliseFastTransferState()
{
	ReleaseTransferChannel(secondaryAddress);
}

void TCBM_Commands::ServiceOpenState()
{
    while (tcbmState == TCBM_STATE_OPEN)
    {
        if (TCBM_Bus::IsReset())
        {
            ResetStateMachine();
            PrepareBrowseIdleBus();
            return;
        }

        u8 command = ReadTCBMCommandByte();
        if (command == 0)
        {
            if (!ReadTCBMCommandByteBlocking(command))
                return;
        }

        switch (command)
        {
            case TCBM_CODE_RECV:
            {
                u8 byte;
                if (ReadTCBMDataByteBlocking(byte))
                    AppendCommandByte(channels[activeChannel], byte);
                break;
            }

            case TCBM_CODE_COMMAND:
            {
                u8 data;
                if (!ReadTCBMDataByteBlocking(data))
                    return;

                if (data == CMD_UNLISTEN)
                {
                    FinaliseOpenState(activeChannel);
                    if (tcbmState == TCBM_STATE_OPEN)
                        tcbmState = TCBM_STATE_IDLE;
                    deviceRole = DEVICE_ROLE_PASSIVE;
                    return;
                }
                break;
            }

            default:
                return;
        }
    }
}

void TCBM_Commands::ServiceLoadState()
{
    Channel& ch = channels[secondaryAddress];

    while (tcbmState == TCBM_STATE_LOAD)
    {
        if (TCBM_Bus::IsReset())
        {
            ResetStateMachine();
            PrepareBrowseIdleBus();
            return;
        }

        u8 command = ReadTCBMCommandByte();
        if (command == 0)
        {
            if (!ReadTCBMCommandByteBlocking(command))
                return;
        }

        switch (command)
        {
            case TCBM_CODE_SEND:
            {
                if (!ch.open)
                {
                    WriteSerialPortByteWithStatus(0x0D, TCBM_STATUS_SEND);
                    tcbmState = TCBM_STATE_IDLE;
                    deviceRole = DEVICE_ROLE_PASSIVE;
                    return;
                }

                u8 byte = 0;
                u32 bytesRead = 0;
                if (IsCbmImageModeActive())
                {
                    if (!ReadCbmImageChannelByte(secondaryAddress, byte))
                    {
                        WriteSerialPortByte(0x0D, true);
                        CloseCbmImageChannel(secondaryAddress);
                        ch.open = false;
                        tcbmState = TCBM_STATE_IDLE;
                        deviceRole = DEVICE_ROLE_PASSIVE;
                        return;
                    }
                    bytesRead = 1;
                }
                else
                {
                    FRESULT res = f_read(&ch.file, &byte, 1, &bytesRead);
                    if (res != FR_OK)
                    {
                        WriteSerialPortByteWithStatus(0x0D, TCBM_STATUS_SEND);
                        Error(ERROR_74_DRlVE_NOT_READY);
                        ch.Close();
                        tcbmState = TCBM_STATE_IDLE;
                        deviceRole = DEVICE_ROLE_PASSIVE;
                        return;
                    }
                }

                if (bytesRead == 0)
                {
                    WriteSerialPortByte(0x0D, true);
                    if (IsCbmImageModeActive())
                        CloseCbmImageChannel(secondaryAddress);
                    ch.Close();
                    tcbmState = TCBM_STATE_IDLE;
                    deviceRole = DEVICE_ROLE_PASSIVE;
                    return;
                }

                bool eoi = false;
                if (IsCbmImageModeActive())
                    eoi = IsCbmImageChannelAtEof(secondaryAddress);
                else
                    eoi = (f_tell(&ch.file) >= ch.fileSize);
                WriteSerialPortByte(byte, eoi);
                if (eoi)
                {
                    ReleaseTransferChannel(secondaryAddress);
                    tcbmState = TCBM_STATE_IDLE;
                    deviceRole = DEVICE_ROLE_PASSIVE;
                    return;
                }
                break;
            }

            case TCBM_CODE_COMMAND:
            case TCBM_CODE_SECOND:
                if (HandleTransferBusCommand(command))
                    return;
                break;

            default:
                return;
        }
    }
}

void TCBM_Commands::ServiceSaveState()
{
    Channel& ch = channels[secondaryAddress];

    u8 command;
    if (!ReadTCBMCommandByteBlocking(command))
    {
        AbortBlockingTransfer("SAVE command");
        return;
    }

    if (command == TCBM_CODE_RECV)
    {
		if (!ch.open)
		{
			u8 discard;
			if (!ReadTCBMDataByteBlocking(discard, TCBM_STATUS_SEND))
			{
				AbortBlockingTransfer("SAVE rejected");
				return;
			}
			PushDebugLine("SAVE rejected byte");
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			return;
		}

        u8 byte;
        if (!ReadTCBMDataByteBlocking(byte, TCBM_STATUS_RECV))
        {
            AbortBlockingTransfer("SAVE data");
            return;
        }

        if (ch.cursor < sizeof(ch.buffer))
            ch.buffer[ch.cursor++] = byte;

        if (ch.WriteFull())
        {
            u32 written = 0;
            if (ch.imageFile) {
                if (!cbm_image_write_channel(secondaryAddress,ch.buffer,ch.cursor)) Error(cbm_image_error());
            } else if (f_write(&ch.file,ch.buffer,ch.cursor,&written)!=FR_OK || written!=ch.cursor) Error(ERROR_25_WRITE_ERROR);
            ch.cursor = 0;
        }
    }
    else if (command == TCBM_CODE_COMMAND)
    {
        u8 data;
        if (!ReadTCBMDataByteBlocking(data))
        {
            AbortBlockingTransfer("SAVE UNLISTEN");
            return;
        }

        if (data == CMD_UNLISTEN)
        {
            if (ch.cursor > 0)
            {
                u32 written = 0;
                if (ch.imageFile) {
                    if (!cbm_image_write_channel(secondaryAddress,ch.buffer,ch.cursor)) Error(cbm_image_error());
                } else if (f_write(&ch.file,ch.buffer,ch.cursor,&written)!=FR_OK || written!=ch.cursor) Error(ERROR_25_WRITE_ERROR);
                ch.cursor = 0;
            }
            if (secondaryAddress==1) CloseFile(secondaryAddress);
            tcbmState = TCBM_STATE_IDLE;
            deviceRole = DEVICE_ROLE_PASSIVE;
        }
    }
}

void TCBM_Commands::ServiceDirectoryState()
{
    Channel& ch = channels[secondaryAddress];

    u8 command;
    if (!ReadTCBMCommandByteBlocking(command))
    {
        AbortBlockingTransfer("DIR command");
        return;
    }

    if (command == TCBM_CODE_SEND)
    {
        if (ch.bytesSent < ch.cursor)
        {
            bool eoi = (ch.bytesSent == ch.cursor - 1);
            WriteSerialPortByte(directoryActive ? directoryStreams[secondaryAddress][ch.bytesSent++] : ch.buffer[ch.bytesSent++], eoi);
            if (eoi)
            {
                ReleaseTransferChannel(secondaryAddress);
                tcbmState = TCBM_STATE_IDLE;
                deviceRole = DEVICE_ROLE_PASSIVE;
            }
        }
        else
        {
            WriteSerialPortByte(0x0D, true);
            ReleaseTransferChannel(secondaryAddress);
            tcbmState = TCBM_STATE_IDLE;
            deviceRole = DEVICE_ROLE_PASSIVE;
        }
    }
    else if (command == TCBM_CODE_COMMAND)
    {
        HandleTransferBusCommand(command);
    }
    else if (command == TCBM_CODE_SECOND)
    {
        HandleTransferBusCommand(command);
    }
}

bool TCBM_Commands::HandleTransferBusCommand(u8 command)
{
    if (command == TCBM_CODE_SECOND)
    {
        u8 discard;
        if (!ReadTCBMDataByteBlocking(discard))
            return true;

        directoryActive=false; statusActive=false;
        tcbmState = TCBM_STATE_IDLE;
        deviceRole = DEVICE_ROLE_PASSIVE;
        PushDebugLine("Transfer aborted on stray SECOND $%02X", discard);
        return true;
    }

    if (command != TCBM_CODE_COMMAND)
        return false;

    u8 data;
    if (!ReadTCBMDataByteBlocking(data))
        return true;

    if (data == CMD_UNTALK || data == CMD_UNLISTEN)
    {
        directoryActive=false; statusActive=false;
        tcbmState = TCBM_STATE_IDLE;
        deviceRole = DEVICE_ROLE_PASSIVE;
        return true;
    }

    if (data == CMD_LISTEN || data == CMD_TALK)
    {
        directoryActive=false; statusActive=false;
        deviceRole = (data == CMD_LISTEN) ? DEVICE_ROLE_LISTEN : DEVICE_ROLE_TALK;

        u8 nextCommand;
        if (!ReadTCBMCommandByteBlocking(nextCommand))
        {
            AbortBlockingTransfer(data == CMD_LISTEN ? "LISTEN handoff" : "TALK handoff");
            return true;
        }

        if (nextCommand != TCBM_CODE_SECOND)
        {
            u8 discard;
            ReadTCBMDataByteBlocking(discard);
            tcbmState = TCBM_STATE_IDLE;
            deviceRole = DEVICE_ROLE_PASSIVE;
            PushDebugLine("Transfer handoff expected SECOND got $%02X", nextCommand);
            return true;
        }

        u8 secondary;
        if (!ReadTCBMDataByteBlocking(secondary))
        {
            AbortBlockingTransfer(data == CMD_LISTEN ? "LISTEN secondary" : "TALK secondary");
            return true;
        }

        if (data == CMD_LISTEN)
            HandleListenSecondary(secondary);
        else
            HandleTalkSecondary(secondary);
        PushDebugLine("Transfer handoff %s sec $%02X", data == CMD_LISTEN ? "LISTEN" : "TALK", secondary);
        return true;
    }

    PushDebugLine("Transfer command $%02X ignored", data);
    return false;
}

// send_data_stream(fast_mode=true) entry in tcbm2sd.ino: start from Kernal
// idle (DAV=1, ACK=1), wait DAV=0, then toggle ACK/DAV per byte (ytm fast
// extension — not in pagetable Kernal article).
bool TCBM_Commands::InitialiseFastHandshake(const char* stage)
{
	if (fastCtx.initialised)
		return true;

	fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
	fastCtx.status = TCBM_STATUS_OK;

	TCBM_Bus::SetDataInput();
	TCBM_Bus::SetStatus(TCBM_STATUS_OK);
	TCBM_Bus::AssertACK();

	if (!WaitForDAVState(false, stage))
		return false;

	fastCtx.initialised = true;
	return true;
}

bool TCBM_Commands::FastSendByte(u8 data)
{
	TCBM_Bus::SetData(data);
	TCBM_Bus::SetStatus(fastCtx.status);
	const Tcbm2sdProtocol::FastHandshakeStep step =
		Tcbm2sdProtocol::NextFastStep(fastCtx.sequence);
	// Some clients advance an IRQ-driven progress display while loading.
	// Pace only mounted images; direct SD browser reads retain full speed.
	const u32 delay=IsCbmImageModeActive()?options.FastloadByteDelayUs():0;
	if(delay)TCBM_Bus::WaitMicroSeconds(delay);
	if (step.ack)
		TCBM_Bus::AssertACK();
	else
		TCBM_Bus::ReleaseACK();

	return WaitForDAVState(step.expectedDav != 0, "FAST DAV", COMMAND_TIMEOUT_US);
}

bool TCBM_Commands::FastSendBlockByte(u8 data)
{
	return FastSendByte(data);
}

bool TCBM_Commands::FastReceiveBlockByte(u8& data)
{
	const Tcbm2sdProtocol::FastHandshakeStep step =
		Tcbm2sdProtocol::NextFastStep(fastCtx.sequence);
	if (!WaitForDAVState(step.expectedDav != 0, "FAST block write DAV", COMMAND_TIMEOUT_US))
		return false;

	TCBM_Bus::ReadBrowseMode();
	data = TCBM_Bus::GetPI_Data();
	// The caller writes the byte and completes final SD synchronization
	// before publishing status and ACK.
	return true;
}

// send_data_stream error/EOI exit: input mode, ACK=1, wait DAV=1 (Kernal idle).
bool TCBM_Commands::FinaliseFastHandshake()
{
	if (!fastCtx.initialised)
		return true;

	TCBM_Bus::SetStatus(fastCtx.status);
	TCBM_Bus::SetDataInput();
	TCBM_Bus::AssertACK();
	bool ok = WaitForDAVState(true, "FAST final DAV=1", COMMAND_TIMEOUT_US);
	TCBM_Bus::SetStatus(TCBM_STATUS_OK);
	fastCtx.initialised = false;
	fastCtx.status = TCBM_STATUS_OK;
	fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
	return ok;
}

bool TCBM_Commands::LoadFastByte(u8& data, bool& eoi)
{
	Channel& ch = channels[secondaryAddress];
	eoi = false;

	if (!ch.open)
	{
		fastCtx.status = TCBM_STATUS_SEND;
		return false;
	}

	if (IsCbmImageModeActive())
	{
		if (!ReadCbmImageChannelByte(secondaryAddress, data))
		{
			fastCtx.status = TCBM_STATUS_SEND;
			return false;
		}
		eoi = IsCbmImageChannelAtEof(secondaryAddress);
	}
	else
	{
		u32 bytesRead = 0;
		FRESULT res = f_read(&ch.file, &data, 1, &bytesRead);
		if (res != FR_OK || bytesRead == 0)
		{
			fastCtx.status = TCBM_STATUS_SEND;
			return false;
		}
		eoi = (f_tell(&ch.file) >= ch.fileSize);
	}

	fastCtx.status = eoi ? TCBM_STATUS_EOI : TCBM_STATUS_OK;
	return true;
}

bool TCBM_Commands::LoadFastDirectoryByte(u8& data, bool& eoi)
{
	Channel& ch = channels[secondaryAddress];
	eoi = false;

	if (ch.bytesSent < ch.cursor)
	{
		data = directoryActive ? directoryStreams[secondaryAddress][ch.bytesSent++] : ch.buffer[ch.bytesSent++];
		eoi = (ch.bytesSent >= ch.cursor);
		fastCtx.status = eoi ? TCBM_STATUS_EOI : TCBM_STATUS_OK;
		return true;
	}

	fastCtx.status = TCBM_STATUS_EOI;
	return false;
}

void TCBM_Commands::ServiceFastLoadState()
{
	if (!InitialiseFastHandshake("FAST load init"))
	{
		fastCtx.status = TCBM_STATUS_SEND;
		Error(ERROR_74_DRlVE_NOT_READY);
		FinaliseFastHandshake();
		FinaliseFastTransferState();
		tcbmState = TCBM_STATE_IDLE;
		deviceRole = DEVICE_ROLE_PASSIVE;
		return;
	}

	while (true)
	{
		if (TCBM_Bus::IsReset())
		{
			AbortBlockingTransfer("FAST load reset");
			return;
		}

		if (fastCtx.status != TCBM_STATUS_OK)
		{
			if (FinaliseFastHandshake())
			{
				FinaliseFastTransferState();
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			else
			{
				NoteTimeout("FAST load finalise");
				FinaliseFastTransferState();
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			return;
		}

		u8 data = 0;
		bool eoi = false;
		if (!LoadFastByte(data, eoi))
		{
			if (fastCtx.status == TCBM_STATUS_OK)
				fastCtx.status = TCBM_STATUS_EOI;
			continue;
		}

		if (!FastSendByte(data))
		{
			NoteTimeout("FAST load byte");
			fastCtx.status = TCBM_STATUS_SEND;
			Error(ERROR_74_DRlVE_NOT_READY);
			FinaliseFastHandshake();
			FinaliseFastTransferState();
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			return;
		}

		if (fastCtx.status == TCBM_STATUS_EOI)
		{
			// Next iteration will finalise handshake
			continue;
		}
	}
}

void TCBM_Commands::ServiceFastDirectoryState()
{
	if (!InitialiseFastHandshake("FAST dir init"))
	{
		fastCtx.status = TCBM_STATUS_SEND;
		Error(ERROR_74_DRlVE_NOT_READY);
		FinaliseFastHandshake();
		FinaliseFastTransferState();
		tcbmState = TCBM_STATE_IDLE;
		deviceRole = DEVICE_ROLE_PASSIVE;
		return;
	}

	while (true)
	{
		if (TCBM_Bus::IsReset())
		{
			AbortBlockingTransfer("FAST load reset");
			return;
		}

		if (fastCtx.status != TCBM_STATUS_OK)
		{
			if (FinaliseFastHandshake())
			{
				FinaliseFastTransferState();
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			else
			{
				NoteTimeout("FAST dir finalise");
				FinaliseFastTransferState();
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			return;
		}

		u8 data = 0;
		bool eoi = false;
		if (!LoadFastDirectoryByte(data, eoi))
		{
			if (fastCtx.status == TCBM_STATUS_OK)
				fastCtx.status = TCBM_STATUS_EOI;
			continue;
		}

		if (!FastSendByte(data))
		{
			NoteTimeout("FAST dir byte");
			fastCtx.status = TCBM_STATUS_SEND;
			Error(ERROR_74_DRlVE_NOT_READY);
			FinaliseFastHandshake();
			FinaliseFastTransferState();
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			return;
		}

		if (fastCtx.status == TCBM_STATUS_EOI)
			continue;
	}
}

void TCBM_Commands::ServiceFastBlockReadState()
{
	if (!InitialiseFastHandshake("FAST block read init"))
	{
		fastCtx.status = TCBM_STATUS_SEND;
		Error(ERROR_74_DRlVE_NOT_READY);
		cbm_image_block_io_end();
		FinaliseFastHandshake();
		tcbmState = TCBM_STATE_IDLE;
		deviceRole = DEVICE_ROLE_PASSIVE;
		return;
	}

	while (true)
	{
		if (TCBM_Bus::IsReset())
		{
			cbm_image_block_io_end();
			AbortBlockingTransfer("FAST block read reset");
			return;
		}

		if (fastCtx.status != TCBM_STATUS_OK)
		{
			cbm_image_block_io_end();
			if (FinaliseFastHandshake())
			{
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			else
			{
				NoteTimeout("FAST block read finalise");
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			return;
		}

		u8 data = 0;
		if (!cbm_image_block_io_read_byte(data))
		{
			fastCtx.status = TCBM_STATUS_SEND;
			Error(ERROR_74_DRlVE_NOT_READY);
			continue;
		}

		if (blockIoBytesRemaining > 0)
			--blockIoBytesRemaining;
		if (blockIoBytesRemaining == 0)
			fastCtx.status = TCBM_STATUS_EOI;

		if (!FastSendBlockByte(data))
		{
			NoteTimeout("FAST block read byte");
			fastCtx.status = TCBM_STATUS_SEND;
			Error(ERROR_74_DRlVE_NOT_READY);
			cbm_image_block_io_end();
			FinaliseFastHandshake();
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			return;
		}

		if (fastCtx.status == TCBM_STATUS_EOI)
			continue;
	}
}

void TCBM_Commands::ServiceFastBlockWriteState()
{
	if (!fastCtx.initialised)
	{
		fastCtx.sequence = Tcbm2sdProtocol::BeginFastWrite();
		fastCtx.status = TCBM_STATUS_OK;
		TCBM_Bus::SetDataInput();
		TCBM_Bus::SetStatus(TCBM_STATUS_OK);
		TCBM_Bus::AssertACK();
		fastCtx.initialised = true;
	}

	while (true)
	{
		if (TCBM_Bus::IsReset())
		{
			cbm_image_block_io_end();
			AbortBlockingTransfer("FAST block write reset");
			return;
		}

		if (fastCtx.status != TCBM_STATUS_OK)
		{
			cbm_image_block_io_end();
			if (FinaliseFastHandshake())
			{
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			else
			{
				NoteTimeout("FAST block write finalise");
				tcbmState = TCBM_STATE_IDLE;
				deviceRole = DEVICE_ROLE_PASSIVE;
			}
			return;
		}

		u8 data = 0;
		// The writer samples STATUS immediately after ACK. EOI therefore has
		// to accompany the final byte, exactly as in state_fastblock().
		if (blockIoBytesRemaining == 1)
			fastCtx.status = TCBM_STATUS_EOI;
		if (!FastReceiveBlockByte(data))
		{
			NoteTimeout("FAST block write byte");
			fastCtx.status = TCBM_STATUS_SEND;
			Error(ERROR_74_DRlVE_NOT_READY);
			cbm_image_block_io_end();
			FinaliseFastHandshake();
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
			return;
		}

		if (!cbm_image_block_io_write_byte(data))
		{
			fastCtx.status = TCBM_STATUS_SEND;
			Error(ERROR_25_WRITE_ERROR);
		}
		else if (blockIoBytesRemaining > 0)
			--blockIoBytesRemaining;

		const bool finished = !blockIoBytesRemaining;
		if (finished)
		{
			if (!cbm_image_block_io_end())
			{
				fastCtx.status = TCBM_STATUS_SEND;
				Error(ERROR_25_WRITE_ERROR);
			}
			lastFastWriteByte = data;
			fastWriteFinalPending = true;
			fastCtx.initialised = false;
			tcbmState = TCBM_STATE_IDLE;
			deviceRole = DEVICE_ROLE_PASSIVE;
		}

		TCBM_Bus::SetStatus(fastCtx.status);
		if (fastCtx.sequence.ack)
			TCBM_Bus::AssertACK();
		else
			TCBM_Bus::ReleaseACK();
		if (finished)
			return;
	}
}

bool TCBM_Commands::PrepareFastBlockRead()
{
	if (!cbm_image_is_mounted() && !EnsureCbmImageModeFromMounted())
	{
		Error(ERROR_74_DRlVE_NOT_READY);
		fastRequest.type = FAST_REQ_NONE;
		return false;
	}

	u32 bytes = 0;
	if (!cbm_image_block_io_begin(fastRequest.track, fastRequest.sector, fastRequest.blockCount, bytes, false))
	{
		Error(ERROR_74_DRlVE_NOT_READY);
		fastRequest.type = FAST_REQ_NONE;
		return false;
	}

	u8 track = fastRequest.track;
	u8 sector = fastRequest.sector;
	u8 count = fastRequest.blockCount;
	blockIoBytesRemaining = bytes;
	fastRequest.type = FAST_REQ_NONE;

	fastCtx.initialised = false;
	fastCtx.sequence = Tcbm2sdProtocol::BeginFastRead();
	fastCtx.status = TCBM_STATUS_OK;
	tcbmState = TCBM_STATE_FAST_BLOCKREAD;
	PushDebugLine("FAST BLOCK READ %u/%u x%u (%u bytes)", track, sector, count, bytes);
	return true;
}

bool TCBM_Commands::PrepareFastBlockWrite()
{
	if (!cbm_image_is_mounted() && !EnsureCbmImageModeFromMounted())
	{
		Error(ERROR_74_DRlVE_NOT_READY);
		fastRequest.type = FAST_REQ_NONE;
		return false;
	}

	u32 bytes = 0;
	if (!cbm_image_block_io_begin(fastRequest.track, fastRequest.sector, fastRequest.blockCount, bytes, true))
	{
		Error(ERROR_74_DRlVE_NOT_READY);
		fastRequest.type = FAST_REQ_NONE;
		return false;
	}

	u8 track = fastRequest.track;
	u8 sector = fastRequest.sector;
	u8 count = fastRequest.blockCount;
	blockIoBytesRemaining = bytes;
	fastRequest.type = FAST_REQ_NONE;

	fastCtx.initialised = false;
	fastCtx.sequence = Tcbm2sdProtocol::BeginFastWrite();
	fastCtx.status = TCBM_STATUS_OK;
	tcbmState = TCBM_STATE_FAST_BLOCKWRITE;
	PushDebugLine("FAST BLOCK WRITE %u/%u x%u (%u bytes)", track, sector, count, bytes);
	return true;
}

bool TCBM_Commands::PreparePendingFastBlockTransfer()
{
	if (fastRequest.type == FAST_REQ_BLOCK_READ)
		return PrepareFastBlockRead();
	if (fastRequest.type == FAST_REQ_BLOCK_WRITE)
		return PrepareFastBlockWrite();
	return false;
}

bool TCBM_Commands::PreparePendingFastTransfer(u8 channel)
{
	if (fastRequest.type == FAST_REQ_FILENAME || fastRequest.type == FAST_REQ_TRACK_SECTOR)
		return PrepareLoadChannel(channel, true);
	return PreparePendingFastBlockTransfer();
}

bool TCBM_Commands::IsPendingFastBlockTransfer() const
{
	return tcbmState == TCBM_STATE_FAST_BLOCKREAD
		|| tcbmState == TCBM_STATE_FAST_BLOCKWRITE;
}

bool TCBM_Commands::ShouldHandoffEmulationFastTalk() const
{
	if (IsPendingFastBlockTransfer())
		return true;
	if (fastRequest.type != FAST_REQ_NONE)
		return true;
	// fastdir uses OPEN "$" + TALK 0x7x with no U0 / fastRequest
	if (mountedImagePath[0] != '\0' || cbm_image_is_mounted())
		return true;
	return false;
}

void TCBM_Commands::CompleteEmulationSecondaryCommandAck()
{
	// ROM at $C0E4 has already read the TALK secondary from DIO; finish the
	// tail of tcbm_read_data() so the bus returns to pagetable step 0.
	TCBM_Bus::SetDataInput();
	TCBM_Bus::SetStatus(TCBM_STATUS_OK);
	TCBM_Bus::AssertACK();
	if (!WaitForDAVState(true, "emu sec DAV=1"))
	{
		PushDebugLine("emu sec ack timeout");
		return;
	}
	TCBM_Bus::SetStatus(TCBM_STATUS_OK);
	TCBM_Bus::AssertACK();
	TCBM_Bus::ReadBrowseMode();
}

bool TCBM_Commands::WriteSerialPortByte(u8 data, bool eoi)
{
    return WriteSerialPortByteWithStatus(data, eoi ? TCBM_STATUS_EOI : TCBM_STATUS_OK);
}

// tcbm_write_data() — device sends a byte to the controller after TCBM_CODE_RECV
// (pagetable "Receiving Bytes" steps 4-14): wait DAV=0, drive DIO+ST, ACK=1,
// wait DAV=1, release DIO+ST, ACK=0, wait DAV=0, ACK=1, wait DAV=1 (idle).
bool TCBM_Commands::WriteSerialPortByteWithStatus(u8 data, u8 status)
{
    if (captureOutput)
    {
        directoryStreams[captureChannel].push_back(data);
        return false;
    }

    debugWriteStep = 1;
    std::snprintf(debugWriteBuffer, sizeof(debugWriteBuffer), "$%02X st=$%02X", data, status);

    if (!WaitForDAVState(false, "DAV=0 (recv step 4)"))
        return true;

    TCBM_Bus::SetData(data);
    TCBM_Bus::SetStatus(status);
    TCBM_Bus::AssertACK();

    debugWriteStep = 2;
    std::snprintf(debugWriteBuffer, sizeof(debugWriteBuffer), "DATA=$%02X ACK=1", data);

    if (!WaitForDAVState(true, "DAV=1 (recv step 8)"))
        return true;

    TCBM_Bus::SetDataInput();
    TCBM_Bus::SetStatus(TCBM_STATUS_OK);
    TCBM_Bus::ReleaseACK();

    debugWriteStep = 3;
    std::snprintf(debugWriteBuffer, sizeof(debugWriteBuffer), "ACK=0 (recv step 11)");

    if (!WaitForDAVState(false, "DAV=0 (recv step 12)"))
        return true;

    TCBM_Bus::AssertACK();
    if (!WaitForDAVState(true, "DAV=1 (recv step 14)"))
        return true;

    debugWriteStep = 4;
    std::snprintf(debugWriteBuffer, sizeof(debugWriteBuffer), "COMPLETE");

    return false;
}

void TCBM_Commands::LoadFile()
{
    ServiceLoadState();
}

void TCBM_Commands::SaveFile()
{
    ServiceSaveState();
}

void TCBM_Commands::LoadDirectory()
{
    ServiceDirectoryState();
}

void TCBM_Commands::RequestPopDir()
{
    // Defer POP_DIR so SimulateIECUpdate can return it once we're back in browse mode
    pendingPopDir = true;
    // Cancel any pending image selection so we don't auto-mount again
    selectedImageName[0] = 0;
    filInfoSelectedImage.fname[0] = 0;
}

void TCBM_Commands::MirrorEmulationOpenCommand(u8 channel, const u8* data, size_t length)
{
	if (channel >= 15)
		return;

	Channel& ch = channels[channel];
	AbortStaleTransferKeepFastRequest(channel);

	length=Tcbm2sdProtocol::DosTextLength(data,length);
	while(length && data[length-1]==13)--length;

	size_t copyLen = std::min(length, sizeof(ch.command) - 1);
	std::memcpy(ch.command, data, copyLen);
	ch.command[copyLen] = '\0';
	ch.cursor = 0;
	ch.bytesSent = 0;
	PushDebugLine("EMU OPEN mirror ch:%u cmd:%s",
		channel, reinterpret_cast<const char*>(ch.command));
}

bool TCBM_Commands::InterceptEmulationU0Command(const u8* data, size_t length)
{
	if (length < 2 || data[0] != 'U' || data[1] != '0')
		return false;

	EnsureCbmImageModeFromMounted();
	AbortStaleTransferKeepFastRequest(0);

	Channel& ch = channels[15];
	ch.cursor = 0;
	size_t copyLen = std::min(length, sizeof(ch.buffer));
	std::memcpy(ch.buffer, data, copyLen);
	ch.cursor = static_cast<u32>(copyLen);
	if (HandleU0Command(ch))
	{
		if (!PreparePendingFastTransfer(0) && fastRequest.type != FAST_REQ_NONE)
			channels[0].command[0] = '\0';
	}
	return true;
}

void TCBM_Commands::HandleEmulationFastTalkHandoff(u8 channel)
{
	bool imageReady = EnsureCbmImageModeFromMounted();
	secondaryAddress = channel;
	const bool fastMode = true;
	if (channel != 15)
		AbortStaleTransferKeepFastRequest(channel);
	PushDebugLine("EMU FAST TALK ch:%u req:%u cmd:%s image:%u mounted:%u",
		channel,
		static_cast<unsigned>(fastRequest.type),
		reinterpret_cast<const char*>(channels[channel].command),
		static_cast<unsigned>(imageReady),
		static_cast<unsigned>(cbm_image_is_mounted()));

	if (channel == 15)
	{
		PrepareStatusResponse(fastMode);
	}
	else
	{
		Channel& ch = channels[channel];
		if (fastMode && fastRequest.type != FAST_REQ_NONE)
		{
			PrepareLoadChannel(channel, true);
		}
		else if (ch.command[0] == '$' || (channel == 0 && ch.command[0] == '\0'))
		{
			if (ch.command[0] != '$')
			{
				ch.command[0] = '$';
				ch.command[1] = '\0';
			}
			PushDebugLine("EMU FAST DIR ch:%u req:%u", channel, static_cast<unsigned>(fastRequest.type));
			PrepareDirectoryResponse(channel, fastMode);
		}
		else if (ch.command[0] != '\0' || ch.open)
		{
			PushDebugLine("EMU FAST LOAD ch:%u cmd:%s open:%u",
				channel, reinterpret_cast<const char*>(ch.command), static_cast<unsigned>(ch.open));
			PrepareLoadChannel(channel, fastMode);
		}
		else
		{
			PushDebugLine("EMU FAST TALK no file ch:%u req:%u", channel, static_cast<unsigned>(fastRequest.type));
			Error(ERROR_62_FILE_NOT_FOUND);
			PrepareFastLoadError(channel);
		}
	}
}

void TCBM_Commands::RestoreAfterEmulationFastHandoff()
{
	if (mountedImagePath[0] != '\0' && PathUsesSectorEmulation(mountedImagePath))
		DeactivateCbmImageMode();
}

void TCBM_Commands::RunBrowserModeTransferUntilIdle()
{
	m6523* savedTpi = TCBM_Bus::TPI;
	TCBM_Bus::TPI = 0;
	PrepareBrowseIdleBus();
	PushDebugLine("FAST handoff run state:%s", GetStateName());

	while (IsTransferActive())
	{
		if (TCBM_Bus::IsReset())
		{
			AbortBlockingTransfer("FAST handoff reset");
			break;
		}
		SimulateIECUpdate();
	}

	RestoreAfterEmulationFastHandoff();
	PushDebugLine("FAST handoff done state:%s mounted:%u",
		GetStateName(), static_cast<unsigned>(cbm_image_is_mounted()));

	TCBM_Bus::TPI = savedTpi;
	if (savedTpi)
		TCBM_Bus::port = savedTpi->GetPortA();
	TCBM_Bus::RefreshOuts1551();
	PrepareBrowseIdleBus();
}
