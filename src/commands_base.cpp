// Pi1551 - Shared SD browser command handling
// Copyright(C) 2024-2026 Maciej Witkowiak
//
// This file is part of Pi1541.
// 
// Pi1541 is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
// 
// Pi1541 is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
// 
// You should have received a copy of the GNU General Public License
// along with Pi1541. If not, see <http://www.gnu.org/licenses/>.

#include "commands_base.h"
#include "tcbm2sd_protocol.h"
#include "cbm_diskimage.h"
#include "defs.h"
#include "ff.h"
#include "DiskImage.h"
#include "Petscii.h"
#include "FileBrowser.h"
#include "Timer.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <algorithm>

extern unsigned versionMajor;
extern unsigned versionMinor;

extern void Reboot_Pi();
extern void SwitchDrive(const char* drive);
extern int numberOfUSBMassStorageDevices;
extern void DisplayMessage(int x, int y, bool LCD, const char* message, u32 textColour, u32 backgroundColour);

#define DRIVE_NAME_OFFSET_IN_DIR_HEADER 8
static u8 DirectoryHeader[] =
{
	1, 4,	// BASIC start address
	1, 1,	// next line pointer
	0, 0,	// line number 0
	0x12,	// Reverse on
	0x22,	// Quote
	'P', 'I', '1', '5', '4', '1', ' ', 'V', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', // Name (will be updated by SetHeaderVersion)
	0x22,	// Quote
	0x20,	// Space
	'P', 'I', ' ', '2', 'A',	// ID, Dos Disk 2A
	00
};

static const u8 DirectoryBlocksFree[] = {
	1, 1,	// Next line pointer
	0, 0,	// 16bit free blocks value
	'B', 'L', 'O', 'C', 'K', 'S', ' ', 'F', 'R', 'E', 'E', '.',
	0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
	0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00
};

static const u8 filetypes[] = {
	'D', 'E', 'L', // 0
	'S', 'E', 'Q', // 1
	'P', 'R', 'G', // 2
	'U', 'S', 'R', // 3
	'R', 'E', 'L', // 4
	'C', 'B', 'M', // 5
	'D', 'I', 'R', // 6
};

// TODO: When we have different file types we then need to detect these type of wildcards:
// *=S selects only sequential files
// *=P selects program files
// *=R selects relative files
// *=U selects user-files

// ErrorMessage is now a member variable

void Commands_Base::SetHeaderVersion()
{
	// Build "PI1551 V01.90" (or similar) padded to 16 characters between the quotes
	char nameField[17];
	snprintf(nameField, sizeof(nameField), "%s V%02u.%02u", PI_DRIVE_NAME, versionMajor, versionMinor);

	u8* ptr = DirectoryHeader + DRIVE_NAME_OFFSET_IN_DIR_HEADER;
	memset(ptr, ' ', 16);
	size_t len = std::min<size_t>(strlen(nameField), static_cast<size_t>(16));
	memcpy(ptr, nameField, len);
}

void Commands_Base::Error(u8 errorCode, u8 track, u8 sector)
{
	const char* msg = "UNKNOWN";
	switch (errorCode)
	{
		case ERROR_00_OK:
			msg = " OK";
		break;
		case 1: msg="FILES SCRATCHED"; break;
        case 26: msg="WRITE PROTECT ON"; break;
        case 64: msg="FILE TYPE MISMATCH"; break;
        case 71: msg="DIRECTORY ERROR"; break;
        case 72: msg="DISK FULL"; break;
        case ERROR_25_WRITE_ERROR:
			msg = "WRITE ERROR";
		break;
		case ERROR_73_DOSVERSION:
			Tcbm2sdProtocol::FormatDosVersionStatus(errorMessage, sizeof(errorMessage),
				PI_DRIVE_NAME, versionMajor, versionMinor, track, sector);
			errorLength = static_cast<u8>(strlen(errorMessage));
			return;
		break;
		case ERROR_30_SYNTAX_ERROR:
		case ERROR_31_SYNTAX_ERROR:
		case ERROR_32_SYNTAX_ERROR:
		case ERROR_33_SYNTAX_ERROR:
		case ERROR_34_SYNTAX_ERROR:
			msg = "SYNTAX ERROR";
		break;
		case ERROR_39_FILE_NOT_FOUND:
			msg = "FILE NOT FOUND";
		break;
		case ERROR_62_FILE_NOT_FOUND:
			msg = "FILE NOT FOUND";
		break;
		case ERROR_63_FILE_EXISTS:
			msg = "FILE EXISTS";
		break;
		case ERROR_70_NO_CHANNEL:
			msg = "NO CHANNEL";
		break;
		default:
			DEBUG_LOG("EC=%d?\r\n", errorCode);
		break;
	}
	snprintf(errorMessage, sizeof(errorMessage)-1, "%02d,%s,%02d,%02d\r", errorCode, msg, track, sector);
	errorLength = static_cast<u8>(strlen(errorMessage));
}

static inline bool IsDirectory(FILINFO& filInfo)
{
	return (filInfo.fattrib & AM_DIR) == AM_DIR;
}

void Commands_Base::Channel::Close()
{
	if (imageFile) { Finish(); cbm_image_close_channel(imageChannel); }
	if (open && !imageFile)
	{
		if (writing)
		{
			u32 bytesWritten;
			if (f_write(&file, buffer, cursor, &bytesWritten) != FR_OK)
			{
			}
		}
		f_close(&file);
		open = false;
	}
	open = false;
	imageFile = false;
	cursor = 0;
	bytesSent = 0;
}

Commands_Base::Commands_Base()
{
	deviceID = 8;
	currentDeviceIndex = 0;
	mountedImagePath[0] = 0;
	swapListPath[0] = 0;
	Reset();
	starFileName = 0;
	displayingDevices = false;
	lowercaseBrowseModeFilenames = false;
	newDiskType = DiskImage::D64;
	imageListingMode = 1;
	wildcardMatchTail = true;
	extensionHiding = false;
	clockSet = false;
	clockBaseTicks = 0;
	clockBaseSeconds = 0;
}

u32 Commands_Base::ClockTicks() const
{
	return TimerGetTicks();
}

void Commands_Base::ClearPendingImageSelection()
{
	selectedImageName[0] = 0;
	filInfoSelectedImage.fname[0] = 0;
}

bool Commands_Base::Channel::Finish()
{
	if (!open) return true;
	if (imageFile) {
        if (writing && cursor && !cbm_image_write_channel(imageChannel,buffer,cursor)) return false;
        cursor=0;
        if (!cbm_image_finish_channel(imageChannel)) return false;
        cbm_image_close_channel(imageChannel);
        open=false; imageFile=false; return true;
    }
	if (writing && cursor) {
		UINT written = 0;
		FRESULT result = f_write(&file, buffer, cursor, &written);
		if (written > cursor) return false;
		memmove(buffer, buffer + written, cursor - written);
		cursor -= written;
		if (result != FR_OK || cursor) return false;
	}
	if (f_sync(&file) != FR_OK || f_close(&file) != FR_OK) return false;
	open = false;
	return true;
}
bool Commands_Base::FinishFiles()
{
	for (unsigned i = 0; i < 15; ++i) {
		if (!channels[i].Finish()) return false;
	}
	return true;
}

void Commands_Base::Reset(void)
{
	receivedCommand = false;
	receivedEOI = false;
	secondaryAddress = 0;
	ClearPendingImageSelection();
	lastOpenPath[0] = 0;
	atnSequence = ATN_SEQUENCE_IDLE;
	deviceRole = DEVICE_ROLE_PASSIVE;
	commandCode = 0;
	Error(ERROR_00_OK);
	CloseAllChannels();
}

void Commands_Base::CloseAllChannels()
{
	for (int i = 0; i < 15; ++i)
	{
		channels[i].Close();
	}
}

void Commands_Base::SetMountedDiskImagePath(const char* path)
{
	if (!path || path[0] == '\0')
	{
		mountedImagePath[0] = '\0';
		return;
	}

	if (path[0] == '/' || (path[0] >= '0' && path[0] <= '9' && path[1] == ':'))
	{
		strncpy(mountedImagePath, path, sizeof(mountedImagePath) - 1);
		mountedImagePath[sizeof(mountedImagePath) - 1] = '\0';
		return;
	}

	char cwd[256];
	if (f_getcwd(cwd, sizeof(cwd)) == FR_OK)
	{
		size_t cwdLen = strlen(cwd);
		if (cwdLen > 0 && cwd[cwdLen - 1] == '/')
			snprintf(mountedImagePath, sizeof(mountedImagePath), "%s%s", cwd, path);
		else
			snprintf(mountedImagePath, sizeof(mountedImagePath), "%s/%s", cwd, path);
	}
	else
	{
		strncpy(mountedImagePath, path, sizeof(mountedImagePath) - 1);
		mountedImagePath[sizeof(mountedImagePath) - 1] = '\0';
	}
}

bool Commands_Base::PathUsesQuasiMountOnly(const char* path)
{
	return CbmImagePathQuasiMountOnly(path);
}

bool Commands_Base::PathUsesSectorEmulation(const char* path)
{
	if (PathUsesQuasiMountOnly(path))
		return false;

	CbmImageType type = CbmImagePathGetType(path);
	if (type == CBM_IMG_D64 || type == CBM_IMG_D64_40 || type == CBM_IMG_D64_42)
		return true;

	return DiskImage::IsDiskImageExtention(path);
}

bool Commands_Base::IsCdMountableImage(const char* path)
{
	return PathUsesQuasiMountOnly(path) || PathUsesSectorEmulation(path);
}

bool Commands_Base::MountDiskImageFromCd(const char* path, const FILINFO& filInfo)
{
	if (PathUsesQuasiMountOnly(path))
	{
		SetMountedDiskImagePath(path);
		if (!ActivateCbmImageMode(mountedImagePath))
		{
			Error(ERROR_62_FILE_NOT_FOUND);
			return false;
		}
		selectedImageName[0] = '\0';
		filInfoSelectedImage = filInfo;
		updateAction = REFRESH;
		return true;
	}

	if (PathUsesSectorEmulation(path))
	{
		DeactivateCbmImageMode();
		strcpy((char*)selectedImageName, path);
		SetMountedDiskImagePath(path);
		filInfoSelectedImage = filInfo;
		return true;
	}

	Error(ERROR_62_FILE_NOT_FOUND);
	return false;
}

void Commands_Base::DeactivateCbmImageMode()
{
    CloseAllChannels();
	cbm_image_unmount();
}

bool Commands_Base::ExitQuasiMountIfActive()
{
	if (!cbm_image_is_mounted())
		return false;
	const bool quasiMount = PathUsesQuasiMountOnly(mountedImagePath);
	DeactivateCbmImageMode();
	if (quasiMount)
		mountedImagePath[0] = '\0';
	return true;
}

