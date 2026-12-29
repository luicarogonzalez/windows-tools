// The programs that start with the session. Explorer normally opens them; without it, that is up to the bar.
#pragma once
#include "common.h"

struct StartupProgram
{
    std::wstring name, file, arguments;
};

/// Separates the executable from its arguments. Many programs register without quotes even though their path has spaces.
StartupProgram parseCommand(const std::wstring& name, const std::wstring& command);
/// Whether the mark left by Task Manager allows it to start. Without a mark, it starts.
bool isStartupApproved(const std::vector<BYTE>& mark);

/// Where Windows records what has already been done in a session. It is deleted by itself at sign-out.
std::wstring startupSessionKey(DWORD session);
/// Records that the startup programs have already been opened, so that nobody else opens them. False if it was already recorded.
bool claimStartup(DWORD session);

/// The enabled ones, in the order Windows opens them.
std::vector<StartupProgram> startupPrograms();
/// Opens them, unless it was already done in this session.
void runStartupPrograms();
