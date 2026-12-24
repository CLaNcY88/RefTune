// Test-only stubs for the Windows console test executable.
//
// MinGW links its own default-manifest.o into every EXE, so the test exe loads
// comctl32 v5 (no Common Controls 6 manifest) and fails before main() with
// 0xC0000139 because JUCE's GUI module imports TaskDialogIndirect (v6 only).
// The tests never open native task dialogs, so resolve it locally.
#ifdef _WIN32
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>

extern "C" int WINAPI TaskDialogIndirect (const void*, int*, int*, BOOL*)
{
    return 0;
}

// commctrl.h declares TaskDialogIndirect as dllimport (callers load the
// function address from __imp_TaskDialogIndirect), so point that at the stub
// and keep the linker from pulling the comctl32 import thunk.
extern "C" void* __imp_TaskDialogIndirect = reinterpret_cast<void*> (&TaskDialogIndirect);
#endif
