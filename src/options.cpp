// Pi1541 - A Commodore 1541 disk drive emulator
// Copyright(C) 2018 Stephen White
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

#include "options.h"
#include "OledSettings.h"
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#define INVALID_VALUE	((unsigned) -1)

char* TextParser::GetToken(bool includeSpace)
{
	bool isSpace;

	do
	{
	} while (ParseComment());

	while (*data != '\0')
	{
		isSpace = isspace(*data);

		if (!isSpace || (includeSpace && isSpace))
			break;

		data++;
	}

	if (*data == '\0')
		return 0;

	char* pToken = data;

	while (*data != '\0')
	{
		isSpace = isspace(*data);

		if ((!includeSpace && isSpace) || (*data == '\n') || (*data == '\r'))
		{
			*data++ = '\0';
			break;
		}
		data++;
	}

	return pToken;
}

void TextParser::SkipWhiteSpace()
{
	while (*data != '\0')
	{
		if (!isspace(*data))
			break;

		data++;
	}
}

bool TextParser::ParseComment()
{
	SkipWhiteSpace();

	if (*data == '\0')
		return 0;

	if (data[0] != '/')
		return false;

	if (data[1] == '/')
	{
		// One line comment
		data += 2;

		while (*data)
		{
			if (*data == '\n')
				break;

			data++;
		}
		SkipWhiteSpace();
		return true;
	}
	else if (data[1] == '*')
	{
		// Multiline comment
		data += 2;

		while (*data)
		{
			if (*data++ == '*' && *data && *data == '/')
			{
				data++;
				break;
			}
		}
		SkipWhiteSpace();
		return true;
	}
	return false;
}


Options::Options(void)
	: TextParser()
	, deviceID(8)
	, onResetChangeToStartingFolder(1)
	, extraRAM(0)
	, RAMBOard(0)
	, disableSD2IECCommands(0)
	, supportUARTInput(0)
	, graphIEC(0)
	, displayTracks(0)
	, quickBoot(0)
	, showOptions(0)
	, displayPNGIcons(0)
	, soundOnGPIO(0)
	, soundOnGPIODuration(1000)
	, soundOnGPIOFreq(1200)
	, invertIECInputs(0)
	, invertIECOutputs(1)
	, splitIECLines(1)
	, ignoreReset(0)
	, tapeMotorAlwaysOn(1)
	, tapeAutoplay(1)
	, skipMotorSpinUpDelay(0)
	, idleSleep(1)
	, fastloadByteDelayUs(32)
	, autoBootFB128(0)
	, displayTemperature(0)
	, displayPC(0)
	, displayTCBMDebug(0)
	, lowercaseBrowseModeFilenames(0)
	, screenWidth(1024)
	, screenHeight(768)
	, i2cBusMaster(1)
	, i2cLcdAddress(0x3C)
	, i2cRtcAddress(0x68)
	, i2cRtcType(I2CRtcType::DS3231)
	, i2cScan(0)
	, i2cLcdFlip(0)
	, i2cLcdOnContrast(128)
	, i2cLcdDimContrast(16)
	, i2cLcdDimTime(16)
	, i2cLcdUseCBMChar(0)
	, i2cLcdModel(LCD_UNKNOWN)
	, scrollHighlightRate(0.1f)
	, keyboardBrowseLCDScreen(0)
        , buttonEnter(1)
        , buttonUp(2)
        , buttonDown(3)
        , buttonBack(4)
        , buttonInsert(5)
	, rotaryEncoderEnable(0) //ROTARY:
	, rotaryEncoderInvert(0) //ROTARY:
{
	autoMountImageName[0] = 0;
	strcpy(ROMFontName, "chargen");
	strcpy(LcdLogoName, "1541classic");
	strcpy(autoBaseName, "autoname");
	C128BootSectorName[0] = 0;
	starFileName[0] = 0;
	strcpy(ROMName, "dos1551.bin");
	ROMNameSlot2[0] = 0;
	ROMNameSlot3[0] = 0;
	ROMNameSlot4[0] = 0;
	ROMNameSlot5[0] = 0;
	ROMNameSlot6[0] = 0;
	ROMNameSlot7[0] = 0;
	ROMNameSlot8[0] = 0;
	ROMName1581[0] = 0;
	ROMName1551[0] = 0;
	LCDName[0] = 0;
	newDiskType[0] = 0;
}

