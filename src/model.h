// 数据模型：周、事件、冲突计算，以及 JSON 读写
#pragma once

#include <string>
#include <vector>

struct Event {
    int day = 0;                 // 0=周一 … 6=周日
    std::wstring title;
    std::wstring start;          // "08:30"
    std::wstring end;            // "10:05"
    std::wstring place;
    std::wstring category = L"course";
};

struct Week {
    std::wstring label;
    std::string start;           // "2026-11-30"
    int dayStart = 8;
    int dayEnd = 22;
    std::vector<Event> events;
};

struct Doc {
    std::wstring owner;
    std::vector<Week> weeks;
};

// UTF-8 <-> UTF-16
std::wstring toWide(const std::string& s);
std::string toUtf8(const std::wstring& s);

// 时间
int parseHM(const std::wstring& s);           // "08:30" -> 510
std::wstring fmtHM(int minutes);              // 510 -> "08:30"

// 日期
bool parseDate(const std::string& s, int& y, int& m, int& d);
int dateToDays(int y, int m, int d);           // 自 1970-01-01 起的天数
std::string daysToDate(int days, bool withYear = true);
std::wstring dateLabel(const std::string& iso);  // "2026-11-30" -> "11-30"

// 文件
Doc loadDoc(const std::string& pathUtf8);
bool saveDoc(const std::string& pathUtf8, const Doc& doc, std::wstring* err = nullptr);

// 冲突：lanes[i] = {lane, total}，conflict[i] = 该事件是否与他人重叠
struct Lanes {
    std::vector<std::pair<int, int>> lanes;
    std::vector<bool> conflict;
    int count = 0;
};
Lanes computeLanes(const std::vector<Event>& events);

// 找今天落在第几周；找不到就返回最近的一周
int weekIndexOf(const Doc& doc, int todayDays);
