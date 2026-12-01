#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "ics.h"
#include "json.h"
#include "model.h"
#include "settings.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")

using namespace Gdiplus;

// ---------------------------------------------------------------- 全局
static const wchar_t* kClassName = L"WeekCardWnd";
static const wchar_t* kTipClass = L"WeekCardTip";
static const wchar_t* kFontFace = L"Microsoft YaHei UI";

struct Category {
    std::wstring key;
    std::wstring label;
    Color fill{255, 0xdb, 0xe7, 0xfb};
    Color ink{255, 0x2b, 0x45, 0x70};
    Color bar{255, 0x7a, 0xa2, 0xdd};
};

struct Theme {
    Color card{255, 255, 255, 255};
    Color bg{255, 0xf2, 0xf5, 0xfa};
    Color ink{255, 0x24, 0x32, 0x47};
    Color muted{255, 0x8b, 0x97, 0xa8};
    Color line{255, 0xe7, 0xec, 0xf5};
    Color border{255, 0xdf, 0xe6, 0xf1};
    Color now{255, 0xe0, 0x48, 0x3b};
    Color today{255, 0x2f, 0x6f, 0xd0};
    std::vector<Category> cats;
};

static Theme g_theme;
static Doc g_doc;
static bool g_isSample = false;  // 当前显示的是内置示例数据
static std::string g_dataPath;
static int g_week = 0;
static bool g_resizing = false;
static bool g_topmost = false;
static HWND g_hwnd = nullptr;
static HWND g_tip = nullptr;

static int g_hitCount = 0;
struct HitRect { RECT r; int index; };
static std::vector<HitRect> g_hits;

struct Layout {
    int W = 0, H = 0;
    int pad = 14, gutter = 46, titleH = 30, headH = 40, gridTop = 0, gridH = 0, tipH = 22, titleFs = 16;
    float colW = 100, px = 1.3f;
};
static Layout g_layout;

// 状态（窗口位置/尺寸等）
struct State {
    int x = 200, y = 60, w = 780, h = 1230;
    bool wheel = true;
    std::string exportPath;
};
static State g_state;

// ---------------------------------------------------------------- 小工具
static void initTheme() {
    g_theme.cats.clear();
    g_theme.cats.push_back({L"course", L"课程", Color(255, 0xdb, 0xe7, 0xfb),
                            Color(255, 0x2b, 0x45, 0x70), Color(255, 0x7a, 0xa2, 0xdd)});
    g_theme.cats.push_back({L"duty", L"值班", Color(255, 0xff, 0xe6, 0xcc),
                            Color(255, 0x8a, 0x4b, 0x00), Color(255, 0xe3, 0x9a, 0x45)});
    g_theme.cats.push_back({L"work", L"活动", Color(255, 0xf0, 0xdd, 0xff),
                            Color(255, 0x5b, 0x2a, 0x86), Color(255, 0xa8, 0x6f, 0xd6)});
}

static const Category& catOf(const std::wstring& key) {
    for (auto& c : g_theme.cats)
        if (c.key == key) return c;
    return g_theme.cats[0];
}

static std::wstring documentsDir() {
    wchar_t buf[MAX_PATH] = L"";
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, buf))) return buf;
    return L"";
}

// 写不进去时的备选路径：同名的「文档」目录位置
static std::wstring fallbackPath(const std::wstring& original) {
    std::wstring docs = documentsDir();
    if (docs.empty()) return L"";
    size_t pos = original.find_last_of(L'\\');
    std::wstring name = pos == std::wstring::npos ? original : original.substr(pos + 1);
    if (name.empty()) name = L"课表.ics";
    return docs + L"\\" + name;
}

static std::wstring appDataPath(const wchar_t* name) {
    wchar_t buf[MAX_PATH];
    GetEnvironmentVariableW(L"APPDATA", buf, MAX_PATH);
    std::wstring dir = std::wstring(buf) + L"\\WeekCardCpp";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\" + name;
}

static std::string readAll(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return "";
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string s(n > 0 ? n : 0, '\0');
    if (n > 0) fread(&s[0], 1, n, f);
    fclose(f);
    return s;
}

static void writeAll(const std::string& path, const std::string& data) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

static void loadState() {
    std::string wpath = toUtf8(appDataPath(L"state.json"));
    std::string raw = readAll(wpath);
    if (raw.empty()) return;
    auto v = json::Parser::parse(raw);
    if (!v || v->type != json::Type::Object) return;
    g_state.x = (int)v->num("x", g_state.x);
    g_state.y = (int)v->num("y", g_state.y);
    g_state.w = (int)v->num("w", g_state.w);
    g_state.h = (int)v->num("h", g_state.h);
    g_state.wheel = v->flag("wheel_switch", true);
    g_state.exportPath = v->str("export_path");
    if (g_state.w < 420 || g_state.w > 4000) g_state.w = 780;
    if (g_state.h < 560 || g_state.h > 4000) g_state.h = 1230;
}

static void saveState() {
    std::string wpath = toUtf8(appDataPath(L"state.json"));
    char buf[512];
    snprintf(buf, sizeof(buf),
             "{\"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d, \"wheel_switch\": %s, "
             "\"export_path\": \"\"}",
             g_state.x, g_state.y, g_state.w, g_state.h, g_state.wheel ? "true" : "false");
    std::string s = buf;
    size_t pos = s.find("\"export_path\": \"\"");
    if (pos != std::string::npos && !g_state.exportPath.empty()) {
        std::string esc;
        for (char c : g_state.exportPath) {
            if (c == '\\') esc += "\\\\";
            else if (c == '"') esc += "\\\"";
            else esc += c;
        }
        s.replace(pos, strlen("\"export_path\": \"\""),
                  "\"export_path\": \"" + esc + "\"");
    }
    writeAll(wpath, s);
}

// 自动启动
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunName = L"WeekCardCpp";

static bool autostartEnabled() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    bool ok = RegQueryValueExW(k, kRunName, nullptr, nullptr, nullptr, nullptr) ==
              ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

static std::wstring exePath() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return buf;
}

static void setAutostart(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_WRITE, nullptr,
                        &k, nullptr) != ERROR_SUCCESS)
        return;
    if (on) {
        std::wstring cmd = L"\"" + exePath() + L"\" \"" + toWide(g_dataPath) + L"\"";
        RegSetValueExW(k, kRunName, 0, REG_SZ, (const BYTE*)cmd.c_str(),
                       (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, kRunName);
    }
    RegCloseKey(k);
}

