// 设置窗口：周次切换、事件增删改、导入 .ics、开机自启、导出
#include "settings.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ics.h"
#include "json.h"
#include "model.h"

extern bool weekcard_export_png(const std::wstring& path);   // 在 main.cpp

namespace {

const wchar_t* kCls = L"WeekCardSettings";
const wchar_t* kEditorCls = L"WeekCardEventEdit";
const wchar_t* kFontFace = L"Microsoft YaHei UI";

// 老系统没有 GetDpiForWindow，动态取；取不到就退回 LOGPIXELSX
static void logImport(const std::wstring& msg) {
    wchar_t dir[MAX_PATH] = L"";
    if (!SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, dir))) return;
    std::wstring p = std::wstring(dir) + L"\\WeekCardCpp";
    CreateDirectoryW(p.c_str(), nullptr);
    p += L"\\import.log";
    FILE* f = _wfopen(p.c_str(), L"a, ccs=UTF-8");
    if (!f) f = _wfopen(p.c_str(), L"a");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"%04d-%02d-%02d %02d:%02d:%02d  %s\n", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, msg.c_str());
    fclose(f);
}

static UINT dpiOf(HWND h) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    typedef UINT(WINAPI * PFN_GetDpiForWindow)(HWND);
    auto p = u32 ? (PFN_GetDpiForWindow)GetProcAddress(u32, "GetDpiForWindow") : nullptr;
    if (p) {
        UINT d = p(h);
        if (d) return d;
    }
    HDC dc = GetDC(h);
    UINT d = dc ? (UINT)GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(h, dc);
    return d ? d : 96;
}


enum {
    ID_WEEK = 1001, ID_LABEL, ID_START, ID_OWNER,
    ID_LIST = 1010,
    ID_ADD = 1020, ID_EDIT, ID_DEL, ID_IMPORT, ID_IMPORT_AS,
    ID_AUTO = 1030, ID_WHEEL, ID_EXPORT_PATH, ID_BROWSE, ID_EXPORT_NOW,
    ID_EXPORT_ICS = 1035,
    ID_SAVE = 1040, ID_CANCEL,
    ID_ED_DAY = 1101, ID_ED_TITLE, ID_ED_START, ID_ED_END, ID_ED_PLACE, ID_ED_CAT,
    ID_ED_OK = 1110, ID_ED_CANCEL
};

struct Ctx {
    Doc doc;
    std::string path;
    int week = 0;
    bool wheel = true;
    std::string exportPath;

    HWND hwnd = nullptr;
    HWND list = nullptr;
    HWND cbWeek = nullptr;
    HWND edLabel = nullptr, edStart = nullptr, edOwner = nullptr;
    HWND edExport = nullptr;
    HWND chkAuto = nullptr, chkWheel = nullptr;
    HWND cbCat = nullptr;
    HFONT font = nullptr;
    bool dirty = false;
};

Ctx* g_ctx = nullptr;

bool autostartOn() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    bool on = RegQueryValueExW(k, L"WeekCardCpp", nullptr, nullptr, nullptr, nullptr) ==
              ERROR_SUCCESS;
    RegCloseKey(k);
    return on;
}

void setAutostart(bool on, const std::string& dataPath) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                        0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return;
    if (on) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(exe) + L"\" \"" + toWide(dataPath) + L"\"";
        RegSetValueExW(k, L"WeekCardCpp", 0, REG_SZ, (const BYTE*)cmd.c_str(),
                       (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"WeekCardCpp");
    }
    RegCloseKey(k);
}

std::wstring getText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}

HWND makeChild(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int id,
               int x, int y, int w, int h, HFONT font) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             parent, (HMENU)(INT_PTR)id, nullptr, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

