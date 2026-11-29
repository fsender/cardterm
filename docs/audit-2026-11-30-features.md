# cardterm 终端功能 / 协议路线审计（2026-11-30，只读调研）

> 调研性质：**只读**。本报告仅基于仓库内代码与文档做现状核实与取舍评估，未修改任何源码。
> 现状基线：cardterm 1.3.2（CHANGELOG 2026-11-28），`src/terminal.cpp` / `src/session.cpp` /
> `src/keyboard.cpp` / `src/ui.*`。外部资料仅作参考，附录注明出处与核实状态。
> **鼠标相关一律排除**（本机无指针设备，任何 mouse protocol 不在讨论范围）。

---

## 1. 概览

### 1.1 现状核实（与任务简报的 4 处出入，以代码为准）

| # | 简报说法 | 代码事实 | 依据 |
|---|---|---|---|
| 1 | CHT / REP / TBC 属"零散待做语义" | **均已实现**：CHT(`CSI I`)、REP(`CSI b`)、TBC(`CSI g`)，另有 CNL/CPL(`E`/`F`)、SU/SD | `terminal.cpp:2064,2085,2100,2104,2110,2071,2078` |
| 2 | bracketed paste(?2004) 已实现 | **仅 DECRQM 应答，模式位未跟踪**：`?2004 h/l` 落空（模式分支只认 25/7/1/1049/1047/47 + ANSI 4），DECRQM 对 2004 恒答"reset"；且**粘贴链路整体不存在**（剪贴板只有 OSC 52 写/读，无注入 PTY 的粘贴键） | `terminal.cpp:2131-2132,2139-2186`；`keyboard.h:28`（Cmd 枚举无 Paste） |
| 3 | reflow/resize 体验待评估 | **rewrap 已实现**（0.7.6 起）：`state_resize` 把主屏历史+活动行并流重折行，alt 屏分流迁移，OOM 回滚、视口锚点平移均修过 | CHANGELOG 0.7.6 修订2 C1/A1-A3 |
| 4 | DECRQM 待补"未知答 0" | **已答 0**：`state` 初值 0，未识别模式回 `CSI ?Ps;0$y`；缺的只是 `?12` 等个别模式与 2004/2026 的如实状态 | `terminal.cpp:2125-2136` |

另有两条对取舍重要的现状：

- **CSI 私有前缀守卫已生效**（`terminal.cpp:1821-1835`）：`CSI >4;1m`（modifyOtherKeys）被安全忽略，
  私有形态不再被误当 ANSI 语义执行——这正是下文"modifyOtherKeys 是否值得真正实现"的起点。
- **DA1 诚实申报**（`\e[?62;6;22;52c`）且**刻意不报 4(Sixel)/18(窗口操作)**（`terminal.cpp:2032-2044`），
  任何图像协议 / XTWINOPS 若做，需同步改 DA1 申报，保持"报了就真做"的一贯口径。

### 1.2 三条硬约束下的取舍总原则

| 约束 | 对功能路线的含义 |
|---|---|
| **320×170 小屏**（80×24 / 53×17 / 40×12 三档） | 每行 12–24 行可见，**翻页/检索/跳转类能力的价值被放大**（开发者要从几百行输出里找东西），而"横排展示"类能力（图像、标题栏、状态栏）价值被压缩——一行 17 行屏高里挤不下标题栏，图像也不过一屏 |
| **纯键盘、46 键矩阵（Fn/Sym/Shift 一层）** | 一切交互必须键盘可达；鼠标/触摸类（已排除）之外，**hover 提示、点击链接这类"指针语义"的协议也连带失去意义**（OSC 8）；Fn 层键位是稀缺资源，新功能尽量复用翻页/滚动既有键位或挂在 Fn 层空位上 |
| **稳态内存约 6MB 硬约束**（12 窗口可控） | 像素级缓冲（图像协议）、按格重排（rewrap）以外的全量拷贝都要警惕；**行级位图/位标志**（提示符标记、URI 区间）是廉价的，**帧缓冲/像素缓存**是昂贵的。每窗 32 行满额 Grid 已有 ~18KB/窗 的已知浪费（0.7.6 未修清单），新增状态应走"位标志 + 惰性分配"路线 |

