# WeekCard（C++ 版）· 桌面周表挂件

同一个挂件的 C++ / Win32 + GDI+ 重写：**单个 250 KB exe，不依赖 Python，不依赖 .NET**，双击就跑。

![截图](docs/screenshot.png)

## 特性

- 无边框圆角卡片，行是时间、列是星期，课程 / 值班 / 活动三种配色
- 拖动移动，四条边、四个角都能拉伸，窗口尺寸和位置自动记住
- 多周数据：滚轮切换（可在设置里关掉）、右键菜单切换
- 冲突检测：时间重叠的事件左右并排，红框 + 右下角统计
- 鼠标悬停弹详情：标题、日期星期、起止、地点、分类、第几周
- 右键「设置」：周次切换、事件增删改、导入 `.ics`、开机自启开关、导出路径
- 导出 PNG（GDI+ 编码，不需要第三方库）
- 导出 .ics（iCalendar，手机日历 / Outlook / Rainlendar 可直接导入）
- 当前时间红线，每分钟刷新一次
- 同一个数据文件只跑一个实例

## 编译

需要 MinGW-w64（本机用的是 `C:\mingw64`）：

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

或者手动：

```bash
g++ -std=c++17 -O2 -municode -mwindows -o WeekCard.exe src/*.cpp \
    -lgdiplus -lcomctl32 -lcomdlg32 -lole32 -luuid -lshell32
```

MSVC 也可以，把链接库换成 `gdiplus.lib comctl32.lib comdlg32.lib shell32.lib`，入口用 `wWinMain`。

## 用法

```bash
WeekCard.exe                        # 用同目录 data.json（没有就用 data.example.json）
WeekCard.exe D:\some\data.json      # 指定数据文件
WeekCard.exe data.json --settings   # 直接打开设置
WeekCard.exe data.json --export out.png   # 导出图片后退出（CI / 脚本用）
WeekCard.exe data.json --export-ics out.ics  # 导出 iCalendar 后退出
WeekCard.exe data.json --week 0     # 指定显示第几周（从 0 开始）
```

数据格式跟 Python 版完全一样（`weeks[].events[]`），两个版本可以共用一个 `data.json`。

## 目录

```
src/main.cpp      窗口、绘制、输入、提示卡、菜单、导出
src/model.cpp     数据模型、JSON 读写、冲突分道
src/ics.cpp       .ics 解析（周重复、UTC、GBK、全天事件跳过）
src/settings.cpp  设置窗口（ListView + 编辑框 + 导入导出）
src/json.h        极简 JSON 解析/输出（不引第三方）
build.ps1         一键编译
```

## 和 Python 版的差别

| | Python 版 | C++ 版 |
| --- | --- | --- |
| 体积 | 需要 Python 3.8+ | 单 exe 250 KB |
| 冷启动 | 约 0.3–1 s | 约 20 ms |
| 内存 | 约 38 MB | 约 8–12 MB |
| 主题配色 | JSON 里可配 | 暂未做（固定三色） |
| 修改代码 | 改 py 即可 | 要重编 |

功能上两边对齐，除了**主题配色**这一项：C++ 版目前写死了课程/值班/活动三种颜色。需要的话可以把 `theme.categories` 接进来。

## 已知限制

- 只支持 Windows（Win32 + GDI+）
- `.ics` 只解析周重复，其它重复规则（每月、自定义）会当单次事件
- 导出图片用的是当前窗口尺寸，想更大就先把窗口拉大

## 许可

MIT
