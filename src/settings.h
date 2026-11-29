#pragma once

#include <string>

#include <string>
#include <windows.h>
#include "model.h"

// 打开设置窗口；关闭后调用方负责重新加载数据
void openSettingsDialog(HWND owner, const std::string& dataPath, int& weekIndex,
                        bool& wheel, std::string& exportPath);

// 由 main.cpp 提供
bool weekcard_export_ics(const std::wstring& path, int* countOut);
bool weekcard_write_ics(const Doc& doc, const std::wstring& path, int* countOut);