// ---------------------------------------------------------------- 绘制
static void roundRect(Graphics& g, RectF r, float radius, const Color& fill,
                      const Color& border, float borderW = 1.0f) {
    GraphicsPath path;
    float d = radius * 2;
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    path.CloseFigure();
    SolidBrush b(fill);
    g.FillPath(&b, &path);
    if (borderW > 0) {
        Pen p(border, borderW);
        g.DrawPath(&p, &path);
    }
}

struct TextBlock {
    RectF box;
};

// 在给定宽度里量出换行后的高度
static float measure(Graphics& g, const std::wstring& text, Font& font, float width) {
    RectF layout(0, 0, width, 4000);
    RectF out;
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetFormatFlags(StringFormatFlagsNoClip);
    g.MeasureString(text.c_str(), (INT)text.size(), &font, layout, &fmt, &out);
    return out.Height;
}

static void drawText(Graphics& g, const std::wstring& text, Font& font, const Color& color,
                     RectF box) {
    SolidBrush brush(color);
    StringFormat fmt;
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetFormatFlags(StringFormatFlagsNoClip);
    g.DrawString(text.c_str(), (INT)text.size(), &font, box, &fmt, &brush);
}

static void computeLayout(int W, int H, const Week& wk) {
    Layout& L = g_layout;
    L.W = W;
    L.H = H;
    L.pad = std::max(8, (int)std::lround(L.W * 0.018));
    L.gutter = std::max(30, (int)std::lround(L.W * 0.060));
    L.colW = (L.W - 2.0f * L.pad - L.gutter) / 7.0f;
    L.titleH = std::max(22, (int)std::lround(L.H * 0.026));
    // 标题字号按宽度算，行高必须跟着字号走，不然大图上标题会压到星期表头
    L.titleFs = std::max(11, (int)std::lround(L.W * 0.023));
    L.titleH = std::max(L.titleH, (int)std::lround(L.titleFs * 1.35));
    // 表头要装得下"周几"(粗) + 日期(小) 两行，按字号反推高度
    {
        int dayFs = std::max(9, std::min((int)std::lround(L.colW * 0.17), 22));
        int dateFs = std::max(7, std::min((int)std::lround(L.colW * 0.12), 16));
        L.headH = std::max(28, (int)std::lround(dayFs * 1.35 + dateFs * 1.5 + 6));
    }
    L.gridTop = L.pad + L.titleH + L.headH;
    // 底部留一条放冲突统计和"第几周"的横条，别让它压住刻度
    L.tipH = std::max(20, (int)std::lround(L.H * 0.024));
    L.gridH = L.H - L.gridTop - L.tipH - (int)(L.pad * 0.6f);
    int span = (wk.dayEnd - wk.dayStart) * 60;
    L.px = span > 0 ? (float)L.gridH / span : 1.0f;
}