bool Commands_Base::ActivateCbmImageMode(const char* path)
{
	return cbm_image_mount(path);
}

bool Commands_Base::EnsureCbmImageModeFromMounted()
{
	if (cbm_image_is_mounted())
		return true;
	if (mountedImagePath[0] == '\0')
		return false;
	return ActivateCbmImageMode(mountedImagePath);
}

bool Commands_Base::IsCbmImageModeActive() const
{
	return cbm_image_is_mounted();
}

u32 Commands_Base::GetCbmImageChannelFileSize(u8 channel) const
{
	return cbm_image_channel_file_size(channel);
}

u32 Commands_Base::GetCbmImageChannelPosition(u8 channel) const
{
	return cbm_image_channel_position(channel);
}

bool Commands_Base::IsCbmImageChannelAtEof(u8 channel) const
{
	return cbm_image_channel_at_eof(channel);
}

void Commands_Base::SetCbmImageChannelPosition(u8 channel, u32 position)
{
	cbm_image_set_channel_position(channel, position);
}

bool Commands_Base::ReadCbmImageChannelByte(u8 channel, u8& data)
{
	return cbm_image_read_channel_byte(channel, data);
}

void Commands_Base::CloseCbmImageChannel(u8 secondary)
{
	cbm_image_close_channel(secondary);
}

void Commands_Base::AppendDirectoryStream(Channel& channel, const u8* data, size_t length)
{
	while (length > 0)
	{
		size_t space = sizeof(channel.buffer) - channel.cursor;
		if (space == 0)
		{
			SendBuffer(channel, false);
			space = sizeof(channel.buffer) - channel.cursor;
		}
		size_t copy = length < space ? length : space;
		memcpy(channel.buffer + channel.cursor, data, copy);
		channel.cursor += static_cast<u32>(copy);
		data += copy;
		length -= copy;
		if (channel.cursor >= sizeof(channel.buffer) - 64)
			SendBuffer(channel, false);
	}
}

void Commands_Base::AppendCbmImageDirLine(Channel& channel, const u8* rawEntry)
{
	u16 size = static_cast<u16>(rawEntry[28] | (rawEntry[29] << 8));
	u8 type = rawEntry[0] & 7;
	bool unclosed = !(rawEntry[0] & 0x80);
	bool locked = rawEntry[0] & 0x40;
	static const char* const ftype[] = { "DEL", "SEQ", "PRG", "USR", "REL", "CBM", "DIR", "???" };

	u8 line[64];
	size_t i = 0;
	line[i++] = 1;
	line[i++] = 1;
	line[i++] = size & 0xff;
	line[i++] = size >> 8;
	if (size < 10)
		line[i++] = ' ';
	if (size < 100)
		line[i++] = ' ';
	if (size < 1000)
		line[i++] = ' ';
	if (size < 10000)
		line[i++] = ' ';
	line[i++] = '"';
	int c = 0;
	for (; c < 16 && rawEntry[3 + c] != 0xa0; ++c)
		line[i++] = rawEntry[3 + c];
	line[i++] = '"';
	for (; c < 16; ++c)
		line[i++] = ' ';
	line[i++] = unclosed ? static_cast<u8>('*') : static_cast<u8>(' ');
	memcpy(line + i, ftype[type & 7], 3);
	i += 3;
	line[i++] = locked ? static_cast<u8>('<') : static_cast<u8>(' ');
	line[i++] = ' ';
	line[i++] = 0;
	AppendDirectoryStream(channel, line, i);
}

void Commands_Base::LoadCbmImageDirectory()
{
	Channel& channel = channels[0];
	CbmFsImage* di = cbm_image_get_fs();
	if (!di)
	{
		Error(ERROR_74_DRlVE_NOT_READY);
		return;
	}

	channel.cursor = 0;
	channel.bytesSent = 0;
	cbm_image_reset_dir_entry_serial();

	u8 header[48];
	size_t hi = 0;
	header[hi++] = 1;
	header[hi++] = 4;
	header[hi++] = 1;
	header[hi++] = 1;
	header[hi++] = 0;
	header[hi++] = 0;
	header[hi++] = 0x12;
	header[hi++] = '"';
	u8* title = cbm_di_title(di);
	for (int t = 0; t < 16; ++t)
	{
		u8 c = title[t];
		header[hi++] = c == 0xa0 ? static_cast<u8>(' ') : c;
	}
	header[hi++] = '"';
	header[hi++] = ' ';
	memcpy(header + hi, title + 18, 5);
	hi += 5;
	for (size_t j = 8; j < hi; ++j)
	{
		if (header[j] == 0xa0)
			header[j] = ' ';
	}
	header[hi++] = 0;
	AppendDirectoryStream(channel, header, hi);

	CbmImageFile* dirFile = cbm_di_open(di, "$", CBM_T_PRG);
	if (dirFile)
	{
		u8 skip[254];
		cbm_di_read(dirFile, skip, sizeof(skip));

		u8 entry[32];
		for (;;)
		{
			u8 chunk = 32;
			u8 serial = cbm_image_dir_entry_serial() + 1;
			if (serial == 8)
			{
				chunk = 30;
				serial = 0;
			}
			cbm_image_set_dir_entry_serial(serial);
			int got = cbm_di_read(dirFile, entry, chunk);
			if (got < 30)
				break;
			if (entry[0] == 0)
				continue;
			AppendCbmImageDirLine(channel, entry);
		}
		cbm_di_close(dirFile);
	}

	memcpy(channel.buffer + channel.cursor, DirectoryBlocksFree, sizeof(DirectoryBlocksFree));
	channel.buffer[channel.cursor + 2] = di->blocksfree & 0xff;
	channel.buffer[channel.cursor + 3] = (di->blocksfree >> 8) & 0xff;
	channel.cursor += sizeof(DirectoryBlocksFree);
	channel.filInfo.fsize = channel.bytesSent + channel.cursor;
	channel.fileSize = static_cast<u32>(channel.filInfo.fsize);
	SendBuffer(channel, true);
}

static bool CopyFile(char* filenameNew, char* filenameOld, bool concatenate)
{
	FRESULT res;
	FIL fpIn;
	bool success = false;
	res = f_open(&fpIn, filenameOld, FA_READ);
	if (res == FR_OK)
	{
		FIL fpOut;
		u8 mode = FA_WRITE;
		if (!concatenate) mode |= FA_CREATE_ALWAYS;
		else mode |= FA_OPEN_APPEND;

		res = f_open(&fpOut, filenameNew, mode);
		if (res == FR_OK)
		{
			char buffer[1024];
			u32 bytes;

			success = true;
			do
			{
				f_read(&fpIn, buffer, sizeof(buffer), &bytes);
				if (bytes > 0)
				{
					// TODO: Should check for disk full.
					if (f_write(&fpOut, buffer, bytes, &bytes) != FR_OK)
					{
						success = false;
						break;
					}
				}
			} while (bytes != 0);

			f_close(&fpOut);
		}
		f_close(&fpIn);
	}
	return success;
}

static const char* ParseName(const char* text, char* name, bool convert, bool includeSpace = false)
{
	char* ptrOut = name;
	const char* ptr = text;
	*name = 0;

	if (isspace(*ptr & 0x7f) || *ptr == ',' || *ptr == '=' || *ptr == ':')
	{
		ptr++;
	}

	// TODO: Should not do this - should use command length to test for the end of a command (use indicies instead of pointers?)
	while (*ptr != '\0')
	{
		if (!isspace(*ptr & 0x7f))
			break;
		ptr++;
	}
	if (*ptr != 0)
	{
		while (*ptr != '\0')
		{
			if ((!includeSpace && isspace(*ptr & 0x7f)) || *ptr == ',' || *ptr == '=' || *ptr == ':')
				break;
			if (convert) *ptrOut++ = petscii2ascii(*ptr++);
			else *ptrOut++ = *ptr++;
		}
	}
	*ptrOut = 0;
	return ptr;
}

static const char* ParseNextName(const char* text, char* name, bool convert)
{
	char* ptrOut = name;
	const char* ptr;
	*name = 0;

	// TODO: looking for these is bad for binary parameters (binary parameter commands should not come through here)
	ptr = strchr(text, ':');
	if (ptr == 0) ptr = strchr(text, '=');
	if (ptr == 0) ptr = strchr(text, ',');

	if (ptr)
		return ParseName(ptr, name, convert);
	*ptrOut = 0;
	return ptr;
}

static bool ParseFilenames(const char* text, char* filenameA, char* filenameB, Commands_Base* cmd)
{
	bool success = false;
	text = ParseNextName(text, filenameA, true);
	if (text)
	{
		ParseNextName(text, filenameB, true);
		if (filenameB[0] != 0) success = true;
		else cmd->Error(ERROR_34_SYNTAX_ERROR);	// File name could not be found in the command
	}
	else
	{
		cmd->Error(ERROR_31_SYNTAX_ERROR);	// could not parse the command
	}
	return success;
}

static int ParsePartition(char** buf)
{
	int part = 0;

	while ((isdigit(**buf & 0x7f)) || **buf == ' ' || **buf == '@')
	{
		if (isdigit(**buf & 0x7f))	part = part * 10 + (**buf - '0');
		(*buf)++;
	}
	return 0;
}

static const char* StripPartitionPrefix(const char* path)
{
	const char* p = path;
	while (isdigit(*p & 0x7f))
		++p;
	if (p > path && p[0] == ':')
		return p + 1;
	return path;
}

static inline char NormaliseCbmChar(char value)
{
	unsigned char ch = static_cast<unsigned char>(value);
	ch &= 0x7f;
	if (ch >= 'a' && ch <= 'z')
		ch = static_cast<unsigned char>(ch - ('a' - 'A'));
	return static_cast<char>(ch);
}

static bool MatchCbmPatternRecursive(const char* pattern, size_t patternLen, const char* name, size_t nameLen, size_t patternIndex, size_t nameIndex)
{
	while (true)
	{
		if (patternIndex == patternLen)
		{
			return nameIndex >= nameLen;
		}

		char patternChar = pattern[patternIndex];

		if (patternChar == '*')
		{
			while (patternIndex + 1 < patternLen && pattern[patternIndex + 1] == '*')
				++patternIndex;
			++patternIndex;
			if (patternIndex == patternLen)
				return true;

			for (size_t i = nameIndex; i <= nameLen; ++i)
			{
				if (MatchCbmPatternRecursive(pattern, patternLen, name, nameLen, patternIndex, i))
					return true;
				if (i == nameLen)
					break;
			}
			return false;
		}

		if (patternChar == '?')
		{
			++patternIndex;
			if (nameIndex < nameLen)
				++nameIndex;
			continue;
		}

		char nameChar = (nameIndex < nameLen) ? name[nameIndex] : ' ';
		if (NormaliseCbmChar(patternChar) != NormaliseCbmChar(nameChar))
			return false;

		++patternIndex;
		if (nameIndex < nameLen)
			++nameIndex;
	}
}