void refreshList(Ctx* c) {
    ListView_DeleteAllItems(c->list);
    if (c->week < 0 || c->week >= (int)c->doc.weeks.size()) return;
    Week& wk = c->doc.weeks[c->week];

    std::vector<int> order(wk.events.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (wk.events[a].day != wk.events[b].day)
            return wk.events[a].day < wk.events[b].day;
        return parseHM(wk.events[a].start) < parseHM(wk.events[b].start);
    });

    static const wchar_t* days[7] = {L"周一", L"周二", L"周三", L"周四",
                                     L"周五", L"周六", L"周日"};
    static const wchar_t* catLabel[3] = {L"课程", L"值班", L"活动"};
    for (size_t row = 0; row < order.size(); row++) {
        const Event& e = wk.events[order[row]];
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = (int)row;
        it.iSubItem = 0;
        it.pszText = (LPWSTR)days[e.day];
        it.lParam = order[row];
        ListView_InsertItem(c->list, &it);
        std::wstring cat = e.category;
        if (cat == L"course") cat = catLabel[0];
        else if (cat == L"duty") cat = catLabel[1];
        else if (cat == L"work") cat = catLabel[2];
        ListView_SetItemText(c->list, (int)row, 1, (LPWSTR)e.start.c_str());
        ListView_SetItemText(c->list, (int)row, 2, (LPWSTR)e.end.c_str());
        ListView_SetItemText(c->list, (int)row, 3, (LPWSTR)e.title.c_str());
        ListView_SetItemText(c->list, (int)row, 4, (LPWSTR)e.place.c_str());
        ListView_SetItemText(c->list, (int)row, 5, (LPWSTR)cat.c_str());
    }
}

void loadWeekFields(Ctx* c) {
    if (c->week < 0 || c->week >= (int)c->doc.weeks.size()) return;
    Week& wk = c->doc.weeks[c->week];
    SetWindowTextW(c->edLabel, wk.label.c_str());
    SetWindowTextW(c->edStart, toWide(wk.start).c_str());
    SetWindowTextW(c->edOwner, c->doc.owner.c_str());
    refreshList(c);
}

void fillWeekCombo(Ctx* c) {
    SendMessageW(c->cbWeek, CB_RESETCONTENT, 0, 0);
    for (auto& wk : c->doc.weeks) {
        std::wstring s = wk.label + L"（" + toWide(wk.start) + L"）";
        SendMessageW(c->cbWeek, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    }
    SendMessageW(c->cbWeek, CB_SETCURSEL, c->week, 0);
}

// ---------------------------------------------------------------- 事件编辑框
struct EditCtx {
    Event ev;
    bool ok = false;
    HWND hwnd = nullptr;
    HWND edTitle, edStart, edEnd, edPlace;
    HWND cbDay, cbCat;
};

EditCtx* g_edit = nullptr;

void runModalEditor(HWND parent, Event& ev, bool& ok);

LRESULT CALLBACK EditorProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_COMMAND:
            if (LOWORD(w) == ID_ED_OK) {
                EditCtx* e = g_edit;
                e->ev.title = getText(e->edTitle);
                std::wstring s = getText(e->edStart);
                std::wstring t = getText(e->edEnd);
                if (e->ev.title.empty()) {
                    MessageBoxW(h, L"标题不能为空", L"提示", MB_ICONWARNING);
                    return 0;
                }
                if (s.size() < 4 || t.size() < 4) {
                    MessageBoxW(h, L"时间格式要像 08:30", L"提示", MB_ICONWARNING);
                    return 0;
                }
                if (parseHM(t) <= parseHM(s)) {
                    MessageBoxW(h, L"结束时间要晚于开始时间", L"提示", MB_ICONWARNING);
                    return 0;
                }
                e->ev.start = s;
                e->ev.end = t;
                e->ev.place = getText(e->edPlace);
                e->ev.day = (int)SendMessageW(e->cbDay, CB_GETCURSEL, 0, 0);
                wchar_t buf[32] = L"";
                GetWindowTextW(e->cbCat, buf, 32);
                e->ev.category = (buf[0] == L'值') ? L"duty"
                                 : (buf[0] == L'活') ? L"work" : L"course";
                e->ok = true;
                DestroyWindow(h);
                return 0;
            }
            if (LOWORD(w) == ID_ED_CANCEL) {
                DestroyWindow(h);
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(h);
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void runModalEditor(HWND parent, Event& ev, bool& ok) {
    EditCtx ctx;
    ctx.ev = ev;
    g_edit = &ctx;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = EditorProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = kEditorCls;
    RegisterClassExW(&wc);

    UINT dpi2 = dpiOf(parent);
    if (dpi2 == 0) dpi2 = 96;
    HFONT font = CreateFontW(-(int)(14.0 * dpi2 / 96.0 + 0.5), 0, 0, 0, FW_NORMAL, 0,
                             0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                             kFontFace);
    RECT pr;
    GetWindowRect(parent, &pr);
    int W = 360, H = 300;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, kEditorCls, L"编辑事件",
                             WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             (pr.left + pr.right) / 2 - W / 2, (pr.top + pr.bottom) / 2 - H / 2,
                             W, H, parent, nullptr, nullptr, nullptr);
    ctx.hwnd = h;

    static const wchar_t* days[7] = {L"周一", L"周二", L"周三", L"周四",
                                     L"周五", L"周六", L"周日"};
    makeChild(h, L"STATIC", L"星期", 0, 0, 16, 16, 40, 22, font);
    ctx.cbDay = makeChild(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 60, 14,
                          110, 200, font);
    for (auto d : days) SendMessageW(ctx.cbDay, CB_ADDSTRING, 0, (LPARAM)d);
    SendMessageW(ctx.cbDay, CB_SETCURSEL, ev.day, 0);

    makeChild(h, L"STATIC", L"标题", 0, 0, 200, 16, 40, 22, font);
    ctx.edTitle = makeChild(h, L"EDIT", ev.title.c_str(),
                            WS_BORDER | ES_AUTOHSCROLL, ID_ED_TITLE, 240, 14, 100, 24, font);

    makeChild(h, L"STATIC", L"开始", 0, 0, 16, 56, 40, 22, font);
    ctx.edStart = makeChild(h, L"EDIT", ev.start.c_str(), WS_BORDER, ID_ED_START, 60, 54,
                            80, 24, font);
    makeChild(h, L"STATIC", L"结束", 0, 0, 152, 56, 40, 22, font);
    ctx.edEnd = makeChild(h, L"EDIT", ev.end.c_str(), WS_BORDER, ID_ED_END, 196, 54, 80,
                          24, font);

    makeChild(h, L"STATIC", L"地点", 0, 0, 16, 96, 40, 22, font);
    ctx.edPlace = makeChild(h, L"EDIT", ev.place.c_str(), WS_BORDER | ES_AUTOHSCROLL,
                            ID_ED_PLACE, 60, 94, 280, 24, font);

    makeChild(h, L"STATIC", L"分类", 0, 0, 16, 136, 40, 22, font);
    ctx.cbCat = makeChild(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 60, 134,
                          110, 200, font);
    SendMessageW(ctx.cbCat, CB_ADDSTRING, 0, (LPARAM)L"课程");
    SendMessageW(ctx.cbCat, CB_ADDSTRING, 0, (LPARAM)L"值班");
    SendMessageW(ctx.cbCat, CB_ADDSTRING, 0, (LPARAM)L"活动");
    int sel = ev.category == L"duty" ? 1 : (ev.category == L"work" ? 2 : 0);
    SendMessageW(ctx.cbCat, CB_SETCURSEL, sel, 0);

    makeChild(h, L"BUTTON", L"确定", BS_DEFPUSHBUTTON, ID_ED_OK, 150, 190, 80, 28, font);
    makeChild(h, L"BUTTON", L"取消", BS_PUSHBUTTON, ID_ED_CANCEL, 240, 190, 80, 28, font);

    EnableWindow(parent, FALSE);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(h)) break;
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    ok = ctx.ok;
    if (ok) ev = ctx.ev;
    g_edit = nullptr;
}