static void renderWidget(Graphics& g, int W, int H) {

        const Week* wk = nullptr;
        if (!g_doc.weeks.empty()) {
            int idx = std::max(0, std::min(g_week, (int)g_doc.weeks.size() - 1));
            wk = &g_doc.weeks[idx];
        }

        SolidBrush bg(g_theme.bg);
        g.FillRectangle(&bg, 0, 0, W, H);
        if (!wk) {
            Font f(kFontFace, 14.0f, FontStyleRegular, UnitPixel);
            drawText(g, L"没有可显示的数据", f, g_theme.muted,
                     RectF(20, H / 2.0f, W - 40, 40));
            return;
        }

        computeLayout(W, H, *wk);
        const Layout& L = g_layout;

        roundRect(g, RectF((float)L.pad - 6, (float)L.pad - 6, (float)W - 2 * L.pad + 12,
                           (float)H - 2 * L.pad + 12),
                  14.0f, g_theme.card, g_theme.border, 1.0f);

        int y, m, d;
        int startDays = 0;
        if (parseDate(wk->start, y, m, d)) startDays = dateToDays(y, m, d);

        // 标题
        {
            std::wstring head = wk->label + L" · " + dateLabel(wk->start) + L" – " +
                                dateLabel(daysToDate(startDays + 6));
            int fs = L.titleFs;
            Font f(kFontFace, (float)fs, FontStyleBold, UnitPixel);
            drawText(g, head, f, g_theme.ink,
                     RectF((float)L.pad + 2, (float)L.pad + 1, (float)W * 0.62f,
                           (float)L.titleH));
        }
        if (!g_doc.owner.empty()) {
            int fs = std::max(8, (int)std::lround(W * 0.015));
            Font f(kFontFace, (float)fs, FontStyleRegular, UnitPixel);
            RectF box(0, (float)L.pad + 4, (float)W - L.pad - 2,
                      (float)L.titleH);
            StringFormat fmt;
            fmt.SetAlignment(StringAlignmentFar);
            SolidBrush br(g_theme.muted);
            g.DrawString(g_doc.owner.c_str(), (INT)g_doc.owner.size(), &f, box, &fmt, &br);
        }

        // 今天
        SYSTEMTIME st;
        GetLocalTime(&st);
        int todayDays = dateToDays(st.wYear, st.wMonth, st.wDay);
        int todayIdx = todayDays - startDays;
        if (todayIdx < 0 || todayIdx > 6) todayIdx = -1;

        static const wchar_t* kDays[7] = {L"周一", L"周二", L"周三", L"周四",
                                          L"周五", L"周六", L"周日"};
        int dayFs = std::max(9, std::min((int)std::lround(L.colW * 0.17), 22));
        int dateFs = std::max(7, std::min((int)std::lround(L.colW * 0.12), 16));
        for (int i = 0; i < 7; i++) {
            float cx = L.pad + L.gutter + i * L.colW;
            Font fd(kFontFace, (float)dayFs, FontStyleBold, UnitPixel);
            StringFormat c;
            c.SetAlignment(StringAlignmentCenter);
            SolidBrush br(i == todayIdx ? g_theme.today : g_theme.ink);
            g.DrawString(kDays[i], 3, &fd, RectF(cx, (float)L.gridTop - L.headH + 4,
                                                 L.colW, (float)L.headH * 0.55f), &c, &br);

            std::wstring dt = toWide(daysToDate(startDays + i, false));
            Font fdt(kFontFace, (float)dateFs, FontStyleRegular, UnitPixel);
            SolidBrush br2(g_theme.muted);
            g.DrawString(dt.c_str(), (INT)dt.size(), &fdt,
                         RectF(cx, (float)L.gridTop - L.headH * 0.45f, L.colW,
                               (float)L.headH * 0.45f), &c, &br2);
        }

        // 网格
        int hourFs = std::max(6, std::min((int)std::lround(L.gutter * 0.28), 14));
        for (int hh = wk->dayStart; hh <= wk->dayEnd; hh++) {
            float gy = L.gridTop + (hh - wk->dayStart) * 60 * L.px;
            Pen p(g_theme.line, 1.0f);
            p.SetDashStyle(DashStyleDot);
            g.DrawLine(&p, (float)L.pad + 2, gy, (float)W - L.pad - 2, gy);

            wchar_t buf[8];
            swprintf_s(buf, L"%02d", hh);
            Font fh(kFontFace, (float)hourFs, FontStyleRegular, UnitPixel);
            StringFormat r;
            r.SetAlignment(StringAlignmentFar);
            SolidBrush br(g_theme.muted);
            g.DrawString(buf, 2, &fh,
                         RectF((float)L.pad, gy - hourFs - 2, (float)L.gutter - 8,
                               (float)hourFs + 4), &r, &br);
        }
        for (int i = 0; i <= 7; i++) {
            float x = L.pad + L.gutter + i * L.colW;
            Pen p(g_theme.line, 1.0f);
            g.DrawLine(&p, x, (float)L.gridTop, x, (float)L.gridTop + L.gridH);
        }

        // 事件块
        Lanes lanes = computeLanes(wk->events);
        g_hits.clear();
        int h0 = wk->dayStart;
        for (size_t i = 0; i < wk->events.size(); i++) {
            const Event& e = wk->events[i];
            const Category& cat = catOf(e.category);
            auto lane = lanes.lanes[i];
            float cellW = (L.colW - 6) / lane.second;
            float x1 = L.pad + L.gutter + e.day * L.colW + 3 + lane.first * cellW;
            float x2 = x1 + cellW - 3;
            float y1 = L.gridTop + (parseHM(e.start) - h0 * 60) * L.px;
            float y2 = L.gridTop + (parseHM(e.end) - h0 * 60) * L.px - 2;
            if (y2 - y1 < 8) y2 = y1 + 8;

            roundRect(g, RectF(x1, y1, x2 - x1, y2 - y1), std::max(4.0f, (x2 - x1) * 0.06f),
                      cat.fill, Color(0, 0, 0, 0), 0.0f);
            SolidBrush barBr(cat.bar);
            float barW = std::max(3.0f, std::min(5.0f, (x2 - x1) * 0.045f));
            g.FillRectangle(&barBr, x1, y1 + 4, barW, (y2 - y1) - 8);

            if (!g_resizing) {
                float innerX = x1 + barW + 3;
                float availW = x2 - innerX - 3;
                float availH = (y2 - y1) - 8;

                int fs = std::max(8, (int)std::lround((x2 - x1) * 0.155));
                fs = std::min(fs, std::max(8, (int)std::lround(availH * 0.45)));
                Font* font = new Font(kFontFace, (float)fs, FontStyleBold, UnitPixel);
                float hgt = measure(g, e.title, *font, availW);
                while (fs > 7 && hgt > availH * 0.60f) {
                    delete font;
                    fs--;
                    font = new Font(kFontFace, (float)fs, FontStyleBold, UnitPixel);
                    hgt = measure(g, e.title, *font, availW);
                }
                drawText(g, e.title, *font, cat.ink, RectF(innerX, y1 + 4, availW, hgt + 4));

                std::wstring meta = e.start + L"–" + e.end;
                if (!e.place.empty() && availW >= 78) meta += L" " + e.place;
                else if (availW < 50) meta = L"";
                if (!meta.empty()) {
                    int ms = std::max(6, (int)std::lround(fs * 0.8));
                    Font mf(kFontFace, (float)ms, FontStyleRegular, UnitPixel);
                    float mh = measure(g, meta, mf, availW);
                    if (hgt + mh + 8 <= availH)
                        drawText(g, meta, mf, cat.ink,
                                 RectF(innerX, y1 + 4 + hgt, availW, mh + 2));
                }
                delete font;
            }

            if (lanes.conflict[i]) {
                Pen p(g_theme.now, 2.0f);
                g.DrawRectangle(&p, x1, y1, x2 - x1, y2 - y1);
            }

            HitRect hr;
            hr.r = {(LONG)x1, (LONG)y1, (LONG)x2, (LONG)y2};
            hr.index = (int)i;
            g_hits.push_back(hr);
        }

        // 当前时间线
        int nowMin = st.wHour * 60 + st.wMinute;
        if (st.wHour >= wk->dayStart && st.wHour < wk->dayEnd) {
            float ny = L.gridTop + (nowMin - h0 * 60) * L.px;
            Pen p(g_theme.now, 2.0f);
            g.DrawLine(&p, (float)L.pad + L.gutter, ny, (float)W - L.pad - 2, ny);
            if (todayIdx >= 0) {
                float cx = L.pad + L.gutter + todayIdx * L.colW + 3;
                SolidBrush b(g_theme.now);
                g.FillEllipse(&b, cx - 3.0f, ny - 3.0f, 6.0f, 6.0f);
            }
        }

        // 角上的拖拽标记
        {
            Pen p(g_theme.line, 2.0f);
            float k = 10;
            g.DrawLine(&p, 5.0f, 5 + k, 5 + k, 5 + k);
            g.DrawLine(&p, 5 + k, 5.0f, 5 + k, 5 + k);
            g.DrawLine(&p, W - 5.0f, 5 + k, W - 5 - k, 5 + k);
            g.DrawLine(&p, W - 5 - k, 5.0f, W - 5 - k, 5 + k);
            g.DrawLine(&p, 5.0f, H - 5 - k, 5 + k, H - 5 - k);
            g.DrawLine(&p, 5 + k, H - 5.0f, 5 + k, H - 5 - k);
            g.DrawLine(&p, W - 5.0f, H - 5 - k, W - 5 - k, H - 5 - k);
            g.DrawLine(&p, W - 5 - k, H - 5.0f, W - 5 - k, H - 5 - k);
        }

        // 底部提示
        {
            wchar_t tipBuf[160] = L"";
            if (g_isSample) {
                wcscpy_s(tipBuf, L"示例数据 · 右键 → 设置，改成你的课表");
                if (lanes.count > 0) {
                    wchar_t c[64];
                    swprintf_s(c, L"    ⚠ %d 个事件时间冲突", lanes.count);
                    wcscat_s(tipBuf, c);
                }
            } else if (lanes.count > 0) {
                swprintf_s(tipBuf, L"⚠ %d 个事件时间冲突", lanes.count);
            }
            if (g_doc.weeks.size() > 1) {
                wchar_t add[64];
                swprintf_s(add, L"%s%d/%d 周", tipBuf[0] ? L"    " : L"",
                           g_week + 1, (int)g_doc.weeks.size());
                wcscat_s(tipBuf, add);
            }
            if (tipBuf[0]) {
                int fs = std::max(8, (int)std::lround(W * 0.013));
                Font f(kFontFace, (float)fs, FontStyleRegular, UnitPixel);
                StringFormat fmt;
                fmt.SetAlignment(StringAlignmentFar);
                fmt.SetLineAlignment(StringAlignmentNear);
                SolidBrush br(lanes.count > 0 ? g_theme.now : g_theme.muted);
                // 放在网格下方的空白处，别压到最后一行刻度、也别顶到卡片边上
                float ty = (float)(L.gridTop + L.gridH + 4);
                g.DrawString(tipBuf, (INT)wcslen(tipBuf), &f,
                             RectF((float)L.pad, ty, (float)W - 2 * L.pad - 2,
                                   (float)fs + 6), &fmt, &br);
            }
        }
}

