#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "output.h"

void setup_utf8_output() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}
