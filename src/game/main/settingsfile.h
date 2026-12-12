//=============================================================================
// File:        settingsfile.h
//
// Description: srr2.ini, the settings file for the Windows port's options.
//
//              Every option the port adds (SRR2_SHADOWS, SRR2_FOV, ...) is
//              read from the environment. srr2.ini, next to SRR2.exe, sets
//              any of them without touching the environment: each line is
//              "name = value", the name with or without the SRR2_ prefix.
//              A variable already set in the environment wins over the
//              file, so a one-off launch can still override it.
//
//              The game's own settings stay in simpsons.ini. The game writes
//              this file only to create a commented template when it is
//              missing, and to save options changed in its menus.
//=============================================================================

#ifndef SETTINGSFILE_H
#define SETTINGSFILE_H

// Reads srr2.ini into the environment. Call first thing in main(), before
// anything reads an SRR2_ setting.
void LoadSettingsFile();

// Logs what LoadSettingsFile() did. Call once logging is set up.
void LogSettingsFile();

// Sets name (without the SRR2_ prefix) to value in srr2.ini, replacing the
// line that sets it, or its commented example, and keeping every other line.
// Takes effect at the next start unless the caller also applies it.
bool SaveSetting(const char* name, const char* value);

#endif // SETTINGSFILE_H
