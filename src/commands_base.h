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

#ifndef COMMANDS_BASE_H
#define COMMANDS_BASE_H

#include "ff.h"
#include "debug.h"
#include "DiskImage.h"
#include "Petscii.h"
#include "FileBrowser.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <algorithm>

#define CBM_NAME_LENGTH 16
#define CBM_NAME_LENGTH_MINUS_D64 CBM_NAME_LENGTH-4

#define DIRECTORY_ENTRY_SIZE 32

#define ERROR_00_OK 0
#define ERROR_25_WRITE_ERROR 25
#define ERROR_30_SYNTAX_ERROR 30
#define ERROR_31_SYNTAX_ERROR 31
#define ERROR_32_SYNTAX_ERROR 32
#define ERROR_33_SYNTAX_ERROR 33
#define ERROR_34_SYNTAX_ERROR 34
#define ERROR_39_FILE_NOT_FOUND 39
#define ERROR_62_FILE_NOT_FOUND 62
#define ERROR_63_FILE_EXISTS 63
#define ERROR_70_NO_CHANNEL 70
#define ERROR_73_DOSVERSION 73
#define ERROR_74_DRlVE_NOT_READY 74

class Commands_Base
{
public:
	enum UpdateAction
	{
		NONE,
		IMAGE_SELECTED,
		DIR_PUSHED,
		POP_DIR,
		POP_TO_ROOT,
		REFRESH,
		DEVICEID_CHANGED,
		DEVICE_SWITCHED,
		SWAP_LIST_CLEARED,
		RESET
	};

	enum DeviceRole
	{
		DEVICE_ROLE_PASSIVE,
		DEVICE_ROLE_LISTEN,
		DEVICE_ROLE_TALK
	};

	Commands_Base();
	virtual ~Commands_Base() {}

	virtual void Initialise() {}

	void SetDeviceId(u8 id) { deviceID = id; }
	u8 GetDeviceId() { return deviceID; }
	u8 GetSecondaryAddress() { return secondaryAddress; }
	DeviceRole GetDeviceRole() { return deviceRole; }

	void SetLowercaseBrowseModeFilenames(bool value) { lowercaseBrowseModeFilenames = value; }
	void SetNewDiskType(DiskImage::DiskType type) { newDiskType = type; }
	void SetStarFileName(const char* fileName) { starFileName = fileName; }

	virtual void Reset(void);
	virtual void SimulateIECBegin(void) = 0;
	virtual UpdateAction SimulateIECUpdate(void) = 0;

	const char* GetNameOfImageSelected() const { return selectedImageName; }
	const FILINFO* GetImageSelected() const { return &filInfoSelectedImage; }
	void ClearPendingImageSelection();
	bool FinishFiles(); // flush buffered host writes and close files before a full reboot
	const char* GetLastOpenPath() const { return lastOpenPath; }
	const char* GetSwapListPath() const { return swapListPath; }
	u8 GetImageListingMode() const { return imageListingMode; }
	bool GetWildcardMatchTail() const { return wildcardMatchTail; }
	bool GetExtensionHiding() const { return extensionHiding; }

	void SetMountedDiskImagePath(const char* path);
	static bool PathUsesQuasiMountOnly(const char* path);
	static bool PathUsesSectorEmulation(const char* path);
	static bool IsCdMountableImage(const char* path);
	bool MountDiskImageFromCd(const char* path, const FILINFO& filInfo);
	bool ActivateCbmImageMode(const char* path);
	void DeactivateCbmImageMode();
	bool ExitQuasiMountIfActive();
	const char* GetMountedDiskImagePath() const { return mountedImagePath; }
	bool IsCbmImageModeActive() const;
	bool EnsureCbmImageModeFromMounted();
	bool ReadCbmImageChannelByte(u8 channel, u8& data);
	u32 GetCbmImageChannelFileSize(u8 channel) const;
	u32 GetCbmImageChannelPosition(u8 channel) const;
	bool IsCbmImageChannelAtEof(u8 channel) const;
	void SetCbmImageChannelPosition(u8 channel, u32 position);

	void SetHeaderVersion();
	int CreateNewDisk(char* filenameNew, char* ID, bool automount);

	void SetDisplayingDevices(bool displayingDevices) { this->displayingDevices = displayingDevices; }

	bool ReadWallClock(unsigned& year, unsigned& month, unsigned& day,
		unsigned& hour, unsigned& minute, unsigned& second) const;
	bool WriteWallClock(unsigned year, unsigned month, unsigned day,
		unsigned hour, unsigned minute, unsigned second);

protected:
	enum ATNSequence 
	{
		ATN_SEQUENCE_IDLE,
		ATN_SEQUENCE_ATN,
		ATN_SEQUENCE_RECEIVE_COMMAND_CODE,
		ATN_SEQUENCE_HANDLE_COMMAND_CODE,
		ATN_SEQUENCE_COMPLETE
	};

	struct Channel
	{
		u8 buffer[0x1000];
		u8 command[0x100];

