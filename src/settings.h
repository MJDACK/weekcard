#pragma once

#include <string>
#include <windows.h>

// 打开设置窗口；关闭后调用方负责重新加载数据
void openSettingsDialog(HWND owner, const std::string& dataPath, int& weekIndex,
                        bool& wheel, std::string& exportPath);
