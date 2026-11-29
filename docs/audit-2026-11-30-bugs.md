# cardterm 只读代码审计报告 — 2026-11-30（正确性 / 终端语义）

审计对象：`projects/cardterm`（工作区当前状态，含未提交的 ED0 分段清屏、CSI 私有前缀守卫、IME 逗号修复——三项均已确认在位，不重复报告）。
审计范围：解析状态机（write/esc_char）、csi_exec/osc_dispatch/SGR、VT 语义（滚动域/擦除/编辑/保存恢复/延迟环绕）、渲染与多窗口/rewrap/回滚、UTF-8/宽字符、应答（DA/DSR/DECRQM/OSC）、键编码（key_seq/kkp_seq）、后台会话贴回。
排除：一切鼠标相关。方法：逐行通读 src/terminal.cpp（4012 行）、session.cpp（1817 行）、keyboard.cpp 关键路径、bgtask.cpp 贴回路径、CHANGELOG/docs 对照，并对照 xterm ctlseqs / VT510 / kitty 键盘协议官方规格（sw.kovidgoyal.net/kitty/keyboard-protocol/）。

## 1. 概览

本次审计共发现 **15 条问题**（H 0 / M 7 / L 8）与 **6 条缺漏**。未发现 H 级问题：近期修复链（ED0、私有前缀守卫、OSC 内 ESC 重放、光标唯一性、CSI 参数溢出钳位、rewrap 光标重定位等）已把历史高危项清掉，本次最重为 M 级。问题集中在三类：① 解析器对**中断/畸形字节流**的自恢复（ESC 不中止 CSI、DCS 吞流、UTF-8 坏序列丢字符）；② **宽字符拆对**在 ICH/DCH 路径的数据丢失；③ **键盘编码**与 xterm/kitty 规格的偏差（Ctrl/Alt 组合、KKP 主/备用屏模式栈）。另有 1 条"宣称已实现但代码无实现"（bracketed paste ?2004）与 1 条 DA1 位 6 的协议准确性问题。

| 严重度 | 数量 | 编号 |
|---|---|---|
| H | 0 | — |
| M | 7 | #1 #2 #3 #4 #5 #6 #7 |
| L | 8 | #8 #9 #10 #11 #12 #13 #14 #15 |
| 缺漏 | 6 | 见 §3 |

## 2. 问题清单