static void paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    // BeginPaint 会把绘制限制在"无效区域"里，拉窗口时只重画新增的那一条，
    // 其余地方留着旧内容 —— 这就是拖拽出现残影的原因。这里把裁剪区去掉，整块重画。
    SelectClipRgn(hdc, nullptr);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) {
        EndPaint(hwnd, &ps);
        return;
    }
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
    HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
    {
        Graphics g(mem);
        renderWidget(g, W, H);
    }
    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}
// ---------------------------------------------------------------- 提示卡
static std::wstring g_tipTitle, g_tipBody;
static int g_tipIndex = -1;
static float g_tipT = 19.0f;    // 标题字号（px）
static float g_tipB = 14.0f;    // 正文字号（px）
static float g_tipPad = 14.0f;  // 内边距

static void tipMetrics() {
    int W = g_layout.W > 0 ? g_layout.W : 780;
    g_tipT = std::max(15.0f, std::roundf(W * 0.024f));
    g_tipB = std::max(12.0f, std::roundf(W * 0.018f));
    g_tipPad = std::max(10.0f, std::roundf(W * 0.018f));
}

static void paintTip(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    SelectClipRgn(hdc, nullptr);
    RECT rc;
    GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush bg(Color(255, 255, 255, 255));
        g.FillRectangle(&bg, 0, 0, rc.right, rc.bottom);
        Pen border(g_theme.border, 1.0f);
        g.DrawRectangle(&border, 0, 0, rc.right - 1, rc.bottom - 1);

        float pad = g_tipPad;
        float titleH = g_tipT * 1.45f;
        Font ft(kFontFace, g_tipT, FontStyleBold, UnitPixel);
        Font fb(kFontFace, g_tipB, FontStyleRegular, UnitPixel);
        drawText(g, g_tipTitle, ft, g_theme.ink,
                 RectF(pad, pad * 0.65f, rc.right - 2 * pad, titleH));
        drawText(g, g_tipBody, fb, Color(255, 0x4b, 0x5a, 0x72),
                 RectF(pad, pad * 0.65f + titleH + 2, rc.right - 2 * pad,
                       rc.bottom - pad));
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static void showTip(const Event& e, const Week& wk, int startDays, POINT pt) {
    static const wchar_t* kDays[7] = {L"周一", L"周二", L"周三", L"周四",
                                      L"周五", L"周六", L"周日"};
    int y, m, d;
    parseDate(wk.start, y, m, d);
    std::string dateU8 = daysToDate(startDays + e.day, false);
    std::wstring date = toWide(dateU8);

    wchar_t buf[256];
    swprintf_s(buf, L"%s %s  %s – %s", date.c_str(), kDays[e.day], e.start.c_str(),
               e.end.c_str());
    std::wstring body = buf;
    if (!e.place.empty()) body += L"\n" + e.place;
    std::wstring meta = catOf(e.category).label;
    if (!wk.label.empty()) meta += L" · " + wk.label;
    if (!meta.empty()) body += L"\n" + meta;

    g_tipTitle = e.title;
    g_tipBody = body;
    tipMetrics();

    HDC hdc = GetDC(nullptr);
    {
        Graphics g(hdc);
        Font ft(kFontFace, g_tipT, FontStyleBold, UnitPixel);
        Font fb(kFontFace, g_tipB, FontStyleRegular, UnitPixel);
        StringFormat nw;
        nw.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);

        auto lineW = [&](const std::wstring& s, Font& f) {
            RectF box(0, 0, 2000, 200), out;
            g.MeasureString(s.c_str(), (INT)s.size(), &f, box, &nw, &out);
            return out.Width;
        };
        auto lineH = [&](const std::wstring& s, Font& f) {
            RectF box(0, 0, 2000, 200), out;
            g.MeasureString(s.c_str(), (INT)s.size(), &f, box, &nw, &out);
            return out.Height;
        };

        float tw = lineW(g_tipTitle, ft);
        float th = lineH(g_tipTitle, ft);
        size_t pos = 0;
        while (pos <= g_tipBody.size()) {
            size_t nl = g_tipBody.find(L'\n', pos);
            std::wstring ln = g_tipBody.substr(
                pos, nl == std::wstring::npos ? std::wstring::npos : nl - pos);
            tw = std::max(tw, lineW(ln, fb));
            th += lineH(ln, fb) + 2;
            if (nl == std::wstring::npos) break;
            pos = nl + 1;
        }

        int w = (int)std::ceil(tw) + (int)(g_tipPad * 2) + 2;
        int h = (int)std::ceil(th) + (int)(g_tipPad * 1.6f);
        w = std::max(180, std::min(w, (int)(g_layout.W * 0.72f)));

        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        int px = pt.x + 18, py = pt.y + 16;
        if (px + w > vx + vw) px = pt.x - w - 12;
        if (py + h > vy + vh) py = pt.y - h - 12;
        px = std::max(vx, px);
        py = std::max(vy, py);

        ReleaseDC(nullptr, hdc);
        SetWindowPos(g_tip, HWND_TOPMOST, px, py, w, h,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(g_tip, nullptr, TRUE);
    }
}

static void hideTip() {
    if (g_tip && IsWindowVisible(g_tip)) ShowWindow(g_tip, SW_HIDE);
    g_tipIndex = -1;
}

// ---------------------------------------------------------------- 导出
static int getEncoderClsid(const WCHAR* format, CLSID* pClsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<BYTE> buf(size);
    ImageCodecInfo* codecs = (ImageCodecInfo*)&buf[0];
    GetImageEncoders(num, size, codecs);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(codecs[i].MimeType, format) == 0) {
            *pClsid = codecs[i].Clsid;
            return (int)i;
        }
    }
    return -1;
}

