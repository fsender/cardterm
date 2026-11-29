## cardterm 1.3.0

### 新增 / 变更

- **输入法用户数据 XDG 规范化**：词频/自造词（luna_pinyin.userdb，librime
  LevelDB 自动落库）与部署产物统一存
  `~/.local/share/cardterm/pinyin_data/`；旧目录
  `~/.local/share/cardterm/rime/` 首次启动整目录自动迁移，数据不丢。
- **三弹窗共用配色方案** `[colors]`：`popup_bg_color` / `popup_border_color` /
  `popup_text_color`（toast、拼音候选框、退出全屏提示共用）。取值 = 16 色
  调色板槽位名（regular0-7 / bright0-7，跟随动态调色板）或 RRGGBB 十六进制；
  留空 = 默认 bright0 / bright4 / bright7。各框专用键（toast_* / prompt_* /
  ime_*）仍可对单框细化覆盖。
- **退出全屏提示透明恒定**：3s/2s/1s 三档均从干净底实时重渲染，透明度逐档
  一致（原实现逐档混合累积，3s 透 1s 完全不透）。真机帧比对：3s 与 1s 帧
  仅倒计时数字 25px 有差异。
- **i 符号框默认表换 70 项**（用户规格）：，。？！、：；—…“”（）《》「」
  ‘’【】〈〉『』￥℃·①②③④⑤⑥⑦⑧⑨⑩≤≥±≠≈∞√°↑↓←→■□●○◉◎△▷▽◁▲▼◆◇
  ＠＃％＆※～。8x14/6x10/4x7 三张字表 70/70 全覆盖（宿主字表校验 0 缺失）。
- **候选框/toast 字形全墨绘制**：宽墨字形（≈∽①-⑩℃—…√■△ 等 9~13px 墨迹、
  单格宽）不再截断为左 8px，墨迹溢出压到右侧相邻格——与终端行渲染同语义，
  光标/相邻字形重叠为预期行为。字形数据完整，问题在绘制阶段的单元宽裁剪。
- **默认配置更贴用户**：初始 config.ini 的 `launch=` 初值 = 用户默认可交互
  shell（passwd 登录 shell → $SHELL → /bin/sh，不再写死 bash）；家目录解析
  在 HOME 缺失时回退 getpwuid（移除 /home/me 硬编码，任何用户名正确）。
- **中文输入法帮助页（im）**：标题后新增空行；apt 安装命令改青色显示；
  命令下方新增依赖状态行——`中文输入功能: 全部已安装, 可用`（绿）/
  `输入框架依赖库状态: 缺少部分库, 暂不可用`（亮黄）/
  `输入框架依赖库状态: 功能未启用, 请编辑 config.ini`（红），三态实测。
- **Fn+H 帮助**：未启用中文输入时不显示 `Type "im" here` 提示行（im 入口命令
  本身保留）。
- **开屏 splash 状态行**：默认开屏行改为 `  53x17 - Pinyin: OK`（占位符
  <term_size_font_size> 只显示终端 cells 尺寸；新增 <pinyin_status> →
  OK / no library / unavailable，配色 5AC7FF）。
- **中文模式标点全交 rime**：字母/数字/符号一律送 rime 处理完毕上屏（`~`
  弹出 17 候选的符号选择框为保留特性，`～` 为第 2 候选）。

### 移除

- **全半角符号转换功能与配置项** `[ime] enable_zh_cn_symbols`（含 rime 用户
  配置里的 punctuator/half_shape/punctuation_map 25 对与 ascii_punct 开关）：
  标点转换由 rime 引擎自身处理，不再由 cardterm 定制。custom_symbols /
  i 符号框 / 简繁配置不受影响。

### 修复

- **rime 用户配置播种语义**：删除 luna_pinyin.custom.yaml 单文件即恢复默认
  重新播种（原实现须连 .stamp 一起删除，与文件头注释不符）。