---

## 2. 逐项评估

字段：【价值 1-5】【成本 1-5（1=极小）】【适配性】= 对 320×170 / 纯键盘 / 6MB 的适配判断；
【建议】做 / 排队做 / 观察 / 不做。

### 2.1 协议与应答类

| 项目 | 价值 | 成本 | 适配性 | 建议 | 理由（受益程序） |
|---|---|---|---|---|---|
| **CSI ?2026h/l 同步输出**（Synchronized Updates） | 3 | 2 | 高：SPI 直刷慢，抑制半帧闪烁正中小屏痛点；实现只是"挂起 present()"一个标志 | **做** | vim 整屏重绘、tmux 刷新、htop 高频刷新会包裹 ?2026；现有 16ms 合帧（`kPresentMs`）只防抖不防中间态。注意 DECRQM 对 2026 的应答要改成真实状态 |
| **查询应答补全**：XTVERSION（`CSI > q` 现被静默忽略）应答 `DCS >\| cardterm/1.3.2 ST`；DECRQM 补 `?12`（光标闪烁）；2004/2026 应答如实化 | 2 | 1 | 高：纯应答字节，零内存 | **做** | XTVERSION 被部分脚本/工具（WezTerm 生态、`tput` 类探测脚本）用来识别终端；`TERM_PROGRAM=cardterm` 已设（session.cpp），XTVERSION 补齐探测闭环。DA1 不报 18/4 的诚实口径不受影响 |
| **OSC 133 提示符标记**（A/B/C/D）+ 提示符间跳转 | 4 | 3 | 高：17 行屏上"上一个提示符在哪"是刚需；行级位标志 1bit/行×历史行，~1KB 以内 | **排队做** | fish ≥3.1 默认发、bash/zsh 装 shell-integration 后发（iTerm2 协议，foot/WezTerm/Consume）。用途：Fn+PgUp 改为"跳上一个提示符"，翻阅构建日志/ssh 输出效率倍增；无 shell 集成时回退现逐页翻。**先做解析+落标，跳转键与搜索共用滚动视图（见 2.3）** |
| **OSC 0/2 窗口标题**（现忽略） | 3 | 2 | 中：无标题栏可显示，但多窗口识别是真实痛点（现在只有 toast "PTY NN"） | **排队做**（与 OSC 7 捆绑） | bash PROMPT_COMMAND / fish / zsh / ssh 远端 / vim 都会设标题。落点：切窗 toast 显示 "PTY 03 — vim foo.cpp"、启动器窗口列表显示标题。只存字符串（每窗 ~64B 截断），无渲染改动 |
| **OSC 7 cwd 通告** | 2 | 2 | 中：同上，字符串级 | **排队做**（与 OSC 0/2 捆绑） | bash/fish/zsh shell integration 发。用途：切窗 toast 带目录、后台会话接回时提示目录、将来"在当前目录新开窗"。与 `config cwd` 语义互补 |
| **OSC 8 超链接** | 2 | 3 | **低：无鼠标无法点击**；键盘"选中链接-打开"需要外部浏览器，本机场景弱 | **不做** | eza/bat/fish 会发，但激活语义全靠指针（已排除）；解析+区间存储+下划线渲染的收益只剩"复制 URL"，该收益可由 2.3 的搜索/复制覆盖。若未来加"键盘跳链接"再重估 |
| **DECRQSS**（`DCS $ q Pt ST`） | 2 | 2 | 中：应答字节小，但要给 DCS 状态机加"拦截 $q 而非整段吞掉" | **不做** | 真实程序几乎不查（xterm ctlseqs 有、foot/WezTerm 实现了但生态用量极低）；vim/tmux/ncurses 均不发。DCS 整段吞掉（0.7.6 已知限制）暂不破例 |
| **XTWINOPS（CSI t）查询子集**（8=尺寸、18=文本区、14/16=像素/单元格） | 2 | 2 | 中：应答即可；但像素查询主要喂图像协议，图像不做则意义减半 | **观察** | vim 偶发 `CSI 18t` 探尺寸（ioctl 失败兜底），chafa/lsix 用像素查询选图（图像不做 → 无用）。DA1 已不报 18，保持现状自洽；若实测某个常用程序因缺它退化，再只做查询子集 |
| **DECOM 原点模式（?6）** | 1 | 2 | 低：与 DECSTBM 组合的边界语义易藏 bug | **不做** | ncurses/vim/htop 均不用；只有 DEC 时代遗留程序（dialog 旧路径）用。做了无人受益，出错伤 TUI |
| **DECALN（ESC # 8）** | 1 | 1 | 高：纯测试序列 | **不做** | 无任何真实程序发（VT 自检用）；当前被 `EscMid` 吞掉是安全行为。自测需求可由注入工具拼测试屏解决，不占代码面 |
| **CHT / REP / TBC / CNL / CPL** | — | 0 | — | **已实现，无需动作** | 见 §1.1 #1；vim/less/htop 的制表与重复输出已受益。仅提醒：REP 对宽字/豆腐的重放语义已按 `s_last_print` 处理，属现有正确行为 |
| **modifyOtherKeys（CSI >4;1m）** | 2 | 3 | 低：46 键布局 + KKP 已覆盖歧义键 | **不做** | xterm 私有方案，被 kitty 键盘协议取代（同一目的：区分 Ctrl+I/Tab 等）。fish 发它只是探测/兼容（本仓库注释实证）；vim/tmux 优先 KKP。实现它=第二套键编码分支+维护负担，收益与 KKP 重叠。维持"安全忽略"（私有前缀守卫）即可 |
| **kitty 键盘协议剩余细节**（flag 1/2/4/8/16 的边界键：功能键备用键码、Enter/Tab 关联文本字段、:2/:3 事件在 ~ 形态的补齐等） | 2 | 2 | 高：键盘是唯一输入 | **观察**（有实测痛点再做） | 5 个 flag 的主干已全部覆盖（`session.cpp kkp_seq`，含压栈/查询 CSI ?u）；0.7.6 修订3 已修 3 处规格偏差。剩余是边界键的字段完整性，受益方只有最严格的解析器（kitty 系）。建议用 kitty 官方 `kitten show-key -m kitty` 做一次黑盒比对后按差异定夺 |
| **八位 C1 控制**（0x9B=CSI 等） | 1 | 2 | 低：与 UTF-8 热路径冲突 | **不做** | UTF-8 模式下 C1 字节是非法序列（现在正确地变 U+FFFD）；支持它会引入"每个 0x80-0x9F 都可能截断 UTF-8"的歧义。foot 等现代终端同样不支持。真实程序在 UTF-8 locale 下不会发 8 位 C1 |

