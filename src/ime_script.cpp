// ime_script.cpp — 候选简繁显示层（两用字静态表 + 纯度保证；逐字处理）
//
// 判定（用户口径，2026-11-29 定稿）：
//   1. 读音门控字（静态小表，简体侧；同类情况按字处理）——两读音对应不同
//      字形，按输入拼音逐字裁决（转换读音优先：gan 列表绝无 乾）：
//        乾 —— 输入含/正续写 qian → 保留（乾坤/乾隆/zhangqian→张乾/qian→乾）；
//               否则（gan/乾杯/乾燥/zhanggan→张干）→ 转 干。
//        徵 —— zheng → 征（徵兵）；zhi → 保留（宫商角徵羽）。
//        著 —— zhe/zhuo → 着（衣著）；zhu → 保留（著作）。
//   2. 必转字（静态小表，简体侧）：後→后（GB2312 收录的繁体字形，现代简体
//      不用；用户口径「繁体字全部不显示」）。
//   3. 两用字（于 於 后 里 台 干 云 只 薹…——某些语境该转、另一些语境不转、
//      读音不变）都在目标字表（GB2312/Big5）内 → 原样保留，绝不误转
//      （皇后/天台/于右任/里面 无字义损失；rule 5）。
//   4. 其余出表字（們 門 時…）→ 整词 OpenCC 转换（词组表语义保护：
//      頭髮→头发、我們→我们、後來→后来）。含门控保留字的词逐字转换防误转。
//   5. 转换后仍出表（椚 発 髪…两不靠字）→ 隐藏。
//
// 显示与上屏走同一函数（含读音参数），所见即所得。rime 自身 simplification
// 会话中强制关闭（防 rime 单字级误转毁掉 乾[qian]）：config [ime]
// simplified_traditional 是唯一权威。不读不改任何词表。
//
// 依赖：libopencc（librime 硬依赖）dlopen 可选，缺失只藏不转；glibc iconv
// 做字表成员性（逐码位缓存）。缺任一依赖不阻断输入。
#include "ime_script.h"

#include <dlfcn.h>
#include <iconv.h>
#include <stdint.h>
#include <string.h>

#include <unordered_set>