static bool exportPngSized(int W, int H, const std::wstring& path) {
    if (W <= 0 || H <= 0) return false;
    Bitmap bmp(W, H, PixelFormat32bppARGB);
    Graphics g(&bmp);
    renderWidget(g, W, H);
    CLSID clsid;
    if (getEncoderClsid(L"image/png", &clsid) < 0) return false;
    return bmp.Save(path.c_str(), &clsid, nullptr) == Ok;
}

bool weekcard_export_png(const std::wstring& path) {
    if (!g_hwnd) return false;
    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    if (W <= 0 || H <= 0) return false;

    Bitmap bmp(W, H, PixelFormat32bppARGB);
    Graphics g(&bmp);
    renderWidget(g, W, H);

    CLSID clsid;
    if (getEncoderClsid(L"image/png", &clsid) < 0) return false;
    return bmp.Save(path.c_str(), &clsid, nullptr) == Ok;
}

// ---------------------------------------------------------------- 导出 .ics
static std::string icsEscape(const std::wstring& w) {
    std::string s = toUtf8(w);
    std::string out;
    for (char c : s) {
        if (c == '\\' || c == ';' || c == ',') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c != '\r') {
            out += c;
        }
    }
    return out;
}

static std::string foldIcs(const std::string& line) {
    std::string out, cur;
    int limit = 75;
    size_t i = 0;
    while (i < line.size()) {
        unsigned char c = (unsigned char)line[i];
        int len = 1;
        if (c >= 0xF0) len = 4;
        else if (c >= 0xE0) len = 3;
        else if (c >= 0xC0) len = 2;
        if (i + len > line.size()) len = 1;
        if ((int)cur.size() + len > limit) {
            out += cur;
            out += "\r\n ";
            cur.clear();
            limit = 74;
        }
        cur.append(line, i, len);
        i += len;
    }
    out += cur;
    return out;
}

// 把整份数据写成 iCalendar；返回事件数（0 表示失败）
static void logExport(const std::wstring& msg) {
    wchar_t dir[MAX_PATH] = L"";
    if (!SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, dir))) return;
    std::wstring p = std::wstring(dir) + L"\\WeekCardCpp";
    CreateDirectoryW(p.c_str(), nullptr);
    p += L"\\export.log";
    FILE* f = _wfopen(p.c_str(), L"a, ccs=UTF-8");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"%04d-%02d-%02d %02d:%02d:%02d  %s\n", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, msg.c_str());
    fclose(f);
}

bool weekcard_write_ics(const Doc& doc, const std::wstring& path, int* countOut) {
    if (countOut) *countOut = 0;
    if (doc.weeks.empty()) return false;

    char stamp[32];
    SYSTEMTIME st;
    GetSystemTime(&st);
    snprintf(stamp, sizeof(stamp), "%04d%02d%02dT%02d%02d%02dZ", st.wYear, st.wMonth,
             st.wDay, st.wHour, st.wMinute, st.wSecond);

    std::vector<std::string> lines = {
        "BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//WeekCard//weekcard//CN",
        "CALSCALE:GREGORIAN", "METHOD:PUBLISH",
        "X-WR-CALNAME:" + icsEscape(doc.owner.empty() ? L"课表" : doc.owner),
        "X-WR-TIMEZONE:Asia/Shanghai",
        "BEGIN:VTIMEZONE", "TZID:Asia/Shanghai", "X-LIC-LOCATION:Asia/Shanghai",
        "BEGIN:STANDARD", "DTSTART:19700101T000000", "TZOFFSETFROM:+0800",
        "TZOFFSETTO:+0800", "TZNAME:CST", "END:STANDARD", "END:VTIMEZONE",
    };

    static const wchar_t* kCatLabel[3] = {L"course", L"duty", L"work"};
    int n = 0;
    for (auto& wk : g_doc.weeks) {
        int y, m, d;
        if (!parseDate(wk.start, y, m, d)) continue;
        int startDays = dateToDays(y, m, d);
        for (auto& e : wk.events) {
            std::string ds = daysToDate(startDays + e.day);
            std::string s = toUtf8(e.start), t = toUtf8(e.end);
            if (s.size() < 5 || t.size() < 5) continue;
            std::string sH = s.substr(0, 2) + s.substr(3, 2) + "00";
            std::string tH = t.substr(0, 2) + t.substr(3, 2) + "00";
            std::string ymd(10, ' ');
            sscanf_s(ds.c_str(), "%*4s", nullptr);  // 保持格式：YYYY-MM-DD
            std::string d8 = ds.substr(0, 4) + ds.substr(5, 2) + ds.substr(8, 2);
            n++;
            char uid[96];
            snprintf(uid, sizeof(uid), "UID:weekcard-%s-%s-%d@local", d8.c_str(),
                     sH.c_str(), n);
            std::string desc = toUtf8(wk.label);
            if (!desc.empty()) desc += " ";
            desc += s + "-" + t;

            lines.push_back("BEGIN:VEVENT");
            lines.push_back(uid);
            lines.push_back(std::string("DTSTAMP:") + stamp);
            lines.push_back("DTSTART;TZID=Asia/Shanghai:" + d8 + "T" + sH);
            lines.push_back("DTEND;TZID=Asia/Shanghai:" + d8 + "T" + tH);
            lines.push_back("SUMMARY:" + icsEscape(e.title));
            lines.push_back("LOCATION:" + icsEscape(e.place));
            lines.push_back("DESCRIPTION:" + icsEscape(toWide(desc)));
            lines.push_back("CATEGORIES:" + icsEscape(e.category));
            lines.push_back("TRANSP:OPAQUE");
            lines.push_back("BEGIN:VALARM");
            int mins = e.category == L"work" ? 30 : (e.category == L"duty" ? 15 : 10);
            char tr[32];
            snprintf(tr, sizeof(tr), "TRIGGER:-PT%dM", mins);
            lines.push_back(tr);
            lines.push_back("ACTION:DISPLAY");
            lines.push_back("DESCRIPTION:" + icsEscape(e.title));
            lines.push_back("END:VALARM");
            lines.push_back("END:VEVENT");
        }
    }
    lines.push_back("END:VCALENDAR");

    std::string out;
    for (size_t i = 0; i < lines.size(); i++) {
        out += foldIcs(lines[i]);
        out += "\r\n";
    }

    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) {
        logExport(L"ics 写入失败: " + path);
        return false;
    }
    logExport(L"ics 写入: " + path);
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    if (countOut) *countOut = n;
    return n > 0;
}