### #1【M】ESC / CAN 不会中止进行中的 CSI/DCS/PM/APC —— 序列被打断后解析失准、DCS 吞屏
- **位置**：src/terminal.cpp:3966-3975（St::Csi 收集分支）、src/terminal.cpp:3996-4001（St::Skip / SkipEsc）；对比已修的 OSC 路径 src/terminal.cpp:3984-3995。
- **现象/触发**：
  - `printf '\033[38;2;10' ` 后程序被 Ctrl+C 打断，下一条输出 `\033[0mHello`：xterm 在 ESC 处中止残缺序列、正常执行 `ESC[0m` 并显示 Hello；cardterm 把 ESC 当参数字节收进 CSI body（0x1B < 0x40 走 terminal.cpp:3970 收集路径），随后 `[`（0x5B 落在 0x40-0x7E）被当作**终结符**执行 `csi_exec(body="38;2;10\x1b", fin='[')`（无效终符、空操作），`0mHello` 里的 `0m` 直接打成文本——屏幕上出现 "0mHello" 且 SGR 状态残留。
  - `cat` 带 `ESC P` 开头而无 `ESC \` 结尾的文件（DCS/PM/APC）：St::Skip 无条件吞到 ST，后续**所有输出不可见**（吞屏）；期间来的新转义序列也被吞（ESC 只把状态挪到 SkipEsc 再回 Skip）。OSC 同类故障已按"xterm 语义：ESC 中止并重放"修复（terminal.cpp:3987-3993），DCS/PM/APC 仍是旧语义（CHANGELOG 0.7.6 修订3 自己标注"已知限制"，至今未修）。
  - CAN(0x18)/SUB(0x1A) 在 CSI/OSC/DCS 中均应中止序列（VT 解析器标准语义），当前被收进参数/载荷。
- **期望语义**：ESC 中止当前未完成序列，ESC 之后的字节按新转义序列重放（与 OscEsc 分支同款）；CAN/SUB 中止序列回 Normal 并丢弃。
- **根因**：write() 的 St::Csi/St::Skip 分支只区分"终结符 0x40-0x7E"与"其余收集"，0x1B/0x18/0x1A 落入收集路径；Skip 状态没有对应的 Esc 中止重放修复。

### #2【M】DCH/ICH 在光标落于宽字对右半时吞字符（repair_pairs 无条件覆盖相邻格）
- **位置**：src/terminal.cpp:1038-1057（repair_pairs，第 1053 行 `r.ch[x + 1] = kChTofuR`）、src/terminal.cpp:1944-1967（case '@'/'P'）；对比 ECH 的正确做法 src/terminal.cpp:1938（先 break_wide 两端）。
- **现象/触发**：行内容 `AB[汉]D`（"汉"占第 2-3 格），发 `CSI 4 G`（光标落到"汉"的右半格）`CSI P`（DCH 1）：左移后第 3 格移入真实字符 `D`，随后 repair_pairs 在 x=2 看到宽左半无右半标记 → 把 ch[3] 覆盖为 kChTofuR —— **`D` 从屏幕上消失**。ICH（`CSI @`）同样路径会把一个插入空格并入宽字对（插入 n 格实际只显示 n-1 格）。
- **期望语义**：xterm 对拆对的处理是把孤儿半字清为空格、移入/移出字符原样保留（等价于先对边界 `break_wide` 再移位，如 ECH/clear_region 所做）。
- **根因**：ICH/DCH 未先拆边界宽字对，而是依赖 repair_pairs 的"补右半标记"分支——该分支**无条件覆盖 ch[x+1] 现有内容**，当 x+1 里是移入的有效字符时即数据丢失。

### #3【M】LF/IND/NEL 在光标位于 DECSTBM 滚动域下方时误滚 + 光标被夹回域底
- **位置**：src/terminal.cpp:1685-1689（line_down）。
- **现象/触发**：`CSI 5;10 r`（滚动域=5..10 行）→ `CSI 15;1 H`（光标到第 15 行，在域外）→ `\n`：xterm 光标下移一行到 16（只在光标**恰在域底**时才滚动）；cardterm 判 `s_row(14) >= s_bot(9)` 成立 → 光标被拉回第 10 行并滚动整个区域——画面整体错位。光标在屏幕底行、域底在上方时 LF 同样误滚（xterm 只是不动）。
- **期望语义**：LF/IND 仅当 `s_row == s_bot` 才 scroll_up，域外（> s_bot）只在屏内下移、不滚动、不夹取；域上方（< s_top）下移照旧（当前 RI 分支 terminal.cpp:3916-3919 的域外处理是对的，唯 LF 错）。
- **根因**：判定用 `>=` 而非 `==`，并把域外光标钳到 s_bot；newline()/自动环绕共用该函数，受害面相同。

### #4【M】RIS 与备用屏切换未复位回滚视图（ED3 已复位）→ 光标消失、翻页假死
- **位置**：src/terminal.cpp:3863-3888（term_ris 清回滚但不动 s_view/s_view_anchor）、src/terminal.cpp:2150-2180（?1049/?1047/?47 进出不复位视图）；对照 src/terminal.cpp:1868-1874（ED3 显式复位并注释"否则翻页假死"）。
- **现象/触发**：Shift+PgUp 翻页浏览回滚（s_view>0）期间程序发 RIS（`ESC c`，如脚本里 `reset`、terminfo rs1、某些 TUI 退出）或进入备用屏：回滚被清空/屏内容切换，但 s_view 保持 → present_core 走"回滚视图"分支（terminal.cpp:1175-1178）**不画光标**；且 scroll_view 因 `hist_size()==0` 直接 return（terminal.cpp:3663-3664），Shift+PgDn 也无法回底——直到程序产生真实滚屏才被 note_view_scroll 带回底部。
- **期望语义**：凡清回滚（RIS/ED3）或主/备用屏切换，均复位 s_view/s_view_anchor/s_view_pending（与 ED3 一致）。
- **根因**：ED3 修复时只补了 ED3 一处，RIS 与备用屏切换两个同类入口漏改。**待实机验证**（触发需要"翻页中+程序自发序列"）。

### #5【M】bracketed paste（?2004）宣称已实现，实际无任何实现；DECRQM 对 2004/2026 恒答"复位"
- **位置**：src/terminal.cpp:2139-2186（'h'/'l' 仅处理 25/7/1/1049/1047/47/ANSI 4）、src/terminal.cpp:2131-2132（DECRQM 对 2004/2026/1000/1002/1003/1006 固定答 2）；全源码 grep 无 `200~`/`201~` 标记、无模式位存储。
- **现象/触发**：应用发 `CSI ? 2004 h` 后 `CSI ? 2004 $ p` 查询得 `CSI ? 2004;2 $ y`（声称"已识别但复位"）；模式实际被静默吞掉。任何以"bracketed paste 已启用"为前提的粘贴/批量文本注入（含 IME 长文本上屏）都不会带 200~/201~ 括号，多行文本可能被应用当作命令执行。
- **期望语义**：跟踪 ?2004 模式位；开启后文本注入用 `ESC[200~ … ESC[201~` 包裹；DECRQM 报真实状态（若不做，应答 0=未识别而非 2）。
- **根因**：任务/文档清单把 ?2004 列入"已实现"，但代码从未接线（同理 ?2026 同步输出也是恒答复位+静默忽略）。

### #6【M】legacy 键编码 Ctrl/Alt 组合与 xterm/kitty 规格偏差（外接键盘 TUI 快捷键失灵）
- **位置**：src/session.cpp:1065-1076（legacy 单字符分支）、src/session.cpp:347-361（ctrl_code）。
- **现象/触发**（对照 kitty 键盘协议规格 "Legacy text keys" / "Legacy ctrl mapping of ASCII keys" 表）：
  1. **Ctrl+Alt+字母丢失 ESC 前缀**：规格 alt+ctrl+i → `ESC 0x09`；实际 send_key 走 `if (ct)` 分支只发 `0x09`（alt 被丢），应用无法区分 Ctrl+I 与 Ctrl+Alt+I。
  2. **Ctrl+Shift+字母应走 CSI u**：规格 ctrl+shift+i → `CSI 105;6 u`；实际发出控制字节 `0x09`（与 Ctrl+I 完全相同），TUI 的 Ctrl+Shift 快捷键全部失灵/误触。
  3. **Ctrl+数字/符号映射缺失**：规格 ctrl+2→0x00、ctrl+3→0x1b、ctrl+4..7→0x1c..0x1f、ctrl+8→0x7f、ctrl+/→0x1f、ctrl+~→0x1e；ctrl_code() 只覆盖 a-z/A-Z/@/space/`[`/`\`/`]`/`^`/`_`/`?`，**Ctrl+2/3/4/5/6/7/8、Ctrl+/ 等不产生任何字节**（按键被静默吞掉）。
  4. 附带：Ctrl/Shift+Enter、Ctrl+Shift+Tab 发出 xterm modifyOtherKeys 形态（`ESC[27;m;13~`，session.cpp:1053、1061），而规格的 legacy 表是 ctrl+enter=0x0d、ctrl+shift+tab=`CSI Z`；不识别该形态的应用会看到乱码序列。**待实机验证**（此条与 1-3 相比属兼容性取舍）。
- **期望语义**：按规格表输出；未映射组合按规格给 CSI u 形态或至少不丢键。
- **根因**：ctrl_code 表不全 + send_key 的 ctrl/alt 分支互斥（ctrl 优先、alt 被忽略），未实现"ctrl+alt=ESC+控制字节"与"ctrl+shift=CSI u"两条规则。

### #7【M】kitty 键盘协议：主/备用屏共用一套 flags 与栈（规格要求各自独立）
- **位置**：src/terminal.cpp:504-506（s_kkp_flags / s_kkp_stack 随 State 共享）、src/terminal.cpp:2150-2180（?1049 切换不切换键盘模式）。
- **现象/触发**：规格明文 "Terminals must maintain separate stacks for the main and alternate screens"。编辑器进备用屏后 `CSI > 1 u` 启用 KKP，若异常退出（崩溃/被杀）没发 `CSI < u`，回到主屏后主屏程序仍收到 CSI u 编码；反之主屏启用的 KKP 在备用屏内既不生效也不可见。正常 push/pop 流程可自愈，异常路径（程序崩溃、RIS 之外的复位）会把模式状态泄漏到另一屏。
- **期望语义**：主/备用屏各自保存 flags+栈，切换时换栈（RIS/DECSTR 清零已做，terminal.cpp:1789、3884）。
- **根因**：State 单套 s_kkp_* 字段，备用屏存档（s_saved_buf 等）未包含键盘模式。

### #8【L】私有前缀守卫清单不全：CSI ?/>/= 与 I/b/S/T/E/F/g 组合仍按 ANSI 语义执行
- **位置**：src/terminal.cpp:1827-1835（守卫 return 清单：m/A/B/C/D/H/f/d/G/X/@/P/L/M/r/Z/s）；漏掉 src/terminal.cpp:2064('I' CHT)、2085('b' REP)、2071('S' SU)、2078('T' SD)、2100('g' TBC)、2104('E' CNL)、2110('F' CPL)。
- **现象/触发**：`CSI ? 3 g` 会清掉全部制表位、`CSI > 5 b` 会 REP 5 次、`CSI ? S` 会滚动区域——这些私有形态按 ECMA-48/DEC 应整体忽略（正是 `CSI > 4;1 m` 修复的同款语义），当前照常执行 ANSI 语义。
- **期望语义**：所有纯参数终符遇非 '?' 私有前缀一律忽略（'J'/'K' 的 '?' 形态保留 DECSED 语义）。
- **根因**：刚加的守卫 return 清单遗漏这 7 个终符（顺藤：与 2 号修复同类）。

### #9【L】UTF-8 解码：坏序列恢复丢合法字符；ESC 不复位解码器状态
- **位置**：src/terminal.cpp:3942-3953（write() 的 UTF-8 累积分支）、src/terminal.cpp:3938（ESC 入口不清 s_u8_need）；对照正确实现 src/terminal.cpp:1424-1441（toast_utf8_next 遇非续字节把新字节留给下一轮）。
- **现象/触发**：
  - 非法序列 `E4 B8 C4 A4`（期望 U+FFFD + Ä）：C4 在"待续字节"状态下走 else 分支只发一个 U+FFFD 并**丢弃 C4 本身**，随后 A4 又发 U+FFFD —— 合法字符 Ä 丢失。
  - 残缺序列（如 `E4`）后跟 `ESC [ 2 J`：s_u8_need 未清，转义序列结束后的续字节会与陈旧码点拼出错误字符。
- **期望语义**：坏序列发 U+FFFD 后把当前字节按新的潜在首字节重新解析；进入 Esc 状态时清 s_u8_need（xterm 行为）。
- **根因**：解码器 else 分支只丢弃不重放；ESC 分支未清解码状态。

### #10【L】ED/EL/TBC 把"空参数"当无效而非默认 0
- **位置**：src/terminal.cpp:1857（`n == 0 || p[0] == 0`）、1879-1881（EL）、2100-2103（TBC）；解析器把空参数记为 -1（terminal.cpp:1812）。
- **现象/触发**：`CSI ; J`（ED 空参数 = ED0）、`CSI ; K`、`CSI ; g`：p[0] = -1，与 0 判等失败 → 三个分支全部落空、**完全不动作**。xterm 空参数按默认值（0）处理。CUP/CHA 等已正确兜底（`p[0] > 0` 判法），唯 ED/EL/TBC 用判 0。
- **期望语义**：空参数（-1）等价 0。
- **根因**：三处判定未把 -1 归入默认值。

### #11【L】DA1 报"位 6 选择性擦除"，但 DECSCA 未实现 —— 协议准确性缺口
- **位置**：src/terminal.cpp:2036-2043（DA1 = `CSI ? 62;6;22;52 c` 与注释）、DECSCA（`CSI Ps " p`）无任何处理（terminal.cpp:2116-2138 的 'p' 分支不认 '"' 前缀）。
- **现象/触发**：应用按 DA1 位 6 依赖 DECSCA/DECSED 语义：`CSI 1 " p`（标记保护）→ `CSI ? J`（选择擦除）。cardterm 忽略 DECSCA、DECSED 直接全擦——"受保护"单元被清掉。注释称"无受保护单元所以等价"，但只有实现了 DECSCA 记账，位 6 才成立；否则是"报了做不到的能力"。
- **期望语义**：或实现 DECSCA 保护位（哪怕恒记账），或 DA1 不报 6（改报 `62;22;52`）。
- **根因**：以"无受保护单元"论证位 6，忽略了应用侧会**发**DECSCA 依赖保护语义。影响面小（DECSCA 罕用），按协议准确性列入。

### #12【L】IL/DL 不清延迟环绕挂起态（ED/EL/ECH/ICH/DCH 已按 STD-070 清）
- **位置**：src/terminal.cpp:1968-1987（case 'L'/'M'）与 src/terminal.cpp:1797-1805（外层"不清"清单把 L/M 列入）；对比 1856/1878/1936/1946（J/K/X/@/P 分支内显式 `s_wrap_pending = false`）。
- **现象/触发**：满列挂起（打印到末列）后发 `CSI 2 L`（插行），下一个可打印字符仍按挂起先换行；xterm 对 IL/DL 是否清挂起未见明文，foot/vt.c 取消 wrap 的集合与 ED/EL 同源。**待实机验证**（行为差异仅在"末列挂起+IL/DL+继续打印"窄窗口内可见）。
- **期望语义**：建议与 J/K/X/@/P 同列清挂起（或实机对 xterm 确认后维持现状并在注释注明依据）。
- **根因**：STD-070 清单迁移时 L/M 只进了"不清"侧。

### #13【L】KKP：DECCKM 开启时 kkp 路径永不发 SS3 形式
- **位置**：src/session.cpp:337-343（final 形态固定 `CSI <fin>`）；legacy 路径正确处理了 app_cursor_keys（src/session.cpp:209-226、1063）。
- **现象/触发**：规格（Legacy functional keys 表注）："cursor key mode（smkx/rmkx）下的替代形式**仅在无修饰时**使用"——即 DECCKM 开 + 无修饰时 Up 应为 `ESC O A`。KKP 任一 flag 启用后（哪怕只有 flag 2），无修饰方向键恒发 `CSI A`。
- **期望语义**：kkp_seq 的 final 形态在 `mods==1 && 无事件后缀 && app_cursor` 时用 SS3。**待实机验证**（规格该注记位于 legacy 表，适用面需对照 kitty 实测）。

### #14【L】KKP flag 16（附带文本）对 Ctrl/Alt 组合仍附 text 字段
- **位置**：src/session.cpp:308-332（want_text / text 字段拼装，tcp 取 lo/up）。
- **现象/触发**：规格：text = "键产生的文本"，且"associated text must not contain control codes"；Ctrl+A 产生的是 0x01（控制码）→ text 字段应**省略**。实际发 `CSI 97;5;97u`（text=97）。严格解析端会把 'a' 当作 Ctrl+A 的"文本"处理。**待实机验证**（对照 kitty 实际行为；本仓库 15 项协议实测可能未覆盖该组合）。
- **期望语义**：ctrl 修饰（或 alt 无文本产出）时省略 text 子段。

### #15【L】后台会话贴回历史的尾部截断可能切碎 UTF-8 首字符
- **位置**：src/bgtask.cpp:158-172（tail_text：`s.substr(s.size() - cap)` 按字节截断）。
- **现象/触发**：剥离输出超过 buffer_kb 且截断点落在多字节字符中间：贴回（attach_parked → term::write，src/session.cpp:1352）首字节被判非法 → 显示 1 个 U+FFFD 豆腐块。
- **期望语义**：截断后跳过开头的续字节（0x80-0xBF）再定界。影响仅 1 个字符，视觉瑕疵级。
- **根因**：按字节截断未做码点边界对齐。

## 3. 缺漏清单（已实现协议之外、终端本应支持而缺失的语义）

| 项 | 位置 | 对真实 TUI 的影响 |
|---|---|---|
| **DECOM（`CSI ? 6 h/l` 原点模式）** | src/terminal.cpp:2141-2181（'h'/'l' 不认 6）；CUP/VPA/CUU/CUD 未按滚动域相对 | 中：DECSTBM 已实现而 DECOM 缺失的组合最伤——用"域内相对定位"的 ncurses/dialog/老式全屏程序（含部分终端测试套件）在设域后定位错位。CUP 恒回屏幕 (1,1) 而非域首（现 terminal.cpp:1996 固定回屏首，DECOM 下应回域首） |
| **DECALN（`ESC # 8` 屏幕对齐）** | src/terminal.cpp:3927-3928（'#' 进 EscMid 吞掉 '8'） | 低：仅屏幕校准/坏点测试用；发了无反应 |
| **SS2/SS3 单移（`ESC N`/`ESC O`）** | src/terminal.cpp:3929（默认丢弃） | 低：DEC 补充字符集（行式打印/日文遗留应用）下一字符显示错误 |
| **DECSCA（`CSI Ps " p` 受保护单元）** | 'p' 分支不识别 '"' 前缀 | 低（但与问题 #11 联动：不实现就该撤 DA1 位 6） |
| **XTWINOPS 窗口操作（`CSI t`）** | csi_exec 无 't' 分支 | 低：图标/标题/尺寸查询无应答；DA1 未报 18 属诚实申报，不算协议谎言 |
| **DECRQM 集合**：模式 6/12 等恒答"未识别" | src/terminal.cpp:2126-2133 | 低：与实现一致（诚实）；但 2004/2026 答"已识别-复位"而模式不可置（见问题 #5），建议一并收敛为 0 或补实现 |

（已按要求不列：kitty KKP、DA1/DA2/DECXCPR/DSR/DECRQM、DECSCUSR、DECSTR/RIS、OSC 4/10/11/12/52/110-112、SGR 16/256/真彩、备用屏、DECSTBM、DECAWM、IRM、ICH/DCH/IL/DL/ECH、CBT/HTS、ED/EL/ED3、宽字符、G0/G1+SO/SI、UTF-8、DECKPAM/DECKPNM 空操作——其实现中的 bug 已列入 §2。）

## 4. 附录：审计过并确认无问题的区域（覆盖面证明）

- CSI 参数解析：空参=-1、32 参数上限、1e6 钳位防溢出（terminal.cpp:1806-1819）——无溢出/越界。
- SGR 38/48 扩展色：分号与 T.416 冒号（含空 colorspace `38:2::r:g:b`）解析逐例核对正确（terminal.cpp:1717-1745）。
- DECSTBM 参数边界：top≥bot 重置全屏、单参/空参/越界钳位（terminal.cpp:1988-1998）。
- DA1/DA2/DECXCPR/DSR 5/6 应答格式逐字节正确（terminal.cpp:1999-2045）；DSR 不回显私有 '?' 的 5。
- OSC 4/10/11/12/52/110-112 分发：4 前缀精确匹配、无分号形式 110-112、rgb: 每段 1-4 hex 扩展、#RRGGBB、OSC52 base64 编解码（terminal.cpp:3332-3543）——核对无误。
- OSC 内 ESC 中止+重放（St::OscEsc，terminal.cpp:3984-3995）与 OSC 溢出丢弃——已修路径确认在位。
- 跨 chunk 断包：s_st/s_csi/s_osc/s_u8_need/s_esc_delim 全部存 State，跨 write() 保留；state_resize 全量迁移（terminal.cpp:3095-3101）。
- 延迟环绕（wrap_pending）在打印/CR/BS/HT/光标移动/ED/EL/ECH/ICH/DCH 间的置位与清除与 xterm pending-wrap 语义一致（除 #12 的 IL/DL）；`full_line_newline` 两档语义（terminal.cpp:3555-3573）自洽。
- 备用屏 ?1049 存/还（内容+光标+列宽截断处理）、?47/?1047 等价化（terminal.cpp:2150-2180）。
- ED0/ED1/ED2 分段清（工作区已修版）、ED2 不动光标、ED3 清回滚+视图复位（terminal.cpp:1854-1875）。
- clear_region / ECH 的宽字对边界拆对（break_wide 两端）正确（terminal.cpp:988-1001、1934-1943）。
- 环形缓冲 head 寻址（buf_row/grid_head）与满屏滚动零搬移、历史归档 RLE（hist_push_live/chan_build）、hist 上限裁剪+视图锚点平移（terminal.cpp:511-613、1641-1667）。
- rewrap（state_resize）：逻辑行合并/尾空白裁剪（光标下限保护）/光标 (逻辑行,宽度偏移) 重定位/视图锚迁移/A2-A3 OOM 回滚——历史修复确认在位（terminal.cpp:2926-3279）。
- 光标唯一性记账（cursor_paint / cursor_dirty_for_repaint / present_core 擦旧画新）与闪烁复位（terminal.cpp:943-1228）。
- quiet 静默解析一致性：maybe_present/present/OSC/ED3 均有 `!s_quiet` 守卫，后台窗口不抢屏（session.cpp:1081-1117 + terminal.cpp 各 present 点）。
- 应答路由：write_reply 按窗口 master 定位、出站有界队列整条入队不切碎转义序列（session.cpp:101-201）。
- kkp_seq 主体：flags 1/2/4/8/16 的 u/final/~ 三形态、mods=raw+1、事件后缀 :2/:3、文本键在 flag 2 下不发 release（符合规格"文本键无 release，除非 flag 8"）、Enter/Tab/Bksp 无 release（符合规格注记）（session.cpp:260-344）。
- 零宽/组合字符丢弃表与 EAW 宽度判定（cp_width，terminal.cpp:3746-3784）；宽字符列尾退化（put_glyph/put_tofu 的末列处理）。
- spawn/exec-fd 探测、TIOCSWINSZ/SIGWINCH（含附着 ±1 行过渡）、键盘按键流经 feed_key 保序（session.cpp:363-488、1149-1159、1353-1382）。

## 5. Top 5 最值得先修（排序）

1. **#1 解析器自恢复**（ESC/CAN 中止 CSI/DCS/PM/APC）——与已修 OSC 吞流同族，DCS 吞屏影响最大、修复可直接套用 OscEsc 的重放模式。
2. **#2 DCH/ICH 宽字对拆对吞字符**——显示数据丢失；修法现成（照 ECH 先 break_wide）。
3. **#3 line_down 滚动域判定 `>=`→`==`**——DECSTBM 场景画面整体错位，一行改动。
4. **#6 legacy Ctrl/Alt 组合编码**——外接键盘 + TUI 的日常快捷键（Ctrl+Shift、Ctrl+Alt、Ctrl+数字）失灵，用户可感。
5. **#4 RIS/备用屏切换复位回滚视图**——"翻页假死/光标消失"，照 ED3 的三行修复补齐两个入口。

（#5 bracketed paste 的取舍——补实现或撤宣称——建议随文档口径一并决策。）
