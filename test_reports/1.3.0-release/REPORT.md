# cardterm 1.3.0 正式版验收测试报告

- 日期：2026-11-28
- 对象：cardterm 1.3.0（rc301→rc307→正式版，release deb `cardterm_1.3.0-1_arm64.deb`）
- 真机：CardputerZero（CM0/512MB，Debian 13，320×170），注入测试装置（keyinjectd，test-kbd 语义）
- 结论：**全部通过，无阻塞缺陷，可以发布**

## 一、六项需求 + 两项追加修复

| 项 | 版本 | 测试方法 | 结果 |
|---|---|---|---|
| IME 用户数据 XDG（pinyin_data） | rc301 | 旧 rime/ 迁移、打字落库、删 custom.yaml 重播种 | PASS |
| popup_* 三弹窗配色 | rc302 | bright1/ff00ff 实拍（候选框/toast/退出提示三处） | PASS |
| 退出提示透明实时重渲染 | rc303 | fb 录 24 帧，3s vs 1s 帧像素差仅 25px（数字格） | PASS |
| i 符号框 70 项默认表 | rc304 | 分页实拍逐项核对；三字表 70/70 覆盖（宿主校验 0 缺失） | PASS |
| launch=默认 shell / 家目录不写死 | rc305 | 生成配置 launch=/bin/bash；pwd=/home/me；env -u HOME 回退正确 | PASS |
| 1.3.0 正式版 + deb 双二进制 | — | banner "cardterm v1.3.0"；bgtask daemon/relay/socket/空闲自退冒烟 | PASS |
| 候选框/toast 全墨绘制（rc306） | rc306 | ≈≋≃（12px 墨/单格宽）全墨实拍，重叠语义同终端 | PASS |
| 删全半角符号功能（rc307） | rc307 | enable_zh_cn_symbols/标点映射已删；`~` 17 候选选择框保留 | PASS |

## 二、金标输入（release 二进制终验）

1. `echo 你好hello`（EN→CN→EN 全链路）→ 输出 `你好hello` ✓
2. `nan` + Tab → 补全 `nano` ✓

## 三、帮助页/开屏（历史需求 7，三态实测）

| 项 | OK 态 | 未启用态 | 缺库态 |
|---|---|---|---|
| 7-1 标题后空行 | ✓ | — | — |
| 7-2 apt 命令青色 | ✓ | ✓ | ✓ |
| 7-3 依赖状态行 | 绿"中文输入功能: 全部已安装, 可用" ✓ | 红"输入框架依赖库状态: 功能未启用, 请编辑 config.ini" ✓ | 亮黄"输入框架依赖库状态: 缺少部分库, 暂不可用" ✓（mv default.yaml 模拟后已还原） |
| 7-4 Fn+H 隐藏 im 提示 | 显示 ✓ | 隐藏 ✓ | — |
| 7-5 splash `53x17 - Pinyin: <状态>` | OK ✓ | unavailable ✓ | no library ✓ |

## 四、rime `~` 输出记录（保留特性）

17 候选/2 页：`~`(007E) `～`(FF5E) `˜`(02DC) `˷`(02F7) `ⸯ`(2E2F) `≈`(2248) `≋`(224B) `≃`(2243) `≅`(2245) `≇`(2247) `∽`(223D) `⋍`(22CD) `≌`(224C) `﹏`(FE4F) `﹋`(FE4B) `﹌`(FE4C) `︴`(FE34)。字库缺 U+02F7/U+2E2F（显示为 □，已知限制）；其余墨迹完整、候选框全墨绘制。

## 五、内存（rc206/216 + 本会话实测）

- 常驻：空闲 5.0–6.4MB（+子进程 1.6MB）；中文态 +13–21MB（rime 常驻不回落）
- 峰值（A17 极限压力）：IME 开 24.2MB / 关 7.9MB，系统 avail 最低 83MB，无 OOM 无崩溃
- bgtask 链路：daemon≈2MB（PSS 956KB）/relay≈1.6MB（PSS 430KB）

## 六、已知限制（非阻塞）

1. rime `~` 候选 U+02F7/U+2E2F 不在字库（□），可后续经 BDF 字体管线补录
2. 既有 config.ini 内嵌旧 splash 文本，删配置重生方见新 `53x17 - Pinyin: OK` 行
3. 测试装置风险备忘：注入守护 root 残留/FIFO 退化/杀守护=拔键盘三条（见 workspace 记忆）

## 七、本轮变更提交

- rc301…rc307 各修复提交（匿名，见 git log）
- `87f7932` 1.3.0 正式版定稿
- `5c32716` 历史需求 7（im 帮助页/splash 状态行）
- `89338fd` cardterm_pinyin → main 合并（fsender，GPG 签名）
- 商店文案更新（app-builder.json，KimiRC 格式：默认英文 + locales.zh-CN）