### 2.2 渲染语义类

| 项目 | 价值 | 成本 | 适配性 | 建议 | 理由（受益程序） |
|---|---|---|---|---|---|
| **SGR 4 下划线、SGR 2 暗淡**（现显式忽略，`terminal.cpp:1707`） | 3 | 1 | 高：下划线=光标渲染同款 `fillRect`（kCellH-2），暗淡=色值×0.5 合成，零内存 | **做** | less/man 的强调、vim 语法高亮（underline/dim 是标准组）、codex/opencode 的 dim 弱化文本、`ls --color` 的 orphan（dim）。当前全按默认渲染会**丢失一层语义**，且 TUI 以为已生效 |
| **SGR 9 删除线 / 5 闪烁 / 3 斜体** | 2 | 1 | 中：删除线便宜；闪烁与光标闪烁抢节拍；点阵字体无真斜体（伪斜体=错位切片，小字号下发虚） | **观察** | 删除线可顺手并入上一项；闪烁价值低（TUI 少用、小屏刺眼）；斜体建议保持"忽略不报错"，与 DA1 不申报的口径一致 |
| **DECSC/DECRC 保存态补全**（现存光标+SGR+wrap，未存 G0/G1/SO、IRM、DECAWM） | 2 | 1 | 高：状态位补齐 | **观察**（顺手可做） | xterm 语义下 DECSC 连字符集/模式一起存；vim 的 `t_ti/t_te` 路径可能依赖。缺项只在"程序保存→改模式→恢复"序列里露馅，实测没踩到就先不动 |

