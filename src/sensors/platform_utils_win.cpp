#include "platform_utils.h"
#include <cstddef>
#include <cstdlib>
#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

struct GLFWwindow;
extern "C" GLFWwindow* glfwGetCurrentContext(void);
extern "C" void* glfwGetWin32Window(GLFWwindow*);

void* Platform_GetNativeWindowHandle(void) {
    GLFWwindow* ctx = glfwGetCurrentContext();
    if (!ctx) return NULL;
    return (void*)glfwGetWin32Window(ctx);
}

void Platform_OpenURL(const char* url) {
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "start \"\" \"%s\"", url);
    system(cmd);
}

void Platform_HideOwnConsole(void) {
    HWND hwnd = GetConsoleWindow();
    if (!hwnd) return;
    DWORD pids[4] = {0};
    DWORD n = GetConsoleProcessList(pids, 4);
    if (n == 1) ShowWindow(hwnd, SW_HIDE);
}