		FILINFO filInfo;
		FIL file;
		u32 cursor;
		u32 bytesSent;
		u32 open : 1;
		u32 writing : 1;
		u32 fileSize;
		bool imageFile = false;
		u8 imageChannel = 16;

		Channel() : cursor(0), bytesSent(0), open(0), writing(0), fileSize(0) {
            memset(command,0,sizeof(command));
        }
		void Close();
		bool Finish();
		bool WriteFull() const { return cursor >= sizeof(buffer); }
		bool CanFit(u32 bytes) const { return bytes <= sizeof(buffer) - cursor; }
	};

	// Pure virtual methods that must be implemented by derived classes
	virtual bool WriteSerialPortByte(u8 data, bool eoi) = 0;
	virtual void ReadBrowseMode() = 0;
	virtual bool IsReset() = 0;

	// Optional method for reading serial port bytes (used by IEC, not TCBM)
	// Returns true if ATN detected (should abort), false otherwise
	virtual bool ReadSerialPortByte(u8& byte, bool eoi = false)
	{
		// Default implementation - unused by TCBM
		byte = 0;
		return false;
	}

	// Protocol-specific methods that may be overridden
	virtual bool CheckATN(void) { return false; }
	virtual void OnATNSequenceComplete() {}
	virtual bool HandleSpecialOpenFile(Channel& channel) { return false; } // Return true if handled
	virtual u32 ClockTicks() const;

	virtual void Listen();
	virtual void Talk();
	virtual void LoadFile();
	virtual void SaveFile();

	void AddDirectoryEntry(Channel& channel, const char* name, u16 blocks, int fileType,
		const char* typeName = 0, bool hidden = false);
	void AddTimestampDirectoryEntry(Channel& channel, const FILINFO& filInfo, const char* name,
		u16 blocks, int fileType, bool longFormat);
	void AppendCbmImageDirLine(Channel& channel, const u8* rawEntry);
	virtual void LoadDirectory();
	void LoadDirectory(const u8* command);
	void LoadCbmImageDirectory();
	void AppendDirectoryStream(Channel& channel, const u8* data, size_t length);
	void OpenFile();
	void OpenCbmImageFile(u8 secondary);
	void CloseCbmImageChannel(u8 secondary);
	void CloseFile(u8 secondary);
	void CloseAllChannels();
	void SendError();
public:
	void Error(u8 errorCode, u8 track = 0, u8 sector = 0);
protected:

	bool Enter(DIR& dir, FILINFO& filInfo);
	bool FindFirst(DIR& dir, const char* matchstr, FILINFO& filInfo);
	static inline bool IsDirectory(FILINFO& filInfo) { return (filInfo.fattrib & AM_DIR) == AM_DIR; }

	void FolderCommand(void);
	void CD(int partition, char* filename);
	void MKDir(int partition, char* filename);
	void RMDir(void);

	void Copy(void);
	void New(void);
	void Rename(void);
	void Scratch(void);
	void Position(void);
	void GetPartitionInfo(void);
	void ChangeDevice(void);

	void Memory(void);
	void User(void);
	void Extended(void);
	void SwapList(void);
	void ExtendedStatus(void);
	void TimeCommand(void);

	void ProcessCommand(void);

	bool SendBuffer(Channel& channel, bool eoi);

	u8 GetFilenameCharacter(u8 value);

	int WriteNewDiskInRAM(char* filenameNew, bool automount, unsigned length);

	// Shared state
	UpdateAction updateAction;
	u8 commandCode;
	bool receivedCommand : 1;
	bool receivedEOI : 1;
	
	u8 deviceID;
	u8 secondaryAddress;
	ATNSequence atnSequence;
	DeviceRole deviceRole;

	struct TimerMicroSeconds
	{
		TimerMicroSeconds()
		{
			count = 0;
			timeout = 0;
		}

		void Start(u32 amount)
		{
			count = 0;
			timeout = amount;
		}

		inline bool TimedOut() { return count >= timeout; }

		bool Tick()
		{
			// Derived classes should implement timing via their bus WaitMicroSeconds in protocol-specific code
			// This just increments the counter
			count++;
			return TimedOut();
		}

		u32 count;
		u32 timeout;
	};

	TimerMicroSeconds timer;

	Channel channels[16];

	char selectedImageName[256];
	FILINFO filInfoSelectedImage;
	char lastOpenPath[256];
	char mountedImagePath[256];
	char swapListPath[256];

	const char* starFileName;

	bool displayingDevices;
	bool lowercaseBrowseModeFilenames;
	DiskImage::DiskType newDiskType;
	u8 imageListingMode;
	bool wildcardMatchTail;
	bool extensionHiding;
	bool clockSet;
	u32 clockBaseTicks;
	u64 clockBaseSeconds;

	char errorMessage[64];
	u8 errorLength;
	u8 currentDeviceIndex;
};

#endif // COMMANDS_BASE_H
