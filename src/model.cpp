#include "model.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <fstream>
#include <sstream>

#include "json.h"

std::wstring toWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0,
                                nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

int parseHM(const std::wstring& s) {
    int h = 0, m = 0;
    if (swscanf_s(s.c_str(), L"%d:%d", &h, &m) != 2) return 0;
    return h * 60 + m;
}

std::wstring fmtHM(int minutes) {
    if (minutes < 0) minutes = 0;
    wchar_t buf[8];
    swprintf_s(buf, L"%02d:%02d", minutes / 60, minutes % 60);
    return buf;
}

bool parseDate(const std::string& s, int& y, int& m, int& d) {
    if (sscanf_s(s.c_str(), "%d-%d-%d", &y, &m, &d) != 3) return false;
    return y > 1970 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

int dateToDays(int y, int m, int d) {
    // 儒略日算法，够用且无时区坑
    int a = (14 - m) / 12;
    int yy = y + 4800 - a;
    int mm = m + 12 * a - 3;
    long jdn = d + (153 * mm + 2) / 5 + 365L * yy + yy / 4 - yy / 100 + yy / 400 - 32045;
    return (int)(jdn - 2440588);
}

std::string daysToDate(int days, bool withYear) {
    long jdn = (long)days + 2440588;
    long a = jdn + 32044;
    long b = (4 * a + 3) / 146097;
    long c = a - 146097 * b / 4;
    long d2 = (4 * c + 3) / 1461;
    long e = c - 1461 * d2 / 4;
    long m2 = (5 * e + 2) / 153;
    int day = (int)(e - (153 * m2 + 2) / 5 + 1);
    int month = (int)(m2 + 3 - 12 * (m2 / 10));
    int year = (int)(100 * b + d2 - 4800 + m2 / 10);
    char buf[16];
    if (withYear)
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
    else
        snprintf(buf, sizeof(buf), "%02d-%02d", month, day);
    return buf;
}

std::wstring dateLabel(const std::string& iso) {
    int y, m, d;
    if (!parseDate(iso, y, m, d)) return L"";
    wchar_t buf[8];
    swprintf_s(buf, L"%02d-%02d", m, d);
    return buf;
}

static std::string readAll(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) return "";
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

Doc loadDoc(const std::string& path) {
    Doc doc;
    std::string raw = readAll(path);
    if (raw.empty()) return doc;
    auto root = json::Parser::parse(raw);
    if (!root || root->type != json::Type::Object) return doc;

    doc.owner = toWide(root->str("owner"));

    auto weekFromJson = [](const json::Ptr& w) {
        Week wk;
        wk.label = toWide(w->str("label"));
        wk.start = w->str("start");
        wk.dayStart = (int)w->num("day_start", 8);
        wk.dayEnd = (int)w->num("day_end", 22);
        json::Ptr evs = w->get("events");
        if (evs && evs->type == json::Type::Array) {
            for (auto& e : evs->array) {
                if (e->type != json::Type::Object) continue;
                Event ev;
                ev.day = (int)e->num("day", 0);
                ev.title = toWide(e->str("title"));
                ev.start = toWide(e->str("start"));
                ev.end = toWide(e->str("end"));
                ev.place = toWide(e->str("place"));
                std::string cat = e->str("category", "course");
                ev.category = toWide(cat);
                if (ev.day < 0) ev.day = 0;
                if (ev.day > 6) ev.day = 6;
                wk.events.push_back(ev);
            }
        }
        return wk;
    };

    json::Ptr weeks = root->get("weeks");
    if (weeks && weeks->type == json::Type::Array) {
        for (auto& w : weeks->array)
            if (w->type == json::Type::Object) doc.weeks.push_back(weekFromJson(w));
    } else if (root->get("events")) {
        // 老的单周格式
        doc.weeks.push_back(weekFromJson(root));
    }
    std::sort(doc.weeks.begin(), doc.weeks.end(),
              [](const Week& a, const Week& b) { return a.start < b.start; });
    return doc;
}

bool saveDoc(const std::string& path, const Doc& doc, std::wstring* err) {
    std::ostringstream o;
    o << "{\n  \"owner\": " << json::encode(toUtf8(doc.owner)) << ",\n  \"weeks\": [\n";
    for (size_t i = 0; i < doc.weeks.size(); i++) {
        const Week& w = doc.weeks[i];
        o << "    {\n";
        o << "      \"label\": " << json::encode(toUtf8(w.label)) << ",\n";
        o << "      \"start\": " << json::encode(w.start) << ",\n";
        o << "      \"day_start\": " << w.dayStart << ",\n";
        o << "      \"day_end\": " << w.dayEnd << ",\n";
        o << "      \"events\": [\n";
        for (size_t k = 0; k < w.events.size(); k++) {
            const Event& e = w.events[k];
            o << "        { \"day\": " << e.day << ", \"title\": "
              << json::encode(toUtf8(e.title)) << ", \"start\": "
              << json::encode(toUtf8(e.start)) << ", \"end\": "
              << json::encode(toUtf8(e.end)) << ", \"place\": "
              << json::encode(toUtf8(e.place)) << ", \"category\": "
              << json::encode(toUtf8(e.category)) << " }"
              << (k + 1 < w.events.size() ? "," : "") << "\n";
        }
        o << "      ]\n    }" << (i + 1 < doc.weeks.size() ? "," : "") << "\n";
    }
    o << "  ]\n}\n";

    std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) {
        if (err) *err = L"无法写入文件";
        return false;
    }
    std::string text = o.str();
    out.write(text.data(), (std::streamsize)text.size());
    return true;
}