### 2.3 应用功能类（协议之外）

| 项目 | 价值 | 成本 | 适配性 | 建议 | 理由（受益程序/场景） |
|---|---|---|---|---|---|
| **剪贴板粘贴 UX**：Fn+V（或 Fn 层空位）把 OSC 52 剪贴板注入 PTY，**?2004 状态跟踪 + 粘贴时包裹 `ESC[200~…ESC[201~`** | 5 | 2 | 高：剪贴板已落盘（`~/.config/cardterm/clipboard`）却只能被程序写、用户永远取不回——半个功能。粘贴是纯键盘流的自然延伸 | **做** | 全部场景受益：ssh 里粘密码/命令、AI CLI 里粘长 prompt、vim 里粘代码。**同时补 ?2004 模式位**（当前模式分支不认它、DECRQM 恒答 reset，见 §1.1 #2）——否则 vim/emacs 收粘贴无法区分粘贴与键入。大粘贴需限速/分片，防 PTY 缓冲淹没 |
| **终端内搜索**（滚动回看全文搜索 + 命中跳转/高亮） | 4 | 3 | 高：17 行屏上"找某行"只能靠翻页数到瞎；纯键盘天然（搜索框复用启动器/IME 输入行样式） | **排队做** | 构建日志、ssh 报错、`git log`、AI CLI 长输出都受益。数据面已有历史行数组（`s_hist`），搜索是线性扫+命中行反显，内存近零；难点在 UI（搜索态的视图锚点与 follow_output 互斥），建议与提示符跳转、选中复制共用一套"滚动视图控制层" |
| **键盘选中复制**（copy-mode 式：光标进回看 → 锚点 → 扩展 → 复制进 OSC 52 剪贴板） | 4 | 3 | 高：无鼠标下这是**唯一**的屏内容导出通道；与粘贴项合成完整剪贴板闭环 | **排队做** | 复制报错信息到 AI CLI、复制命令到别处跑。渲染上只需"选区反显"（复用 SGR 反显合成）；语义参考 tmux copy-mode（见 docs/tmux-backend-prep.md 的键位约定）。与搜索共用视图控制层，成本可摊薄 |
| **tmux 后端会话恢复**（`tmux -L cardterm` 命名会话方案） | 4 | 3 | 中：tmux server 常驻内存（docs 实测每会话 ~0.1–0.4MB，可配 history-limit），与 6MB 约束**冲突需预算**；换来"cardterm 退出后会话真存活" | **排队做**（方案已备） | `docs/tmux-backend-prep.md` 已把命名/剥离/恢复逐条实测过（`cardterm_PTY_NN`、`new -A`、无 tty 约束）。收益：比现有 bgtask 纯文本贴回更强的恢复（TUI 画面原样回来）、tmux copy-mode 白嫖复制/搜索。风险：双层终端键位冲突（前缀键待定）、每会话内存增量。**建议先在设备实测 tmux 内存预算再排期** |
| **reflow/resize 体验**（字号切换三档网格互换） | — | 0 | — | **已实现，观察残余** | `state_resize` 重折行 + alt 分流 + 视口锚点平移均已修（0.7.6 修订2）。残余观察项：满历史窄化裁剪的 rewrap 语义（每项 1-2 行改动级），以及 `full_line_newline` 与 rewrap 空行并回的交互（CHANGELOG 未发布段已记录语义） |
| **tmux/screen 兼容性**（cardterm 内跑 tmux/screen） | 2 | 1 | 中 | **观察** | 现状：DCS 整段吞掉 = tmux passthrough（OSC 52 转发）不生效但不致乱；`TERM=xterm-256color` 下 tmux 默认可用。待实测清单：前缀键与 Fn 层冲突、`ESC` 延迟（长按 2s 退出 vs tmux 转义）、status off 下 17 行利用。只有实测出问题才动 |

