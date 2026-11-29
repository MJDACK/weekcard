// .ics 解析：只做周课表需要的子集
#pragma once

#include <string>
#include <vector>

#include "model.h"

// weekStart: 目标那一周周一的 day 数（1970 起）
// 返回落在这一周内的事件；skippedAllDay 是跳过的全天事件数
bool parseIcs(const std::string& path, int weekStart, std::vector<Event>& out,
              int& skippedAllDay, std::wstring& err, const std::wstring& forceCategory = L"");