bool weekcard_export_ics(const std::wstring& path, int* countOut) {
    return weekcard_write_ics(g_doc, path, countOut);
}

// ---------------------------------------------------------------- 窗口过程

static const int ID_MENU_SETTINGS = 100;
static const int ID_MENU_EXPORT = 101;
static const int ID_MENU_PREV = 102;
static const int ID_MENU_NEXT = 103;
static const int ID_MENU_TODAY = 104;
static const int ID_MENU_RELOAD = 105;
static const int ID_MENU_TOPMOST = 106;
static const int ID_MENU_RESET = 107;
static const int ID_MENU_QUIT = 108;
static const int ID_MENU_EXPORT_ICS = 109;
static const int ID_MENU_QUICK_ICS = 110;

enum Zone { Z_NONE, Z_N, Z_S, Z_E, Z_W, Z_NW, Z_NE, Z_SW, Z_SE };

static Zone zoneAt(int x, int y) {
    const int E = 7, C = 18;
    int W = g_layout.W, H = g_layout.H;
    bool l = x <= E, r = x >= W - E, t = y <= E, b = y >= H - E;
    bool cl = x <= C, cr = x >= W - C, ct = y <= C, cb = y >= H - C;
    if (ct && cl) return Z_NW;
    if (ct && cr) return Z_NE;
    if (cb && cl) return Z_SW;
    if (cb && cr) return Z_SE;
    if (t) return Z_N;
    if (b) return Z_S;
    if (l) return Z_W;
    if (r) return Z_E;
    return Z_NONE;
}

static LPCTSTR cursorFor(Zone z) {
    switch (z) {
        case Z_NW: case Z_SE: return IDC_SIZENWSE;
        case Z_NE: case Z_SW: return IDC_SIZENESW;
        case Z_N: case Z_S: return IDC_SIZENS;
        case Z_E: case Z_W: return IDC_SIZEWE;
        default: return IDC_ARROW;
    }
}

static bool g_dragging = false, g_moving = false;
static Zone g_zone = Z_NONE;
static POINT g_dragOrigin;
static RECT g_dragRect;

static void switchWeek(int delta) {
    if (g_doc.weeks.empty()) return;
    int n = (int)g_doc.weeks.size();
    g_week = ((g_week + delta) % n + n) % n;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void reloadDoc() {
    Doc d = loadDoc(g_dataPath);
    if (!d.weeks.empty()) {
        g_doc = d;
        SYSTEMTIME st;
        GetLocalTime(&st);
        g_week = weekIndexOf(g_doc, dateToDays(st.wYear, st.wMonth, st.wDay));
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void showMenu(HWND hwnd, POINT pt) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_MENU_SETTINGS, L"设置…");
    HMENU sub = CreatePopupMenu();
    AppendMenuW(sub, MF_STRING, 120, L"当前窗口");
    AppendMenuW(sub, MF_STRING, 121, L"1:1 方图 1440×1440");
    AppendMenuW(sub, MF_STRING, 122, L"4:5 竖图 1200×1500");
    AppendMenuW(sub, MF_STRING, 123, L"9:16 竖图 1080×1920");
    AppendMenuW(sub, MF_STRING, 124, L"16:9 横图 1920×1080");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, L"导出图片");
    AppendMenuW(m, MF_STRING, ID_MENU_EXPORT_ICS, L"导出 .ics…");
    AppendMenuW(m, MF_STRING, ID_MENU_QUICK_ICS, L"快速导出 .ics（存到文档）");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_MENU_PREV, L"上一周");
    AppendMenuW(m, MF_STRING, ID_MENU_NEXT, L"下一周");
    AppendMenuW(m, MF_STRING, ID_MENU_TODAY, L"回到本周");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_MENU_RELOAD, L"重新加载数据");
    AppendMenuW(m, MF_STRING | (g_topmost ? MF_CHECKED : 0), ID_MENU_TOPMOST, L"置顶");
    AppendMenuW(m, MF_STRING, ID_MENU_RESET, L"重置大小");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_MENU_QUIT, L"关闭");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd,
                             nullptr);
    DestroyMenu(m);

    switch (cmd) {
        case ID_MENU_SETTINGS:
            openSettingsDialog(hwnd, g_dataPath, g_week, g_state.wheel, g_state.exportPath);
            saveState();
            reloadDoc();
            break;
        case 120:
        case 121:
        case 122:
        case 123:
        case 124: {
            static const int sizes[][2] = {{0, 0},      {1440, 1440}, {1200, 1500},
                                           {1080, 1920}, {1920, 1080}};
            int idx = cmd - 120;
            int tw = sizes[idx][0], th = sizes[idx][1];
            if (tw == 0) {
                RECT c;
                GetClientRect(hwnd, &c);
                tw = c.right;
                th = c.bottom;
            }
            wchar_t path[MAX_PATH];
            swprintf_s(path, L"课表_%dx%d.png", tw, th);
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"PNG 图片\0*.png\0";
            ofn.lpstrFile = path;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrDefExt = L"png";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            std::wstring docs = documentsDir();
            ofn.lpstrInitialDir = docs.empty() ? nullptr : docs.c_str();
            if (GetSaveFileNameW(&ofn)) {
                if (exportPngSized(tw, th, path)) {
                    g_state.exportPath = toUtf8(path);
                    saveState();
                    MessageBoxW(hwnd, L"已导出", L"周表", MB_ICONINFORMATION);
                } else {
                    MessageBoxW(hwnd, L"导出失败", L"周表", MB_ICONERROR);
                }
            }
            break;
        }
        case ID_MENU_EXPORT_ICS: {
            wchar_t path[MAX_PATH] = L"课表.ics";
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"iCalendar\0*.ics\0";
            ofn.lpstrFile = path;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrDefExt = L"ics";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (GetSaveFileNameW(&ofn)) {
                int count = 0;
                std::wstring used = path;
                bool ok = weekcard_export_ics(path, &count);
                if (!ok) {
                    std::wstring alt = fallbackPath(path);
                    if (!alt.empty() && weekcard_export_ics(alt, &count)) {
                        ok = true;
                        used = alt;
                    }
                }
                if (ok) {
                    wchar_t msg[MAX_PATH + 96];
                    if (used == std::wstring(path))
                        swprintf_s(msg, L"已导出 %d 个事件", count);
                    else
                        swprintf_s(msg, L"原位置写不进去，已改存到：\n%s\n（%d 个事件）",
                                   used.c_str(), count);
                    MessageBoxW(hwnd, msg, L"周表", MB_ICONINFORMATION);
                } else {
                    MessageBoxW(hwnd, L"导出失败", L"周表", MB_ICONERROR);
                }
            }
            break;
        }
        case ID_MENU_QUICK_ICS: {
            std::wstring docs = documentsDir();
            if (docs.empty()) { MessageBoxW(hwnd, L"找不到「文档」目录", L"周表", MB_ICONERROR); break; }
            SYSTEMTIME lt;
            GetLocalTime(&lt);
            wchar_t name[64];
            swprintf_s(name, L"课表_%04d%02d%02d-%02d%02d.ics", lt.wYear, lt.wMonth, lt.wDay,
                       lt.wHour, lt.wMinute);
            std::wstring path = docs + L"\\" + name;
            int count = 0;
            if (weekcard_export_ics(path, &count)) {
                wchar_t msg[MAX_PATH + 64];
                swprintf_s(msg, L"已导出 %d 个事件：\n%s", count, path.c_str());
                MessageBoxW(hwnd, msg, L"周表", MB_ICONINFORMATION);
            } else {
                MessageBoxW(hwnd, L"导出失败", L"周表", MB_ICONERROR);
            }
            break;
        }
        case ID_MENU_PREV: switchWeek(-1); break;
        case ID_MENU_NEXT: switchWeek(1); break;
        case ID_MENU_TODAY: {
            SYSTEMTIME st;
            GetLocalTime(&st);
            g_week = weekIndexOf(g_doc, dateToDays(st.wYear, st.wMonth, st.wDay));
            InvalidateRect(hwnd, nullptr, FALSE);
            break;
        }
        case ID_MENU_RELOAD: reloadDoc(); break;
        case ID_MENU_TOPMOST:
            g_topmost = !g_topmost;
            SetWindowPos(hwnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE);
            break;
        case ID_MENU_RESET:
            g_state.w = 780;
            g_state.h = 1230;
            SetWindowPos(hwnd, nullptr, g_state.x, g_state.y, g_state.w, g_state.h,
                         SWP_NOZORDER);
            saveState();
            break;
        case ID_MENU_QUIT: DestroyWindow(hwnd); break;
    }
}

