// TieHuxer P4b/P4c designer UI logic (pure).  See designer_ui_core.h.
#include "designer_ui_core.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <set>

namespace tiehuxer::designer::ui {
namespace {

int DepthOf(const Document& doc, const std::string& id) {
  int depth = 0;
  std::set<std::string> seen;
  std::string cursor = id;
  while (seen.insert(cursor).second) {
    const Node* node = doc.FindNode(cursor);
    if (!node || node->parent_id.empty()) break;
    cursor = node->parent_id;
    ++depth;
  }
  return depth;
}

bool ContainsPoint(const Rect& rect, double x, double y) {
  return x >= rect.x && y >= rect.y && x < rect.x + rect.w &&
         y < rect.y + rect.h;
}

std::string TrimText(const std::string& s) {
  std::size_t b = 0, e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

bool ParseWholeDouble(const std::string& text, double* out) {
  if (text.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end != text.c_str() + text.size() || !std::isfinite(value))
    return false;
  *out = value;
  return true;
}

bool ParseWholeInt(const std::string& text, long long* out) {
  double value = 0;
  if (!ParseWholeDouble(text, &value)) return false;
  if (value != std::floor(value) || value > 9.0e15 || value < -9.0e15)
    return false;
  *out = static_cast<long long>(value);
  return true;
}

}  // namespace

bool IsAncestorOrSelf(const Document& doc, const std::string& ancestor,
                      const std::string& id) {
  std::set<std::string> seen;
  std::string cursor = id;
  while (!cursor.empty() && seen.insert(cursor).second) {
    if (cursor == ancestor) return true;
    const Node* node = doc.FindNode(cursor);
    cursor = node ? node->parent_id : "";
  }
  return false;
}

int SiblingIndex(const Document& doc, const std::string& id) {
  const Node* node = doc.FindNode(id);
  if (!node) return -1;
  const std::vector<const Node*> siblings = doc.ChildrenOf(node->parent_id);
  for (std::size_t i = 0; i < siblings.size(); ++i)
    if (siblings[i]->id == id) return static_cast<int>(i);
  return -1;
}

std::string HitTestNode(const Document& doc,
                        const MeasureResult& measure, double x, double y) {
  std::string best;
  int best_depth = -1;
  double best_area = 0;
  for (const MeasuredNode& node : measure.nodes) {
    if (!ContainsPoint(node.rect, x, y)) continue;
    const int depth = DepthOf(doc, node.id);
    const double area = node.rect.w * node.rect.h;
    if (depth > best_depth ||
        (depth == best_depth && area < best_area)) {
      best = node.id;
      best_depth = depth;
      best_area = area;
    }
  }
  // Small leaves (an empty 文本框 measures ~24x30dp, ~17x22 on
  // canvas at shell scale) are effectively untappable: the tap
  // lands on the parent layout and the child can never be
  // selected or dragged (device video 2026-12-23).  When the
  // exact hit is only an ancestor, retry with each deeper node's
  // rect expanded to a minimum touch target; nearest centre
  // wins so siblings do not steal each other's taps.
  std::string slop_best;
  int slop_depth = best_depth;
  double slop_dist = 1e18;
  for (const MeasuredNode& node : measure.nodes) {
    const int depth = DepthOf(doc, node.id);
    if (depth <= best_depth) continue;
    if (!best.empty() && !IsAncestorOrSelf(doc, best, node.id))
      continue;
    const double w = std::max(node.rect.w, 56.0);
    const double h = std::max(node.rect.h, 48.0);
    const Rect expanded{node.rect.x + (node.rect.w - w) / 2,
                        node.rect.y + (node.rect.h - h) / 2, w, h};
    if (!ContainsPoint(expanded, x, y)) continue;
    const double cx = node.rect.x + node.rect.w / 2;
    const double cy = node.rect.y + node.rect.h / 2;
    const double dist = (x - cx) * (x - cx) + (y - cy) * (y - cy);
    if (depth > slop_depth ||
        (depth == slop_depth && dist < slop_dist)) {
      slop_best = node.id;
      slop_depth = depth;
      slop_dist = dist;
    }
  }
  return slop_best.empty() ? best : slop_best;
}

DropTarget ResolveDrop(const Document& doc, const MeasureResult& measure,
                       double x, double y,
                       const std::string& dragged_id) {
  DropTarget out;
  const Node* dragged = doc.FindNode(dragged_id);
  if (!dragged) {
    out.reason = "组件不存在：" + dragged_id;
    return out;
  }
  const std::string hit = HitTestNode(doc, measure, x, y);
  if (hit.empty()) {
    out.reason = "落点不在画布内";
    return out;
  }
  // Dropping on itself (or its own subtree) keeps the current
  // position: a no-op the caller can ignore silently.
  if (IsAncestorOrSelf(doc, dragged_id, hit)) {
    out.valid = true;
    out.parent_id = dragged->parent_id;
    out.index = SiblingIndex(doc, dragged_id);
    return out;
  }
  // Receiving container: the hit node when it is a layout, else
  // the nearest layout ancestor (dropping on a button inside a
  // linear layout reorders within that layout).
  std::string container = hit;
  while (!container.empty()) {
    const Node* node = doc.FindNode(container);
    if (!node) break;
    if (IsLayoutKind(node->kind) || !IsKnownKind(node->kind)) break;
    container = node->parent_id;
  }
  if (container.empty()) {
    out.reason = "没有可放入的布局";
    return out;
  }
  const Node* parent = doc.FindNode(container);
  if ((parent->kind == "滚动布局" || parent->kind == "横向滚动布局") &&
      dragged->parent_id != container &&
      !doc.ChildrenOf(container).empty()) {
    out.reason = "滚动布局只能有一个子组件";
    return out;
  }
  if (parent->kind == "自适应布局" && IsLayoutKind(dragged->kind)) {
    out.reason = "自适应布局中不能加入布局组件";
    return out;
  }
  if (dragged->kind == "侧滑布局" && !container.empty()) {
    out.reason = "侧滑布局只能作根布局";
    return out;
  }
  // Sibling index from the pointer position along the container's
  // main axis: before the first child whose center is past the
  // pointer.  The dragged node itself is skipped so same-parent
  // reorders read naturally.
  const bool vertical =
      parent->kind != "线性布局" ||
      parent->Get("纵向布局").value_or(Value::Bool(false)).boolean;
  int index = 0;
  for (const Node* child : doc.ChildrenOf(container)) {
    if (child->id == dragged_id) continue;
    const MeasuredNode* measured = measure.Find(child->id);
    if (!measured) {
      ++index;
      continue;
    }
    const double center =
        vertical ? measured->rect.y + measured->rect.h / 2.0
                 : measured->rect.x + measured->rect.w / 2.0;
    const double pointer = vertical ? y : x;
    if (pointer < center) break;
    ++index;
  }
  out.valid = true;
  out.parent_id = container;
  out.index = index;
  return out;
}

std::string AddParentFor(const Document& doc,
                         const std::string& selected_id) {
  const Node* selected = doc.FindNode(selected_id);
  if (selected) {
    if (IsLayoutKind(selected->kind) || !IsKnownKind(selected->kind))
      return selected->id;
    if (!selected->parent_id.empty()) return selected->parent_id;
  }
  const Node* root = doc.Root();
  return root ? root->id : "";
}

PropInputResult ParsePropInput(const PropSchema& schema,
                               const std::string& raw_text) {
  PropInputResult out;
  const std::string text = TrimText(raw_text);
  auto fail = [&out](const std::string& message) {
    out.error = message;
    return out;
  };
  if (text.empty() && schema.editor != EditorKind::Text)
    return fail(schema.name + " 不能为空（删除属性请用删除按钮）");
  switch (schema.editor) {
    case EditorKind::Boolean:
      if (text == "真" || text == "true" || text == "1") {
        out.value = Value::Bool(true);
      } else if (text == "假" || text == "false" || text == "0") {
        out.value = Value::Bool(false);
      } else {
        return fail(schema.name + " 须为真/假");
      }
      break;
    case EditorKind::Text:
      out.value = Value::TextOf(raw_text);
      break;
    case EditorKind::Color: {
      if (!text.empty() && text[0] == '#') {
        const std::optional<long long> argb = HexToArgb(text);
        if (!argb) return fail(schema.name + " 颜色须为 #RRGGBB 或 #AARRGGBB");
        out.value = Value::Int(*argb);
      } else {
        long long value = 0;
        if (!ParseWholeInt(text, &value))
          return fail(schema.name + " 颜色须为 #AARRGGBB 或整数 ARGB");
        out.value = Value::Int(value);
      }
      break;
    }
    case EditorKind::Integer: {
      long long value = 0;
      if (!ParseWholeInt(text, &value))
        return fail(schema.name + " 须为整数");
      out.value = Value::Int(value);
      break;
    }
    case EditorKind::Decimal: {
      // 宽度/高度/字体大小 (对象）: -1/-2, dp numbers, "Ndp"/"N%".
      const bool size_like = schema.name == "宽度" ||
                             schema.name == "高度" ||
                             schema.type == "对象";
      if (size_like &&
          (text.back() == '%' ||
           (text.size() > 2 &&
            text.compare(text.size() - 2, 2, "dp") == 0))) {
        const std::string number =
            text.back() == '%' ? text.substr(0, text.size() - 1)
                               : text.substr(0, text.size() - 2);
        double parsed = 0;
        if (!ParseWholeDouble(TrimText(number), &parsed))
          return fail(schema.name + " 数值不合法：" + text);
        out.value = Value::TextOf(text);
        break;
      }
      double value = 0;
      if (!ParseWholeDouble(text, &value))
        return fail(schema.name + " 须为数值");
      out.value = value == std::floor(value) && std::fabs(value) < 9.0e15
                      ? Value::Int(static_cast<long long>(value))
                      : Value::Dec(value);
      break;
    }
    case EditorKind::Enum: {
      const bool known =
          std::find(schema.enum_options.begin(),
                    schema.enum_options.end(),
                    text) != schema.enum_options.end();
      if (!known) return fail(schema.name + " 须从选项中选择");
      // Metadata enum values are numeric literals; basic-library
      // options are 类名.成员 references.
      long long numeric = 0;
      out.value = ParseWholeInt(text, &numeric)
                      ? Value::Int(numeric)
                      : Value::EnumOf(text);
      break;
    }
    case EditorKind::Resource:
    case EditorKind::Raw:
      // Resource references and raw expressions are edited as
      // their source form; the panel only offers this for values
      // that already parse as identifier/enum references.
      out.value = Value::IdentOf(text);
      break;
  }
  out.ok = true;
  return out;
}

std::string FormatPropValue(const std::string& name, const Value& value) {
  if ((name == "宽度" || name == "高度") &&
      value.kind == ValueKind::Integer) {
    if (value.integer == -1) return "-1（填满）";
    if (value.integer == -2) return "-2（包内容）";
  }
  if ((name.find("颜色") != std::string::npos || name == "颜色" ||
       name.find("背景色") != std::string::npos ||
       name.find("主题") != std::string::npos &&
           name.find("色") != std::string::npos) &&
      value.kind == ValueKind::Integer) {
    return ArgbToHex(value.integer);
  }
  switch (value.kind) {
    case ValueKind::Boolean:
      return value.boolean ? "真" : "假";
    case ValueKind::Text:
    case ValueKind::EnumRef:
    case ValueKind::Ident:
    case ValueKind::Raw:
      return value.text;
    case ValueKind::Integer:
    case ValueKind::Decimal:
      return value.Emit();
  }
  return value.Emit();
}

bool PropMatchesQuery(const std::string& name, const std::string& query) {
  const std::string needle = TrimText(query);
  if (needle.empty()) return true;
  auto lower = [](std::string s) {
    for (char& c : s)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  return lower(name).find(lower(needle)) != std::string::npos;
}

std::optional<Value> DefaultPropValue(const Node& node,
                                      const PropSchema& schema,
                                      const std::string& parent_kind) {
  if (schema.default_value) return schema.default_value;
  const std::string& name = schema.name;
  const std::string& kind = node.kind;
  auto is = [&](const char* n) { return name == n; };
  auto kind_in = [&](std::initializer_list<const char*> kinds) {
    for (const char* k : kinds)
      if (kind == k) return true;
    return false;
  };
  if (schema.parent_channel) {
    // MarginLayoutParams / LinearLayout.LayoutParams defaults are
    // 0 (Android); measure treats unset the same way.
    if (is("外边距") || is("左外边距") || is("上外边距") ||
        is("右外边距") || is("下外边距") || is("外边距DP") ||
        is("左外边距DP") || is("上外边距DP") || is("右外边距DP") ||
        is("下外边距DP") || is("权重") || is("宽度比例") ||
        is("高度比例") || is("横坐标比例") || is("纵坐标比例"))
      return Value::Int(0);
    // RelativeLayout starts with no rules.
    if (is("位于布局中间") || is("位于布局顶部") || is("位于布局底部") ||
        is("位于布局左边") || is("位于布局右边"))
      return Value::Bool(false);
    // $布局对齐方式 (gravity -1 = unspecified) and $位于某组件*
    // target ids have no honest one-line default.
    return std::nullopt;
  }
  (void)parent_kind;
  // 可视化组件 (Android View defaults; basic-library setters
  // forward to the View, stdlib-t/组件/安卓_可视化组件.t).
  if (is("宽度") || is("高度")) {
    // Setter creates LayoutParams(-2, -2) when absent and measure
    // wraps when unset; the root fills the viewport when unset.
    return Value::Int(node.parent_id.empty() ? -1 : -2);
  }
  if (is("宽度DP") || is("高度DP")) return Value::Int(-2);
  if (is("横坐标") || is("纵坐标") || is("竖坐标") || is("横向偏移") ||
      is("纵向偏移") || is("横向偏移DP") || is("纵向偏移DP") ||
      is("竖向偏移") || is("旋转角") || is("X轴旋转角") ||
      is("Y轴旋转角") || is("阴影"))
    return Value::Int(0);
  if (is("透明度")) return Value::Dec(1.0);
  if (is("可用") || is("可视")) return Value::Bool(true);
  if (is("可视状态")) return Value::EnumOf("组件可视状态.可视");
  if (is("背景颜色")) return Value::Int(0);  // no background
  if (is("ID")) return Value::Int(-1);       // View.NO_ID
  if (is("填充系统界面") || is("硬件加速")) return Value::Bool(false);
  if (is("可获取焦点"))
    return Value::Bool(kind_in({"按钮", "编辑框", "多选框", "单选框",
                                "开关", "下拉列表框", "拖动条",
                                "评分条"}));
  // 线性布局: LinearLayout defaults to horizontal (measure too).
  if (is("纵向布局")) return Value::Bool(false);
  // 滚动布局/横向滚动布局: scrollbar enabled, fillViewport off.
  if (is("显示滚动条")) return Value::Bool(true);
  if (is("完全显示")) return Value::Bool(false);
  // 文本框 chain (TextView defaults).
  if (is("内容") || is("提示文本") || is("文本_打开") ||
      is("文本_关闭") || is("图片路径") || is("附加资源") ||
      is("网址"))
    return Value::TextOf("");
  if (is("粗体") || is("斜体") || is("单行显示") || is("跑马灯效果"))
    return Value::Bool(false);
  if (is("密码输入") || is("单行输入")) return Value::Bool(false);
  if (is("显示光标")) return Value::Bool(true);
  // 复合按钮: CompoundButton starts unchecked.
  if (is("选中")) return Value::Bool(false);
  // 图片框 (ImageView defaults).
  if (is("图像缩放类型"))
    return Value::EnumOf("图像缩放类型.自适应居中");  // FIT_CENTER
  if (is("图片透明度")) return Value::Int(255);
  if (is("图像级别")) return Value::Int(0);
  if (is("裁切内边距") || is("图片自适应")) return Value::Bool(false);
  // 进度条/拖动条 (ProgressBar defaults).
  if (is("进度") || is("缓冲进度")) return Value::Int(0);
  if (is("最大进度")) return Value::Int(100);
  if (is("模糊进度")) return Value::Bool(false);
  // 评分条 (RatingBar defaults: 5 stars, 0.5 step).
  if (is("总评分")) return Value::Int(5);
  if (is("评分")) return Value::Dec(0.0);
  if (is("最小评分单位")) return Value::Dec(0.5);
  // 列表框 (AbsListView defaults).
  if (is("支持快速滚动") || is("始终显示快速滚动条"))
    return Value::Bool(false);
  // Everything else （字体大小/字体颜色/内边距/对齐方式/支持*/
  // 分割线高度/下拉宽度…): theme- or listener-dependent, no
  // provable default -- panel shows 未设置.
  return std::nullopt;
}

PropDisplay DisplayProp(const Node& node, const PropSchema& schema,
                        const std::string& parent_kind) {
  PropDisplay out;
  if (const PropEntry* entry = node.Find(schema.name,
                                         schema.parent_channel)) {
    out.is_set = true;
    out.text = FormatPropValue(schema.name, entry->value);
    return out;
  }
  const std::optional<Value> fallback =
      DefaultPropValue(node, schema, parent_kind);
  if (!fallback) {
    out.text = "未设置";
    return out;
  }
  out.is_default = true;
  std::string text = FormatPropValue(schema.name, *fallback);
  if (fallback->kind == ValueKind::Text && fallback->text.empty())
    text = "（空）";
  if (schema.editor == EditorKind::Color &&
      fallback->kind == ValueKind::Integer && fallback->integer == 0)
    text = "透明";
  out.text = text + "（默认）";
  return out;
}

SelectionOps OpsForSelection(const Document& doc,
                             const std::string& selected_id,
                             bool clipboard_empty) {
  SelectionOps ops;
  ops.can_paste = !clipboard_empty;
  const Node* selected = doc.FindNode(selected_id);
  if (!selected) return ops;
  ops.has_selection = true;
  ops.can_copy = true;
  ops.can_delete = true;
  const int index = SiblingIndex(doc, selected_id);
  const int count =
      static_cast<int>(doc.ChildrenOf(selected->parent_id).size());
  ops.can_move_prev = index > 0;
  ops.can_move_next = index >= 0 && index + 1 < count;
  return ops;
}

// ------------------------------------------------------ drag editing

std::vector<std::pair<Handle, std::pair<double, double>>> HandleCenters(
    const Rect& rect) {
  const double cx = rect.x + rect.w / 2.0;
  const double cy = rect.y + rect.h / 2.0;
  const double r = rect.x + rect.w;
  const double b = rect.y + rect.h;
  return {{Handle::NW, {rect.x, rect.y}},
          {Handle::NE, {r, rect.y}},
          {Handle::SW, {rect.x, b}},
          {Handle::SE, {r, b}},
          {Handle::N, {cx, rect.y}},
          {Handle::S, {cx, b}},
          {Handle::W, {rect.x, cy}},
          {Handle::E, {r, cy}}};
}

Handle HitTestHandle(const Rect& rect, double x, double y,
                     double tolerance) {
  Handle best = Handle::None;
  double best_dist = tolerance;
  for (const auto& [handle, center] : HandleCenters(rect)) {
    const double dist = std::max(std::abs(x - center.first),
                                 std::abs(y - center.second));
    if (dist <= best_dist) {
      best = handle;
      best_dist = dist;
    }
  }
  return best;
}

Rect ResizeRect(const Rect& start, Handle handle, double dx, double dy,
                double min_size) {
  Rect out = start;
  const bool west = handle == Handle::NW || handle == Handle::W ||
                    handle == Handle::SW;
  const bool east = handle == Handle::NE || handle == Handle::E ||
                    handle == Handle::SE;
  const bool north = handle == Handle::NW || handle == Handle::N ||
                     handle == Handle::NE;
  const bool south = handle == Handle::SW || handle == Handle::S ||
                     handle == Handle::SE;
  if (east) out.w = std::max(min_size, start.w + dx);
  if (west) {
    out.w = std::max(min_size, start.w - dx);
    out.x = start.x + (start.w - out.w);
  }
  if (south) out.h = std::max(min_size, start.h + dy);
  if (north) {
    out.h = std::max(min_size, start.h - dy);
    out.y = start.y + (start.h - out.h);
  }
  return out;
}

namespace {

long long RoundDp(double value) {
  return static_cast<long long>(std::llround(value));
}

// Effective dp of a possibly-unset property (fallback when unset
// or not numeric, e.g. percent text -- caller uses the measured
// rect for those).
double EffectiveDp(const Node& node, const char* name,
                   bool parent_channel, double fallback) {
  const std::optional<Value> value = node.Get(name, parent_channel);
  if (!value) return fallback;
  const std::optional<double> dp = value->AsDp();
  return dp ? *dp : fallback;
}

double MarginDp(const Node& node, const char* side) {
  const double all = EffectiveDp(node, "外边距", true, 0);
  return EffectiveDp(node, side, true, all);
}

// Parent padding (measure Place() insets children by it, so
// 横坐标 is relative to the padded inner origin).
double PaddingDp(const Node& node, const char* side) {
  const double all = EffectiveDp(node, "内边距", false, 0);
  return EffectiveDp(node, side, false, all);
}

// Append a write unless it restates the current value; queue the
// ratio removal that would otherwise override it in measure.
void AddWrite(DragPlan& plan, const Node& node, const std::string& name,
              bool parent_channel, long long value,
              const char* ratio_name) {
  const std::optional<Value> current = node.Get(name, parent_channel);
  if (!current || current->kind != ValueKind::Integer ||
      current->integer != value)
    plan.writes.push_back(
        {name, parent_channel, Value::Int(value)});
  if (ratio_name && node.Get(ratio_name, true))
    plan.removals.push_back({ratio_name, true});
}

std::string WritesSummary(const DragPlan& plan) {
  std::string out;
  for (const Document::PropWrite& write : plan.writes) {
    if (!out.empty()) out += "，";
    out += (write.parent_channel ? "$" : "") + write.name + " = " +
           FormatPropValue(write.name, write.value);
  }
  return out;
}

}  // namespace

DragPlan PlanResize(const Document& doc, const MeasureResult& measure,
                    const std::string& id, Handle handle, double dx,
                    double dy) {
  DragPlan plan;
  const Node* node = doc.FindNode(id);
  const MeasuredNode* measured = measure.Find(id);
  if (!node || !measured) {
    plan.reason = "组件不存在：" + id;
    return plan;
  }
  if (handle == Handle::None) {
    plan.reason = "没有拖到缩放手柄";
    return plan;
  }
  if (node->parse_error) {
    plan.reason = "该声明无法解析，只读保留";
    return plan;
  }
  const Rect start = measured->rect;
  const Rect next = ResizeRect(start, handle, dx, dy);
  const bool west = handle == Handle::NW || handle == Handle::W ||
                    handle == Handle::SW;
  const bool east = handle == Handle::NE || handle == Handle::E ||
                    handle == Handle::SE;
  const bool north = handle == Handle::NW || handle == Handle::N ||
                     handle == Handle::NE;
  const bool south = handle == Handle::SW || handle == Handle::S ||
                     handle == Handle::SE;
  const Node* parent = doc.FindNode(node->parent_id);
  const std::string parent_kind = parent ? parent->kind : "";
  if (west || east)
    AddWrite(plan, *node, "宽度", false, RoundDp(next.w), "宽度比例");
  if (north || south)
    AddWrite(plan, *node, "高度", false, RoundDp(next.h), "高度比例");
  // West/north handles move the origin too: compensate through
  // the parent's positioning channel so the opposite edge stays
  // where the finger left it.  Linear layout reflows instead --
  // size only, no position write exists there.
  const double shift_x = next.x - start.x;
  const double shift_y = next.y - start.y;
  if (parent_kind == "自适应布局") {
    const MeasuredNode* parent_rect = measure.Find(parent->id);
    const double origin_x =
        (parent_rect ? parent_rect->rect.x : 0) +
        PaddingDp(*parent, "左内边距");
    const double origin_y =
        (parent_rect ? parent_rect->rect.y : 0) +
        PaddingDp(*parent, "上内边距");
    if (west)
      AddWrite(plan, *node, "横坐标", false,
               RoundDp(start.x - origin_x + shift_x), "横坐标比例");
    if (north)
      AddWrite(plan, *node, "纵坐标", false,
               RoundDp(start.y - origin_y + shift_y), "纵坐标比例");
  } else if (parent_kind == "相对布局") {
    if (west)
      AddWrite(plan, *node, "左外边距", true,
               RoundDp(MarginDp(*node, "左外边距") + shift_x), nullptr);
    if (north)
      AddWrite(plan, *node, "上外边距", true,
               RoundDp(MarginDp(*node, "上外边距") + shift_y), nullptr);
  }
  plan.valid = true;
  plan.summary = "已缩放 " + id + "：" + WritesSummary(plan);
  return plan;
}

DragPlan PlanMove(const Document& doc, const MeasureResult& measure,
                  const std::string& id, double dx, double dy,
                  double drop_x, double drop_y) {
  DragPlan plan;
  const Node* node = doc.FindNode(id);
  const MeasuredNode* measured = measure.Find(id);
  if (!node || !measured) {
    plan.reason = "组件不存在：" + id;
    return plan;
  }
  if (node->parent_id.empty()) {
    plan.reason = "根布局不能移动（可拖边角改大小）";
    return plan;
  }
  if (node->parse_error) {
    plan.reason = "该声明无法解析，只读保留";
    return plan;
  }
  const Node* parent = doc.FindNode(node->parent_id);
  const MeasuredNode* parent_rect =
      parent ? measure.Find(parent->id) : nullptr;
  const bool inside_parent =
      parent_rect && ContainsPoint(parent_rect->rect, drop_x, drop_y);
  if (parent && inside_parent && parent->kind == "自适应布局") {
    const double origin_x =
        parent_rect->rect.x + PaddingDp(*parent, "左内边距");
    const double origin_y =
        parent_rect->rect.y + PaddingDp(*parent, "上内边距");
    const double max_x =
        std::max(0.0, parent_rect->rect.w - 8.0);
    const double max_y =
        std::max(0.0, parent_rect->rect.h - 8.0);
    const double next_x = std::clamp(
        measured->rect.x - origin_x + dx, 0.0, max_x);
    const double next_y = std::clamp(
        measured->rect.y - origin_y + dy, 0.0, max_y);
    AddWrite(plan, *node, "横坐标", false, RoundDp(next_x),
             "横坐标比例");
    AddWrite(plan, *node, "纵坐标", false, RoundDp(next_y),
             "纵坐标比例");
    plan.valid = true;
    plan.summary = "已移动 " + id + "：" + WritesSummary(plan);
    return plan;
  }
  if (parent && inside_parent && parent->kind == "相对布局") {
    AddWrite(plan, *node, "左外边距", true,
             RoundDp(MarginDp(*node, "左外边距") + dx), nullptr);
    AddWrite(plan, *node, "上外边距", true,
             RoundDp(MarginDp(*node, "上外边距") + dy), nullptr);
    plan.valid = true;
    plan.summary = "已移动 " + id + "：" + WritesSummary(plan);
    return plan;
  }
  if (parent && inside_parent && IsMetadataKind(parent->kind) &&
      !IsLayoutKind(node->kind) &&
      parent->kind.find("纵向") == std::string::npos &&
      parent->kind.find("横向") == std::string::npos &&
      parent->kind.find("流式") == std::string::npos &&
      FindProp(node->kind, "偏移横", false, "")) {
    // Stack-like metadata parent: free move writes 偏移横/纵.
    AddWrite(plan, *node, "偏移横", false,
             RoundDp(EffectiveDp(*node, "偏移横", false, 0) + dx),
             nullptr);
    AddWrite(plan, *node, "偏移纵", false,
             RoundDp(EffectiveDp(*node, "偏移纵", false, 0) + dy),
             nullptr);
    plan.valid = true;
    plan.summary = "已移动 " + id + "：" + WritesSummary(plan);
    return plan;
  }
  // 线性布局 reorder, and reparenting for every layout kind
  // (including 自适应/相对 drops outside the current parent).
  const DropTarget drop = ResolveDrop(doc, measure, drop_x, drop_y, id);
  if (!drop.valid) {
    plan.reason = drop.reason;
    return plan;
  }
  plan.valid = true;
  if (drop.parent_id == node->parent_id &&
      drop.index == SiblingIndex(doc, id)) {
    plan.summary = "";  // dropped back where it started: no-op
    return plan;
  }
  plan.move_parent = drop.parent_id;
  plan.move_index = drop.index;
  plan.summary = drop.parent_id == node->parent_id
                     ? "已调整 " + id + " 的顺序"
                     : "已移动 " + id + " 到 " + drop.parent_id;
  return plan;
}

bool ApplyDragPlan(Document& doc, const std::string& id,
                   const DragPlan& plan, std::string* error) {
  if (!plan.valid) {
    if (error) *error = plan.reason;
    return false;
  }
  if (plan.empty()) return true;
  if (!plan.move_parent.empty())
    return doc.MoveNode(id, plan.move_parent, plan.move_index, error);
  return doc.ApplyPropWrites(id, plan.writes, plan.removals, error);
}

int PickDesignerFileIndex(
    const std::vector<std::pair<std::string, std::string>>& candidates) {
  int first_config = -1;
  int first_window = -1;
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const Document doc = Document::Parse(candidates[i].second);
    if (!doc.ok()) continue;
    if (first_window < 0) first_window = static_cast<int>(i);
    if (doc.Root()) return static_cast<int>(i);
    if (!doc.nodes().empty() && first_config < 0)
      first_config = static_cast<int>(i);
  }
  return first_config >= 0 ? first_config : first_window;
}

std::vector<std::string> ExistingEvents(const std::string& source,
                                        const std::string& var_name) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  const std::string keyword = "事件";
  std::size_t pos = 0;
  while (pos < source.size()) {
    const std::size_t eol = source.find('\n', pos);
    const std::size_t line_end =
        eol == std::string::npos ? source.size() : eol;
    const std::string line = source.substr(pos, line_end - pos);
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (line.compare(i, keyword.size(), keyword) == 0) {
      std::size_t j = i + keyword.size();
      while (j < line.size() && (line[j] == ' ' || line[j] == '\t')) ++j;
      if (line.compare(j, var_name.size(), var_name) == 0) {
        std::size_t k = j + var_name.size();
        while (k < line.size() && (line[k] == ' ' || line[k] == '\t'))
          ++k;
        std::size_t name_begin = std::string::npos;
        if (k < line.size() && line[k] == ':') {
          name_begin = k + 1;
        } else if (line.compare(k, 3, "：") == 0) {
          name_begin = k + 3;
        }
        if (name_begin != std::string::npos) {
          while (name_begin < line.size() &&
                 (line[name_begin] == ' ' || line[name_begin] == '\t'))
            ++name_begin;
          const std::size_t paren = line.find('(', name_begin);
          if (paren != std::string::npos && paren > name_begin) {
            const std::string name =
                TrimText(line.substr(name_begin, paren - name_begin));
            if (!name.empty() && seen.insert(name).second)
              out.push_back(name);
          }
        }
      }
    }
    if (eol == std::string::npos) break;
    pos = eol + 1;
  }
  return out;
}

const std::vector<DevicePreset>& DevicePresets() {
  static const std::vector<DevicePreset> presets = {
      {"本机", 0.0, 0.0, ShellKind::Phone, false},
      {"紧凑手机", 360.0, 800.0, ShellKind::Phone, false},
      {"标准手机", 393.0, 873.0, ShellKind::Phone, false},
      {"大屏手机", 412.0, 915.0, ShellKind::Phone, false},
      {"超大手机", 430.0, 932.0, ShellKind::Phone, false},
      {"折叠屏展开", 673.0, 841.0, ShellKind::Fold, false},
      {"平板", 768.0, 1024.0, ShellKind::Tablet, false},
      {"大平板", 800.0, 1280.0, ShellKind::Tablet, false},
  };
  return presets;
}

std::string DeviceSizeLabel(double width, double height) {
  if (width <= 0.0 || height <= 0.0) return "自适应";
  return std::to_string(static_cast<int>(width + 0.5)) + " × " +
         std::to_string(static_cast<int>(height + 0.5));
}

std::string DeviceSizeLabel(const DevicePreset& preset) {
  return DeviceSizeLabel(preset.width, preset.height);
}

ShellKind ShellKindForSize(double width, double height) {
  if (width >= 600.0 && height >= 600.0) {
    const double ratio =
        width > height ? width / height : height / width;
    if (ratio < 1.45 && width < 760.0) return ShellKind::Fold;
    return ShellKind::Tablet;
  }
  return ShellKind::Phone;
}

const char* ShellKindName(ShellKind kind) {
  switch (kind) {
    case ShellKind::Tablet: return "平板";
    case ShellKind::Fold: return "折叠屏";
    case ShellKind::Phone: return "手机";
  }
  return "手机";
}

namespace {
const char* ShellKindToken(ShellKind kind) {
  switch (kind) {
    case ShellKind::Tablet: return "tablet";
    case ShellKind::Fold: return "fold";
    case ShellKind::Phone: return "phone";
  }
  return "phone";
}
}  // namespace

std::vector<DevicePreset> ParseCustomDevices(const std::string& text) {
  std::vector<DevicePreset> out;
  std::size_t pos = 0;
  while (pos <= text.size() && out.size() < 20) {
    const std::size_t eol = text.find('\n', pos);
    const std::string line = TrimText(text.substr(
        pos, (eol == std::string::npos ? text.size() : eol) - pos));
    pos = eol == std::string::npos ? text.size() + 1 : eol + 1;
    if (line.empty()) continue;
    std::vector<std::string> fields;
    std::size_t fpos = 0;
    while (true) {
      const std::size_t tab = line.find('\t', fpos);
      fields.push_back(TrimText(line.substr(
          fpos, (tab == std::string::npos ? line.size() : tab) - fpos)));
      if (tab == std::string::npos) break;
      fpos = tab + 1;
    }
    if (fields.size() < 3 || fields[0].empty() ||
        fields[0].size() > 64)
      continue;
    const std::optional<double> w = ParseDeviceDimension(fields[1]);
    const std::optional<double> h = ParseDeviceDimension(fields[2]);
    if (!w || !h) continue;
    bool dup = false;
    for (const DevicePreset& d : out)
      if (d.name == fields[0]) dup = true;
    for (const DevicePreset& d : DevicePresets())
      if (d.name == fields[0]) dup = true;
    if (dup) continue;
    ShellKind kind = ShellKindForSize(*w, *h);
    if (fields.size() >= 4) {
      if (fields[3] == "tablet") kind = ShellKind::Tablet;
      else if (fields[3] == "fold") kind = ShellKind::Fold;
      else if (fields[3] == "phone") kind = ShellKind::Phone;
    }
    out.push_back(DevicePreset{fields[0], *w, *h, kind, true});
  }
  return out;
}

std::string SerializeCustomDevices(
    const std::vector<DevicePreset>& devices) {
  std::string out;
  for (const DevicePreset& d : devices) {
    if (!d.custom || d.name.empty()) continue;
    out += d.name + "\t" +
           std::to_string(static_cast<int>(d.width + 0.5)) + "\t" +
           std::to_string(static_cast<int>(d.height + 0.5)) + "\t" +
           ShellKindToken(d.kind) + "\n";
  }
  return out;
}

std::string CustomDeviceError(
    const std::vector<DevicePreset>& existing, const std::string& name,
    double width, double height) {
  const std::string trimmed = TrimText(name);
  if (trimmed.empty()) return "请填写设备名称。";
  if (trimmed.size() > 64 ||
      trimmed.find('\t') != std::string::npos ||
      trimmed.find('\n') != std::string::npos)
    return "设备名称不合法。";
  if (!ParseDeviceDimension(std::to_string(width)) ||
      !ParseDeviceDimension(std::to_string(height)))
    return "尺寸须为 200–2000 之间的数字（dp），宽高都要填。";
  if (existing.size() >= 20) return "自定义设备已达上限（20 个）。";
  for (const DevicePreset& d : existing)
    if (d.name == trimmed) return "已有同名设备「" + trimmed + "」。";
  for (const DevicePreset& d : DevicePresets())
    if (d.name == trimmed) return "名称与预设「" + trimmed + "」重复。";
  return "";
}

std::optional<double> ParseDeviceDimension(const std::string& text) {
  std::string t = TrimText(text);
  if (t.size() > 2 && t.compare(t.size() - 2, 2, "dp") == 0)
    t = TrimText(t.substr(0, t.size() - 2));
  double value = 0.0;
  if (!ParseWholeDouble(t, &value)) return std::nullopt;
  if (value < 200.0 || value > 2000.0) return std::nullopt;
  return value;
}

ShellGeometry ComputeShellGeometry(double canvas_w, double canvas_h,
                                   double device_w, double device_h,
                                   bool shell, ShellKind kind) {
  ShellGeometry geo;
  geo.device_w = device_w > 0.0 ? device_w : canvas_w;
  geo.device_h = device_h > 0.0 ? device_h : canvas_h;
  if (geo.device_w <= 0.0 || geo.device_h <= 0.0) return geo;
  geo.bezel = !shell ? 0.0
              : kind == ShellKind::Tablet ? 18.0
              : kind == ShellKind::Fold   ? 9.0
                                           : 11.0;
  const double margin = shell ? 14.0 : 0.0;
  const double avail_w = std::max(40.0, canvas_w - 2.0 * (margin + geo.bezel));
  const double avail_h = std::max(40.0, canvas_h - 2.0 * (margin + geo.bezel));
  geo.scale = std::min({avail_w / geo.device_w, avail_h / geo.device_h, 1.25});
  if (geo.scale <= 0.0) geo.scale = 1.0;
  geo.screen_x = (canvas_w - geo.device_w * geo.scale) / 2.0;
  geo.screen_y = (canvas_h - geo.device_h * geo.scale) / 2.0;
  return geo;
}

std::pair<double, double> CanvasToDevice(const ShellGeometry& geo,
                                         double x, double y) {
  const double scale = geo.scale > 0.0 ? geo.scale : 1.0;
  return {(x - geo.screen_x) / scale, (y - geo.screen_y) / scale};
}

std::vector<ShellShadowLayer> ShellShadowLayers(bool dark) {
  const double k = dark ? 0.55 : 1.0;
  return {{4.5, 3.0, 0.010 * k},
          {3.0, 3.0, 0.014 * k},
          {1.5, 3.0, 0.018 * k}};
}

namespace {

// Value text after `name =` / `name=` on a line, or "" when the
// name is not assigned.  Skips comparisons (==) and declarations
// (属性写/变量 lines carry no plain assignment to the window).
std::string AssignedValue(const std::string& source,
                          const std::string& name) {
  std::size_t pos = 0;
  while ((pos = source.find(name, pos)) != std::string::npos) {
    std::size_t i = pos + name.size();
    while (i < source.size() &&
           (source[i] == ' ' || source[i] == '\t'))
      ++i;
    if (i < source.size() && source[i] == '=' &&
        (i + 1 >= source.size() || source[i + 1] != '=')) {
      std::size_t end = source.find('\n', i);
      return TrimText(source.substr(
          i + 1, (end == std::string::npos ? source.size() : end) -
                     i - 1));
    }
    pos += name.size();
  }
  return "";
}

std::optional<long long> ParseColorValue(const std::string& text) {
  std::string t = TrimText(text);
  // [[#RRGGBB]] / "#RRGGBB" / #RRGGBB
  const std::size_t hash = t.find('#');
  if (hash != std::string::npos) {
    std::string hex;
    for (std::size_t i = hash + 1; i < t.size() &&
         std::isxdigit(static_cast<unsigned char>(t[i])); ++i)
      hex += t[i];
    if (hex.size() == 6)
      return static_cast<long long>(
          0xFF000000LL | std::strtoll(hex.c_str(), nullptr, 16));
    if (hex.size() == 8)
      return static_cast<long long>(
          static_cast<long long>(static_cast<std::uint32_t>(
              std::strtoll(hex.c_str(), nullptr, 16))));
    return std::nullopt;
  }
  // Integer ARGB literal (decimal, possibly negative, or 0x..).
  char* end = nullptr;
  const long long v = std::strtoll(t.c_str(), &end, 0);
  if (end != t.c_str()) return v & 0xFFFFFFFFLL;
  return std::nullopt;
}

std::optional<bool> ParseBoolValue(const std::string& text) {
  if (text.rfind("真", 0) == 0 || text.rfind("true", 0) == 0)
    return true;
  if (text.rfind("假", 0) == 0 || text.rfind("false", 0) == 0)
    return false;
  return std::nullopt;
}

double Luminance(long long argb) {
  const double r = static_cast<double>((argb >> 16) & 0xFF) / 255.0;
  const double g = static_cast<double>((argb >> 8) & 0xFF) / 255.0;
  const double b = static_cast<double>(argb & 0xFF) / 255.0;
  return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

long long Darken(long long argb, double factor) {
  auto ch = [&](int shift) {
    return static_cast<long long>(
        static_cast<double>((argb >> shift) & 0xFF) * factor);
  };
  return (argb & 0xFF000000LL) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

}  // namespace

WindowChrome ParseWindowChrome(const std::string& source) {
  WindowChrome chrome;
  // @主题配置.主题色([[#2196f3]])
  const std::size_t theme_pos = source.find("主题配置.主题色");
  if (theme_pos != std::string::npos) {
    const std::size_t end = source.find('\n', theme_pos);
    chrome.theme_color = ParseColorValue(source.substr(
        theme_pos, (end == std::string::npos ? source.size() : end) -
                       theme_pos));
  }
  const std::size_t type_pos = source.find("主题配置.主题类型");
  if (type_pos != std::string::npos) {
    const std::size_t end = source.find('\n', type_pos);
    const std::string line = source.substr(
        type_pos, (end == std::string::npos ? source.size() : end) -
                      type_pos);
    chrome.theme_light = line.find("亮主题") != std::string::npos;
    chrome.theme_dark = !chrome.theme_light &&
                        (line.find("MD主题") != std::string::npos ||
                         line.find("HOLO主题") != std::string::npos ||
                         line.find("暗") != std::string::npos);
    chrome.dark_title_bar =
        line.find("暗色标题栏") != std::string::npos;
    chrome.no_title_bar = line.find("无标题栏") != std::string::npos;
  }
  chrome.status_color =
      ParseColorValue(AssignedValue(source, "状态栏颜色"));
  chrome.title_color =
      ParseColorValue(AssignedValue(source, "标题颜色"));
  chrome.show_title =
      ParseBoolValue(AssignedValue(source, "显示标题栏"));
  chrome.status_dark_icons =
      ParseBoolValue(AssignedValue(source, "状态栏字体黑色"));
  const std::optional<bool> immersive2 =
      ParseBoolValue(AssignedValue(source, "沉浸模式2"));
  const std::optional<bool> immersive =
      ParseBoolValue(AssignedValue(source, "沉浸模式"));
  chrome.immersive =
      (immersive2 && *immersive2) || (immersive && *immersive);
  const std::string title = AssignedValue(source, "标题");
  if (!title.empty()) {
    // [[text]] / "text" / bare text
    std::string t = title;
    if (t.rfind("[[", 0) == 0 && t.size() >= 4 &&
        t.compare(t.size() - 2, 2, "]]") == 0)
      t = t.substr(2, t.size() - 4);
    else if (t.size() >= 2 && t.front() == '"' && t.back() == '"')
      t = t.substr(1, t.size() - 2);
    if (!t.empty()) chrome.title = t;
  }
  return chrome;
}

ResolvedChrome ResolveChrome(const WindowChrome& chrome, bool host_dark,
                             const std::string& fallback_title) {
  ResolvedChrome out;
  const bool dark =
      chrome.theme_dark || (!chrome.theme_light && host_dark);
  // Title bar: theme colour wins; otherwise the carrier default
  // is a dark bar (built-app evidence 2026-12-24: no-theme basic
  // app shows dark title bar, preview must match).
  if (chrome.theme_color)
    out.title_bg = *chrome.theme_color;
  else
    out.title_bg = 0xFF333333LL;
  out.title_text = chrome.title_color
                       ? *chrome.title_color
                       : (Luminance(out.title_bg) > 0.6
                              ? 0xFF212121LL
                              : 0xFFFFFFFFLL);
  // Status bar: explicit colour wins; immersive follows the title
  // bar; themed apps darken the theme colour (Material
  // colorPrimaryDark); otherwise system default.
  if (chrome.status_color)
    out.status_bg = *chrome.status_color;
  else if (chrome.immersive)
    out.status_bg = out.title_bg;
  else if (chrome.theme_color)
    out.status_bg = Darken(*chrome.theme_color, 0.8);
  else
    out.status_bg = dark ? 0xFF000000LL : 0xFFFFFFFFLL;
  out.status_dark_icons = chrome.status_dark_icons
                              ? *chrome.status_dark_icons
                              : Luminance(out.status_bg) > 0.6;
  out.show_title = chrome.show_title
                       ? *chrome.show_title
                       : !chrome.no_title_bar;
  out.title = chrome.title ? *chrome.title : fallback_title;
  return out;
}

const std::vector<std::string>& DesignerNoticeLines() {
  static const std::vector<std::string> lines = {
      "自适应布局中不能加入布局组件，只能直接加入可视化组件拖动布局。",
      "滚动布局只能有一个子组件。",
      "侧滑布局只能作根布局。",
      "分页布局不能在设计器中动态调整子组件位置，调整顺序请用代码编辑方式。",
      "布局完毕后会在代码中生成相应的变量以及其属性配置，请勿擅自修改生成区。",
  };
  return lines;
}

}  // namespace tiehuxer::designer::ui