---

## 3. 三条路线

### 3.1 立刻做（低成本高价值，单数人日级）

1. **剪贴板粘贴闭环：Fn+V 粘贴 + ?2004 状态跟踪与 200~/201~ 包裹**——把 OSC 52 的"半个剪贴板"补成完整功能；?2004 模式位是粘贴正确性的前提（现状未跟踪，见 §1.1 #2）。
2. **SGR 渲染语义补全：4 下划线 + 2 暗淡**（顺手带 9 删除线）——一行丢语义变两行保留，vim/less/AI CLI 全受益。
3. **CSI ?2026h/l 同步输出**——挂起 present 的一个标志位 + DECRQM 状态如实化；直接改善 TUI 整屏重绘闪烁。
4. **查询应答补全**：XTVERSION（`CSI > q` → `DCS >| cardterm/ver ST`）、DECRQM `?12`、2004/2026 应答与真实状态一致。

### 3.2 排队做（中成本，价值明确，建议按此顺序）

1. **OSC 133 提示符标记 + 提示符间跳转**（行级位标志 + Fn+PgUp 语义增强）。
2. **键盘选中复制**（copy-mode 式）与 **终端内搜索**——共用"滚动视图控制层"一起设计；完成后剪贴板 UX 全闭环（写屏→复制→粘贴）。
3. **OSC 0/2 标题 + OSC 7 cwd 窗口语义包**——切窗 toast / 启动器列表显示 "PTY NN — 标题/目录"，只加字符串存储。
4. **tmux 后端会话恢复**（`docs/tmux-backend-prep.md` 方案）——先做设备内存预算实测（每会话 history-limit 500 约 0.1MB×12 窗），再排期。

### 3.3 明确不做（及原因）

| 项目 | 为什么不做 |
|---|---|
| **图像协议三件套**（Sixel / kitty graphics / iTerm2 inline images） | 320×170 一张图就占满一屏（109KB RGB565/帧级像素缓存起步，kitty graphics 还要按图 id 管理生命周期），与 6MB 硬约束直接冲突；无鼠标无法交互；真实受益场景（fastfetch logo、`timg` 预览）在 40×12 网格上观感远不如文本。**维持 DA1 不报 4 的口径**。若将来只做一件事，iTerm2 单图（复用现有 PNG/JPG 背景解码）成本最低，也只到"观察"级 |
| **八位 C1 控制** | 与 UTF-8 热路径互斥；UTF-8 locale 下真实程序不发；现代终端（foot）同样不支持 |
| **modifyOtherKeys 真正实现** | 目的（歧义键区分）已被 kitty 键盘协议全覆盖且更现代；做它等于维护两套键编码。维持私有前缀守卫"安全忽略"，并以 KKP 为唯一增强键通道 |
| **DECOM 原点模式** | 无真实受益程序（ncurses/vim 不用），边界语义易伤 TUI |
| **DECALN（ESC # 8）** | 仅 VT 自检用途，当前安全吞掉即可 |
| **OSC 8 超链接** | 激活语义依赖指针（排除）；纯键盘下收益仅剩"复制 URL"，被搜索/复制项覆盖 |
| **DECRQSS** | 生态用量趋零，且需打破"DCS 整段吞掉"的现状；查询方（若有）拿不到应答也只是回退猜测，不致损坏 |

