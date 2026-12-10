// ime_script.h — 候选简繁显示层（小模块：两用字处理 + 纯度保证）
//
// 职责：对 rime 候选/上屏文本逐字规范化，保证 simplified 只出简体字、
// traditional 只出繁体字。不读不改任何词表；纯运行时显示层。
//
// 口径（用户验收，2026-11-29）：
//   · 两用字（于 於 后 里 台 干 薹…——某些语境该转、另一些语境不转、
//     读音不变）属于两字表（GB2312 ∩ Big5）→ 候选原样保留，绝不转换。
//   · 读音门控字（少数，静态表）：两种读音对应不同字形，按输入拼音逐字
//     裁决——乾：含 qian 保留（乾坤/张乾），否则转 干（乾杯/乾燥/gan）；
//     著：含 zhu 保留（著作），zhe/zhuo 转 着（衣著）。转换读音优先：
//     gan 列表绝不出现 乾。门控仅简体侧；繁体侧 乾 两读音同形。
//   · 其余出表字（們 門 時…）→ 整词 OpenCC 转换（词组表语义保护：
//     皇后→皇后、天台→天台、于右任→于右任；頭髮→头发、我們→我们）。
//   · 转换后仍出表（椚 発 髪…）→ 隐藏。
//   · 候选唯一性：最终候选表逐条去重（同文本只留首见，如 张/張→张 只出
//     一个），keep_idx 保留原始序供选词映射。
//
// 显示与上屏走同一函数（含读音参数），所见即所得。与 rime 的
// simplification 开关无关（会话中强制关闭）。config [ime]
// simplified_traditional 是唯一权威。
//
// 依赖：libopencc（librime 硬依赖）dlopen 可选，缺失只藏不转；glibc
// iconv 做字表成员性。缺任一依赖不阻断输入。
#pragma once

#include <string>
#include <vector>

namespace ime {

// 简繁模式（config [ime] simplified_traditional）
enum class Script { All, Simplified, Traditional };

// 单条规范化：false = 该候选应隐藏；true = *out 为应显示/上屏文本。
// py = 本次输入拼音（读音门控用；空 = 未定 → 门控按保留，不误杀）。
bool script_norm(Script mode, const std::string& py,
                 const std::string& raw, std::string* out);

// 批量：转换 + 去重（首见优先）。keep_idx[i] = out[i] 对应的原始候选绝对序
// （select_candidate 用）。
void script_filter(Script mode, const std::string& py,
                   const std::vector<std::string>& in,
                   std::vector<int>* keep_idx, std::vector<std::string>* out);

// 纯度（自检/测试）：每个汉字属于目标字表（非汉字恒通过）。
bool script_pure(Script mode, const std::string& s);

// 预热：强制完成 OpenCC dlopen/双向字典加载与 iconv 字表初始化（含一次真实
// 转换走通全路径）。切换到中文的瞬间调用，把显示层的懒加载挪出首次按键
// （实测 OpenCC 字典加载 ~490ms，落进首键就是数百毫秒卡顿）。
void script_warm();

}  // namespace ime
