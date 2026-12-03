// Daniel DOOM: on Windows a crash says where it happened, in the log the
// launcher shows.  Kept apart from the game's headers: windows.h has its own
// "boolean".
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>

static LONG WINAPI D_CrashReport(EXCEPTION_POINTERS* ep)
{
	HMODULE base = GetModuleHandleA(NULL);
	void* at = ep->ExceptionRecord->ExceptionAddress;

	fprintf(stderr, "\nCRASH: exception 0x%08lx at %p (exe+0x%llx)\n",
		(unsigned long)ep->ExceptionRecord->ExceptionCode, at,
		(unsigned long long)((char*)at - (char*)base));
	fflush(stderr);
	fflush(stdout);
	return EXCEPTION_CONTINUE_SEARCH;
}

void D_InstallCrashReport(void)
{
	SetUnhandledExceptionFilter(D_CrashReport);
	setvbuf(stdout, NULL, _IONBF, 0);   // the log keeps everything up to a crash
}
#else
void D_InstallCrashReport(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
}
#endif