**观察（暂缓，不排期，留触发条件）**：XTWINOPS 查询子集（触发条件：实测常用程序缺它退化）、KKP 边界键细节（触发条件：kitten show-key 比对出差异）、SGR 3/5、DECSC 保存态补全、tmux/screen 内跑兼容性。

---

## 4. 附录：资料来源

### 4.1 仓库内（现状判断的第一依据，均为本次直接阅读）

| 来源 | 用于核实 |
|---|---|
| `src/terminal.cpp`（`csi_exec` / `sgr` / `osc_dispatch` / `esc_char` / `write` 状态机 / `term_decstr`） | CSI/OSC/ESC 全部实现面；私有前缀守卫；DECRQM 应答集；DA1 申报；OSC 0/2 忽略 |
| `src/session.cpp`（`kkp_seq` / `spawn` 环境变量） | kitty 键盘协议 flag 1/2/4/8/16 编码现状；TERM/COLORTERM/TERM_PROGRAM |
| `src/keyboard.h:28`（Cmd 枚举） | 确认无粘贴/复制/搜索命令 |
| `README.zh-CN.md`、`CHANGELOG.md`（0.7.x–1.3.2） | 特性清单、rewrap（0.7.6 修订2）、KKP 偏差修正（0.7.6 修订3）、`full_line_newline`（未发布段） |
| `docs/scrollback-reflow-analysis.md`、`docs/column-resize-survey.md` | foot/fbterm/xterm/VTE/alacritty/kitty 的 scrollback 与 resize/rewrap 先例（行级存储、字节预算仅 kitty pagerhist 一家） |
| `docs/tmux-backend-prep.md` | tmux 后端命名/剥离/恢复方案与实测语义；内存预算（history-limit 500 ≈ 0.1MB/会话） |

### 4.2 外部（标准文档，按名引用；**未在本次调研中逐条联网核实**，如有出入以实现方文档为准）

| 来源 | 引用点 |
|---|---|
| xterm control sequences（`ctlseqs.txt`，invisible-island.net/ctlseqs/） | DECRQM/DECRQSS、XTWINOPS、modifyOtherKeys（CSI >4;…m）、DECALN、DECSC 保存集、OSC 0/2/7/8/133 惯例 |
| kitty keyboard protocol（sw.kovidgoyal.net/kitty/keyboard-protocol/） | flag 1/2/4/8/16 语义、CSI u 形态与字段顺序、压栈/查询（本仓库 `kkp_seq` 注释亦引此规格） |
| foot 文档与源码（codeberg.org/dnkl/foot） | KKP 实现语义、DECRQM 诚实应答风格、OSC 支持面（仓库 `docs/scrollback-reflow-analysis.md` 已做源码级分析） |
| WezTerm docs（wezfurlong.org/wezterm/） | OSC 133/OSC 7 消费方、XTVERSION、Synchronized Updates 生态 |
| iTerm2 escape codes / shell integration（iterm2.com/documentation-escape-codes.html） | OSC 133 A/B/C/D 定义与 shell 侧发射方（fish/bash/zsh integration） |
| Synchronized Updates（contour-terminal 家的 ?2026 提案，WezTerm/foot/kitty 已收） | ?2026 语义 |
| tmux wiki / man tmux（tmux 3.4/3.5） | 前缀键、copy-mode、passthrough（本仓库 `tmux-backend-prep.md` 已实测关键语义） |

> 注：外部引用均为终端生态公认规格/文档；本报告的**现状**结论全部以 §4.1 仓库内代码为依据，
> 外部资料只用于"哪些真实程序会发/消费该序列"的生态判断。

---

*本报告为只读调研产物，不包含任何源码改动。*