static bool MatchCbmPattern(const char* pattern, const char* name, bool matchTail = true)
{
	size_t length = strlen(pattern);
	if (!matchTail)
	{
		const char* star = strchr(pattern, '*');
		if (star) length = static_cast<size_t>(star - pattern + 1);
	}
	return MatchCbmPatternRecursive(pattern, length, name, strlen(name), 0, 0);
}

struct DirectoryQuery
{
	char pattern[256];
	char type;
	bool includeHidden;
	bool timestamps;
	bool longTimestamps;
	bool suppressTimestamps;
	bool partitions;
};

static DirectoryQuery ParseDirectoryQuery(const u8* command)
{
	DirectoryQuery query = {{'*', 0}, 0, false, false, false, false, false};
	if (!command || command[0] != '$') return query;

	const char* text = reinterpret_cast<const char*>(command) + 1;
	if (strncasecmp(text, "=P", 2) == 0)
	{
		query.partitions = true;
		text += 2;
	}
	else if (strncasecmp(text, "=T", 2) == 0)
	{
		query.timestamps = true;
		text += 2;
	}
	while (isdigit(*text & 0x7f)) ++text;
	if (*text == ':') ++text;
	if (!*text) return query;

	strncpy(query.pattern, text, sizeof(query.pattern) - 1);
	query.pattern[sizeof(query.pattern) - 1] = 0;
	char* options = strrchr(query.pattern, '=');
	if (options)
	{
		*options++ = 0;
		if (!query.pattern[0]) strcpy(query.pattern, "*");
		for (char* option = options; *option; ++option)
		{
			char value = static_cast<char>(toupper(*option & 0x7f));
			if (value == 'H') query.includeHidden = true;
			else if (value == 'L') query.longTimestamps = true;
			else if (value == 'N') query.suppressTimestamps = true;
			else if (!query.type && (value == 'P' || value == 'S' || value == 'U'
				|| value == 'R' || value == 'B' || value == 'D')) query.type = value;
		}
	}
	return query;
}

static bool DirectoryEntryMatches(const DirectoryQuery& query, const FILINFO& info, int fileType,
	const char* displayName, bool wildcardMatchTail)
{
	bool hidden = (info.fattrib & AM_HID) != 0 || info.fname[0] == '.';
	if (hidden && !query.includeHidden) return false;
	if (!MatchCbmPattern(query.pattern, displayName, wildcardMatchTail)) return false;
	if (query.type == 'B' || query.type == 'D') return fileType == 6;
	if (query.type == 'P') return fileType == 2;
	if (query.type == 'S') return fileType == 1;
	if (query.type == 'U') return fileType == 3;
	if (query.type == 'R') return fileType == 4;
	return true;
}

bool Commands_Base::Enter(DIR& dir, FILINFO& filInfo)
{
	filInfoSelectedImage = filInfo;

	if (IsCdMountableImage(filInfo.fname))
	{
		if (PathUsesQuasiMountOnly(filInfo.fname))
		{
			if (MountDiskImageFromCd(filInfo.fname, filInfo))
				updateAction = REFRESH;
			return false;
		}
		DeactivateCbmImageMode();
		strcpy((char*)selectedImageName, filInfo.fname);
		SetMountedDiskImagePath(filInfo.fname);
		return true;
	}
	else if (IsDirectory(filInfo))
	{
		if (f_chdir(filInfo.fname) == FR_OK) updateAction = DIR_PUSHED;
		else Error(ERROR_62_FILE_NOT_FOUND);
	}
	return false;
}

bool Commands_Base::FindFirst(DIR& dir, const char* matchstr, FILINFO& filInfo)
{
	char pattern[256];
	FRESULT res;

	// CBM-FileBrowser can only determine if it is a disk image if the extention is in the name.
	// So for files that are too long we stomp the last 4 characters with the image extention and pattern match it.
	// This basically changes a file name from something like
	// SOMELONGDISKIMAGENAME.D64 to SOMELONGDISKIMAGENAME*.D64
	// so the actual SOMELONGDISKIMAGENAMETHATISWAYTOOLONGFORCBMFILEBROWSERTODISPLAY.D64 will be found.
	bool diskImage = DiskImage::IsDiskImageExtention(matchstr);
	strcpy(pattern, matchstr);
	if (strlen(pattern) > CBM_NAME_LENGTH_MINUS_D64)
	{
		const char* ext = strrchr(matchstr, '.');
		if (ext && diskImage)
		{
			char* ptr = strrchr(pattern, '.');
			*ptr++ = '*';
			for (int i = 0; i < 4; i++)
			{
				*ptr++ = *ext++;
			}
			*ptr = 0;
		}
		else
		{
			// For folders we do the same except we need to change the last character to a *
			int len = strlen(matchstr);
			if (len >= CBM_NAME_LENGTH)
				pattern[CBM_NAME_LENGTH - 1] = '*';
		}
	}
	for (char* ptr = pattern; *ptr; ++ptr)
		*ptr = static_cast<char>(toupper(static_cast<unsigned char>(*ptr)));

	res = f_findfirst(&dir, &filInfo, ".", (const TCHAR*)"*");
	if (res != FR_OK)
		return false;

	while (filInfo.fname[0] != 0)
	{
		if (!(filInfo.fname[0] == '.' && (filInfo.fname[1] == 0 || (filInfo.fname[1] == '.' && filInfo.fname[2] == 0))))
		{
			char visibleName[256];
			strncpy(visibleName, filInfo.fname, sizeof(visibleName) - 1);
			visibleName[sizeof(visibleName) - 1] = 0;
			if (extensionHiding)
			{
				char* extension = strrchr(visibleName, '.');
				if (extension && (!strcasecmp(extension, ".prg") || !strcasecmp(extension, ".seq")
					|| !strcasecmp(extension, ".usr") || !strcasecmp(extension, ".rel"))) *extension = 0;
			}
			if (MatchCbmPattern(pattern, visibleName, wildcardMatchTail))
				return true;
		}

		res = f_findnext(&dir, &filInfo);
		if (res != FR_OK)
			break;
	}
	return false;
}

// Append this to commands_base.cpp - Shared command methods

bool Commands_Base::SendBuffer(Channel& channel, bool eoi)
{
	for (u32 i = 0; i < channel.cursor; ++i)
	{
		u8 finalbyte = eoi && (channel.bytesSent == (channel.fileSize - 1));
		if (WriteSerialPortByte(channel.buffer[i], finalbyte))
		{
			return true;
		}
		channel.bytesSent++;
	}
	channel.cursor = 0;
	return false;
}

void Commands_Base::SendError()
{
	int len = errorLength;
	for (int index = 0; index < len; ++index)
	{
		if (WriteSerialPortByte(errorMessage[index], index + 1 == len))
			break;
	}
}

u8 Commands_Base::GetFilenameCharacter(u8 value)
{
	if (lowercaseBrowseModeFilenames)
		value = tolower(value);

	return ascii2petscii(value);
}

void Commands_Base::AddDirectoryEntry(Channel& channel, const char* name, u16 blocks, int fileType,
	const char* typeName, bool hidden)
{
	u8* data = channel.buffer + channel.cursor;
	const u32 dirEntryLength = DIRECTORY_ENTRY_SIZE;
	int i = 0;
	int index = 0;
	bool diskImage = DiskImage::IsDiskImageExtention(name);

	memset(data, ' ', dirEntryLength);
	data[dirEntryLength - 1] = 0;

	data[index++] = 0x01;
	data[index++] = 0x01;
	data[index++] = blocks & 0xff;
	data[index++] = blocks >> 8;

	if (blocks < 1000)
		index++;
	if (blocks < 100)
		index++;
	if (blocks < 10)
		index++;

	data[index++] = '"';

	if (strlen(name) > CBM_NAME_LENGTH && diskImage)
	{
		const char* extName = strrchr(name, '.');

		do
		{
			data[index + i++] = GetFilenameCharacter(*name++);
		}
		while (!(*name == 0x22 || *name == 0 || i == CBM_NAME_LENGTH_MINUS_D64));

		for (int extIndex = 0; extIndex < 4; ++extIndex)
		{
			data[index + i++] = GetFilenameCharacter(*extName++);
		}
	}
	else
	{
		do
		{
			data[index + i++] = GetFilenameCharacter(*name++);
		}
		while (!(*name == 0x22 || *name == 0 || i == CBM_NAME_LENGTH));
	}
	data[index + i] = '"';
	index++;
	index += CBM_NAME_LENGTH;
	index++;

	const u8* type = typeName ? reinterpret_cast<const u8*>(typeName) : filetypes + fileType * 3;
	for (i = 0; i < 3; ++i)
	{
		data[index++] = type[i];
	}
	if (hidden && index + 2 < static_cast<int>(dirEntryLength))
		data[index + 1] = 'H';
	channel.cursor += dirEntryLength;
}

void Commands_Base::AddTimestampDirectoryEntry(Channel& channel, const FILINFO& filInfo,
	const char* name, u16 blocks, int fileType, bool longFormat)
{
	u8 line[64];
	memset(line, ' ', sizeof(line));
	size_t index = 0;
	line[index++] = 1; line[index++] = 1;
	line[index++] = blocks & 0xff; line[index++] = blocks >> 8;
	char displayName[17] = {};
	for (size_t i = 0; i < 16 && name[i]; ++i)
		displayName[i] = static_cast<char>(GetFilenameCharacter(name[i]));
	unsigned year = 1980 + ((filInfo.fdate >> 9) & 0x7f);
	unsigned month = (filInfo.fdate >> 5) & 0x0f;
	unsigned day = filInfo.fdate & 0x1f;
	unsigned hour24 = (filInfo.ftime >> 11) & 0x1f;
	unsigned minute = (filInfo.ftime >> 5) & 0x3f;
	unsigned hour12 = hour24 % 12; if (!hour12) hour12 = 12;
	char text[60];
	if (longFormat)
		snprintf(text, sizeof(text), "    \"%-16s\" %.3s %02u/%02u/%02u %02u.%02u %s",
			displayName, reinterpret_cast<const char*>(filetypes + fileType * 3),
			month, day, year % 100, hour12, minute, hour24 >= 12 ? "PM" : "AM");
	else
		snprintf(text, sizeof(text), "    \"%-16s\" %c %02u/%02u %02u.%02u %c",
			displayName, filetypes[fileType * 3], month, day, hour12, minute,
			hour24 >= 12 ? 'P' : 'A');
	size_t length = std::min(strlen(text), sizeof(line) - index - 1);
	memcpy(line + index, text, length); index += length; line[index++] = 0;
	AppendDirectoryStream(channel, line, index);
}

