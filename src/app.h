#pragma once
#include <string>
// Opens the app window and returns once it is closed. folder is where slicer.exe, profiles and models are.
// With show off it prints the address instead of opening a window, for testing.
int runApp(const std::string& folder, bool show);