namespace ime {
namespace {

// ── UTF-8 ─────────────────────────────────────────────────────────
size_t u8_next(const std::string& s, size_t i, uint32_t* cp)
{
  const unsigned char c = (unsigned char)s[i];
  size_t n = (c < 0x80) ? 1 : (c < 0xe0) ? 2 : (c < 0xf0) ? 3 : 4;
  if (i + n > s.size()) n = 1;
  uint32_t v = 0;
  if (n == 1) v = c;
  else if (n == 2) v = ((c & 0x1f) << 6) | ((unsigned char)s[i + 1] & 0x3f);
  else if (n == 3) v = ((c & 0x0f) << 12) | (((unsigned char)s[i + 1] & 0x3f) << 6) |
                      ((unsigned char)s[i + 2] & 0x3f);
  else v = ((c & 7) << 18) | (((unsigned char)s[i + 1] & 0x3f) << 12) |
           (((unsigned char)s[i + 2] & 0x3f) << 6) | ((unsigned char)s[i + 3] & 0x3f);
  *cp = v;
  return n;
}

std::string u8_cp(uint32_t cp)
{
  char b[4];
  size_t n = 0;
  if (cp < 0x80) { b[0] = (char)cp; n = 1; }
  else if (cp < 0x800) {
    b[0] = (char)(0xc0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 0x3f)); n = 2;
  } else if (cp < 0x10000) {
    b[0] = (char)(0xe0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
    b[2] = (char)(0x80 | (cp & 0x3f)); n = 3;
  } else {
    b[0] = (char)(0xf0 | (cp >> 18)); b[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    b[2] = (char)(0x80 | ((cp >> 6) & 0x3f)); b[3] = (char)(0x80 | (cp & 0x3f)); n = 4;
  }
  return std::string(b, n);
}

// 汉字判定（含扩展区）；〇/々/拉丁/标点等非汉字恒视为中性
bool is_han(uint32_t cp)
{
  return (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) ||
         (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x20000 && cp <= 0x2FA1F);
}

// ── 字表成员性（iconv GB2312 / BIG5，逐码位缓存）──────────────────
struct Tbl {
  iconv_t cd = (iconv_t)-1;
  uint8_t st[0x9FFF - 0x3400 + 1] = {};   // 0 未知 / 1 在表 / 2 不在表
  bool has(uint32_t cp)
  {
    uint8_t* slot = nullptr;
    if (cp >= 0x3400 && cp <= 0x9FFF) {
      slot = &st[cp - 0x3400];
      if (*slot != 0) return *slot == 1;
    }
    bool r = false;
    if (cd != (iconv_t)-1) {
      const std::string u = u8_cp(cp);
      char inb[4], outb[8];
      memcpy(inb, u.data(), u.size());
      char* pi = inb; char* po = outb;
      size_t il = u.size(), ol = sizeof outb;
      iconv(cd, nullptr, nullptr, nullptr, nullptr);
      r = iconv(cd, &pi, &il, &po, &ol) != (size_t)-1;
    }
    if (slot != nullptr) *slot = r ? 1 : 2;
    return r;
  }
};

struct Tbls { Tbl gb, b5; bool ready = false; };
Tbls& tbls()
{
  static Tbls t;
  if (!t.ready) {
    t.ready = true;
    t.gb.cd = iconv_open("GB2312", "UTF-8");
    t.b5.cd = iconv_open("BIG5", "UTF-8");
  }
  return t;
}

bool pure_in(Script mode, const std::string& s)
{
  Tbls& t = tbls();
  Tbl& tbl = (mode == Script::Simplified) ? t.gb : t.b5;
  for (size_t i = 0; i < s.size();) {
    uint32_t cp;
    i += u8_next(s, i, &cp);
    if (is_han(cp) && !tbl.has(cp)) return false;
  }
  return true;
}

// ── OpenCC（dlopen；缺失 = 只藏不转）──────────────────────────────
struct Occ {
  void* dl = nullptr;
  void* (*open)(const char*) = nullptr;
  char* (*conv)(void*, const char*, size_t) = nullptr;
  void (*free_)(char*) = nullptr;
  void *t2s = nullptr, *s2t = nullptr;
  bool ready = false;
};
Occ& occ()
{
  static Occ o;
  if (!o.ready) {
    o.ready = true;
    o.dl = dlopen("libopencc.so.1.1", RTLD_NOW | RTLD_LOCAL);
    if (o.dl == nullptr) o.dl = dlopen("libopencc.so.1", RTLD_NOW | RTLD_LOCAL);
    if (o.dl == nullptr) return o;
    o.open = (void* (*)(const char*))dlsym(o.dl, "opencc_open");
    o.conv = (char* (*)(void*, const char*, size_t))dlsym(o.dl, "opencc_convert_utf8");
    o.free_ = (void (*)(char*))dlsym(o.dl, "opencc_convert_utf8_free");
    if (o.open == nullptr || o.conv == nullptr || o.free_ == nullptr) return o;
    o.t2s = o.open("/usr/share/opencc/t2s.json");
    o.s2t = o.open("/usr/share/opencc/s2t.json");
    if (o.t2s == (void*)-1) o.t2s = nullptr;
    if (o.s2t == (void*)-1) o.s2t = nullptr;
  }
  return o;
}

bool occ_conv(bool to_simp, const std::string& in, std::string* out)
{
  Occ& o = occ();
  void* h = to_simp ? o.t2s : o.s2t;
  if (h == nullptr) return false;
  char* r = o.conv(h, in.c_str(), (size_t)-1);
  if (r == nullptr) return false;
  *out = r;
  o.free_(r);
  return true;
}

// ── 静态表（少量两可字；同类情况按字处理）────────────────────────
// 读音门控（仅简体侧；繁体侧乾/著/徵 两读音同形同字）：
//   conv 读音优先判定；keep 读音（或未键完的前缀）→ 保留；其余 → 转换。
struct Gate {
  uint32_t cp;
  const char* conv1;          // 转换读音
  const char* conv2;
  const char* keep;           // 保留读音
  uint32_t to;                // 转换目标
};
const Gate kGates[] = {
  { 0x4E7E /*乾*/, "gan",  nullptr, "qian", 0x5E72 /*干*/ },
  { 0x5FB5 /*徵*/, "zheng", nullptr, "zhi",  0x5F81 /*征*/ },
  { 0x8457 /*著*/, "zhe",  "zhuo",  "zhu",  0x7740 /*着*/ },
};

// 必转字（简体侧）：GB2312 收录的繁体字形，现代简体不单用（用户口径藏/转）。
struct Conv { uint32_t cp; uint32_t to; };
const Conv kMustConv[] = {
  { 0x5F8C /*後*/, 0x540E /*后*/ },
};

// py 尾部是否正续写成 r（键入未完也算命中："q"/"zhangq" ⊂ qian）
bool tail_may_be(const std::string& py, const char* r)
{
  const size_t rl = strlen(r);
  for (size_t k = 1; k <= rl && k <= py.size(); k++) {
    if (strncmp(py.c_str() + py.size() - k, r, k) == 0) return true;
  }
  return false;
}

enum GateAct { G_KEEP, G_CONV };
GateAct gate_act(const Gate& g, const std::string& py)
{
  if (py.empty()) return G_KEEP;   // 读音未定 → 保留，不误杀
  auto has = [&py](const char* s) {
    return s != nullptr && py.find(s) != std::string::npos;
  };
  if (has(g.conv1) || has(g.conv2)) return G_CONV;          // 转换读音优先
  if (has(g.keep) || tail_may_be(py, g.keep)) return G_KEEP; // qian / 未键完
  return G_CONV;   // 严格：只有输入 qian 才出 乾
}

}  // namespace

bool script_pure(Script mode, const std::string& s)
{
  if (mode == Script::All) return true;
  return pure_in(mode, s);
}

bool script_norm(Script mode, const std::string& py,
                 const std::string& raw, std::string* out)
{
  if (mode == Script::All) { *out = raw; return true; }
  const bool simp = (mode == Script::Simplified);

  // ① 逐字：门控裁决 + 必转字 + 出表字标记
  std::string step;
  bool need = false;    // 出表字（需转换）
  bool keep = false;    // 门控保留字（转换时逐字保护，防整词误转）
  for (size_t i = 0; i < raw.size();) {
    uint32_t cp;
    const size_t n = u8_next(raw, i, &cp);
    const std::string piece = raw.substr(i, n);
    i += n;
    if (!is_han(cp)) { step += piece; continue; }
    if (simp) {
      for (const Gate& g : kGates) {
        if (g.cp == cp) {
          if (gate_act(g, py) == G_KEEP) { step += piece; keep = true; }
          else step += u8_cp(g.to);
          goto next;
        }
      }
      for (const Conv& v : kMustConv) {
        if (v.cp == cp) { step += u8_cp(v.to); goto next; }
      }
    }
    if (pure_in(mode, piece)) { step += piece; goto next; }   // 两用字/表内字
    step += piece;
    need = true;
  next:;
  }
  if (!need) { *out = step; return true; }   // 纯净（含两用字、门控保留字）

  // ② 出表字转换：词级（语义保护）优先；含门控保留字时逐字（防误转 乾）
  std::string y;
  if (keep) {
    for (size_t i = 0; i < step.size();) {
      uint32_t cp;
      const size_t n = u8_next(step, i, &cp);
      const std::string piece = step.substr(i, n);
      i += n;
      if (!is_han(cp) || pure_in(mode, piece)) { y += piece; continue; }
      std::string one;
      if (occ_conv(simp, piece, &one)) y += one;
      else y += piece;
    }
  } else {
    if (!occ_conv(simp, step, &y)) y = step;   // 无 OpenCC：只藏不转
  }
  if (!pure_in(mode, y)) return false;         // 两不靠字（椚 発 髪…）→ 藏
  *out = y;
  return true;
}

void script_filter(Script mode, const std::string& py,
                   const std::vector<std::string>& in,
                   std::vector<int>* keep_idx, std::vector<std::string>* out)
{
  keep_idx->clear();
  out->clear();
  std::unordered_set<std::string> seen;
  for (int i = 0; i < (int)in.size(); i++) {
    std::string y;
    if (!script_norm(mode, py, in[i], &y)) continue;
    // 候选唯一性：最终候选表逐条去重（转换后同文本只留首见，
    // 如 张/張 → 张 仅出一个；原始序 i 保留作 select 映射）
    if (!seen.insert(y).second) continue;
    keep_idx->push_back(i);
    out->push_back(y);
  }
}

void script_warm()
{
  tbls();                       // iconv GB2312/BIG5 字表
  Occ& o = occ();               // OpenCC dlopen + 双向字典加载（大头）
  std::string y;
  if (o.t2s != nullptr) occ_conv(true, "們", &y);   // 真实转换走通全路径
  if (o.s2t != nullptr) occ_conv(false, "们", &y);
  Tbls& t = tbls();
  t.gb.has(0x4F60);             // iconv 成员性查询热身
  t.b5.has(0x4F60);
}

}  // namespace ime