static bool IsDirectoryListingDiskImage(const char* fname)
{
	const char* ext = strrchr(fname, '.');
	if (!ext)
		return false;
	return strcasecmp(ext, ".d64") == 0
		|| strcasecmp(ext, ".g64") == 0
		|| strcasecmp(ext, ".d71") == 0
		|| strcasecmp(ext, ".d81") == 0
		|| strcasecmp(ext, ".d80") == 0
		|| strcasecmp(ext, ".d82") == 0;
}

static int HiddenExtensionFileType(const char* name)
{
	const char* extension = strrchr(name, '.');
	if (!extension) return -1;
	if (!strcasecmp(extension, ".prg")) return 2;
	if (!strcasecmp(extension, ".seq")) return 1;
	if (!strcasecmp(extension, ".usr")) return 3;
	if (!strcasecmp(extension, ".rel")) return 4;
	return -1;
}

static int BrowserDirectoryEntryType(const FILINFO* filInfo, u8 imageListingMode, bool extensionHiding)
{
	if (filInfo->fattrib & AM_DIR)
		return 6;
	if (imageListingMode == 1 && IsDirectoryListingDiskImage(filInfo->fname))
		return 6;
	if (extensionHiding)
	{
		int type = HiddenExtensionFileType(filInfo->fname);
		if (type >= 0) return type;
	}
	return 2;
}

struct greater
{
	bool operator()(const FileBrowser::BrowsableList::Entry& lhs, const FileBrowser::BrowsableList::Entry& rhs) const
	{
		if (strcasecmp(lhs.filImage.fname, "..") == 0)
			return true;
		else if (strcasecmp(rhs.filImage.fname, "..") == 0)
			return false;
		else if (((lhs.filImage.fattrib & AM_DIR) && (rhs.filImage.fattrib & AM_DIR)) || (!(lhs.filImage.fattrib & AM_DIR) && !(rhs.filImage.fattrib & AM_DIR)))
			return strcasecmp(lhs.filImage.fname, rhs.filImage.fname) < 0;
		else if ((lhs.filImage.fattrib & AM_DIR) && !(rhs.filImage.fattrib & AM_DIR))
			return true;
		else
			return false;
	}
};

void Commands_Base::LoadDirectory()
{
	LoadDirectory(channels[15].buffer);
}

void Commands_Base::LoadDirectory(const u8* command)
{
	if (cbm_image_is_mounted())
	{
		LoadCbmImageDirectory();
		return;
	}

	DIR dir;
	char* ext;
	FRESULT res;

	Channel& channel = channels[0];
	DirectoryQuery query = ParseDirectoryQuery(command);

	SetHeaderVersion();
	memcpy(channel.buffer, DirectoryHeader, sizeof(DirectoryHeader));
	channel.cursor = sizeof(DirectoryHeader);

	if (query.partitions)
	{
		for (int partition = 0; partition <= numberOfUSBMassStorageDevices; ++partition)
		{
			char name[17];
			if (partition == 0) strcpy(name, "sd");
			else snprintf(name, sizeof(name), "usb%02d", partition);
			if (!MatchCbmPattern(query.pattern, name)) continue;
			if (!channel.CanFit(DIRECTORY_ENTRY_SIZE)) SendBuffer(channel, false);
			AddDirectoryEntry(channel, name, static_cast<u16>(partition), 2, "FAT");
		}
		SendBuffer(channel, false);
		channel.buffer[0] = 0; channel.buffer[1] = 0; channel.cursor = 2;
		channel.filInfo.fsize = channel.bytesSent + channel.cursor;
		channel.fileSize = static_cast<u32>(channel.filInfo.fsize);
		SendBuffer(channel, true);
		return;
	}

	FileBrowser::BrowsableList::Entry entry;
	std::vector<FileBrowser::BrowsableList::Entry> entries;

	if (displayingDevices)
	{
		FileBrowser::RefreshDevicesEntries(entries, true);
	}
	else
	{
		res = f_opendir(&dir, ".");
		if (res == FR_OK)
		{
			do
			{
				res = f_readdir(&dir, &entry.filImage);
				ext = strrchr(entry.filImage.fname, '.');
				bool dotEntry = entry.filImage.fname[0] == '.' &&
					(entry.filImage.fname[1] == 0 || (entry.filImage.fname[1] == '.' && entry.filImage.fname[2] == 0));
				if (res == FR_OK && entry.filImage.fname[0] != 0 && !dotEntry
					&& !(ext && strcasecmp(ext, ".png") == 0))
					entries.push_back(entry);
			} while (res == FR_OK && entry.filImage.fname[0] != 0);
			f_closedir(&dir);

			std::sort(entries.begin(), entries.end(), greater());
		}
	}

	for (u32 i = 0; i < entries.size(); ++i)
	{
		FILINFO* filInfo = &entries[i].filImage;
		const char* fileName = filInfo->fname;

		char displayName[256];
		strncpy(displayName, fileName, sizeof(displayName) - 1);
		displayName[sizeof(displayName) - 1] = 0;
		if (extensionHiding && HiddenExtensionFileType(displayName) >= 0)
		{
			char* extension = strrchr(displayName, '.');
			if (extension) *extension = 0;
		}
		int types[2] = {BrowserDirectoryEntryType(filInfo, imageListingMode, extensionHiding), -1};
		if (imageListingMode == 2 && IsDirectoryListingDiskImage(fileName))
			types[1] = 6;
		for (unsigned typeIndex = 0; typeIndex < 2 && types[typeIndex] >= 0; ++typeIndex)
		{
			int type = types[typeIndex];
			if (!DirectoryEntryMatches(query, *filInfo, type, displayName, wildcardMatchTail)) continue;
			u16 blocks = type == 6 ? 0 : static_cast<u16>(1 + filInfo->fsize / 254);
			if (query.timestamps && !query.suppressTimestamps)
			{
				if (!channel.CanFit(64)) SendBuffer(channel, false);
				AddTimestampDirectoryEntry(channel, *filInfo, displayName, blocks, type, query.longTimestamps);
			}
			else
			{
				if (!channel.CanFit(DIRECTORY_ENTRY_SIZE)) SendBuffer(channel, false);
				AddDirectoryEntry(channel, displayName, blocks, type, 0, (filInfo->fattrib & AM_HID) != 0);
			}
		}
	}

	SendBuffer(channel, false);

	memcpy(channel.buffer, DirectoryBlocksFree, sizeof(DirectoryBlocksFree));

	FATFS* fs;
	DWORD fre_clust, fre_sect, free_blocks;
	res = f_getfree("", &fre_clust, &fs);
	if (res == FR_OK)
	{
		fre_sect = fre_clust * fs->csize;
		free_blocks = fre_sect << 1;

		if (free_blocks > 0x10000)
		{
			channel.buffer[2] = 0xff;
			channel.buffer[3] = 0xff;
		}
		else
		{
			channel.buffer[2] = free_blocks & 0xff;
			channel.buffer[3] = (free_blocks >> 8) & 0xff;;
		}
	}
	else
	{
		channel.buffer[2] = 0;
		channel.buffer[3] = 0;
	}
	channel.cursor = sizeof(DirectoryBlocksFree);
	
	channel.filInfo.fsize = channel.bytesSent + channel.cursor;
	channel.fileSize = (u32)channel.filInfo.fsize;
	SendBuffer(channel, true);
}

void Commands_Base::LoadFile()
{
	Channel& channel = channels[secondaryAddress];

	if (channel.filInfo.fname[0] != 0)
	{
		FSIZE_t size = f_size(&channel.file);
		FSIZE_t sizeRemaining = size;
		u32 bytesRead;
		channel.fileSize = (u32)channel.filInfo.fsize;

		char* ext = strrchr((char*)channel.filInfo.fname, '.');
		if (ext && toupper((char)ext[1]) == 'P' && isdigit(ext[2]) && isdigit(ext[3]))
		{
			bool validP00 = false;

			f_read(&channel.file, channel.buffer, 26, &bytesRead);
			if (bytesRead > 0)
			{
				if (strncmp((const char*)channel.buffer, "C64File", 7) == 0)
				{
					validP00 = channel.buffer[0x19] == 0;
					sizeRemaining -= bytesRead;
					channel.bytesSent += bytesRead;
				}

				if (!validP00)
					f_lseek(&channel.file, 0);
			}
		}
		else if (ext && toupper((char)ext[1]) == 'T' && ext[2] == '6' && ext[3] == '4')
		{
			bool validT64 = false;

			f_read(&channel.file, channel.buffer, sizeof(channel.buffer), &bytesRead);

			if (bytesRead > 0)
			{
				if ((memcmp(channel.buffer, "C64 tape image file", 20) == 0) || (memcmp(channel.buffer, "C64s tape image file", 21) == 0))
				{
					DEBUG_LOG("T64\r\n");
					u16 version = channel.buffer[0x20] | (channel.buffer[0x21] << 8);
					u16 entries = channel.buffer[0x22] | (channel.buffer[0x23] << 8);
					u16 entriesUsed = channel.buffer[0x24] | (channel.buffer[0x25] << 8);
					char name[25] = { 0 };
					strncpy(name, (const char*)(channel.buffer + 0x28), 24);

					DEBUG_LOG("%x %d %d %s\r\n", version, entries, entriesUsed, name);

					u16 entryIndex;

					for (entryIndex = 0; entryIndex < entriesUsed; ++entryIndex)
					{
						char nameEntry[17] = { 0 };
						int offset = 0x40 + entryIndex * 32;
						u8 type = channel.buffer[offset];
						u8 fileType = channel.buffer[offset + 1];
						u16 startAddress = channel.buffer[offset + 2] | (channel.buffer[offset + 3] << 8);
						u16 endAddress = channel.buffer[offset + 4] | (channel.buffer[offset + 5] << 8);
						u32 fileOffset = channel.buffer[offset + 8] | (channel.buffer[offset + 9] << 8) | (channel.buffer[offset + 10] << 16) | (channel.buffer[offset + 11] << 24);
						strncpy(nameEntry, (const char*)(channel.buffer + offset + 0x10), 16);

						DEBUG_LOG("%d %02x %04x %04x %0x8 %s\r\n", type, fileType, startAddress, endAddress, fileOffset, nameEntry);

						channel.bytesSent = 0;
						channel.buffer[0] = startAddress & 0xff;
						channel.buffer[1] = (startAddress >> 8) & 0xff;
	
						validT64 = true;
						sizeRemaining = endAddress - startAddress;
						channel.fileSize = sizeRemaining + 2;
						channel.bytesSent = 0;
						channel.cursor = 2;

						SendBuffer(channel, false);

						f_lseek(&channel.file, fileOffset);

						break; // For now only load the first file.
					}
				}

				if (!validT64)
					f_lseek(&channel.file, 0);
			}
		}

		do
		{
			f_read(&channel.file, channel.buffer, sizeof(channel.buffer), &bytesRead);
			if (bytesRead > 0)
			{
				sizeRemaining -= bytesRead;
				channel.cursor = bytesRead;
				if (SendBuffer(channel, sizeRemaining <= 0))
					return;
			}
		}
		while (bytesRead > 0);
	}
	else
	{
		Error(ERROR_62_FILE_NOT_FOUND);
	}
}