#define ELSE_CHECK_DECIMAL_OPTION(Name) \
	else if (strcasecmp(pOption, #Name) == 0) \
	{ \
		unsigned nValue = 0; \
		if ((nValue = GetDecimal(pValue)) != INVALID_VALUE) \
			Name = nValue; \
	}
#define ELSE_CHECK_FLOAT_OPTION(Name) \
	else if (strcasecmp(pOption, #Name) == 0) \
	{ \
		float value = 0; \
		if ((value = GetFloat(pValue)) != INVALID_VALUE) \
			Name = value; \
	}

void Options::Process(char* buffer)
{
	SetData(buffer);

	char* pOption;
	while ((pOption = GetToken()) != 0)
	{
		/*char* equals = */GetToken();
		char* pValue = GetToken();

		// Pi1551 options.txt — only settings that vary per installation.
		if ((strcasecmp(pOption, "Font") == 0) || (strcasecmp(pOption, "ChargenFont") == 0))
		{
			strncpy(ROMFontName, pValue, 255);
		}
		else if ((strcasecmp(pOption, "AutoMountImage") == 0))
		{
			strncpy(autoMountImageName, pValue, 255);
		}
		ELSE_CHECK_DECIMAL_OPTION(deviceID)
		ELSE_CHECK_DECIMAL_OPTION(onResetChangeToStartingFolder)
		ELSE_CHECK_DECIMAL_OPTION(RAMBOard)
		ELSE_CHECK_DECIMAL_OPTION(disableSD2IECCommands)
		ELSE_CHECK_DECIMAL_OPTION(graphIEC)
		ELSE_CHECK_DECIMAL_OPTION(quickBoot)
		ELSE_CHECK_DECIMAL_OPTION(showOptions)
		ELSE_CHECK_DECIMAL_OPTION(displayPNGIcons)
		ELSE_CHECK_DECIMAL_OPTION(soundOnGPIO)
		ELSE_CHECK_DECIMAL_OPTION(soundOnGPIODuration)
		ELSE_CHECK_DECIMAL_OPTION(soundOnGPIOFreq)
		ELSE_CHECK_DECIMAL_OPTION(ignoreReset)
		ELSE_CHECK_DECIMAL_OPTION(tapeMotorAlwaysOn)
		ELSE_CHECK_DECIMAL_OPTION(tapeAutoplay)
		ELSE_CHECK_DECIMAL_OPTION(skipMotorSpinUpDelay)
		ELSE_CHECK_DECIMAL_OPTION(idleSleep)
		ELSE_CHECK_DECIMAL_OPTION(fastloadByteDelayUs)
		ELSE_CHECK_DECIMAL_OPTION(autoMountEnabled)
		ELSE_CHECK_DECIMAL_OPTION(oledDimming)
		ELSE_CHECK_DECIMAL_OPTION(soundEnabled)
		else if (strcasecmp(pOption, "oledSound") == 0)
		{
			unsigned nValue = GetDecimal(pValue);
			if (nValue != INVALID_VALUE) soundEnabled = nValue;
		}
		ELSE_CHECK_DECIMAL_OPTION(lowercaseBrowseModeFilenames)
		ELSE_CHECK_DECIMAL_OPTION(displayTemperature)
		ELSE_CHECK_DECIMAL_OPTION(displayPC)
		ELSE_CHECK_DECIMAL_OPTION(displayTCBMDebug)
		ELSE_CHECK_DECIMAL_OPTION(i2cLcdAddress)
		ELSE_CHECK_DECIMAL_OPTION(i2cRtcAddress)
		else if (strcasecmp(pOption, "i2cRtcType") == 0)
		{
			if (strcasecmp(pValue, "ds1307") == 0) i2cRtcType = I2CRtcType::DS1307;
			else if (strcasecmp(pValue, "ds3231") == 0) i2cRtcType = I2CRtcType::DS3231;
		}
		ELSE_CHECK_DECIMAL_OPTION(i2cScan)
		ELSE_CHECK_DECIMAL_OPTION(i2cLcdFlip)
		ELSE_CHECK_DECIMAL_OPTION(i2cLcdOnContrast)
		ELSE_CHECK_DECIMAL_OPTION(i2cLcdDimContrast)
		ELSE_CHECK_DECIMAL_OPTION(i2cLcdDimTime)
		ELSE_CHECK_DECIMAL_OPTION(i2cLcdUseCBMChar)
		ELSE_CHECK_FLOAT_OPTION(scrollHighlightRate)
		ELSE_CHECK_DECIMAL_OPTION(rotaryEncoderEnable) //ROTARY:
		ELSE_CHECK_DECIMAL_OPTION(rotaryEncoderInvert) //ROTARY:
		else if ((strcasecmp(pOption, "StarFileName") == 0))
		{
			strncpy(starFileName, pValue, 255);
		}
		else if ((strcasecmp(pOption, "AutoBaseName") == 0))
		{
			strncpy(autoBaseName, pValue, 255);
		}
		else if ((strcasecmp(pOption, "LCDLogoName") == 0)
			|| (strcasecmp(pOption, "LcdLogoName") == 0))
		{
			strncpy(LcdLogoName, pValue, 255);
		}
		else if ((strcasecmp(pOption, "LCDName") == 0))
		{
			strncpy(LCDName, pValue, 255);
			if (strcasecmp(pValue, "ssd1306_128x64") == 0)
				i2cLcdModel = LCD_1306_128x64;
			else if (strcasecmp(pValue, "ssd1306_128x32") == 0)
				i2cLcdModel = LCD_1306_128x32;
			else if (strcasecmp(pValue, "sh1106_128x64") == 0)
				i2cLcdModel = LCD_1106_128x64;
		}
		else if ((strcasecmp(pOption, "ROM1") == 0) || (strcasecmp(pOption, "ROM") == 0))
		{
			strncpy(ROMName, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM2") == 0))
		{
			strncpy(ROMNameSlot2, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM3") == 0))
		{
			strncpy(ROMNameSlot3, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM4") == 0))
		{
			strncpy(ROMNameSlot4, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM5") == 0))
		{
			strncpy(ROMNameSlot5, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM6") == 0))
		{
			strncpy(ROMNameSlot6, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM7") == 0))
		{
			strncpy(ROMNameSlot7, pValue, 255);
		}
		else if ((strcasecmp(pOption, "ROM1551") == 0))
		{
			strncpy(ROMName1551, pValue, 255);
		}
		else if ((strcasecmp(pOption, "NewDiskType") == 0))
		{
			strncpy(newDiskType, pValue, 31);
		}
	}

	// Pi1551 hat: OLED is on I2C bus 1 (GPIO2/SDA, GPIO3/SCL). GPIO0 is tape sense.
	i2cBusMaster = 1;
}

unsigned Options::GetDecimal(char* pString)
{
	if (pString == 0 || *pString == '\0')
		return 0;

	return strtol(pString, NULL, 0);
}

float Options::GetFloat(char* pString)
{
	if (pString == 0 || *pString == '\0')
		return 0;

	return atof(pString);
}

const char* Options::GetRomName(int index) const
{
	if (index == 0)
	{
		if (ROMName[0] != 0)
			return ROMName;
		if (ROMName1551[0] != 0)
			return ROMName1551;
		return "dos1551.bin";
	}

	switch (index)
	{
	case 1:
		return ROMNameSlot2;
	case 2:
		return ROMNameSlot3;
	case 3:
		return ROMNameSlot4;
	case 4:
		return ROMNameSlot5;
	case 5:
		return ROMNameSlot6;
	case 6:
		return ROMNameSlot7;
	case 7:
		return ROMNameSlot8;
	}
	return ROMName;
}

const char* Options::GetRomName1551() const
{
	if (ROMName1551[0] == 0)
		return "dos1551-318008-01.bin";
	else
		return ROMName1551;
}

const char* Options::GetRomName1581() const
{
	if (ROMName1581[0] == 0)
		return "1581-rom.318045-02.bin";
	else
		return ROMName1581;
}

bool Options::LoadRuntimeText(const std::string& text)
{
    std::map<oled::Setting, int> parsed;
    if (!oled::ParseRuntimeSettings(text, parsed)) return false;
    Options defaults;
    for (unsigned i = 0; i < (unsigned)oled::Setting::Count; ++i) {
        oled::Setting id = (oled::Setting)i;
        SetRuntime(id, parsed.count(id) ? parsed[id] : defaults.Runtime(id));
    }
    return true;
}

int Options::Runtime(oled::Setting id) const
{
    using oled::Setting;
    switch (id) {
    case Setting::Device: return deviceID;
    case Setting::Idle: return idleSleep;
    case Setting::RAM: return RAMBOard;
    case Setting::Spinup: return skipMotorSpinUpDelay;
    case Setting::IgnoreReset: return ignoreReset;
    case Setting::MotorAlways: return tapeMotorAlwaysOn;
    case Setting::TapeAutoplay: return tapeAutoplay;
    case Setting::AutoMount: return autoMountEnabled;
    case Setting::ResetPath: return onResetChangeToStartingFolder;
    case Setting::Lowercase: return lowercaseBrowseModeFilenames;
    case Setting::SD2IEC: return !disableSD2IECCommands;
    case Setting::Contrast: return I2CLcdOnContrast();
    case Setting::Dimming: return oledDimming;
    case Setting::Orient: return i2cLcdFlip;
    case Setting::Font: return i2cLcdUseCBMChar;
    case Setting::Scroll: return scrollHighlightRate > 0 ? (int)(scrollHighlightRate * 1000 + 0.5f) : 100;
    case Setting::Reverse: return rotaryEncoderInvert;
    case Setting::Sound: return soundEnabled;
    case Setting::Freq: return soundOnGPIOFreq;
    case Setting::Temp: return displayTemperature;
    case Setting::DimTime: return i2cLcdDimTime;
    case Setting::DimLevel: return i2cLcdDimContrast;
    case Setting::Duration: return soundOnGPIODuration;
    case Setting::SoundMode: return soundOnGPIO;
    case Setting::NewType: return GetNewDiskType() == DiskImage::G64;
    default: return 0;
    }
}
void Options::SetRuntime(oled::Setting id, int value)
{
    using oled::Setting;
    switch (id) {
    case Setting::Device: deviceID = value; break;
    case Setting::Idle: idleSleep = value; break;
    case Setting::RAM: RAMBOard = value; break;
    case Setting::Spinup: skipMotorSpinUpDelay = value; break;
    case Setting::IgnoreReset: ignoreReset = value; break;
    case Setting::MotorAlways: tapeMotorAlwaysOn = value; break;
    case Setting::TapeAutoplay: tapeAutoplay = value; break;
    case Setting::AutoMount: autoMountEnabled = value; break;
    case Setting::ResetPath: onResetChangeToStartingFolder = value; break;
    case Setting::Lowercase: lowercaseBrowseModeFilenames = value; break;
    case Setting::SD2IEC: disableSD2IECCommands = !value; break;
    case Setting::Contrast: i2cLcdOnContrast = std::max(1, std::min(255, value)); break;
    case Setting::Dimming: oledDimming = value; break;
    case Setting::Orient: i2cLcdFlip = value; break;
    case Setting::Font: i2cLcdUseCBMChar = value; break;
    case Setting::Scroll: scrollHighlightRate = value / 1000.0f; break;
    case Setting::Reverse: rotaryEncoderInvert = value; break;
    case Setting::Sound: soundEnabled = value; break;
    case Setting::Freq: soundOnGPIOFreq = value; break;
    case Setting::Temp: displayTemperature = value; break;
    case Setting::DimTime: i2cLcdDimTime = value; break;
    case Setting::DimLevel: i2cLcdDimContrast = value; break;
    case Setting::Duration: soundOnGPIODuration = value; break;
    case Setting::SoundMode: soundOnGPIO = value; break;
    case Setting::NewType: strcpy(newDiskType, value ? "g64" : "d64"); break;
    default: break;
    }
}

DiskImage::DiskType Options::GetNewDiskType() const
{
	if (strcasecmp(newDiskType, "g64") == 0)
		return DiskImage::G64;

	return DiskImage::D64;
}