Lanes computeLanes(const std::vector<Event>& events) {
    Lanes out;
    out.lanes.assign(events.size(), {0, 1});
    out.conflict.assign(events.size(), false);

    for (int d = 0; d < 7; d++) {
        std::vector<int> idx;
        for (int i = 0; i < (int)events.size(); i++)
            if (events[i].day == d) idx.push_back(i);
        if (idx.empty()) continue;
        std::sort(idx.begin(), idx.end(), [&](int a, int b) {
            return parseHM(events[a].start) < parseHM(events[b].start);
        });

        std::vector<std::vector<int>> clusters;
        std::vector<int> cur;
        int end = -1;
        for (int i : idx) {
            int a = parseHM(events[i].start), b = parseHM(events[i].end);
            if (!cur.empty() && a >= end) {
                clusters.push_back(cur);
                cur.clear();
                end = -1;
            }
            cur.push_back(i);
            end = std::max(end, b);
        }
        if (!cur.empty()) clusters.push_back(cur);

        for (auto& cl : clusters) {
            if (cl.size() > 1) {
                out.count += (int)cl.size();
                for (int i : cl) out.conflict[i] = true;
            }
            std::vector<int> laneEnds;
            for (int i : cl) {
                int a = parseHM(events[i].start), b = parseHM(events[i].end);
                int lane = -1;
                for (int k = 0; k < (int)laneEnds.size(); k++)
                    if (laneEnds[k] <= a) { lane = k; break; }
                if (lane < 0) {
                    lane = (int)laneEnds.size();
                    laneEnds.push_back(b);
                } else {
                    laneEnds[lane] = b;
                }
                out.lanes[i] = {lane, (int)cl.size()};
            }
        }
    }
    return out;
}

int weekIndexOf(const Doc& doc, int todayDays) {
    int best = 0, bestDist = 1 << 30;
    for (int i = 0; i < (int)doc.weeks.size(); i++) {
        int y, m, d;
        if (!parseDate(doc.weeks[i].start, y, m, d)) continue;
        int s = dateToDays(y, m, d);
        int e = s + 6;
        if (todayDays >= s && todayDays <= e) return i;
        int dist = std::min(std::abs(todayDays - s), std::abs(todayDays - e));
        if (dist < bestDist) { bestDist = dist; best = i; }
    }
    return best;
}