void Commands_Base::SaveFile()
{
	u32 bytesWritten;
	u8 byte;

	Channel& channel = channels[secondaryAddress];
	if (channel.open && channel.writing)
	{
		while (!ReadSerialPortByte(byte, false))
		{
			channel.buffer[channel.cursor++] = byte;
			if (channel.WriteFull())
			{
				if (f_write(&channel.file, channel.buffer, sizeof(channel.buffer), &bytesWritten) != FR_OK)
				{
				}
				channel.cursor = 0;
			}
		}
	}
}

void Commands_Base::CloseFile(u8 secondary)
{
	Channel& channel = channels[secondary];
	if (!channel.Finish()) { Error(ERROR_25_WRITE_ERROR); return; }
	channel.Close();
}

void Commands_Base::Copy(void)
{
	char filenameNew[256];
	char filenameToCopy[256];
	Channel& channel = channels[15];

	FILINFO filInfo;
	FRESULT res;
	const char* text = (char*)channel.buffer;

	text = ParseNextName(text, filenameNew, true);

	if (filenameNew[0] != 0)
	{
		res = f_stat(filenameNew, &filInfo);
		if (res == FR_NO_FILE)
		{
			int fileCount = 0;
			do
			{
				text = ParseNextName(text, filenameToCopy, true);
				if (filenameToCopy[0] != 0)
				{
					res = f_stat(filenameToCopy, &filInfo);
					if (res == FR_OK)
					{
						if (!IsDirectory(filInfo))
						{
							if (CopyFile(filenameNew, filenameToCopy, fileCount != 0)) updateAction = REFRESH;
							else Error(ERROR_25_WRITE_ERROR);
						}
					}
					else
					{
						Error(ERROR_62_FILE_NOT_FOUND);
					}
				}
				fileCount++;
			} while (filenameToCopy[0] != 0);
		}
		else
		{
			DEBUG_LOG("Copy file exists\r\n");
			Error(ERROR_63_FILE_EXISTS);
		}
	}
	else
	{
		Error(ERROR_34_SYNTAX_ERROR);
	}
}

void Commands_Base::ChangeDevice(void)
{
	Channel& channel = channels[15];
	const char* text = (char*)channel.buffer;

	if (strlen(text) > 2)
	{
		int deviceIndex = atoi(text + 2);

		if (deviceIndex == 0)
		{
			SwitchDrive("SD:");
			currentDeviceIndex = 0;
			displayingDevices = false;
			updateAction = DEVICE_SWITCHED;
		}
		else if ((deviceIndex - 1) < numberOfUSBMassStorageDevices)
		{
			char USBDriveId[16];
			sprintf(USBDriveId, "USB%02d:", deviceIndex);
			SwitchDrive(USBDriveId);
			currentDeviceIndex = static_cast<u8>(deviceIndex);
			displayingDevices = false;
			updateAction = DEVICE_SWITCHED;
		}
		else
		{
			Error(ERROR_74_DRlVE_NOT_READY);
		}
	}
	else
	{
		Error(ERROR_31_SYNTAX_ERROR);
	}
}

void Commands_Base::Memory(void)
{
	Channel& channel = channels[15];
	char* text = (char*)channel.buffer;
	u16 address;
	int length;
	u8 bytes = 1;
	u8* ptr;

	if (channel.cursor > 2)
	{
		char code = toupper(channel.buffer[2]);
		if (code == 'R' || code == 'W' || code == 'E')
		{
			ptr = (u8*)strchr(text, ':');
			if (ptr == 0) ptr = (u8*)&channel.buffer[3];
			else ptr++;

			length = channel.cursor - 3;

			address = (u16)((u8)(ptr[1]) << 8) | (u16)ptr[0];
			if (length > 2)
			{
				bytes = ptr[2];
				if (bytes == 0)
					bytes = 1;
			}

			switch (code)
			{
				case 'R':
					DEBUG_LOG("M-R %04x %d\r\n", address, bytes);
				break;
				case 'W':
					DEBUG_LOG("M-W %04x %d\r\n", address, bytes);
				break;
				case 'E':
					DEBUG_LOG("M-E %04x\r\n", address);
				break;
			}
		}
		else
		{
			Error(ERROR_31_SYNTAX_ERROR);
		}
	}
}

void Commands_Base::New(void)
{
	Channel& channel = channels[15];
	char filenameNew[256];
	char ID[256];

	if (ParseFilenames((char*)channel.buffer, filenameNew, ID, this))
	{
		int ret = CreateNewDisk(filenameNew, ID, true);

		if (ret==0)
			updateAction = REFRESH;
		else
			Error(ret);
	}
}

void Commands_Base::Rename(void)
{
	Channel& channel = channels[15];
	char filenameNew[256];
	char filenameOld[256];

	if (ParseFilenames((char*)channel.buffer, filenameNew, filenameOld, this))
	{
		FRESULT res;
		FILINFO filInfo;

		res = f_stat(filenameNew, &filInfo);
		if (res == FR_NO_FILE)
		{
			res = f_stat(filenameOld, &filInfo);
			if (res == FR_OK)
			{
				f_rename(filenameOld, filenameNew);
			}
			else
			{
				Error(ERROR_62_FILE_NOT_FOUND);
			}
		}
		else
		{
			Error(ERROR_63_FILE_EXISTS);
		}
	}
}

void Commands_Base::Scratch(void)
{
	Channel& channel = channels[15];
	DIR dir;
	FILINFO filInfo;
	FRESULT res;
	char filename[256];
	const char* text = (const char*)channel.buffer;

	text = ParseNextName(text, filename, true);
	while (filename[0])
	{
		res = f_findfirst(&dir, &filInfo, ".", (const TCHAR*)filename);
		while (res == FR_OK && filInfo.fname[0])
		{
			if (filInfo.fname[0] != 0 && !IsDirectory(filInfo))
			{
				f_unlink(filInfo.fname);
			}
			res = f_findnext(&dir, &filInfo);
			updateAction = REFRESH;
		}
		text = ParseNextName(text, filename, true);
	}
}

void Commands_Base::Position(void)
{
	Channel& command = channels[15];
	if (command.cursor < 2 || command.cursor > 6)
	{
		Error(ERROR_31_SYNTAX_ERROR);
		return;
	}

	u8 channelNumber = command.buffer[1];
	if (channelNumber >= 15 || !channels[channelNumber].open)
	{
		Error(ERROR_70_NO_CHANNEL);
		return;
	}

	u32 position = 0;
	for (u32 i = 2; i < command.cursor; ++i)
		position |= static_cast<u32>(command.buffer[i]) << ((i - 2) * 8);

	Channel& target = channels[channelNumber];
	if (target.imageFile)
	{
		SetCbmImageChannelPosition(channelNumber, position);
		target.bytesSent = 0;
		target.fileSize = GetCbmImageChannelFileSize(channelNumber) > position
			? GetCbmImageChannelFileSize(channelNumber) - position : 0;
		return;
	}

	if (f_lseek(&target.file, position) != FR_OK)
	{
		Error(ERROR_70_NO_CHANNEL);
		return;
	}
	target.cursor = 0;
	target.bytesSent = 0;
	target.fileSize = f_size(&target.file) > position
		? static_cast<u32>(f_size(&target.file) - position) : 0;
}

void Commands_Base::GetPartitionInfo(void)
{
	Channel& command = channels[15];
	if (command.cursor < 3 || command.buffer[1] != '-' || toupper(command.buffer[2]) != 'P')
	{
		Error(ERROR_31_SYNTAX_ERROR);
		return;
	}

	u8 partition = command.cursor > 3 && command.buffer[3] != 0xff
		? command.buffer[3] : currentDeviceIndex;
	memset(errorMessage, 0, 31);
	errorMessage[30] = '\r';
	errorLength = 31;
	if (partition > numberOfUSBMassStorageDevices) return;

	errorMessage[0] = 1;
	errorMessage[1] = static_cast<char>(0xe2);
	errorMessage[2] = partition;
	memset(errorMessage + 3, 0xa0, 16);
	char name[17];
	if (partition == 0) strcpy(name, "SD");
	else snprintf(name, sizeof(name), "USB%02u", partition);
	memcpy(errorMessage + 3, name, std::min<size_t>(strlen(name), 16));
	errorMessage[27] = static_cast<char>(0xff);
	errorMessage[28] = static_cast<char>(0xff);
	errorMessage[29] = static_cast<char>(0xff);
}

struct SD2IECTime
{
	unsigned year, month, day, hour, minute, second;
};