static LRESULT CALLBACK TipProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) {
        paintTip(h);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    return DefWindowProcW(h, m, w, l);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT:
            paint(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (g_dragging) {
                POINT cur;
                GetCursorPos(&cur);
                int dx = cur.x - g_dragOrigin.x, dy = cur.y - g_dragOrigin.y;
                int nx = g_dragRect.left, ny = g_dragRect.top;
                int nw = g_dragRect.right - g_dragRect.left;
                int nh = g_dragRect.bottom - g_dragRect.top;
                bool e = g_zone == Z_E || g_zone == Z_NE || g_zone == Z_SE;
                bool w = g_zone == Z_W || g_zone == Z_NW || g_zone == Z_SW;
                bool n = g_zone == Z_N || g_zone == Z_NE || g_zone == Z_NW;
                bool s = g_zone == Z_S || g_zone == Z_SE || g_zone == Z_SW;
                int maxW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
                int maxH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
                if (e) nw = std::max(420, std::min(nw + dx, maxW));
                if (s) nh = std::max(560, std::min(nh + dy, maxH));
                if (w) { int nw2 = std::max(420, std::min(nw - dx, maxW)); nx += nw - nw2; nw = nw2; }
                if (n) { int nh2 = std::max(560, std::min(nh - dy, maxH)); ny += nh - nh2; nh = nh2; }
                SetWindowPos(hwnd, nullptr, nx, ny, nw, nh,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (g_moving) {
                POINT cur;
                GetCursorPos(&cur);
                SetWindowPos(hwnd, nullptr, g_dragRect.left + cur.x - g_dragOrigin.x,
                             g_dragRect.top + cur.y - g_dragOrigin.y, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }

            Zone z = zoneAt(x, y);
            SetCursor(LoadCursor(nullptr, cursorFor(z)));

            int hit = -1;
            for (auto& h : g_hits)
                if (x >= h.r.left && x <= h.r.right && y >= h.r.top && y <= h.r.bottom) {
                    hit = h.index;
                    break;
                }
            if (hit >= 0 && !g_resizing && !g_doc.weeks.empty()) {
                if (hit != g_tipIndex) {
                    POINT pt;
                    GetCursorPos(&pt);
                    int idx = std::max(0, std::min(g_week, (int)g_doc.weeks.size() - 1));
                    const Week& wk = g_doc.weeks[idx];
                    int y2, m2, d2;
                    int startDays = parseDate(wk.start, y2, m2, d2)
                                        ? dateToDays(y2, m2, d2)
                                        : 0;
                    if (hit < (int)wk.events.size()) {
                        showTip(wk.events[hit], wk, startDays, pt);
                        g_tipIndex = hit;
                    }
                }
            } else {
                hideTip();
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            Zone z = zoneAt(x, y);
            GetCursorPos(&g_dragOrigin);
            GetWindowRect(hwnd, &g_dragRect);
            if (z != Z_NONE) {
                g_dragging = true;
                g_resizing = true;
                g_zone = z;
            } else {
                g_moving = true;
            }
            SetCapture(hwnd);
            return 0;
        }

        case WM_LBUTTONUP:
            if (g_dragging || g_moving) {
                ReleaseCapture();
                g_dragging = g_moving = false;
                g_resizing = false;
                RECT rc;
                GetWindowRect(hwnd, &rc);
                g_state.x = rc.left;
                g_state.y = rc.top;
                g_state.w = rc.right - rc.left;
                g_state.h = rc.bottom - rc.top;
                saveState();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_MOUSEWHEEL:
            if (g_state.wheel) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                switchWeek(delta > 0 ? -1 : 1);
            }
            return 0;

        case WM_RBUTTONUP: {
            POINT pt;
            GetCursorPos(&pt);
            showMenu(hwnd, pt);
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// 没有任何数据文件时用的示例周，保证双击就能看到东西
static Doc sampleDoc() {
    Doc d;
    d.owner = L"你的名字";
    Week w;
    w.label = L"示例周";
    // 本周一
    SYSTEMTIME st;
    GetLocalTime(&st);
    int days = dateToDays(st.wYear, st.wMonth, st.wDay);
    int dow = ((days % 7) + 7) % 7;  // 1970-01-01 是周四
    int back = (dow + 3) % 7;        // 回到周一
    w.start = daysToDate(days - back);
    w.dayStart = 8;
    w.dayEnd = 22;
    auto ev = [](int day, const wchar_t* title, const wchar_t* s, const wchar_t* e,
                 const wchar_t* place, const wchar_t* cat) {
        Event x;
        x.day = day;
        x.title = title;
        x.start = s;
        x.end = e;
        x.place = place;
        x.category = cat;
        return x;
    };
    w.events.push_back(ev(0, L"高等数学", L"08:30", L"10:05", L"F3-101", L"course"));
    w.events.push_back(ev(0, L"大学英语", L"14:00", L"15:40", L"F3-102", L"course"));
    w.events.push_back(ev(2, L"线性代数", L"10:20", L"11:55", L"F3-103", L"course"));
    w.events.push_back(ev(3, L"值班", L"13:00", L"15:40", L"办公室", L"duty"));
    w.events.push_back(ev(4, L"社团活动", L"18:30", L"20:30", L"活动中心", L"work"));
    d.weeks.push_back(w);
    return d;
}

// ---------------------------------------------------------------- 入口
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    std::string dataArg;
    if (__argc > 1) dataArg = toUtf8(__wargv[1]);
    g_dataPath = dataArg.empty() ? "data.json" : dataArg;

    wchar_t exePathBuf[MAX_PATH];
    GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
    std::wstring dir(exePathBuf);
    size_t slash = dir.find_last_of(L'\\');
    if (slash != std::wstring::npos) dir = dir.substr(0, slash);
    if (dataArg.empty()) {
        std::string p = toUtf8(dir) + "\\data.json";
        FILE* f = fopen(p.c_str(), "rb");
        if (f) {
            fclose(f);
            g_dataPath = p;
        } else {
            // 第一次跑：把示例复制成 data.json，之后所有修改都写这一份
            std::string ex = toUtf8(dir) + "\\data.example.json";
            std::wstring wp = toWide(p), wex = toWide(ex);
            if (CopyFileW(wex.c_str(), wp.c_str(), TRUE)) {
                g_dataPath = p;
            } else {
                FILE* f2 = fopen(ex.c_str(), "rb");
                if (f2) {
                    fclose(f2);
                    g_dataPath = ex;
                }
            }
        }
    }

    char mutexName[128];
    snprintf(mutexName, sizeof(mutexName), "Local\\WeekCardCpp_%08x",
             (unsigned)std::hash<std::string>{}(g_dataPath) & 0xFFFFFFFFu);
    HANDLE mutex = CreateMutexA(nullptr, FALSE, mutexName);
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    // 动态取：老系统（Win7/8）没有这个函数，静态导入会直接启动失败
    {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        typedef BOOL(WINAPI * PFN_SetCtx)(HANDLE);
        auto pSet = u32 ? (PFN_SetCtx)GetProcAddress(u32, "SetProcessDpiAwarenessContext")
                        : nullptr;
        if (pSet)
            pSet((HANDLE)-4);  // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        else
            SetProcessDPIAware();
    }

    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &gsi, nullptr);
    InitCommonControls();
    // 公共文件对话框内部走 COM，没有初始化的话 GetOpenFileNameW/GetSaveFileNameW
    // 会直接返回 FALSE，表现为"点了一点反应都没有"
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    initTheme();
    loadState();

    g_doc = loadDoc(g_dataPath);
    if (g_doc.weeks.empty()) {
        // 找不到数据：给一份示例，别让人双击之后看见一片空白
        g_doc = sampleDoc();
        g_isSample = true;
    }
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        g_week = weekIndexOf(g_doc, dateToDays(st.wYear, st.wMonth, st.wDay));
    }

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    WNDCLASSEXW tc = {};
    tc.cbSize = sizeof(tc);
    tc.lpfnWndProc = TipProc;
    tc.hInstance = inst;
    tc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    tc.lpszClassName = kTipClass;
    RegisterClassExW(&tc);

    g_tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            kTipClass, L"", WS_POPUP, 0, 0, 300, 100, nullptr, nullptr,
                            inst, nullptr);

    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kClassName, L"周表", WS_POPUP, g_state.x,
                             g_state.y, g_state.w, g_state.h, nullptr, nullptr, inst,
                             nullptr);

    {
        RECT rc;
        GetWindowRect(g_hwnd, &rc);
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        int w = std::min((int)(rc.right - rc.left), vw);
        int h = std::min((int)(rc.bottom - rc.top), vh);
        int x = std::max(vx, std::min((int)rc.left, vx + vw - w));
        int y = std::max(vy, std::min((int)rc.top, vy + vh - h));
        SetWindowPos(g_hwnd, nullptr, x, y, w, h, SWP_NOZORDER);
    }

    // 调试：--week N 指定显示第几周（从 0 开始）
    for (int i = 2; i + 1 < __argc; i++) {
        if (wcscmp(__wargv[i], L"--week") == 0) {
            int n = _wtoi(__wargv[i + 1]);
            if (n >= 0 && n < (int)g_doc.weeks.size()) g_week = n;
        }
    }

    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    SetTimer(g_hwnd, 1, 60000, nullptr);

    if (__argc > 2 && wcscmp(__wargv[2], L"--settings") == 0) {        openSettingsDialog(g_hwnd, g_dataPath, g_week, g_state.wheel, g_state.exportPath);
        reloadDoc();
    }

    // 命令行导出：WeekCard.exe data.json --export out.png
    if (__argc > 4 && wcscmp(__wargv[2], L"--export-size") == 0) {
        int w = 0, h = 0;
        swscanf_s(__wargv[3], L"%dx%d", &w, &h);
        bool ok = exportPngSized(w, h, __wargv[4]);
        GdiplusShutdown(token);
        return ok ? 0 : 1;
    }

    if (__argc > 2 && wcscmp(__wargv[2], L"--export-ics") == 0) {
        std::wstring out = __argc > 3 ? __wargv[3] : L"export.ics";
        int count = 0;
        bool ok = weekcard_export_ics(out, &count);
        GdiplusShutdown(token);
        return ok ? 0 : 1;
    }

    if (__argc > 2 && wcscmp(__wargv[2], L"--export") == 0) {
        std::wstring out = __argc > 3 ? __wargv[3] : L"export.png";
        bool ok = weekcard_export_png(out);
        GdiplusShutdown(token);
        return ok ? 0 : 1;
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    GdiplusShutdown(token);
    return 0;
}
// WeekCard（C++ / Win32 + GDI+）—— 桌面周表挂件
// 单一 exe，无运行时依赖；窗口、绘制、数据、导入导出都在这里和几个小文件里。

