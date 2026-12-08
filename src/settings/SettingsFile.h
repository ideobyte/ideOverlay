#pragma once
#include <string>

#include "settings/Settings.h"

// settings.ini in %APPDATA%\<app>. Plain text you can read and edit; anything missing or
// not understood keeps its default, so a damaged file never stops the overlay starting.
namespace settings {

std::wstring SettingsPath();

// False if there is no file (the defaults stay).
bool Load(Settings& s);

// Writes a temporary file and moves it over the old one, so a crash or power cut mid-save
// leaves either the old file or the new one, never half of one.
bool Save(const Settings& s);

}  // namespace settings