static bool IsLeapYear(unsigned year)
{
	return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

static unsigned DaysInMonth(unsigned year, unsigned month)
{
	static const u8 days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
	if (month < 1 || month > 12) return 0;
	return days[month - 1] + (month == 2 && IsLeapYear(year));
}

static bool ValidTime(const SD2IECTime& value)
{
	return value.year >= 1980 && value.year <= 2155 && value.month >= 1 && value.month <= 12
		&& value.day >= 1 && value.day <= DaysInMonth(value.year, value.month)
		&& value.hour < 24 && value.minute < 60 && value.second < 60;
}

static u64 TimeToSeconds(const SD2IECTime& value)
{
	u64 days = 0;
	for (unsigned year = 1980; year < value.year; ++year) days += IsLeapYear(year) ? 366 : 365;
	for (unsigned month = 1; month < value.month; ++month) days += DaysInMonth(value.year, month);
	days += value.day - 1;
	return ((days * 24 + value.hour) * 60 + value.minute) * 60 + value.second;
}

static SD2IECTime SecondsToTime(u64 seconds)
{
	SD2IECTime value = {1980, 1, 1, 0, 0, 0};
	u64 days = seconds / 86400;
	seconds %= 86400;
	value.hour = seconds / 3600; seconds %= 3600;
	value.minute = seconds / 60; value.second = seconds % 60;
	while (days >= (IsLeapYear(value.year) ? 366u : 365u))
	{
		days -= IsLeapYear(value.year) ? 366 : 365;
		++value.year;
	}
	while (days >= DaysInMonth(value.year, value.month))
	{
		days -= DaysInMonth(value.year, value.month);
		++value.month;
	}
	value.day = static_cast<unsigned>(days) + 1;
	return value;
}

static unsigned DayOfWeek(const SD2IECTime& value)
{
	return static_cast<unsigned>((TimeToSeconds(value) / 86400 + 2) % 7); // 1980-01-01 was Tuesday
}

static u8 ToBCD(unsigned value) { return static_cast<u8>(((value / 10) << 4) | (value % 10)); }
static unsigned FromBCD(u8 value) { return ((value >> 4) * 10) + (value & 15); }

bool Commands_Base::ReadWallClock(unsigned& year, unsigned& month, unsigned& day,
	unsigned& hour, unsigned& minute, unsigned& second) const
{
	if (!clockSet) return false;
	SD2IECTime value = SecondsToTime(clockBaseSeconds
		+ static_cast<u32>(ClockTicks() - clockBaseTicks) / HZ);
	year = value.year; month = value.month; day = value.day;
	hour = value.hour; minute = value.minute; second = value.second;
	return true;
}

bool Commands_Base::WriteWallClock(unsigned year, unsigned month, unsigned day,
	unsigned hour, unsigned minute, unsigned second)
{
	SD2IECTime value = {year, month, day, hour, minute, second};
	if (!ValidTime(value)) return false;
	clockBaseSeconds = TimeToSeconds(value);
	clockBaseTicks = ClockTicks();
	clockSet = true;
	return true;
}

void Commands_Base::TimeCommand(void)
{
	Channel& command = channels[15];
	if (command.cursor < 4 || command.buffer[1] != '-')
	{
		Error(ERROR_30_SYNTAX_ERROR);
		return;
	}
	char operation = static_cast<char>(toupper(command.buffer[2]));
	char format = static_cast<char>(toupper(command.buffer[3]));
	if ((operation != 'R' && operation != 'W') || (format != 'A' && format != 'I' && format != 'D' && format != 'B'))
	{
		Error(ERROR_30_SYNTAX_ERROR);
		return;
	}

	if (operation == 'W')
	{
		SD2IECTime value = {};
		if (format == 'I')
		{
			if (command.cursor < 23 || sscanf(reinterpret_cast<char*>(command.buffer) + 4,
				"%4u-%2u-%2uT%2u:%2u:%2u", &value.year, &value.month, &value.day,
				&value.hour, &value.minute, &value.second) != 6) value.year = 0;
		}
		else if (format == 'A')
		{
			char dayName[5] = {}, ampm[3] = {};
			unsigned year;
			if (sscanf(reinterpret_cast<char*>(command.buffer) + 4,
				"%4s %2u/%2u/%2u %2u:%2u:%2u %2s", dayName, &value.month, &value.day,
				&year, &value.hour, &value.minute, &value.second, ampm) != 8) value.year = 0;
			else
			{
				value.year = year < 80 ? 2000 + year : 1900 + year;
				if (value.hour < 1 || value.hour > 12) value.year = 0;
				else value.hour = (value.hour % 12) + (toupper(ampm[0]) == 'P' ? 12 : 0);
			}
		}
		else
		{
			if (command.cursor < 12) value.year = 0;
			else
			{
				const u8* bytes = command.buffer + 4;
				auto number = [format](u8 byte) { return format == 'B' ? FromBCD(byte) : static_cast<unsigned>(byte); };
				unsigned year = number(bytes[1]);
				value.year = format == 'B' ? (year < 80 ? 2000 + year : 1900 + year) : 1900 + year;
				value.month = number(bytes[2]); value.day = number(bytes[3]);
				unsigned hour = number(bytes[4]); value.minute = number(bytes[5]); value.second = number(bytes[6]);
				if (hour < 1 || hour > 12) value.year = 0;
				else value.hour = (hour % 12) + (bytes[7] ? 12 : 0);
			}
		}
		if (!ValidTime(value))
		{
			Error(ERROR_31_SYNTAX_ERROR);
			return;
		}
		clockBaseSeconds = TimeToSeconds(value);
		clockBaseTicks = ClockTicks();
		clockSet = true;
		return;
	}

	if (!clockSet)
	{
		Error(ERROR_31_SYNTAX_ERROR);
		return;
	}
	SD2IECTime value = SecondsToTime(clockBaseSeconds
		+ static_cast<u32>(ClockTicks() - clockBaseTicks) / HZ);
	unsigned weekday = DayOfWeek(value);
	static const char* const daysLong[] = {"SUN.","MON.","TUES","WED.","THUR","FRI.","SAT."};
	static const char* const daysShort[] = {"SUN","MON","TUE","WED","THU","FRI","SAT"};
	unsigned hour12 = value.hour % 12; if (!hour12) hour12 = 12;
	if (format == 'A')
	{
		snprintf(errorMessage, sizeof(errorMessage), "%s %02u/%02u/%02u %02u:%02u:%02u %s\r",
			daysLong[weekday], value.month, value.day, value.year % 100, hour12,
			value.minute, value.second, value.hour >= 12 ? "PM" : "AM");
		errorLength = static_cast<u8>(strlen(errorMessage));
	}
	else if (format == 'I')
	{
		snprintf(errorMessage, sizeof(errorMessage), "%04u-%02u-%02uT%02u:%02u:%02u %s\r",
			value.year, value.month, value.day, value.hour, value.minute, value.second, daysShort[weekday]);
		errorLength = static_cast<u8>(strlen(errorMessage));
	}
	else
	{
		u8 result[9] = {static_cast<u8>(weekday), static_cast<u8>(format == 'B' ? value.year % 100 : value.year - 1900),
			static_cast<u8>(value.month), static_cast<u8>(value.day), static_cast<u8>(hour12),
			static_cast<u8>(value.minute), static_cast<u8>(value.second), static_cast<u8>(value.hour >= 12), 13};
		if (format == 'B') for (unsigned i = 1; i <= 6; ++i) result[i] = ToBCD(result[i]);
		memcpy(errorMessage, result, sizeof(result));
		errorLength = sizeof(result);
	}
}

void Commands_Base::User(void)
{
	Channel& channel = channels[15];

	switch (toupper(channel.buffer[1]))
	{
		case 'A':
		case 'B':
		case '1':
		case '2':
			Error(ERROR_31_SYNTAX_ERROR);
		break;

		case 'I':
		case '9':
			if (channel.cursor == 2)
			{
				Error(ERROR_73_DOSVERSION);
				return;
			}
			// VIC20 timing handling is IEC-specific, so derived classes handle this
			Error(ERROR_73_DOSVERSION);
		break;

		case 'J':
		case ':':
			Error(ERROR_73_DOSVERSION);
		break;
		case 202:
			Reboot_Pi();
		break;
		case '0':
			if ((channel.buffer[2] & 0x1f) == 0x1e && channel.buffer[3] >= 4 && channel.buffer[3] <= 30)
			{
				SetDeviceId(channel.buffer[3]);
				updateAction = DEVICEID_CHANGED;
				DEBUG_LOG("Changed deviceID to %d\r\n", channel.buffer[3]);
			}
			else
			{
				Error(ERROR_31_SYNTAX_ERROR);
			}
		break;
		default:
			Error(ERROR_31_SYNTAX_ERROR);
		break;
	}
}

void Commands_Base::Extended(void)
{
	Channel& channel = channels[15];
	if (channel.cursor == 1)
	{
		ExtendedStatus();
		return;
	}

	switch (toupper(channel.buffer[1]))
	{
		case '?':
			Error(ERROR_73_DOSVERSION);
		break;
		case 'S':
			SwapList();
		break;
		case 'I':
			if (channel.cursor == 3 && channel.buffer[2] >= '0' && channel.buffer[2] <= '2')
				imageListingMode = channel.buffer[2] - '0';
			else
				Error(ERROR_31_SYNTAX_ERROR);
		break;
		case '*':
			if (channel.cursor == 3 && (channel.buffer[2] == '+' || channel.buffer[2] == '-'))
				wildcardMatchTail = channel.buffer[2] == '+';
			else
				Error(ERROR_31_SYNTAX_ERROR);
		break;
		case 'E':
			if (channel.cursor == 3 && (channel.buffer[2] == '+' || channel.buffer[2] == '-'))
				extensionHiding = channel.buffer[2] == '+';
			else
				Error(ERROR_31_SYNTAX_ERROR);
		break;
		default:
			Error(ERROR_31_SYNTAX_ERROR);
		break;
	}
}

void Commands_Base::ExtendedStatus(void)
{
	snprintf(errorMessage, sizeof(errorMessage), "03,I%u:E%c:*%c,%02u,00\r",
		imageListingMode, extensionHiding ? '+' : '-', wildcardMatchTail ? '+' : '-', deviceID);
	errorLength = static_cast<u8>(strlen(errorMessage));
}

void Commands_Base::SwapList(void)
{
	Channel& channel = channels[15];
	if (channel.cursor == 2)
	{
		swapListPath[0] = '\0';
		updateAction = SWAP_LIST_CLEARED;
		return;
	}

	char filename[256];
	ParseName(reinterpret_cast<const char*>(channel.buffer) + 2, filename, true, true);
	FILINFO filInfo = {};
	const char* extension = strrchr(filename, '.');
	if (filename[0] == '\0' || !extension || strcasecmp(extension, ".lst") != 0
		|| f_stat(filename, &filInfo) != FR_OK || IsDirectory(filInfo))
	{
		Error(ERROR_62_FILE_NOT_FOUND);
		return;
	}

	strncpy(swapListPath, filename, sizeof(swapListPath) - 1);
	swapListPath[sizeof(swapListPath) - 1] = '\0';
	strncpy(selectedImageName, filename, sizeof(selectedImageName) - 1);
	selectedImageName[sizeof(selectedImageName) - 1] = '\0';
	filInfoSelectedImage = filInfo;
	updateAction = IMAGE_SELECTED;
}

void Commands_Base::ProcessCommand(void)
{
	Error(ERROR_00_OK);

	Channel& channel = channels[15];

    const unsigned verb=channel.cursor?toupper(channel.buffer[0]):0;
    const unsigned sub=channel.cursor>=2?toupper(channel.buffer[1]):0;
    const bool binary=(verb=='M' && sub=='-') || verb=='P' || (verb=='U' && sub=='0') ||
        (verb=='T' && sub=='-') || (verb=='G' && sub=='-');
    const bool extension=verb=='X' || (verb=='C' && sub=='P') ||
        (sub=='D' && (verb=='C' || verb=='M' || verb=='R'));
    if(!binary) {
        if(!extension)channel.cursor=Tcbm2sdProtocol::DosTextLength(channel.buffer,channel.cursor);
        while(channel.cursor && channel.buffer[channel.cursor-1]==13)--channel.cursor;
        if(channel.cursor<sizeof(channel.buffer))channel.buffer[channel.cursor]=0;
    }

	if (channel.cursor == 0)
	{
		Error(ERROR_30_SYNTAX_ERROR);
	}
	else
	{
		if (toupper(channel.buffer[0]) != 'X' && toupper(channel.buffer[1]) == 'D')
		{
			FolderCommand();
			return;
		}

        if(cbm_image_is_mounted() && (toupper(channel.buffer[0])=='S' ||
            (toupper(channel.buffer[0])=='R' && channel.buffer[1]!='D') ||
            toupper(channel.buffer[0])=='V' || toupper(channel.buffer[0])=='N')) {
            char command[256];
            unsigned n=std::min<unsigned>(channel.cursor,sizeof(command)-1);
            memcpy(command,channel.buffer,n);command[n]=0;
            unsigned deleted=0;
            if(!cbm_image_edit_command(command,deleted))Error(cbm_image_error());
            else if(toupper(channel.buffer[0])=='S')Error(1,deleted,0);
            return;
        }

		switch (toupper(channel.buffer[0]))
		{
			case 'B':
				Error(ERROR_31_SYNTAX_ERROR);
			break;
			case 'C':
				if (channel.buffer[1] == 'P')
					ChangeDevice();
				else
					Copy();
			break;
			case 'D':
				Error(ERROR_31_SYNTAX_ERROR);
			break;
			case 'G':
				GetPartitionInfo();
			break;
			case 'I':
				// Initialise
			break;
			case 'M':
				Memory();
			break;
			case 'N':
				New();
			break;
			case 'P':
				Position();
			break;
			case 'R':
				Rename();
			break;
			case 'S':
				if (channel.buffer[1] == '-')
				{
					Error(ERROR_31_SYNTAX_ERROR);
					break;
				}
				Scratch();
			break;
			case 'T':
				TimeCommand();
			break;
			case 'U':
				User();
			break;
			case 'V':
			break;
			case 'W':
			break;
			case 'X':
				Extended();
			break;
			case '/':
			break;
			default:
				Error(ERROR_31_SYNTAX_ERROR);
			break;
		}
	}
}

void Commands_Base::CD(int partition, char* filename)
{
	char filenameEdited[256];

	if (filename[0] == '/' && filename[1] == '/')
		sprintf(filenameEdited, "\\\\%s\\%s", DEFAULT_BROWSE_DIR + 1, filename + 2);
	else
		strcpy(filenameEdited, filename);

	int len = strlen(filenameEdited);

	for (int i = 0; i < len; i++)
	{
		if (filenameEdited[i] == '/')
			filenameEdited[i] = '\\';
		filenameEdited[i] = petscii2ascii(filenameEdited[i]);
	}

	DEBUG_LOG("CD %s\r\n", filenameEdited);
	if (filenameEdited[0] == '_' && len == 1)
	{
#if defined(PI1551SUPPORT)
		// The kernel/UI owns flushing and image-vs-directory parent semantics.
		updateAction = POP_DIR;
#else
		if (cbm_image_is_mounted())
		{
			DeactivateCbmImageMode();
			updateAction = REFRESH;
		}
		else
			updateAction = POP_DIR;
#endif
	}
	else if (filenameEdited[0] == '.' && filenameEdited[1] == '.' && len == 2)
	{
#if defined(PI1551SUPPORT)
		updateAction = POP_DIR;
#else
		if (cbm_image_is_mounted())
		{
			DeactivateCbmImageMode();
			updateAction = REFRESH;
		}
		else
			updateAction = POP_DIR;
#endif
	}
	else if (len && filenameEdited[len - 1] == '\\')
	{
		// CD/ and CD// name directories, not an empty filename pattern.
		if (f_chdir(filenameEdited) == FR_OK) updateAction = DIR_PUSHED;
		else Error(ERROR_62_FILE_NOT_FOUND);
	}
	else
	{
		if (displayingDevices)
		{
			if (strncmp(filename, "SD", 2) == 0)
			{
				SwitchDrive("SD:");
				displayingDevices = false;
				updateAction = DEVICE_SWITCHED;
			}
			else
			{
				for (int USBDriveIndex = 0; USBDriveIndex < numberOfUSBMassStorageDevices; ++USBDriveIndex)
				{
					char USBDriveId[16];
					sprintf(USBDriveId, "USB%02d:", USBDriveIndex + 1);

					if (strncmp(filename, USBDriveId, 5) == 0)
					{
						SwitchDrive(USBDriveId);
						displayingDevices = false;
						updateAction = DEVICE_SWITCHED;
					}
				}
			}
		}
		else
		{
			DIR dir = {};
			FILINFO filInfo;

			char path[256] = { 0 };
			char* pattern = strrchr(filenameEdited, '\\');

			if (pattern)
			{
				int len = pattern - filenameEdited;
				strncpy(path, filenameEdited, len);

				pattern++;

				if ((f_stat(path, &filInfo) != FR_OK) || !IsDirectory(filInfo))
				{
					Error(ERROR_62_FILE_NOT_FOUND);
				}
				else
				{
					char cwd[1024];
					if (f_getcwd(cwd, 1024) == FR_OK)
					{
						f_chdir(path);

						bool found = f_findfirst(&dir, &filInfo, ".", pattern) == FR_OK && filInfo.fname[0] != 0;

						if (found)
						{
							if (IsCdMountableImage(filInfo.fname))
							{
								if (f_stat(filInfo.fname, &filInfoSelectedImage) != FR_OK)
								{
									f_chdir(cwd);
									Error(ERROR_62_FILE_NOT_FOUND);
								}
								else if (!MountDiskImageFromCd(filInfo.fname, filInfoSelectedImage))
									f_chdir(cwd);
							}
								else
								{
									if (f_chdir(filInfo.fname) != FR_OK)
									{
										Error(ERROR_62_FILE_NOT_FOUND);
										f_chdir(cwd);
									}
									else
									{
#if !defined(PI1551SUPPORT)
										if (cbm_image_is_mounted()) DeactivateCbmImageMode();
#endif
										updateAction = DIR_PUSHED;
									}
								}
						}
						else
						{
							Error(ERROR_62_FILE_NOT_FOUND);
							f_chdir(cwd);
						}
					}
				}
			}
			else
			{
				bool found = FindFirst(dir, filenameEdited, filInfo);

				if (found)
				{
					if (IsCdMountableImage(filInfo.fname))
					{
						if (f_stat(filInfo.fname, &filInfoSelectedImage) == FR_OK)
							MountDiskImageFromCd(filInfo.fname, filInfoSelectedImage);
						else
							Error(ERROR_62_FILE_NOT_FOUND);
					}
					else
					{
						if (f_chdir(filInfo.fname) != FR_OK)
							Error(ERROR_62_FILE_NOT_FOUND);
						else
						{
#if !defined(PI1551SUPPORT)
							if (cbm_image_is_mounted()) DeactivateCbmImageMode();
#endif
							updateAction = DIR_PUSHED;
						}
					}
				}
				else
				{
					Error(ERROR_62_FILE_NOT_FOUND);
				}
			}
			f_closedir(&dir);
		}
	}
}

void Commands_Base::MKDir(int partition, char* filename)
{
	char filenameEdited[256];

	if (filename[0] == '/' && filename[1] == '/')
		sprintf(filenameEdited, "\\\\%s\\%s", DEFAULT_BROWSE_DIR + 1, filename + 2);
	else
		strcpy(filenameEdited, filename);
	int len = strlen(filenameEdited);

	for (int i = 0; i < len; i++)
	{
		if (filenameEdited[i] == '/')
			filenameEdited[i] = '\\';

		filenameEdited[i] = petscii2ascii(filenameEdited[i]);
	}

	f_mkdir(filenameEdited);
	updateAction = REFRESH;
}

void Commands_Base::RMDir(void)
{
	DIR dir;
	FILINFO filInfo;
	FRESULT res;
	char filename[256];
	Channel& channel = channels[15];

	const char* text = (char*)channel.buffer;

	text = ParseNextName(text, filename, true);
	if (filename[0])
	{
		res = f_findfirst(&dir, &filInfo, ".", (const TCHAR*)filename);
		if (res == FR_OK)
		{
			if (filInfo.fname[0] != 0 && IsDirectory(filInfo))
			{
				DEBUG_LOG("rmdir %s\r\n", filInfo.fname);
				f_unlink(filInfo.fname);
				updateAction = REFRESH;
			}
			f_closedir(&dir);
		}
		else
		{
			Error(ERROR_62_FILE_NOT_FOUND);
		}
	}
	else
	{
		Error(ERROR_34_SYNTAX_ERROR);
	}
}

void Commands_Base::FolderCommand(void)
{
	Channel& channel = channels[15];

	switch (toupper(channel.buffer[0]))
	{
		case 'M':
		{
			char* in = (char*)channel.buffer;
			int part;

			part = ParsePartition(&in);
			if (part > 0)
			{
				return;
			}
			in += 2;
			if (*in == ':')
				in++;
			MKDir(part, in);
		}
		break;
		case 'C':
		{
			char* in = (char*)channel.buffer;
			int part;

			part = ParsePartition(&in);
			if (part > 0)
			{
				return;
			}
			in += 2;
			if (*in == ':')
				in++;
			CD(part, in);
		}
		break;
		case 'R':
			RMDir();
		break;
		default:
			Error(ERROR_31_SYNTAX_ERROR);
		break;
	}
}

int Commands_Base::CreateNewDisk(char* filenameNew, char* ID, bool automount)
{
	DisplayMessage(240, 280, false, "Creating new disk", RGBA(0xff, 0xff, 0xff, 0xff), RGBA(0xff, 0, 0, 0xff));
	DisplayMessage(0, 0, true, "Creating new disk", RGBA(0xff, 0xff, 0xff, 0xff), RGBA(0xff, 0, 0, 0xff));

	switch (newDiskType)
	{
		case DiskImage::D64:
			if (!(strstr(filenameNew, ".d64") || strstr(filenameNew, ".D64")))
				strcat(filenameNew, ".d64");
		break;
		case DiskImage::G64:
			if (!(strstr(filenameNew, ".g64") || strstr(filenameNew, ".G64")))
				strcat(filenameNew, ".g64");
		break;
		default:
			return ERROR_25_WRITE_ERROR;
		break;
	}

	unsigned length = DiskImage::CreateNewDiskInRAM(filenameNew, ID);

	return WriteNewDiskInRAM(filenameNew, automount, length);
}

int Commands_Base::WriteNewDiskInRAM(char* filenameNew, bool automount, unsigned length)
{
	FILINFO filInfo;
	FRESULT res;

	res = f_stat(filenameNew, &filInfo);
	if (res == FR_NO_FILE)
	{
		DiskImage diskImage;
		diskImage.OpenD64((const FILINFO*)0, (unsigned char*)DiskImage::readBuffer, length);

		switch (newDiskType)
		{
			case DiskImage::D64:
				if (!diskImage.WriteD64(filenameNew))
					return ERROR_25_WRITE_ERROR;
			break;
			case DiskImage::G64:
				if (!diskImage.WriteG64(filenameNew))
					return ERROR_25_WRITE_ERROR;
			break;
			default:
				return ERROR_25_WRITE_ERROR;
			break;
		}

		if (automount && f_stat(filenameNew, &filInfo) == FR_OK)
		{
			DIR dir;
			Enter(dir, filInfo);
		}
		return(ERROR_00_OK);
	}
	else
	{
		return(ERROR_63_FILE_EXISTS);
	}
}

void Commands_Base::OpenFile()
{
	u8 secondary = secondaryAddress;
	Channel& channel = channels[secondary];
	if (cbm_image_is_mounted() && channel.command[0] != '$' && channel.command[0] != '#')
	{
		OpenCbmImageFile(secondary);
		return;
	}
	if (channel.command[0] == '#')
	{
		// Direct access is unsupported. Allow derived classes to handle special cases
		if (HandleSpecialOpenFile(channel))
		{
			return;
		}
	}
	else if (channel.command[0] == '$')
	{
	}
	else
	{
		if (!channel.open)
		{
			bool found = false;
			DIR dir;
			FRESULT res;
			const char* text;
			char filename[256];
			char filetype[8];
			char filemode[8];
			bool needFileToExist = true;
			bool writing = false;
			u8 mode = FA_READ;

			filetype[0] = 0;
			filemode[0] = 0;

			if (secondary == 1)
				strcat(filemode, "W");

			char* in = (char*)channel.command;
			int part = ParsePartition(&in);
			if (part > 0)
			{
				return;
			}
			if (*in == ':')
				in++;
			else
				in = (char*)channel.command;

			text = ParseName((char*)in, filename, true, true);
			if (text)
			{
				text = ParseNextName(text, filetype, true);
				if (text)
					text = ParseNextName(text, filemode, true);
			}

			bool starRequested = false;
			if (starFileName && starFileName[0] != 0)
			{
				if (filename[0] == '*')
				{
					starRequested = true;
				}
				else
				{
					const char* commandPtr = reinterpret_cast<const char*>(channel.command);
					if (*commandPtr == '*')
					{
						starRequested = true;
					}
					else if (isdigit(*commandPtr & 0x7f) && commandPtr[1] == ':' && commandPtr[2] == '*')
					{
						starRequested = true;
					}
				}
			}

			if (starRequested)
			{
				// Always construct absolute path under DEFAULT_BROWSE_DIR.
				// StarFileName is a bare filename (boot.t2sd); strip optional 0: partition prefix.
				const char* starPath = StripPartitionPrefix(starFileName);
				if (starPath[0] == '/')
					++starPath;

				size_t browseDirLen = strlen(DEFAULT_BROWSE_DIR);
				size_t starPathLen = strlen(starPath);
				if (browseDirLen + 1 + starPathLen < sizeof(filename))
				{
					strncpy(filename, DEFAULT_BROWSE_DIR, sizeof(filename));
					filename[browseDirLen] = '/';
					strncpy(filename + browseDirLen + 1, starPath, sizeof(filename) - browseDirLen - 1);
					filename[browseDirLen + 1 + starPathLen] = '\0';
				}
				strncpy(lastOpenPath, filename, sizeof(lastOpenPath) - 1);
				lastOpenPath[sizeof(lastOpenPath) - 1] = '\0';
			}
			

			if (toupper(filetype[0]) == 'L')
			{
				return;
			}
			else
			{
				switch (toupper(filemode[0]))
				{
					case 'W':
						needFileToExist = false;
						writing = true;
						mode = FA_CREATE_ALWAYS | FA_WRITE;
					break;
					case 'A':
						needFileToExist = true;
						writing = true;
						mode = FA_OPEN_APPEND | FA_WRITE;
					break;
					case 'R':
						needFileToExist = true;
						writing = false;
						mode = FA_READ;
					break;
				}
			}

			channel.writing = writing;

			if (needFileToExist)
			{
				// Star file uses an absolute path; FindFirst only pattern-matches
				// basenames in the current directory.
				if (starRequested)
				{
					res = f_open(&channel.file, filename, mode);
					if (res == FR_OK)
					{
						found = true;
						channel.open = true;
						f_stat(filename, &channel.filInfo);
					}
					else
					{
						// Fall back to case-insensitive match in the star file directory.
						char dirPath[256];
						char starBase[256];
						strncpy(dirPath, filename, sizeof(dirPath));
						dirPath[sizeof(dirPath) - 1] = '\0';
						char* lastSlash = strrchr(dirPath, '/');
						if (lastSlash)
						{
							strncpy(starBase, lastSlash + 1, sizeof(starBase));
							starBase[sizeof(starBase) - 1] = '\0';
							*lastSlash = '\0';
						}
						else
						{
							strncpy(starBase, filename, sizeof(starBase));
							starBase[sizeof(starBase) - 1] = '\0';
							dirPath[0] = '\0';
						}

						if (dirPath[0] != '\0' && f_opendir(&dir, dirPath) == FR_OK)
						{
							while (f_readdir(&dir, &channel.filInfo) == FR_OK && channel.filInfo.fname[0] != 0)
							{
								if ((channel.filInfo.fattrib & AM_DIR) != 0)
									continue;
								if (strcasecmp(channel.filInfo.fname, starBase) == 0)
								{
									char resolvedPath[256];
									snprintf(resolvedPath, sizeof(resolvedPath), "%s/%s", dirPath, channel.filInfo.fname);
									res = f_open(&channel.file, resolvedPath, mode);
									if (res == FR_OK)
									{
										found = true;
										channel.open = true;
										strncpy(filename, resolvedPath, sizeof(filename) - 1);
										filename[sizeof(filename) - 1] = '\0';
										strncpy(lastOpenPath, resolvedPath, sizeof(lastOpenPath) - 1);
										lastOpenPath[sizeof(lastOpenPath) - 1] = '\0';
									}
									break;
								}
							}
							f_closedir(&dir);
						}
					}
				}
				else if (FindFirst(dir, filename, channel.filInfo))
				{
					res = FR_OK;
					while ((channel.filInfo.fattrib & AM_DIR) == AM_DIR)
					{
						res = f_findnext(&dir, &channel.filInfo);
					}

					if (res == FR_OK && channel.filInfo.fname[0] != 0)
					{
						found = true;
						res = f_open(&channel.file, channel.filInfo.fname, mode);
						if (res == FR_OK)
							channel.open = true;
					}
				}
				else
				{
					Error(ERROR_62_FILE_NOT_FOUND);
				}

				if (!found)
				{
					strncpy(lastOpenPath, filename, sizeof(lastOpenPath) - 1);
					lastOpenPath[sizeof(lastOpenPath) - 1] = '\0';
					DEBUG_LOG("Can't find %s", filename);
					Error(ERROR_62_FILE_NOT_FOUND);
				}
			}
			else
			{
				res = f_open(&channel.file, filename, mode);
				if (res == FR_OK)
				{
					channel.open = true;
					channel.cursor = 0;
					res = f_stat(filename, &channel.filInfo);
				}
			}
		}
	}
}

void Commands_Base::OpenCbmImageFile(u8 secondary)
{
	Channel& ch = channels[secondary];
	CloseCbmImageChannel(secondary);
	ch.open = false;

	if (!cbm_image_is_mounted())
	{
		Error(ERROR_74_DRlVE_NOT_READY);
		return;
	}

	char filename[256];
	char* in = (char*)ch.command;
	int part = ParsePartition(&in);
	(void)part;
	if (*in == ':')
		in++;
	else
		in = (char*)ch.command;
    // CBM OPEN supports a file type and access mode after the name.
    // Secondary 1 defaults to PRG,W; other secondaries default to PRG,R.
    const char* rest=ParseName(in, filename, true, true);
    bool writing=secondary==1;
    CbmFileType type=secondary<2?CBM_T_PRG:CBM_T_DEL;
    if(rest && *rest==',') {
        char option[256];
        rest=ParseName(rest+1,option,true,true);
        if(toupper(static_cast<unsigned char>(option[0]))=='S')type=CBM_T_SEQ;
        else if(toupper(static_cast<unsigned char>(option[0]))=='U')type=CBM_T_USR;
        else if(toupper(static_cast<unsigned char>(option[0]))=='W')writing=true;
        else if(toupper(static_cast<unsigned char>(option[0]))=='R')writing=false;
        else if(toupper(static_cast<unsigned char>(option[0]))!='P') {Error(64);return;}
        if(rest && *rest==',') {
            ParseName(rest+1,option,true,true);
            if(toupper(static_cast<unsigned char>(option[0]))=='W')writing=true;
            else if(toupper(static_cast<unsigned char>(option[0]))=='R')writing=false;
            else {Error(ERROR_31_SYNTAX_ERROR);return;}
        }
    }
    if(writing && type==CBM_T_DEL)type=CBM_T_PRG;
    u32 fileSize=0;
    bool ok=writing?cbm_image_open_write(secondary,filename,type):
        cbm_image_open_file(secondary,filename,fileSize,type);
    if(!ok) {
        strncpy(lastOpenPath,filename,sizeof(lastOpenPath)-1);
        lastOpenPath[sizeof(lastOpenPath)-1]=0;
        Error(static_cast<u8>(writing?cbm_image_error():62));
        return;
    }
    ch.open=true;
    ch.imageFile=true;
    ch.imageChannel=secondary;
    ch.writing=writing;

	ch.cursor = 0;
	ch.bytesSent = 0;
	ch.fileSize = fileSize;
}

void Commands_Base::Listen()
{
	u8 byte;

	if ((commandCode & 0x0f) == 0x0f || (commandCode & 0xf0) == 0xf0)
	{
		Channel& channel = channels[15];
		channel.Close();

		while (!ReadSerialPortByte(byte, false))
		{
			if (!channel.WriteFull())
			{
				channel.buffer[channel.cursor++] = byte;
			}
			if (receivedEOI)
				receivedCommand = true;
		}

		if (channel.cursor > 1)
		{
			// Strip any CRs from the command
			if (channel.buffer[channel.cursor - 1] == 0x0d) channel.cursor -= 1;
			else if (channel.cursor > 2 && channel.buffer[channel.cursor - 2] == 0x0d) channel.cursor -= 2;
		}

		// TODO: Should not do this - should use command length to test for the end of a command
		if (!channel.WriteFull())
			channel.buffer[channel.cursor] = 0;
	}
	else
	{
		OpenFile();
		SaveFile();
	}
}

void Commands_Base::Talk()
{
	if (commandCode == 0x6f)
	{
		SendError();
	}
	else
	{
		Channel& channelCommand = channels[15];

		if (channelCommand.buffer[0] == '$')
		{
			LoadDirectory();
		}
		else
		{
			OpenFile();
			LoadFile();
		}
	}
}