// ---------------------------------------------------------------- 设置窗口
LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Ctx* c = g_ctx;
    switch (m) {
        case WM_CREATE: {
            UINT dpi = dpiOf(h);
            if (dpi == 0) dpi = 96;
            int fs = std::max(13, (int)(14.0 * dpi / 96.0 + 0.5));
            c->font = CreateFontW(-fs, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH, kFontFace);
            HFONT f = c->font;

            makeChild(h, L"STATIC", L"周次", 0, 0, 12, 14, 34, 22, f);
            c->cbWeek = makeChild(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, ID_WEEK,
                                  48, 12, 180, 240, f);
            makeChild(h, L"STATIC", L"标题", 0, 0, 240, 14, 34, 22, f);
            c->edLabel = makeChild(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, ID_LABEL,
                                   276, 12, 110, 24, f);
            makeChild(h, L"STATIC", L"周一", 0, 0, 396, 14, 34, 22, f);
            c->edStart = makeChild(h, L"EDIT", L"", WS_BORDER, ID_START, 432, 12, 100, 24, f);
            makeChild(h, L"STATIC", L"署名", 0, 0, 542, 14, 34, 22, f);
            c->edOwner = makeChild(h, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, ID_OWNER,
                                   578, 12, 100, 24, f);

            c->list = makeChild(h, WC_LISTVIEWW, L"",
                                LVS_REPORT | LVS_SINGLESEL | WS_BORDER | LVS_SHOWSELALWAYS,
                                ID_LIST, 12, 46, 736, 360, f);
            ListView_SetExtendedListViewStyle(c->list,
                                              LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            const wchar_t* heads[] = {L"星期", L"开始", L"结束", L"标题", L"地点", L"分类"};
            int widths[] = {60, 66, 66, 260, 160, 70};
            for (int i = 0; i < 6; i++) {
                col.pszText = (LPWSTR)heads[i];
                col.cx = widths[i];
                ListView_InsertColumn(c->list, i, &col);
            }

            makeChild(h, L"BUTTON", L"添加事件", BS_PUSHBUTTON, ID_ADD, 12, 414, 90, 26, f);
            makeChild(h, L"BUTTON", L"编辑", BS_PUSHBUTTON, ID_EDIT, 108, 414, 70, 26, f);
            makeChild(h, L"BUTTON", L"删除", BS_PUSHBUTTON, ID_DEL, 184, 414, 70, 26, f);
            makeChild(h, L"BUTTON", L"导入 .ics", BS_PUSHBUTTON, ID_IMPORT, 300, 414, 90,
                      26, f);
            makeChild(h, L"STATIC", L"归为", 0, 0, 400, 418, 34, 22, f);
            c->cbCat = makeChild(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST, ID_IMPORT_AS, 436,
                                 416, 90, 200, f);
            SendMessageW(c->cbCat, CB_ADDSTRING, 0, (LPARAM)L"自动");
            SendMessageW(c->cbCat, CB_ADDSTRING, 0, (LPARAM)L"课程");
            SendMessageW(c->cbCat, CB_ADDSTRING, 0, (LPARAM)L"值班");
            SendMessageW(c->cbCat, CB_ADDSTRING, 0, (LPARAM)L"活动");
            SendMessageW(c->cbCat, CB_SETCURSEL, 0, 0);

            HWND chk = makeChild(h, L"BUTTON", L"开机自启动", BS_AUTOCHECKBOX, ID_AUTO, 12,
                                 450, 110, 24, f);
            c->chkAuto = chk;
            SendMessageW(chk, BM_SETCHECK, autostartOn() ? BST_CHECKED : BST_UNCHECKED, 0);
            c->chkWheel = makeChild(h, L"BUTTON", L"滚轮切换周", BS_AUTOCHECKBOX, ID_WHEEL,
                                    130, 450, 110, 24, f);
            SendMessageW(c->chkWheel, BM_SETCHECK, c->wheel ? BST_CHECKED : BST_UNCHECKED, 0);

            makeChild(h, L"STATIC", L"导出路径", 0, 0, 260, 452, 60, 22, f);
            c->edExport = makeChild(h, L"EDIT", toWide(c->exportPath).c_str(),
                                    WS_BORDER | ES_AUTOHSCROLL, ID_EXPORT_PATH, 322, 450,
                                    238, 24, f);
            makeChild(h, L"BUTTON", L"浏览…", BS_PUSHBUTTON, ID_BROWSE, 566, 449, 56, 26, f);
            makeChild(h, L"BUTTON", L"导出图片", BS_PUSHBUTTON, ID_EXPORT_NOW, 626, 449, 72,
                      26, f);
            makeChild(h, L"BUTTON", L"导出 .ics", BS_PUSHBUTTON, ID_EXPORT_ICS, 702, 449, 70,
                      26, f);

            makeChild(h, L"BUTTON", L"保存", BS_DEFPUSHBUTTON, ID_SAVE, 560, 486, 80, 28, f);
            makeChild(h, L"BUTTON", L"取消", BS_PUSHBUTTON, ID_CANCEL, 650, 486, 80, 28, f);

            fillWeekCombo(c);
            loadWeekFields(c);
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(w);
            if (id == ID_WEEK && HIWORD(w) == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(c->cbWeek, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)c->doc.weeks.size()) {
                    c->week = sel;
                    loadWeekFields(c);
                }
                return 0;
            }
            if (id == ID_ADD || id == ID_EDIT) {
                Week& wk = c->doc.weeks[c->week];
                int sel = -1;
                if (id == ID_EDIT) {
                    sel = ListView_GetNextItem(c->list, -1, LVNI_SELECTED);
                    if (sel < 0) {
                        MessageBoxW(h, L"先选中一行", L"提示", MB_ICONINFORMATION);
                        return 0;
                    }
                    LVITEMW it = {};
                    it.mask = LVIF_PARAM;
                    it.iItem = sel;
                    ListView_GetItem(c->list, &it);
                    sel = (int)it.lParam;
                }
                Event ev;
                if (id == ID_ADD) {
                    ev.title = L"新事件";
                    ev.start = L"08:00";
                    ev.end = L"09:00";
                } else {
                    ev = wk.events[sel];
                }
                bool ok = false;
                runModalEditor(h, ev, ok);
                if (ok) {
                    if (id == ID_ADD) wk.events.push_back(ev);
                    else wk.events[sel] = ev;
                    refreshList(c);
                    c->dirty = true;
                }
                return 0;
            }
            if (id == ID_DEL) {
                int sel = ListView_GetNextItem(c->list, -1, LVNI_SELECTED);
                if (sel < 0) return 0;
                LVITEMW it = {};
                it.mask = LVIF_PARAM;
                it.iItem = sel;
                ListView_GetItem(c->list, &it);
                int idx = (int)it.lParam;
                if (MessageBoxW(h, L"删除这条？", L"确认", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    Week& wk = c->doc.weeks[c->week];
                    wk.events.erase(wk.events.begin() + idx);
                    refreshList(c);
                    c->dirty = true;
                }
                return 0;
            }
            if (id == ID_IMPORT) {
                wchar_t path[MAX_PATH] = L"";
                OPENFILENAMEW ofn = {};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = h;
                ofn.lpstrFilter = L"iCalendar\0*.ics\0所有文件\0*.*\0";
                ofn.lpstrFile = path;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
                if (!GetOpenFileNameW(&ofn)) {
                    DWORD ce = CommDlgExtendedError();
                    if (ce) {
                        wchar_t m3[128];
                        swprintf_s(m3, L"文件对话框打不开（错误码 0x%08X）", (unsigned)ce);
                        logImport(m3);
                        MessageBoxW(h, m3, L"导入", MB_ICONERROR);
                    }
                    return 0;
                }

                Week& wk = c->doc.weeks[c->week];
                int y, mo, d;
                if (!parseDate(wk.start, y, mo, d)) return 0;
                int weekStart = dateToDays(y, mo, d);

                int sel = (int)SendMessageW(c->cbCat, CB_GETCURSEL, 0, 0);
                std::wstring force = sel == 1 ? L"course" : sel == 2 ? L"duty"
                                    : sel == 3 ? L"work" : L"";
                std::vector<Event> got;
                int skipped = 0;
                std::wstring err;
                bool parseOk = parseIcs(toUtf8(path), weekStart, got, skipped, err, force);
                {
                    wchar_t line[512];
                    swprintf_s(line, L"import file=%s weekStart=%s ok=%d got=%d skipped=%d err=%s",
                               path, wk.start.c_str(), (int)parseOk, (int)got.size(), skipped,
                               err.empty() ? L"-" : err.c_str());
                    logImport(line);
                }
                if (!parseOk) {
                    MessageBoxW(h, err.c_str(), L"解析失败", MB_ICONERROR);
                    return 0;
                }
                if (got.empty()) {
                    wchar_t m2[256];
                    swprintf_s(m2, L"在 %s ~ %s 这一周里没找到事件。\n如果 .ics 是别的周的，先在左边切到对应周再导入。",
                               wk.start.c_str(), daysToDate(weekStart + 6).c_str());
                    logImport(L"empty week range");
                    MessageBoxW(h, m2, L"导入", MB_ICONINFORMATION);
                    return 0;
                }
                int r = MessageBoxW(h, L"是＝替换本周事件，否＝追加，取消＝不动",
                                    L"导入方式", MB_YESNOCANCEL | MB_ICONQUESTION);
                if (r == IDCANCEL) return 0;
                if (r == IDYES) {
                    wk.events = got;
                } else {
                    for (auto& e : got) {
                        bool dup = false;
                        for (auto& old : wk.events)
                            if (old.day == e.day && old.start == e.start &&
                                old.title == e.title)
                                dup = true;
                        if (!dup) wk.events.push_back(e);
                    }
                }
                refreshList(c);
                c->dirty = true;
                wchar_t msg[128];
                swprintf_s(msg, L"导入 %d 条%s", (int)got.size(),
                           skipped ? L"（跳过全天事件）" : L"");
                MessageBoxW(h, msg, L"导入完成", MB_ICONINFORMATION);
                return 0;
            }
            if (id == ID_BROWSE) {
                wchar_t path[MAX_PATH] = L"课表.png";
                OPENFILENAMEW ofn = {};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = h;
                ofn.lpstrFilter = L"PNG 图片\0*.png\0";
                ofn.lpstrFile = path;
                ofn.nMaxFile = MAX_PATH;
                ofn.lpstrDefExt = L"png";
                ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
                wchar_t docs[MAX_PATH] = L"";
                if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs)))
                    ofn.lpstrInitialDir = docs;
                if (GetSaveFileNameW(&ofn)) SetWindowTextW(c->edExport, path);
                return 0;
            }
            if (id == ID_EXPORT_NOW) {
                std::wstring p = getText(c->edExport);
                if (p.empty()) return 0;
                if (weekcard_export_png(p)) MessageBoxW(h, L"已导出", L"周表", MB_ICONINFORMATION);
                else MessageBoxW(h, L"导出失败", L"周表", MB_ICONERROR);
                return 0;
            }
            if (id == ID_EXPORT_ICS) {
                wchar_t path[MAX_PATH] = L"课表.ics";
                OPENFILENAMEW ofn = {};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = h;
                ofn.lpstrFilter = L"iCalendar\0*.ics\0";
                ofn.lpstrFile = path;
                ofn.nMaxFile = MAX_PATH;
                ofn.lpstrDefExt = L"ics";
                ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
                wchar_t docs[MAX_PATH] = L"";
                if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, docs)))
                    ofn.lpstrInitialDir = docs;
                if (GetSaveFileNameW(&ofn)) {
                    int count = 0;
                    if (weekcard_write_ics(c->doc, path, &count)) {
                        wchar_t msg[128];
                        swprintf_s(msg, L"已导出 %d 个事件", count);
                        MessageBoxW(h, msg, L"周表", MB_ICONINFORMATION);
                    } else {
                        MessageBoxW(h, L"导出失败", L"周表", MB_ICONERROR);
                    }
                }
                return 0;
            }
            if (id == ID_SAVE) {
                Week& wk = c->doc.weeks[c->week];
                wk.label = getText(c->edLabel);
                std::wstring st = getText(c->edStart);
                wk.start = toUtf8(st);
                int y, mo, d;
                if (!parseDate(wk.start, y, mo, d)) {
                    MessageBoxW(h, L"周一日期要像 2026-11-30", L"日期错误", MB_ICONWARNING);
                    return 0;
                }
                c->doc.owner = getText(c->edOwner);
                c->wheel = SendMessageW(c->chkWheel, BM_GETCHECK, 0, 0) == BST_CHECKED;
                c->exportPath = toUtf8(getText(c->edExport));
                setAutostart(SendMessageW(c->chkAuto, BM_GETCHECK, 0, 0) == BST_CHECKED,
                             c->path);
                std::wstring err;
                if (!saveDoc(c->path, c->doc, &err)) {
                    MessageBoxW(h, err.c_str(), L"保存失败", MB_ICONERROR);
                    return 0;
                }
                DestroyWindow(h);
                return 0;
            }
            if (id == ID_CANCEL) {
                DestroyWindow(h);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            DestroyWindow(h);
            return 0;

        case WM_DESTROY:
            if (c->font) DeleteObject(c->font);
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

}  // namespace

