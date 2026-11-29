#include "ics.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <regex>
#include <sstream>

static bool looksUtf8(const std::string& s) {
    int need = 0;
    for (unsigned char c : s) {
        if (need == 0) {
            if (c < 0x80) continue;
            if ((c >> 5) == 0x6) need = 1;
            else if ((c >> 4) == 0xE) need = 2;
            else if ((c >> 3) == 0x1E) need = 3;
            else return false;
        } else {
            if ((c >> 6) != 0x2) return false;
            need--;
        }
    }
    return need == 0;
}

static std::wstring decodeText(const std::string& raw) {
    // 去 BOM
    std::string s = raw;
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB &&
        (unsigned char)s[2] == 0xBF)
        s = s.substr(3);
    if (looksUtf8(s)) return toWide(s);
    // 退回 GB18030
    int n = MultiByteToWideChar(54936, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return toWide(s);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(54936, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::wstring guessCategory(const std::wstring& title) {
    struct KW { const wchar_t* s; const wchar_t* cat; };
    static const KW dutyKW[] = {{L"值班", L"duty"}, {L"执勤", L"duty"},
                                {L"站岗", L"duty"}, {L"轮值", L"duty"}};
    static const KW workKW[] = {{L"会", L"work"},   {L"活动", L"work"},
                                {L"演出", L"work"}, {L"比赛", L"work"},
                                {L"志愿", L"work"}, {L"讲座", L"work"},
                                {L"培训", L"work"}, {L"排练", L"work"}};
    for (auto& k : dutyKW)
        if (title.find(k.s) != std::wstring::npos) return k.cat;
    for (auto& k : workKW)
        if (title.find(k.s) != std::wstring::npos) return k.cat;
    return L"course";
}

static std::vector<std::wstring> split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> out;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == sep) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

bool parseIcs(const std::string& path, int weekStart, std::vector<Event>& out,
              int& skippedAllDay, std::wstring& err, const std::wstring& forceCategory) {
    skippedAllDay = 0;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { err = L"打不开文件"; return false; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string raw(n > 0 ? n : 0, '\0');
    if (n > 0) fread(&raw[0], 1, n, f);
    fclose(f);

    std::wstring text = decodeText(raw);
    // 统一换行
    std::wstring t;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == L'\r') {
            if (i + 1 < text.size() && text[i + 1] == L'\n') i++;
            t += L'\n';
        } else {
            t += text[i];
        }
    }
    // 折行还原
    std::wstring unfolded;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == L'\n' && i + 1 < t.size() && (t[i + 1] == L' ' || t[i + 1] == L'\t')) {
            i++;
            continue;
        }
        unfolded += t[i];
    }

    struct Prop { std::wstring params; std::wstring value; };
    std::vector<std::map<std::wstring, Prop>> events;
    std::map<std::wstring, Prop> cur;
    bool inEvent = false;

    std::wstringstream ss(unfolded);
    std::wstring line;
    while (std::getline(ss, line)) {
        if (line.rfind(L"BEGIN:VEVENT", 0) == 0) { cur.clear(); inEvent = true; continue; }
        if (line.rfind(L"END:VEVENT", 0) == 0) {
            if (inEvent) events.push_back(cur);
            inEvent = false;
            continue;
        }
        if (!inEvent) continue;
        size_t colon = line.find(L':');
        if (colon == std::wstring::npos) continue;
        std::wstring key = line.substr(0, colon);
        std::wstring value = line.substr(colon + 1);
        std::vector<std::wstring> parts = split(key, L';');
        std::wstring name = parts[0];
        for (auto& ch : name) ch = towupper(ch);
        Prop p;
        for (size_t i = 1; i < parts.size(); i++) {
            if (parts[i].find(L'=') != std::wstring::npos) p.params += parts[i] + L";";
        }
        p.value = value;
        cur[name] = p;
    }

    for (auto& ev : events) {
        auto itStatus = ev.find(L"STATUS");
        if (itStatus != ev.end() && itStatus->second.value == L"CANCELLED") continue;
        auto itStart = ev.find(L"DTSTART");
        if (itStart == ev.end()) continue;
        std::wstring v = itStart->second.value;
        while (!v.empty() && (v.back() == L'\r' || v.back() == L' ')) v.pop_back();

        bool allDay = itStart->second.params.find(L"VALUE=DATE") != std::wstring::npos ||
                      v.size() == 8;
        if (allDay) { skippedAllDay++; continue; }

        int y = 0, mo = 0, d = 0, h = 0, mi = 0;
        bool utc = !v.empty() && v.back() == L'Z';
        if (swscanf_s(v.c_str(), L"%4d%2d%2dT%2d%2d", &y, &mo, &d, &h, &mi) < 5) continue;
        if (utc) {
            h += 8;
            if (h >= 24) {
                h -= 24;
                int days = dateToDays(y, mo, d) + 1;
                std::string ds = daysToDate(days);
                sscanf_s(ds.c_str(), "%d-%d-%d", &y, &mo, &d);
            }
        }
        int startDays = dateToDays(y, mo, d);
        int startMin = h * 60 + mi;

        int eh = h, emi = mi;
        auto itEnd = ev.find(L"DTEND");
        if (itEnd != ev.end()) {
            std::wstring ev2 = itEnd->second.value;
            if (ev2.size() >= 13 &&
                swscanf_s(ev2.c_str(), L"%4d%2d%2dT%2d%2d", &y, &mo, &d, &eh, &emi) >= 5) {
                if (ev2.back() == L'Z') { eh += 8; if (eh >= 24) eh -= 24; }
            }
        } else {
            eh = h + 1;
            emi = mi;
        }

        std::wstring title = L"未命名";
        auto itSum = ev.find(L"SUMMARY");
        if (itSum != ev.end()) title = itSum->second.value;
        while (!title.empty() && (title.back() == L'\r')) title.pop_back();

        std::wstring place;
        auto itLoc = ev.find(L"LOCATION");
        if (itLoc != ev.end()) place = itLoc->second.value;

        std::wstring cat = forceCategory.empty() ? guessCategory(title) : forceCategory;

        // 简单的周重复展开
        std::vector<int> occurrences{startDays};
        auto itRrule = ev.find(L"RRULE");
        if (itRrule != ev.end() && itRrule->second.value.find(L"FREQ=WEEKLY") !=
                                        std::wstring::npos) {
            occurrences.clear();
            int interval = 1, count = 999;
            std::wstring rule = itRrule->second.value;
            size_t p = rule.find(L"INTERVAL=");
            if (p != std::wstring::npos) interval = std::max(1, _wtoi(rule.c_str() + p + 9));
            p = rule.find(L"COUNT=");
            if (p != std::wstring::npos) count = _wtoi(rule.c_str() + p + 6);
            for (int k = 0; k < count && k < 60; k++)
                occurrences.push_back(startDays + k * 7 * interval);
        }

        int weekEnd = weekStart + 6;
        for (int occ : occurrences) {
            if (occ < weekStart || occ > weekEnd) continue;
            Event e;
            e.day = occ - weekStart;
            e.title = title;
            e.start = fmtHM(startMin);
            int endMin = eh * 60 + emi;
            if (endMin <= startMin) endMin = startMin + 60;
            e.end = fmtHM(endMin);
            e.place = place;
            e.category = cat;
            out.push_back(e);
        }
    }

    std::sort(out.begin(), out.end(), [](const Event& a, const Event& b) {
        if (a.day != b.day) return a.day < b.day;
        return parseHM(a.start) < parseHM(b.start);
    });
    return true;
}
