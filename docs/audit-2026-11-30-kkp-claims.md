# cardterm 只读审计 — kitty 键盘协议（KKP）符合性与"声称 vs 实际"— 2026-11-30

审计对象：`projects/cardterm` **工作树现状**（含已暂存未提交的键位改绑：Fn+Y=导出、Fn+J=PrSc 透传、
Super+J 吞键、kkp_seq 新增 `{99,{57361,'u'}}` 与 PUA 功能键 CSI u 形态；`git diff --cached` 已核对）。
方法：逐行通读 `src/session.cpp`（kkp_seq/key_seq/send_key/ctrl_code/键盘事件分发）、`src/keyboard.cpp`
（KeyEvent 产生、板载 Fn 层/外接 Super 层、修饰跟踪）、`src/terminal.cpp`（`CSI =/>/</? u`、DECRQM、
DA1/DA2/DECXCPR/DSR、?2004/?2026、备用屏切换），对照 kitty 官方规格
[sw.kovidgoyal.net/kitty/keyboard-protocol](https://sw.kovidgoyal.net/kitty/keyboard-protocol/)
（本报告引文均出自该页，下称"规格"），并核对 README / CHANGELOG / config 模板 / 帮助页 /
app-builder.json 商店文案。**未修改任何源码**。

与前轮审计（`docs/audit-2026-11-30-bugs.md`）对照：**#5（bracketed paste 无实现）已由 1.4.0 修复**
（`src/terminal.cpp:507、2169、2189-2190` + `src/session.cpp:1625` 包裹 200~/201~，DECRQM 如实应答）；
**#6（legacy Ctrl/Alt 编码）、#7（主/备用屏共用 KKP 状态）、#13（DECCKM 下 kkp 不发 SS3）、
#14（flag 16 对 Ctrl 组合附 text）、#11（DA1 位 6 无 DECSCA）全部仍在**（本报告 §3 按新编号收录、
不再长篇重述，只补证据与同类新缺口）。

## 1. 概览

cardterm 的 KKP 实现**主干完整、边界半残**：五个 progressive enhancement flag（1/2/4/8/16）的
启用/置位/清除、`CSI u` 三形态的字段顺序与省略规则、mods=raw+1、`:2/:3` 事件后缀、text-as-codepoints
单码点、压栈/查询（`CSI > u / < n u / ? u`）都按规格实现且细节讲究（如 F3 固定走 `13~` 避开 CPR 冲突、
u 形态恒先输出 mods 字段防 text 被误读、RIS/DECSTR 清键盘状态）；但**功能键码表只覆盖 24 个键**
（规格有 90+），小键盘/锁定键/Pause/Menu/F13+/媒体键/修饰键全部缺失——其中"有名字但不在 kTab"的键
（KP_Enter、Pause、Menu）在 KKP 下会发出**非法的 `CSI 0;1u`**（1.4.2 只修了 PrSc 一个）；外接键盘未映射
键"按下丢弃、松开泄漏 `CSI 0;1:3u`"；flag 8 不报修饰键事件、caps/num 锁定位永不报告；主/备用屏共用
一套 flags 与栈（规格明文要求分栈）；legacy 编码的 Ctrl/Alt 族偏差（#6）依旧。键码覆盖之外的协议
声称面（DA1/DA2/DECXCPR/DSR/DECRQM/DECSCUSR/DECSTR/RIS/OSC 4-12/52/110-112、?2004/?2026）经核对
基本属实，唯 DA1 位 6（选择性擦除）在 DECSCA 缺位下是"报了做不到的能力"，README 的
`buffer_kb` 默认值 256KB 与实际 1024KB 不符，1.4.2 CHANGELOG"PUA 功能键（57361 **等**）"的"等"字夸大。

**KKP 支持度分级：B-（主干可用，边界缺口明显）**——分项：
控制序列（set/push/pop/query）A；CSI u 编码形态与字段规则 A-；功能键码覆盖 **C**（24/90+，
且残键发垃圾 `CSI 0`）；修饰/锁/修饰键事件语义 **C**（super/caps/num 全缺、flag 8 缺修饰键上报）；
模式状态管理 C+（栈满语义错、主/备用屏共用）。

## 2. KKP 逐节符合性表

规格节 → 状态 → 证据（src 文件:行号）→ 缺口

| 规格节 | 状态 | 证据 | 缺口 |
|---|---|---|---|
| §Progressive enhancement：`CSI = flags ; mode u`，mode 1/2/3 = 全设/置位/清位，mode 缺省 1 | ✅ | terminal.cpp:1929-1934（`& 0x1F` 只取 5 位合法；mode 缺省 1） | — |
| §Disambiguate（flag 1）：Esc、alt/ctrl/ctrl+alt/shift+alt+key 转 CSI u；Enter/Tab/Bksp 仍发 legacy 字节 | ⚠️ | session.cpp:292-296（`u_form=(f&8)||((f&1)&&(code==1\|\|has_ac))`；Enter/Tab/Bksp 无修饰/仅 shift 走旧字节） | 语义主体正确；但 flag 1 要求"非文本小键盘键用专用码上报"未做（见 KP_*） |
| §Report event types（flag 2）：`mods:2/:3`，无修饰时 mods 字段=1 带事件子字段 | ⚠️ | session.cpp:275（无 flag 2 丢松开）、306-309（:2/:3）、311（mods+1）；文本键无 release（286） | ①flag 1+2（无 8）时 Enter/Tab/Bksp 的 ctrl/alt 形态仍发 `:3` 松开，违反"Enter/Tab/Backspace will not have release events unless flag 8 is also set"；②flag 2 单独启用时 Esc 松开/重复丢失（kkp_seq 返回空交回旧路径，旧路径丢松开、重复发裸 `\x1b`） |
| §Report alternate keys（flag 4）：shifted key 仅当 shift 在修饰中才报；base-layout key 用空子字段 | ⚠️ | session.cpp:320-327（仅 shifted，`alt!=0 && alt!=k.key` 省略） | **base-layout key 从不发送**（规格允许只报 shifted，但非 US 布局快捷键匹配场景缺一半；本机只支持 US 布局，影响 L） |
| §Report all keys（flag 8）：文本键也转义码上报、text 不直发、**修饰键按下也要上报**、Enter/Tab/Bksp 全上报 | ⚠️ | session.cpp:285（`!(f&8)` 才直发文本）、295-296（flag 8 强制 u 形态） | **修饰键（LEFT_SHIFT 57441…RIGHT_META 57452）事件从不上报**——keyboard.cpp:636-647（外接修饰键直接 return）、1009-1021（板载 Ctrl/Alt）、1024-1025（Meta/Caps 静默跳过） |
| §Report associated text（flag 16）：text 为第三字段、多码点冒号分隔、**"associated text must not contain control codes"**、无键关联用 key 0 | ⚠️ | session.cpp:312-337（text 落第三字段、前有完整 mods 字段——注释②③正确） | ①Ctrl/Alt 组合仍附 text（Ctrl+A 发 `CSI 97;5;97u`，应省略 text）＝前轮 #14；②只支持单码点；③IME/粘贴纯文本注入（session.cpp:1954、1982）在 flag 8/16 下仍直发 UTF-8，未按"key 0 + text 码点"的纯文本事件形态 |
| §Key codes：键码恒为 un-shifted 小写码点；`ctrl+shift+a` → `CSI 97;…u` 而非 65 | ✅ | session.cpp:290（`k.key=e.lo?e.lo:e.up`，lo 恒为未上档字符） | — |
| §Text as code points 示例（shift+a → `CSI 97;2;65u`） | ✅ | session.cpp:333-336（tcp 取 shift 后字符） | — |
| §Functional key definitions 码表（90+ 键） | ❌ | session.cpp:265-274（kTab 仅 24 项：Esc/Enter/Tab/Bksp/PrSc/箭头/Home/End/Ins/Del/PgUp/PgDn/F1-F12） | 缺 CAPS_LOCK 57358 / SCROLL_LOCK 57359 / NUM_LOCK 57360 / PAUSE 57362 / MENU 57363 / F13-F35 57376-57398 / KP_0…KP_BEGIN 57399-57427 / 媒体键 57428-57440 / 修饰键 57441-57452 / ISO_LEVEL3/5 57453-57454。触发后果见 §3-G2/G3 |
| §Functional：F3 只能 `13~`（`CSI R` 与 CPR 冲突已从规格移除） | ✅ | session.cpp:271（`{61,{13,'~'}}`，F3 不用 'R'） | — |
| §Modifiers 编码：`1+shift+2alt+4ctrl+8super+…+64caps+128num`；"a modifier is active…must have the bit set" | ⚠️ | session.cpp:311（`mods=e.mods+1`，raw 位 shift=1/alt=2/ctrl=4，keyboard.cpp:579-582、812-815） | super(8)/hyper/meta 被吞为本地快捷键（设计取舍）；**caps_lock(64)/num_lock(128) 永不报告**（锁状态根本不跟踪：keyboard.cpp:648、1025 丢弃 CAPSLOCK，全源无 NUMLOCK） |
| §Modifiers：修饰键事件的 mods 位须含"当前事件的效果" | ❌ | 无（修饰键不产生事件） | 随 flag 8 缺口一并缺失 |
| §Event types：`:1` 可省、`:2` 重复、`:3` 松开 | ✅ | session.cpp:275、306-309 | （flag 2 裸启时 Esc/文本键边界见上） |
| §An overview：字段顺序 `key[:alt][;mods[:ev]][;text]`，仅 key 必填 | ⚠️ | session.cpp:318-338（顺序正确；u 形态恒输出 `;1` mods 字段） | 恒输出 mods 字段合法（缺省值即 1），无缺口；~ 形态按需省略亦合法 |
| §Progressive enhancement 状态查询 `CSI ? u` → `CSI ? flags u` | ✅ | terminal.cpp:1943-1947 | — |
| §压栈/出栈：`CSI > flags u`（缺省 0）、`CSI < n u`（出栈 n 层，缺省 1） | ⚠️ | terminal.cpp:1935-1942（push 缺省 0 ✓；pop 读参数 n ✓；空栈得 0 ✓） | **满栈语义错**：规格"If a push request is received and the stack is full, the oldest entry from the stack must be evicted"，实际 `if (sp<8)` 才入栈（terminal.cpp:1936-1937）→ 第 9 次压栈**丢弃最新保存态**而非移除最旧，深栈 pop 链错位 |
| §栈：**"Terminals must maintain separate stacks for the main and alternate screens"** | ❌ | terminal.cpp:504-506（`s_kkp_flags/s_kkp_stack/s_kkp_sp` 单套）；?1049/?1047/?47 切换只存屏幕/光标（2194-2219）不动键盘模式 | 前轮 #7 仍在：备用屏内设的 KKP 泄漏回主屏（异常退出场景） |
| §Legacy functional keys：terminfo 对照表（含 MENU=kf16 `CSI 29~`）、smkx 下无修饰用 SS3 形式"only in cursor key mode and only when no modifiers are present" | ⚠️ | key_seq session.cpp:211-246（Up/Dn/Lt/Rt/Home/End SS3 形 ✓ 由 `app_cursor_keys()` 分流，3769）；F1-F4 SS3 P/Q/R/S ✓ | ①MENU `CSI 29~` 缺失；②**KKP 路径（kkp_seq final 形态，session.cpp:342-348）无视 DECCKM 恒发 `CSI A`**，前轮 #13 仍在；legacy 路径正确、两路不一致 |
| §"无 legacy 编码键"两流派：kitty 一律 CSI u（legacy 模式也发）；或忽略 | ⚠️ | 选择**忽略派**：legacy 模式（flags=0）不进 kkp_seq（session.cpp:1103-1107），PrSc/Pause/Menu 等无编码键静默 | 在 KKP 模式内**不自洽**：PrSc 特判进 kTab 走 kitty 派（267），其余残键却发非法 `CSI 0;1u`（290+297-298）——两派都不是 |
| §C0 controls 表（Enter/Esc/Bksp/Tab/Space × 7 种修饰组合） | ⚠️ | session.cpp:1111-1137 | Bksp 全列 ✓、Space 大部分 ✓；**Enter/Tab 的 ctrl/shift/组合改发 xterm modifyOtherKeys 形态**（1115、1123 `CSI 27;m;13~/9~`，规格应 0x0d / CSI Z / ESC 前缀）；**Alt+Esc 丢 ESC ESC**（1111 恒发裸 `\x1b`）；Ctrl+Alt+Space 丢 ESC 前缀 |
| §Legacy text keys 算法（alt→ESC 前缀；ctrl→映射表；否则 shift 上档；其余组合 → CSI u） | ❌ | session.cpp:1127-1137、352-366（ctrl_code） | 前轮 #6 全在：ctrl+alt 丢 ESC（`if(ct)` 优先吞 alt）；ctrl+shift 不走 CSI u（发与 ctrl 相同控制字节）；ctrl+数字/符号（2-8、`/`、`~`）**按键静默吞掉**（ctrl_code 返回 -1 且无兜底）；表外 ctrl+符号（`,` `.` `;` `'` 等规格要求"left untouched"原样输出）也被吞 |
| §Legacy ctrl mapping 表（2→0、3→27、4-7→28-31、8→127、/→31、~→30、0/1/9 原样） | ❌ | session.cpp:352-366 仅 a-z/A-Z/@/空格/`[\]^_?` | 同上（#6.3） |
| §Quickstart：`CSI > 1 u` 进、`CSI < u` 出恢复原模式 | ✅（常见路径） | terminal.cpp:1935-1942 | pop"清空栈则复位"语义与规格措辞在"入栈前 flags≠0"时可能分歧（规格原文："If a pop request is received that empties the stack, all flags are reset"）——实现是恢复入栈值；主流流程（入栈前=0）两者等价。**待实机对 kitty 验证** |

## 3. 缺口清单

> 【严重度 H/M/L】【file:line】【触发输入】【期望语义（规格原文）】。已知问题（前轮 #6/#7/#13/#14/#11）
> 标"（前轮 x）"，只列新证据与新增同类项。

### G1【M】（前轮 #6 并扩展）legacy Ctrl/Alt 编码族与规格 C0/legacy-text 表全面偏差
- **file:line**：src/session.cpp:1111（Esc）、1112-1115（Enter）、1119-1123（Tab）、1127-1137（单字符）、352-366（ctrl_code）。
- **触发输入**（legacy 模式，即未开 KKP 的 shell/TUI）：
  - `Ctrl+Alt+I` → 发 `0x09`（规格：`ESC 0x09`）；应用无法区分 Ctrl+I；
  - `Ctrl+Shift+I` → 发 `0x09`（规格：`CSI 105;6 u`）；TUI 的 Ctrl+Shift 快捷键全部失灵；
  - `Ctrl+2`（应 `0x00`）/`Ctrl+3`（应 `0x1b`）/`Ctrl+4..7`/`Ctrl+8`（应 `0x7f`）/`Ctrl+/`（应 `0x1f`）/`Ctrl+~`（应 `0x1e`）→ **不发任何字节**；
  - `Ctrl+,` `Ctrl+.` `Ctrl+;` 等表外符号 → 静默吞键（规格："Any ASCII keys not in the table must be left untouched by ctrl"，应原样输出）；
  - `Alt+Esc` → `0x1b`（规格 C0 表 Alt 列：`0x1b 0x1b`）；
  - `Ctrl+Enter`/`Shift+Enter`/`Ctrl+Shift+Tab`/`Alt+Shift+Tab` → `CSI 27;m;13~/9~`（规格 C0 表：0x0d / CSI Z / ESC CSI Z）。
- **期望语义**：规格"Legacy text keys"四步算法 + "C0 controls"表 + "Legacy ctrl mapping"表；未映射组合按表外规则原样/CSI u。
- **影响**：外接键盘 + TUI/编辑器日常快捷键（vim/htop/emacs 系）可感失灵。

### G2【M】kTab 键码表残缺 → KKP 下"有名字无键码"的键发**非法 `CSI 0;1u`**
- **file:line**：src/session.cpp:265-274（kTab 缺项）、290（`k.key=e.lo?e.lo:e.up`，非打印键恒 0）、297-298（!func → u 形态）；命名来源 src/keyboard.cpp:175-184（kControls：96 "Enter"、119 "Paus"、139 "Menu"）。
- **触发输入**：KKP 任意 flag 开启后按 **小键盘 Enter（KP_ENTER, evdev 96）**——外接数字键盘最常见的键；板载 Fn 层的 Pause/Menu（若 keymap2 产生 119/139，**待实机验证可达性**）。
- **实际输出**：`CSI 0;1u`（key 0 在规格里表示"纯文本事件"，此处既无 text 也非文本键，严格解析端判为垃圾）。
- **期望语义**（规格 Functional key codes）：KP_ENTER=`57414 u`（或按 legacy 表退化为 Enter 语义）；PAUSE=`57362 u`；MENU=`57363 u`。
- **注**：1.4.2 CHANGELOG 自己承认"此前会误发 `CSI 0;1 u`"，但只补了 PrSc（57361）一个键，其余残键同病未除。

### G3【M】外接键盘未映射键：按下静默丢、松开泄漏 `CSI 0;1:3u`；flag 8 下按键整体不可见
- **file:line**：src/keyboard.cpp:720-721（按下 `if (text.empty()) return;` 丢弃）vs 712-717（松开**恒** push）；std_translate 226-232 只认 kStdPunct/kLetters/kDigits/kStdControls。
- **触发输入**：外接键盘按 **Pause(119)/Menu(139)/F13-F35/音量、播放等媒体键/NumLock(69)/ScrollLock(70)**；KKP flag 2 开启时会收到该键的松开事件 `CSI 0;1:3u`（无对应按下）。
- **期望语义**：flag 8 "all keys are reported as escape codes"（应报 57362/57363/57376-57398/57428-57440/57358-57360）；flag 2 下至少不得产生无按下配对的假松开。
- **注**：板载路径同类（keyboard.cpp:1082-1086 松开恒上报 vs 1090-1091 按下丢弃）。

### G4【M】（前轮 #7）主/备用屏共用一套 KKP flags 与栈
- **file:line**：src/terminal.cpp:504-506（单套 s_kkp_*）；2194-2219（?1049/?1047/?47 切换只换屏幕/光标）；3123-3141（resize 迁移证明字段在 State 但无分屏）。
- **触发输入**：备用屏内程序 `CSI > 1 u` 后崩溃（未发 `CSI < u`）→ 回主屏后主屏程序仍收 CSI u 编码。
- **期望语义**：规格："Terminals must maintain separate stacks for the main and alternate screens…a program that uses the alternate screen…can change the keyboard mode in the alternate screen only"。

### G5【M】flag 8 不报修饰键事件 + caps_lock/num_lock 位永不报告
- **file:line**：src/keyboard.cpp:579-582（dev_mods_mask 只有 shift/alt/ctrl 三位）、647-648（Meta 记状态、CAPSLOCK 直接丢）、1024-1025（板载 Meta/Caps 静默）；src/session.cpp:311（mods+1）。
- **触发输入**：①flag 8 下按左 Ctrl（应报 `CSI 57442 u`…）无任何输出；②CapsLock 锁定后打字，mods 位恒无 64——规格："If a modifier is active when the key event occurs…the key event must have the bit for that modifier set"，且 flag 1 注记"To get lock modifiers for all keys use the Report all keys enhancement"（flag 8 下必须报）。
- **期望语义**：修饰键 57441-57452 按 flag 8/2 上报；mods 含 64/128。
- **注**：Super 吞为窗口快捷键属产品取舍（kitty 也保留快捷键），但至少 Caps/Num 锁定位是纯协议语义，无取舍理由。

### G6【L】flag 2 事件豁免规则被破坏（两头）
- **file:line**：src/session.cpp:295-296、306-309。
- **触发输入**：①flags=3（1+2）下 `Alt+Enter` → 按下 `CSI 13;3u` 后**又发 `CSI 13;3:3u` 松开**——规格："The Enter, Tab and Backspace keys will not have release events unless Report all keys as escape codes is also set"（无论形态）；②flags=2 单独启用时按 Esc：按下发裸 `\x1b`、松开**无输出**、重复发裸 `\x1b`（kkp_seq 交回旧路径）——Esc 是非文本键，flag 2 承诺 repeat/release 上报（`CSI 27;1:2u`/`:3u`）。**待实机验证**（对照 kitty flag-2-only 行为）。

### G7【L】（前轮 #13）DECCKM 开启时 kkp 路径永不发 SS3 形式
- **file:line**：src/session.cpp:342-348（final 形态固定 `CSI A` 系）；legacy 路径正确（211-228 + 3769）。
- **触发输入**：`CSI ? 1 h`（DECCKM）后开 KKP（如 flag 2），按无修饰 ↑。
- **期望语义**：规格 legacy 表注："Some keys have an alternate representation when the terminal is in cursor key mode (the smkx/rmkx terminfo capabilities). This form is used only in cursor key mode and only when no modifiers are present."→ 应发 `ESC O A`。**待实机验证**（该注记在 legacy 节，对 flag≥1 形态的适用面建议对 kitty 实测）。

### G8【L】（前轮 #14 并扩展）flag 16 的 text 字段违规
- **file:line**：src/session.cpp:313、333-336。
- **触发输入**：flags=8+16 下按 `Ctrl+A` → 发 `CSI 97;5;97u`（text=97）。
- **期望语义**：规格："The associated text must not contain control codes"；Ctrl+A 产出 0x01（控制码）→ text 应省略（kitty 实测为 `CSI 97;5u`）。同理 Ctrl+Space（产出 0x00）不该附 text=32。扩展：IME/粘贴纯文本（session.cpp:1954、1982）在 flag 8/16 下应按纯文本事件 `CSI 0;;<码点:…>u` 上报，当前直发 UTF-8。**待实机验证**（IME 纯文本事件形态对照 kitty）。

### G9【L】压栈满栈语义违反规格
- **file:line**：src/terminal.cpp:1935-1938。
- **触发输入**：连续 9 次 `CSI > <flags> u` 后逐层 `CSI < u`。
- **期望语义**："If a push request is received and the stack is full, the oldest entry from the stack must be evicted"——应移栈底最旧项；实际丢弃第 9 个保存态，pop 链整体错位。

### G10【L】小键盘（KP_*）在 flag 1 下不报独立键码；numlock-off 导航键永不工作
- **file:line**：src/keyboard.cpp:196-201（KP_* 映射成 '1'-'9' 等普通字符）；src/session.cpp:290（键码取字符值）。
- **触发输入**：flag 1 下按小键盘 1 → 发 `CSI 49 u`（应 `CSI 57400 u` + 备用键 49）；NumLock 关时按 KP_8（物理 ↑）→ 发字符 '8'（应 KP_UP 57419 或 ↑ 语义）。
- **期望语义**：flag 1 注记："all non text keypad keys will be reported as separate keys with CSI u encoding, using dedicated numbers from the table"；legacy 注记："All keypad keys are reported as their equivalent non-keypad keys. To distinguish these, use the disambiguate flag."（legacy 现状 ✓，flag 1 起必须区分）。

### G11【L】MENU 的 legacy 编码（kf16 = `CSI 29~`）缺失
- **file:line**：src/session.cpp:211-246（key_seq 无 29~）；keyboard.cpp:180（"Menu" 名存在）。
- **触发输入**：legacy 模式按 Menu 键（若可达）→ 无输出；规格 legacy 表给出 `CSI 29 ~`。

### G12【L】DA1 位 6（选择性擦除）声称与 DECSCA 缺位（前轮 #11）
- **file:line**：src/terminal.cpp:2062-2063、2069（`?62;6;22;52c`）；DECSCA（`CSI Ps " p`）无处理（2153-2177 'p' 分支只认 `!`）。
- **触发输入**：应用 `CSI 1 " p` 标记保护 → `CSI ? J`：保护单元被清。
- **期望语义**：位 6 语义要求 DECSCA 记账；否则应不报 6。

## 4. 声称 vs 实际表

| 声称来源 | 声称内容 | 实际状态 | 判定 |
|---|---|---|---|
| README.md:7、27；README.zh-CN.md:6、23；app-builder.json store.description（中英） | "kitty keyboard protocol (KKP)" | 主干 5 flag + push/pop/query 齐（§2），但键码表 24/90+、残键发 `CSI 0`、flag 8 缺修饰键、锁定位缺、主/备用屏共栈 | **基本属实、覆盖范围夸大**（未声明"子集"；建议 README 注明支持范围或修 G2/G3） |
| 同上 | `DA1/DA2/DECXCPR/DSR/DECRQM` | DA1 `?62;6;22;52c`（terminal.cpp:2069）、DA2 `>0;Pv;0c`（2050）、DECXCPR `CSI ? 6 n`（2025-2037）、DSR 5/6、DECRQM 集合（2164-2171）全部实现 | **属实** |
| DA1 应答位 6（terminal.cpp:2062-2069） | 选择性擦除（DECSCA/DECSED/DECSEL） | DECSED/DECSEL 等价 ED/EL ✓，但 **DECSCA 未实现**，应用依赖保护语义即破 | **夸大**（G12） |
| DA1 应答位 62 | VT220 级基准 | DECOM/DECALN/SS2/SS3/DECSCA 缺（前轮 §3 缺漏清单）；与 foot 同口径 | 基本属实（行业口径，不精确） |
| DA1 应答位 22 / 52 | ANSI 色 / OSC52 | SGR 16/256/真彩 ✓；OSC52 set/query ✓（前轮 §4 已核） | 属实 |
| DECRQM 应答集（terminal.cpp:2164-2171） | 1/7/12/25/47/1047/1049/2004/2026/4 答真实状态；1000/1002/1003/1006 恒答 2 | 前者全部可置位且如实 ✓；鼠标四模式**恒答"已识别-复位"但永不可置**（鼠标未实现、无鼠标硬件） | 属实（前组）/轻微夸大（鼠标组答 2 而无实现；答 0 更严谨，L） |
| CHANGELOG [1.4.0]："bracketed paste（CSI ?2004）真实跟踪…DECRQM 如实应答" | ?2004 全链路 | s_paste 状态位（terminal.cpp:507、2189-2190）+ 粘贴包裹 200~/201~（session.cpp:1625）+ DECRQM 如实（2169）✓ | **属实**（前轮 #5 已修复） |
| CHANGELOG [1.4.0]："同步输出（CSI ?2026）…2s 看门狗…RIS/DECSTR 一并复位" | ?2026 全链路 | s_sync（508、2191-2193）、看门狗（3684-3685）、复位（1814、3938）✓ | 属实 |
| CHANGELOG [1.4.2]："顺带修正 KKP 编码：PUA 功能键（57361 **等**）改走 CSI u 形态，此前会误发 `CSI 0;1 u`" | 该类问题已修 | 只加了 PrSc 一项（session.cpp:267）；KP_Enter/Pause/Menu 等**仍发 `CSI 0;1u`**（G2） | **夸大**（"等"字失实，同类只修 1/N） |
| CHANGELOG [1.4.2]："Fn+J…发 `CSI 57361;1 u`…legacy 模式与主流终端一致不发；外接 PrtSc 同语义（此前被静默丢弃）" | PrSc 透传 | kTab 99（267）+ 外接 kStdControls 99（keyboard.cpp:212）+ legacy 无分支不发 ✓ | 属实 |
| README.md:84 / zh:77："kitty protocol: `CSI 57361 u`" | PrSc 编码 | 实发 `CSI 57361;1 u`（多 `;1`，合法等价） | 属实（字节细节以 CHANGELOG 为准） |
| CHANGELOG 0.x（821、1582）："flags 1/2/4/8/16 + push/pop/query…hex 实测 15/15" | KKP 支持 | 主干形态确实过测；15/15 未覆盖边界键/锁定位/分栈 | 属实（测试口径内） |
| README.md:38-39 / zh:31 + 两文配置示例（README.md:131 `buffer_kb=256`、zh:118）："默认 256KB" | 后台贴回默认 256KB | 实际默认 **1024KB**（config.cpp:161 `buffer_kb=1024`，CHANGELOG [1.3.1]"256KB→1MB"），README 未同步 | **失实**（数字过期） |
| app-builder.json store.description："re-attached text is limited to 4MB"（中："回贴文本上限 4MB"） | 上限 4MB | clamp 16-4096KB（config.cpp:400-408）✓，默认 1MB | 属实（上限口径） |
| config.cpp:43-46（模板注释）："Buffer export (Fn+Y)"；README key 表 Fn+Y/Fn+J/V 行 | 新键位语义 | 与工作树改绑一致（keyboard.cpp:1040-1050、session.cpp:815-823） | 属实 |
| 帮助页（session.cpp:815-823）："Fn+V Paste / Fn+Y Export output to file" | 帮助文案 | 与 Cmd::Paste/Export 绑定一致 | 属实 |
| src/session.cpp:1634、1927 注释："Fn+J（PrSc/SysRq）：导出…/ Fn+J：导出缓冲区到文件" | （代码注释当文档读时） | 改绑后应为 Fn+Y；Fn+J 已改语义 | **过期注释**（L，顺手改） |
| README/store："TUI 兼容性 codex/opencode/crush/vim/htop/nano" | TUI 实测正常 | 与 CHANGELOG/实测记录一致；但 G1 的 Ctrl+Shift/Ctrl+数字缺口正是 TUI 快捷键痛点，兼容性声称对快捷键维度偏乐观 | 属实（渲染/交互）/附条件（快捷键见 G1） |
| README/store："DECSCUSR、DECSTR/RIS、OSC 4/10/11/12/52/110-112" | 逐项 | 'q' 分支 DECSCUSR+XTVERSION（terminal.cpp:2073+）、term_ris/DECSTR（1809-1814、3926-3938，且已清 KKP）、OSC 分发（前轮 §4 核过） | 属实 |

## 5. 快速修复清单（按性价比排序）

1. **kTab 补齐 + 消灭 `CSI 0;1u`**（G2/G3，~30 行）：kTab 增 KP_ENTER 57414、PAUSE 57362、MENU 57363
   （及可达的 F13+ / 媒体键 / 锁定键）；`kkp_seq` 对 `k.key==0` 兜底 return ""（宁可不发，不发垃圾）；
   keyboard.cpp:715 松开事件仅在按下被接受时上报（按/松配对）。一处改动同时消掉 G2/G3 的假事件。
2. **legacy Ctrl/Alt 族**（G1，照规格两张表换 ctrl_code + send_key 分支）：ctrl+alt=ESC+控制字节、
   ctrl+shift=CSI u、Ctrl+数字/符号补表、表外 ctrl+符号原样透传、Alt+Esc=ESC ESC。外接键盘 TUI
   快捷键日常可感，前轮 Top5 已列。
3. **主/备用屏分栈**（G4，照 ?1049 存还样板）：State 里把 s_kkp_* 三字段随屏幕切换交换（各留一套），
   30 行以内，堵住模式泄漏。
4. **flag 8 修饰键事件 + caps/num 锁定位**（G5）：mods_mask 增 caps/num 两位（跟踪 KEY_CAPSLOCK/
   KEY_NUMLOCK 状态即可，不用锁语义）；flag 8/2 下修饰键按 57441-57452 上报。规格合规度直接受益。
5. **flag 16 text 过滤**（G8，几行）：ctrl 修饰或产出为控制码时省略 text 子段；顺带把 IME/粘贴纯文本
   在 flag 8/16 下包成 `CSI 0;;…u`。
6. **flag 2 豁免两头**（G6）：Enter/Tab/Bksp 在 flag 8 缺席时一律不发 `:3`；flag 2 单独启用时 Esc 的
   重复/松开补 `:2/:3` CSI u 形态（需先对 kitty 实测定形）。
7. **DECCKM×KKP SS3**（G7）与**满栈淘汰最旧**（G9）：各几行，随 6 一并做。
8. **KP_* 独立键码**（G10）+ MENU legacy `CSI 29~`（G11）：小键盘从 kStdPunct 拆出走 kTab（flag 1
   用 57399-57427，legacy 沿用字符），并补 numlock-off 导航映射。
9. **文档口径**：DA1 撤位 6 或实现 DECSCA（G12）；README `buffer_kb` 256KB→1024KB（README.md:38-39、
   131；zh:31、118）；CHANGELOG [1.4.2]"57361 等"改"57361"或等 G2 修完再发；session.cpp:1634/1927
   注释改 Fn+Y；README KKP 声称后补一句支持范围（或链本报告）。
