#ifndef PLATFORM_UTILS_H
#define PLATFORM_UTILS_H

// Platform-independent helper to retrieve the native window handle.
// On Windows: returns HWND from GLFW.
// On Linux: returns NULL (unused for tablet).
void* Platform_GetNativeWindowHandle(void);

// Open a URL in the default browser (platform-specific).
void Platform_OpenURL(const char* url);

// Hide the console window only when this process owns it exclusively.
// Used by --headless so launchers do not leave a console window on screen.
// Does nothing when the console is shared with a parent terminal.
void Platform_HideOwnConsole(void);

#endif