void openSettingsDialog(HWND owner, const std::string& dataPath, int& weekIndex,
                        bool& wheel, std::string& exportPath) {
    Ctx ctx;
    ctx.doc = loadDoc(dataPath);
    ctx.path = dataPath;
    ctx.week = std::max(0, std::min(weekIndex, (int)ctx.doc.weeks.size() - 1));
    ctx.wheel = wheel;
    ctx.exportPath = exportPath;
    if (ctx.exportPath.empty()) {
        wchar_t pics[MAX_PATH] = L"";
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_MYPICTURES, nullptr, 0, pics)))
            ctx.exportPath = toUtf8(std::wstring(pics) + L"\\课表.png");
    }
    g_ctx = &ctx;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SettingsProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = kCls;
    RegisterClassExW(&wc);

    InitCommonControls();

    RECT sr;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &sr, 0);
    int W = 780, H = 560;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, kCls, L"设置 · 周表",
                             WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             sr.left + (sr.right - sr.left - W) / 2,
                             sr.top + (sr.bottom - sr.top - H) / 3, W, H, owner, nullptr,
                             nullptr, nullptr);
    ctx.hwnd = h;

    EnableWindow(owner, FALSE);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(h)) break;
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);

    weekIndex = ctx.week;
    wheel = ctx.wheel;
    exportPath = ctx.exportPath;
    g_ctx = nullptr;
}
