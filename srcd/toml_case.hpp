#pragma once
#include <string>
struct InitSetting;
void readTomlCase(const std::string& filename, InitSetting& settings);
