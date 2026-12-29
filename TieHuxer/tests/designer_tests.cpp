// P4a layout-designer core tests: model/schema/parse/emit
// round-trip/measure/undo/event stub.  Pure C++, no UI.
#include <cmath>
#include <cstdio>
#include <string>

#include "../src/designer/designer.h"

using namespace tiehuxer::designer;

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg)                                       \
  do {                                                         \
    ++checks;                                                  \
    if (!(cond)) {                                             \
      ++failures;                                              \
      std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); \
    }                                                          \
  } while (0)

static bool Near(double a, double b) { return std::fabs(a - b) < 0.01; }

// Real template source: research/tiecode-sample-20261220 sample
// project 源代码/初始代码.t (original 结绳-generated declaration
// region, annotations above the class included on purpose: bytes
// outside the region must survive untouched).
static const char* kSample = R"TIE(@附加清单.组件配置([[zhujian="1245"]])
@附加清单.URI关联([[uri]])
@附加清单.文件关联([[file]])
@附加清单.组件属性([[zjsx="dfgh"]])
@附加清单([[<manifest fujiaqingd="fgghh" />]])
类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1})
	变量 滚动布局1: 滚动布局
	@组件配置(父布局 = 滚动布局1, {})
	变量 线性布局1: 线性布局
	@组件配置(父布局 = 线性布局1, {})
	变量 文本框1: 文本框
	@组件配置(父布局 = 线性布局1, {})
	变量 图片框1: 图片框
	@组件配置(父布局 = 线性布局1, {})
	变量 下拉列表框1: 下拉列表框
	@组件配置(父布局 = 线性布局1, {})
	变量 按钮1: 按钮
	
	事件 启动窗口:创建完毕()
		申请所有权限()
		弹出提示("你好，结绳！")
	结束 事件
	
结束 类
)TIE";

static std::string PrefixOf(const std::string& text) {
  const std::size_t pos = text.find("\t@组件配置");
  return pos == std::string::npos ? text : text.substr(0, pos);
}
static std::string SuffixOf(const std::string& text) {
  const std::size_t pos = text.rfind("变量 按钮1: 按钮");
  if (pos == std::string::npos) return "";
  const std::size_t eol = text.find('\n', pos);
  return eol == std::string::npos ? "" : text.substr(eol);
}

int main() {
  // ---- schema counts (research §3: 202 props / ~79 events) ----
  const SchemaStats stats = DesignerSchemaStats();
  CHECK(stats.prop_names == 202, "schema: 202 writable property names");
  CHECK(stats.event_names == 79, "schema: 79 virtual event names");
  CHECK(stats.layout_prop_names == 29, "schema: 29 layout property names");
  CHECK(stats.classes >= 80, "schema: component classes scanned");

  // ---- phase-1 registry: 5 layouts + 15 controls ----
  const auto& components = DesignerComponents();
  CHECK(components.size() == 20, "registry: 20 phase-1 components");
  int layouts = 0;
  bool all_known = true;
  for (const ComponentInfo& info : components) {
    if (info.is_layout) ++layouts;
    if (!info.known || !info.phase1) all_known = false;
  }
  CHECK(layouts == 5, "registry: 5 layouts");
  CHECK(all_known, "registry: every phase-1 kind exists in schema");
  CHECK(IsLayoutKind("线性布局") && !IsLayoutKind("按钮"),
        "registry: layout detection via inheritance");
  CHECK(KindInherits("按钮", "文本框") && KindInherits("按钮", "可视化组件"),
        "registry: inheritance chain");
  CHECK(!LookupComponent("画板").phase1 && LookupComponent("画板").known,
        "registry: phase-2 kind known but not in palette");
  CHECK(!LookupComponent("不存在的组件").known, "registry: unknown kind");

  // Inherited props/events merge through the chain.
  CHECK(FindProp("按钮", "内容", false, "").has_value(),
        "schema: 按钮 inherits 内容 from 文本框");
  CHECK(FindProp("按钮", "宽度", false, "").has_value(),
        "schema: 按钮 inherits 宽度 from 可视化组件");
  CHECK(FindProp("文本框", "字体颜色", false, "")->editor ==
            EditorKind::Color,
        "schema: 字体颜色 is a color editor (整数 ARGB, P4-12)");
  CHECK(FindProp("文本框", "可视", false, "")->editor ==
            EditorKind::Boolean,
        "schema: 可视 is boolean");
  CHECK(FindProp("按钮", "权重", true, "线性布局").has_value(),
        "schema: $权重 from 线性布局 @布局属性");
  CHECK(!FindProp("按钮", "权重", true, "相对布局").has_value(),
        "schema: $权重 not offered under 相对布局");
  CHECK(FindProp("按钮", "位于布局底部", true, "相对布局").has_value(),
        "schema: relative rules offered under 相对布局");
  CHECK(FindEvent("按钮", "被单击").has_value(),
        "schema: 按钮 inherits 被单击");
  CHECK(FindEvent("文本框", "内容被改变").has_value(),
        "schema: 文本框 内容被改变");
  CHECK(FindEvent("启动窗口", "创建完毕").has_value() ||
            FindEvent("窗口组件", "创建完毕").has_value(),
        "schema: 创建完毕 virtual event scanned");

  // Color literal helpers (signed ARGB decimal is the emission).
  CHECK(ArgbToHex(-65536) == "#FFFF0000", "color: argb to hex");
  CHECK(HexToArgb("#FFFF0000") == std::optional<long long>(-65536),
        "color: hex to signed argb");
  CHECK(HexToArgb("#FF0000") == std::optional<long long>(-65536),
        "color: RRGGBB gains FF alpha");
  CHECK(!HexToArgb("#XYZ").has_value(), "color: invalid hex rejected");

  // ---- parse the real sample ----
  Document doc = Document::Parse(kSample);
  CHECK(doc.ok(), "parse: sample ok");
  CHECK(doc.class_name() == "启动窗口", "parse: window class located");
  CHECK(doc.nodes().size() == 6, "parse: 6 nodes");
  CHECK(doc.Root() && doc.Root()->id == "滚动布局1", "parse: root");
  const Node* button = doc.FindNode("按钮1");
  CHECK(button && button->kind == "按钮" &&
            button->parent_id == "线性布局1",
        "parse: button parent/kind");
  const Node* root = doc.Root();
  CHECK(root && root->Get("宽度") &&
            root->Get("宽度")->integer == -1,
        "parse: root 宽度=-1 fill");
  CHECK(doc.diagnostics().empty(), "parse: sample has no diagnostics");
  CHECK(!doc.dirty(), "parse: fresh document not dirty");

  // Unmodified emit is byte-identical to the source.
  CHECK(doc.Emit() == kSample, "emit: unmodified sample byte-identical");
  CHECK(doc.EmitVerified().has_value() &&
            *doc.EmitVerified() == kSample,
        "emit: verified round-trip byte-identical");

  // Modify one property: only that declaration changes; bytes
  // outside the region are untouched.
  std::string error;
  CHECK(doc.SetProp("按钮1", "内容", Value::TextOf("确定"), false, &error),
        "edit: set button 内容");
  const std::string edited = doc.Emit();
  CHECK(PrefixOf(edited) == PrefixOf(kSample),
        "emit: prefix outside region byte-identical");
  CHECK(SuffixOf(edited) == SuffixOf(kSample),
        "emit: suffix (event body) byte-identical");
  CHECK(edited.find("内容 = [[确定]]") != std::string::npos,
        "emit: text value uses [[...]] long text");
  CHECK(edited.find("\t@组件配置(父布局 = 线性布局1, {})\n\t变量 文本框1: 文本框") !=
            std::string::npos,
        "emit: unmodified node reuses original span verbatim");
  const auto verified = doc.EmitVerified(&error);
  CHECK(verified.has_value(), "emit: edited round-trip verified");
  Document reparsed = Document::Parse(*verified);
  CHECK(reparsed.FindNode("按钮1")->Get("内容")->text == "确定",
        "round-trip: edited value survives reparse");

  // Undo/redo restore model and dirty state.
  CHECK(doc.CanUndo() && doc.Undo(), "undo: step back");
  CHECK(doc.Emit() == kSample, "undo: back to original bytes");
  CHECK(doc.Redo(), "redo: step forward");
  CHECK(doc.FindNode("按钮1")->Get("内容").has_value(), "redo: value back");
  CHECK(doc.Undo(), "undo: again");

  // Add / move / remove / rename.
  const std::string added = doc.AddNode("编辑框", "线性布局1", &error);
  CHECK(added == "编辑框1", "add: generated unique name");
  CHECK(doc.EmitVerified().has_value(), "add: round-trip verified");
  CHECK(doc.MoveNode(added, "线性布局1", 0, &error), "move: to front");
  CHECK(doc.ChildrenOf("线性布局1").front()->id == added,
        "move: sibling order updated");
  CHECK(doc.EmitVerified().has_value(), "move: round-trip verified");
  CHECK(doc.RenameNode(added, "输入框", &error), "rename: node");
  CHECK(doc.FindNode("输入框") != nullptr, "rename: new id present");
  CHECK(doc.CountOutsideReferences("按钮1") == 0,
        "rename: outside references counted (none for 按钮1)");
  CHECK(doc.RemoveNode("输入框", &error), "remove: node");
  CHECK(doc.Emit() == kSample, "remove: original bytes restored");
  CHECK(!doc.AddNode("文本框", "按钮1", &error).empty() == false,
        "add: non-layout parent refused");
  CHECK(doc.AddNode("按钮", "滚动布局1", &error).empty(),
        "add: scroll layout single-child rule enforced");
  CHECK(!error.empty(), "add: refusal is named");

  // Property deletion (P4-8) and schema guard.
  CHECK(doc.SetProp("文本框1", "字体大小", Value::Int(20)), "edit: font");
  CHECK(doc.RemoveProp("文本框1", "字体大小"), "edit: delete property");
  CHECK(doc.Emit() == kSample, "edit: deletion restores bytes");
  CHECK(!doc.SetProp("文本框1", "不存在的属性", Value::Int(1), false,
                     &error),
        "edit: schema-less property refused");

  // ---- unknown property / kind / raw expression preservation ----
  const char* kUnknown = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1})
	变量 线性布局1: 线性布局
	@组件配置(父布局 = 线性布局1, {内容 = [[你好]], 神秘属性 = 42, 宽度 = 某变量 + 10})
	变量 文本框1: 文本框
	@组件配置(父布局 = 线性布局1, {自定义值 = [[x]]})
	变量 我的组件1: 我的自定义组件
	事件 启动窗口:创建完毕()
	结束 事件
结束 类
)TIE";
  Document unknown = Document::Parse(kUnknown);
  CHECK(unknown.ok() && unknown.nodes().size() == 3, "unknown: parsed");
  const Node* text_node = unknown.FindNode("文本框1");
  CHECK(text_node && text_node->Find("神秘属性") &&
            text_node->Find("神秘属性")->unknown,
        "unknown: schema-less property marked unknown");
  CHECK(text_node && text_node->Find("宽度") &&
            text_node->Find("宽度")->value.kind == ValueKind::Raw,
        "unknown: expression value kept raw");
  CHECK(!unknown.SetProp("文本框1", "神秘属性", Value::Int(1), false,
                         &error),
        "unknown: unknown property read-only for set");
  CHECK(!unknown.RemoveProp("文本框1", "神秘属性", false, &error),
        "unknown: unknown property read-only for delete");
  CHECK(unknown.Emit() == kUnknown,
        "unknown: unmodified emit byte-identical");
  CHECK(unknown.SetProp("文本框1", "内容", Value::TextOf("改了")),
        "unknown: known property still editable");
  const std::string unknown_edited = unknown.Emit();
  CHECK(unknown_edited.find("神秘属性 = 42") != std::string::npos,
        "unknown: unknown property preserved after sibling edit");
  CHECK(unknown_edited.find("宽度 = 某变量 + 10") != std::string::npos,
        "unknown: raw expression preserved after sibling edit");
  CHECK(unknown.EmitVerified().has_value(),
        "unknown: round-trip verified with unknowns");

  // ---- conflict detection ----
  CHECK(!doc.HasExternalChange(kSample), "conflict: same text no conflict");
  CHECK(doc.HasExternalChange(std::string(kSample) + "\n// 外部改动"),
        "conflict: external change detected");

  // ---- empty document: create root into a bare window class ----
  const char* kBare = R"TIE(类 启动窗口 : 窗口
	事件 启动窗口:创建完毕()
	结束 事件
结束 类
)TIE";
  Document bare = Document::Parse(kBare);
  CHECK(bare.ok() && bare.nodes().empty(), "bare: no declarations yet");
  CHECK(bare.AddNode("线性布局", "", &error) == "线性布局1",
        "bare: root created");
  CHECK(bare.AddNode("按钮", "线性布局1", &error) == "按钮1",
        "bare: child created");
  const auto bare_emitted = bare.EmitVerified(&error);
  CHECK(bare_emitted.has_value(), "bare: round-trip verified");
  CHECK(bare_emitted->find("事件 启动窗口:创建完毕()") !=
            std::string::npos,
        "bare: event body preserved");
  Document bare_reparsed = Document::Parse(*bare_emitted);
  CHECK(bare_reparsed.nodes().size() == 2 &&
            bare_reparsed.Root()->kind == "线性布局",
        "bare: reparse sees created tree");

  // ---- constraint validation ----
  const char* kBad = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {})
	变量 滚动布局1: 滚动布局
	@组件配置(父布局 = 滚动布局1, {})
	变量 文本框1: 文本框
	@组件配置(父布局 = 滚动布局1, {})
	变量 文本框2: 文本框
结束 类
)TIE";
  Document bad = Document::Parse(kBad);
  bool scroll_rule = false;
  for (const Diagnostic& d : bad.Validate())
    if (d.message.find("滚动布局只能有一个子组件") != std::string::npos)
      scroll_rule = true;
  CHECK(scroll_rule, "validate: scroll single-child rule reported");

  // ---- event stub (shared with 添加事件/方法) ----
  EventStubResult stub =
      MakeEventStub(kSample, "启动窗口", "按钮1", "按钮", "被单击");
  CHECK(stub.ok && !stub.already_exists, "stub: generated for 按钮1");
  CHECK(stub.stub_text.find("事件 按钮1:被单击()") != std::string::npos,
        "stub: header form matches sample events");
  std::string with_stub = kSample;
  with_stub.insert(stub.insert_pos, stub.stub_text);
  CHECK(with_stub.find("\t事件 按钮1:被单击()") <
            with_stub.rfind("结束 类"),
        "stub: inserted inside class body");
  EventStubResult again =
      MakeEventStub(with_stub, "启动窗口", "按钮1", "按钮", "被单击");
  CHECK(again.ok && again.already_exists, "stub: existing detected");
  EventStubResult typed = MakeEventStub(kSample, "启动窗口", "文本框1",
                                        "文本框", "被触摸");
  CHECK(typed.ok &&
            typed.stub_text.find("来源事件: 触摸事件") !=
                std::string::npos &&
            typed.stub_text.find("返回 假") != std::string::npos,
        "stub: params and return default from schema");
  EventStubResult bogus =
      MakeEventStub(kSample, "启动窗口", "按钮1", "按钮", "不存在的事件");
  CHECK(!bogus.ok && !bogus.error.empty(), "stub: unknown event refused");

  // ---- measure: linear vertical + weight + fill/wrap ----
  const char* kLinear = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1, 纵向布局 = 真})
	变量 线性布局1: 线性布局
	@组件配置(父布局 = 线性布局1, {宽度 = -1, 高度 = 100})
	变量 文本框1: 文本框
	@组件配置(父布局 = 线性布局1, {宽度 = -2, 高度 = -2, $权重 = 1})
	变量 按钮1: 按钮
	@组件配置(父布局 = 线性布局1, {宽度 = -2, 高度 = -2, $权重 = 3})
	变量 按钮2: 按钮
结束 类
)TIE";
  Document linear = Document::Parse(kLinear);
  MeasureResult measured = Measure(linear, 360, 640);
  const MeasuredNode* m_root = measured.Find("线性布局1");
  CHECK(m_root && Near(m_root->rect.w, 360) && Near(m_root->rect.h, 640),
        "measure: root fills viewport (-1/-1)");
  const MeasuredNode* m_text = measured.Find("文本框1");
  CHECK(m_text && Near(m_text->rect.w, 360) && Near(m_text->rect.h, 100),
        "measure: fixed height, fill width");
  const MeasuredNode* m_b1 = measured.Find("按钮1");
  const MeasuredNode* m_b2 = measured.Find("按钮2");
  CHECK(m_b1 && Near(m_b1->rect.y, 100) && Near(m_b1->rect.h, 135),
        "measure: weight 1 takes 1/4 of remainder");
  CHECK(m_b2 && Near(m_b2->rect.y, 235) && Near(m_b2->rect.h, 405),
        "measure: weight 3 takes 3/4 of remainder");
  CHECK(m_b1 && m_b1->rect.w >= 88, "measure: wrap width intrinsic");

  // Margins + padding.
  const char* kMargins = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1, 内边距 = 16})
	变量 线性布局1: 线性布局
	@组件配置(父布局 = 线性布局1, {宽度 = 100, 高度 = 50, $左外边距 = 8, $上外边距 = 4})
	变量 文本框1: 文本框
结束 类
)TIE";
  Document margins = Document::Parse(kMargins);
  MeasureResult mm = Measure(margins, 360, 640);
  const MeasuredNode* m_child = mm.Find("文本框1");
  CHECK(m_child && Near(m_child->rect.x, 24) && Near(m_child->rect.y, 20),
        "measure: padding + margins offset child");

  // Relative rules.
  const char* kRelative = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1})
	变量 相对布局1: 相对布局
	@组件配置(父布局 = 相对布局1, {ID = 1, 宽度 = 100, 高度 = 50})
	变量 文本框1: 文本框
	@组件配置(父布局 = 相对布局1, {宽度 = 80, 高度 = 40, $位于某组件之下 = 1, $位于布局右边 = 真})
	变量 按钮1: 按钮
	@组件配置(父布局 = 相对布局1, {宽度 = 60, 高度 = 30, $位于布局中间 = 真})
	变量 文本框2: 文本框
结束 类
)TIE";
  Document relative = Document::Parse(kRelative);
  MeasureResult rm = Measure(relative, 360, 640);
  const MeasuredNode* r_button = rm.Find("按钮1");
  CHECK(r_button && Near(r_button->rect.x, 280) &&
            Near(r_button->rect.y, 50),
        "measure: relative below + align right");
  const MeasuredNode* r_center = rm.Find("文本框2");
  CHECK(r_center && Near(r_center->rect.x, 150) &&
            Near(r_center->rect.y, 305),
        "measure: relative center");

  // Adaptive coordinates + percent size; frame stacking for
  // phase-2 containers; scroll child wraps along the axis.
  const char* kAdaptive = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1})
	变量 自适应布局1: 自适应布局
	@组件配置(父布局 = 自适应布局1, {横坐标 = 40, 纵坐标 = 60, 宽度 = [[50%]], 高度 = 30})
	变量 文本框1: 文本框
结束 类
)TIE";
  Document adaptive = Document::Parse(kAdaptive);
  MeasureResult am = Measure(adaptive, 360, 640);
  const MeasuredNode* a_child = am.Find("文本框1");
  CHECK(a_child && Near(a_child->rect.x, 40) && Near(a_child->rect.y, 60) &&
            Near(a_child->rect.w, 180),
        "measure: adaptive coords + percent width");

  MeasureResult sample_measured = Measure(doc, 360, 640);
  const MeasuredNode* s_linear = sample_measured.Find("线性布局1");
  const MeasuredNode* s_button = sample_measured.Find("按钮1");
  CHECK(s_linear && Near(s_linear->rect.w, 360),
        "measure: scroll child fills cross axis");
  CHECK(s_button && s_button->rect.x > 0,
        "measure: sample children stacked (horizontal default row "
        "still places every child)");
  CHECK(sample_measured.nodes.size() == 6, "measure: all nodes placed");

  // Alternate argument order ({...} first), enum value, color
  // literal emission as signed ARGB decimal.
  const char* kAlt = R"TIE(类 启动窗口 : 窗口
	@组件配置({宽度 = -1, 高度 = -1}, 根布局 = 真)
	变量 线性布局1: 线性布局
	@组件配置({内容 = [[标题]], 对齐方式 = 对齐方式.居中, 字体颜色 = -65536}, 父布局 = 线性布局1)
	变量 文本框1: 文本框
结束 类
)TIE";
  Document alt = Document::Parse(kAlt);
  CHECK(alt.ok() && alt.Root() && alt.Root()->id == "线性布局1",
        "alt-order: root parsed with table first");
  const Node* alt_text = alt.FindNode("文本框1");
  CHECK(alt_text && alt_text->parent_id == "线性布局1",
        "alt-order: parent parsed with table first");
  CHECK(alt_text && alt_text->Get("对齐方式") &&
            alt_text->Get("对齐方式")->kind == ValueKind::EnumRef,
        "alt-order: enum reference value");
  CHECK(alt.Emit() == kAlt, "alt-order: unmodified byte-identical");
  CHECK(alt.SetProp("文本框1", "字体颜色",
                    Value::Int(*HexToArgb("#FF00FF00"))),
        "color: set via hex conversion");
  CHECK(alt.Emit().find("字体颜色 = -16711936") != std::string::npos,
        "color: emitted as signed ARGB decimal");
  CHECK(alt.EmitVerified().has_value(), "color: round-trip verified");
  const auto visibility = FindProp("文本框", "可视状态", false, "");
  CHECK(visibility && visibility->editor == EditorKind::Enum &&
            visibility->enum_options.size() == 3,
        "schema: 可视状态 enum options from static constants");


  // ---- generic metadata registry (user 2026-12-24): a brand-new
  // UI library appears by shipping 组件元数据.json only; the host
  // has no component table for it.  Fake lib + HUI-shaped entries.
  {
    const char* kFakeMeta = R"JSON({
      "schema版本": 1,
      "配置表特殊键": ["父布局", "根布局", "标识", "语义标识"],
      "预览令牌": {"主色": "#6750A4", "主色上文字": "#FFFFFF",
                   "文字色": "#1C1B1F", "圆角": 20},
      "组件注册表": [
        {"种": "假纵向布局", "名": "假纵向布局", "分组": "布局",
         "父类": "假布局基类", "容器": true, "可拖放": true,
         "布局": "纵向",
         "属性schema": [
           {"名": "宽度", "类型": "小数", "通道": "自身", "默认值": -2,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "高度", "类型": "小数", "通道": "自身", "默认值": -2,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "内边距", "类型": "小数", "通道": "自身", "默认值": 0,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "间距", "类型": "小数", "通道": "自身", "默认值": 0,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "主轴对齐", "类型": "枚举", "通道": "自身", "默认值": 0,
            "分组": "布局", "可设计": true, "可写": true,
            "可选值": [{"值": "0", "标签": "开始"},
                       {"值": "1", "标签": "居中"}]}],
         "事件集": []},
        {"种": "假按钮", "名": "假按钮", "分组": "按钮",
         "预览形态": {"形态": "按钮", "圆角": 24},
         "父类": "假组件基类", "容器": false, "可拖放": true,
         "属性schema": [
           {"名": "宽度", "类型": "小数", "通道": "自身", "默认值": -2,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "高度", "类型": "小数", "通道": "自身", "默认值": -2,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "权重", "类型": "小数", "通道": "父", "默认值": 0,
            "分组": "布局", "可设计": true, "可写": true},
           {"名": "文本", "类型": "文本", "通道": "自身", "默认值": "",
            "分组": "内容", "可设计": true, "可写": true},
           {"名": "可见", "类型": "逻辑型", "通道": "自身",
            "默认值": true, "分组": "通用", "可设计": true,
            "可写": true}],
         "事件集": [{"名": "被假单击", "签名": "被假单击()"}]},
        {"种": "假文本", "名": "假文本", "分组": "展示",
         "父类": "假组件基类", "容器": false, "可拖放": true,
         "属性schema": [
           {"名": "文本", "类型": "文本", "通道": "自身", "默认值": "",
            "分组": "内容", "可设计": true, "可写": true},
           {"名": "字号", "类型": "小数", "通道": "自身", "默认值": 15,
            "分组": "内容", "可设计": true, "可写": true}],
         "事件集": []},
        {"种": "假输入", "名": "假输入", "分组": "输入",
         "父类": "假组件基类", "容器": false, "可拖放": true,
         "属性schema": [
           {"名": "标签", "类型": "文本", "通道": "自身", "默认值": "",
            "分组": "内容", "可设计": true, "可写": true},
           {"名": "提示文本", "类型": "文本", "通道": "自身",
            "默认值": "", "分组": "内容", "可设计": true,
            "可写": true}],
         "事件集": []},
        {"种": "假开关", "名": "假开关", "分组": "选择",
         "父类": "假组件基类", "容器": false, "可拖放": true,
         "属性schema": [
           {"名": "文本", "类型": "文本", "通道": "自身", "默认值": "",
            "分组": "内容", "可设计": true, "可写": true},
           {"名": "选中", "类型": "逻辑型", "通道": "自身",
            "默认值": false, "分组": "内容", "可设计": true,
            "可写": true}],
         "事件集": []}
      ]})JSON";
    std::string meta_error;
    CHECK(LoadComponentMetadata("假新库", kFakeMeta, &meta_error),
          "metadata: fake new lib loads");
    // dualschema1224 device regression: re-opening the designer
    // reloads the same library; its own kinds must not read as a
    // basic-library conflict.  Other-lib and basic kinds still do.
    CHECK(LoadComponentMetadata("假新库", kFakeMeta, &meta_error),
          "metadata: same lib reloads (designer re-open)");
    CHECK(!LoadComponentMetadata("另一库", kFakeMeta, &meta_error),
          "metadata: other lib same kind refused");
    CHECK(!LoadComponentMetadata(
              "撞基本库",
              "{\"组件注册表\":[{\"种\":\"文本框\"}]}", &meta_error),
          "metadata: basic kind refused");
    const auto palette = MetadataComponents({"假新库"});
    CHECK(palette.size() == 5 && palette[0].kind == "假纵向布局",
          "metadata: palette auto-appears from JSON only");
    CHECK(IsLayoutKind("假纵向布局") && IsKnownKind("假按钮"),
          "metadata: container/known from JSON");
    CHECK(FindProp("假按钮", "文本", false, "").has_value() &&
              FindProp("假按钮", "标识", false, "").has_value() &&
              FindEvent("假按钮", "被假单击").has_value(),
          "metadata: props/special-key/event from JSON");
    const char* kFakeSrc = R"TIE(类 启动窗口 : 假窗口
	@组件配置({间距 = 10, 内边距 = 20}, 根布局 = 真)
	变量 主布局: 假纵向布局
	@组件配置({文本 = [[你好]], 标识 = [[fake.hello]]}, 父布局 = 主布局)
	变量 按钮甲: 假按钮
	@组件配置({文本 = [[世界]]}, 父布局 = 主布局)
	变量 按钮乙: 假按钮
结束 类
)TIE";
    Document fake = Document::Parse(kFakeSrc, {"假新库"});
    CHECK(fake.metadata_mode() && fake.nodes().size() == 3,
          "metadata: document adopts registry");
    CHECK(fake.Emit() == kFakeSrc,
          "metadata: unmodified byte-identical");
    const MeasureResult fm = Measure(fake, 360, 640);
    const MeasuredNode* fa = fm.Find("按钮甲");
    const MeasuredNode* fb = fm.Find("按钮乙");
    CHECK(fa && fb && Near(fa->rect.x, 20) && Near(fa->rect.y, 20) &&
              fb->rect.y > fa->rect.y + fa->rect.h &&
              Near(fb->rect.y - (fa->rect.y + fa->rect.h), 10),
          "metadata: vertical layout + padding + gap measured");
    CHECK(!fa->placeholder, "metadata: not placeholder");
    std::string add_error;
    CHECK(fake.AddNode("按钮", "主布局", &add_error).empty(),
          "metadata: basic kind refused (防混加)");
    const std::string added = fake.AddNode("假按钮", "主布局", &add_error);
    CHECK(!added.empty(), "metadata: add from palette kind");
    CHECK(fake.SetProp(added, "文本", Value::TextOf("新按钮")),
          "metadata: set prop from JSON schema");
    CHECK(fake.SetProp(added, "权重", Value::Int(1), true),
          "metadata: parent-channel prop");
    const auto emitted = fake.EmitVerified(&add_error);
    CHECK(emitted && emitted->find("权重 = 1") != std::string::npos &&
              emitted->find("$权重") == std::string::npos &&
              emitted->find("@组件配置({") != std::string::npos,
          "metadata: table-first emit, bare parent channel");
    // Preview fidelity (user 2026-12-24): metadata text wraps at
    // the offered width with height by lines at its real 字号,
    // labelled input stacks label over field, switch reserves
    // track width.  Generic by group, fake lib included.
    const char* kPreviewSrc = R"TIE(类 启动窗口 : 假窗口
	@组件配置({间距 = 16, 内边距 = 24}, 根布局 = 真)
	变量 主布局: 假纵向布局
	@组件配置({文本 = [[你好，假库！]], 字号 = 28}, 父布局 = 主布局)
	变量 标题: 假文本
	@组件配置({文本 = [[纯 .t 组件库，声明式布局，长按菜单进入布局设计可视化编辑。]], 字号 = 15}, 父布局 = 主布局)
	变量 说明: 假文本
	@组件配置({标签 = [[名字]], 提示文本 = [[输入你的名字]]}, 父布局 = 主布局)
	变量 输入: 假输入
	@组件配置({文本 = [[开关示例]], 选中 = 假}, 父布局 = 主布局)
	变量 开关: 假开关
结束 类
)TIE";
    Document preview = Document::Parse(kPreviewSrc, {"假新库"});
    const MeasureResult pm = Measure(preview, 412, 915);
    const MeasuredNode* title = pm.Find("标题");
    const MeasuredNode* desc = pm.Find("说明");
    const MeasuredNode* input = pm.Find("输入");
    const MeasuredNode* sw = pm.Find("开关");
    CHECK(title && title->rect.h >= 38 && title->rect.x == 24,
          "preview: title at real font size, left aligned");
    CHECK(desc && desc->rect.w <= 412 - 48 && desc->rect.h >= 40,
          "preview: long text wraps, height by lines");
    CHECK(input && input->rect.h >= 76 && input->rect.w >= 220,
          "preview: labelled input stacks label over field");
    CHECK(sw && sw->rect.w >= 120 && sw->rect.h == 40,
          "preview: switch text plus track width");
    const PreviewSpec fake_spec = PreviewForKind("假按钮");
    CHECK(fake_spec.shape == "按钮" && fake_spec.tokens.primary &&
              (*fake_spec.tokens.primary & 0xFFFFFF) == 0x6750A4 &&
              fake_spec.tokens.corner == 24,
          "preview: declared tokens/shape from metadata");
    CHECK(PreviewForKind("假文本").shape == "文本" &&
              PreviewForKind("文本框").shape == "文本" &&
              PreviewForKind("按钮").shape == "按钮",
          "preview: group/basic shape fallback");
    Document basic = Document::Parse(kSample);
    CHECK(basic.AddNode("假按钮", "线性布局1", &add_error).empty(),
          "metadata: metadata kind refused in basic document");
    ClearComponentMetadata("假新库");
    CHECK(!IsKnownKind("假按钮"), "metadata: clear removes registry");
  }

  // ---- unified registry: plugin component sources (2026-12-27)
  // Same registry as rope metadata + basic library; plugin kinds
  // overlay both document modes, conflicts named + excluded,
  // clear (disable/uninstall) removes them.
  {
    auto star_decl = [] {
      ComponentSourceDecl decl;
      decl.kind = "星级评分";
      decl.title = "星级评分";
      decl.category = "选择";
      decl.preview_shape = "评分";
      decl.preview_tokens.primary = HexToArgb("#F9A825");
      PropSchema stars;
      stars.name = "星数";
      stars.type = "整数";
      stars.group = "内容";
      stars.editor = EditorKind::Integer;
      stars.default_value = Value::Int(3);
      decl.props.push_back(stars);
      EventSchema changed;
      changed.name = "星数改变";
      changed.params = "星数: 整数";
      decl.events.push_back(changed);
      return decl;
    };
    std::vector<std::string> conflicts;
    const std::string source = LoadPluginComponents(
        "example.star-rating", {star_decl()}, &conflicts);
    CHECK(source == "plugin:example.star-rating" && conflicts.empty() &&
              IsPluginKind("星级评分") && IsKnownKind("星级评分"),
          "plugin: component loads into unified registry");
    CHECK(FindProp("星级评分", "星数", false, "").has_value() &&
              FindEvent("星级评分", "星数改变").has_value() &&
              FindEvent("星级评分", "星数改变")->params == "星数: 整数",
          "plugin: prop/event schema from declaration");
    const PreviewSpec star_spec = PreviewForKind("星级评分");
    CHECK(star_spec.shape == "评分" && star_spec.tokens.primary &&
              (*star_spec.tokens.primary & 0xFFFFFF) == 0xF9A825,
          "plugin: preview shape/tokens from declaration");
    // Basic document: palette merges plugin into 选择, add+emit
    // keeps basic marker-first form, round-trip verifies.
    Document basic = Document::Parse(kSample, {}, {source});
    CHECK(!basic.metadata_mode(), "plugin: overlay keeps basic mode");
    bool in_palette = false;
    for (const ComponentInfo& info : basic.Palette())
      if (info.kind == "星级评分" && info.category == "选择")
        in_palette = true;
    CHECK(in_palette && basic.Palette().size() == 21,
          "plugin: palette merges into basic categories");
    std::string add_error;
    const std::string added =
        basic.AddNode("星级评分", "线性布局1", &add_error);
    CHECK(!added.empty() &&
              basic.SetProp(added, "星数", Value::Int(5)),
          "plugin: add node + set declared prop");
    const auto emitted = basic.EmitVerified(&add_error);
    CHECK(emitted &&
              emitted->find("@组件配置(父布局 = 线性布局1, {星数 = 5})") !=
                  std::string::npos,
          "plugin: marker-first emit, round-trip verified");
    // Not enabled for this document: named refusal.
    Document gated = Document::Parse(kSample);
    CHECK(gated.AddNode("星级评分", "线性布局1", &add_error).empty() &&
              add_error.find("未启用") != std::string::npos,
          "plugin: kind refused when plugin not enabled");
    // Conflicts: basic kind, rope kind, other plugin, in-plugin
    // duplicate -- each excluded + named, the rest still load.
    ComponentSourceDecl basic_clash = star_decl();
    basic_clash.kind = "按钮";
    ComponentSourceDecl dup = star_decl();
    dup.kind = "插件独有件";
    conflicts.clear();
    LoadPluginComponents("example.clash",
                         {basic_clash, star_decl(), dup, dup},
                         &conflicts);
    CHECK(conflicts.size() == 3 && IsKnownKind("插件独有件") &&
              RegistryOfKind("星级评分") == source,
          "plugin: basic/other-plugin/duplicate conflicts named");
    CHECK(conflicts[0].find("基本库") != std::string::npos &&
              conflicts[1].find("example.star-rating") !=
                  std::string::npos &&
              conflicts[2].find("插件内重名") != std::string::npos,
          "plugin: conflict messages name the other source");
    const char* kRopeMeta =
        "{\"组件注册表\":[{\"种\":\"绳包件\",\"分组\":\"展示\","
        "\"容器\":true,\"可拖放\":true,\"布局\":\"纵向\","
        "\"属性schema\":[],\"事件集\":[]}]}";
    std::string meta_error;
    CHECK(LoadComponentMetadata("示例绳包", kRopeMeta, &meta_error),
          "plugin: rope source loads beside plugin sources");
    ComponentSourceDecl rope_clash = star_decl();
    rope_clash.kind = "绳包件";
    conflicts.clear();
    LoadPluginComponents("example.clash2", {rope_clash}, &conflicts);
    CHECK(conflicts.size() == 1 &&
              conflicts[0].find("绳包「示例绳包」") != std::string::npos &&
              RegistryOfKind("绳包件") == "示例绳包",
          "plugin: rope kind wins, plugin component excluded");
    // Metadata document: plugin overlay still addable, library
    // kinds still refused from basic, emit form per kind.
    const char* kMetaSrc = R"TIE(类 启动窗口 : 假窗口
	@组件配置({间距 = 10}, 根布局 = 真)
	变量 主布局: 绳包件
结束 类
)TIE";
    Document meta = Document::Parse(kMetaSrc, {"示例绳包"}, {source});
    CHECK(meta.metadata_mode() &&
              !meta.AddNode("星级评分", "主布局", &add_error).empty(),
          "plugin: overlay addable in metadata document");
    CHECK(meta.AddNode("按钮", "主布局", &add_error).empty(),
          "plugin: basic kind still refused in metadata document");
    // Disable/uninstall: clear removes every plugin source.
    ClearPluginComponentSources();
    CHECK(!IsKnownKind("星级评分") && !IsKnownKind("插件独有件") &&
              IsKnownKind("绳包件"),
          "plugin: clear removes plugin sources only");
    ClearComponentMetadata("示例绳包");
  }

  // ---- slim metadata (2026-12-26): 公共属性schema merge,
  // 顶点引用 rebuild from sibling 组件.t, envelope library
  // data injection; old inline form still loads; dangling
  // reference fails by name.
  {
    const char* kSlimMeta = R"JSON({
      "schema版本": 1,
      "配置表特殊键": ["父布局", "根布局", "标识", "语义标识"],
      "公共属性schema": {
        "前段": [
          {"名": "宽度", "类型": "小数", "通道": "自身", "默认值": -2,
           "分组": "通用", "可设计": true, "可写": true,
           "声明于": "绘制组件基类"},
          {"名": "高度", "类型": "小数", "通道": "自身", "默认值": -2,
           "分组": "通用", "可设计": true, "可写": true,
           "声明于": "绘制组件基类"},
          {"名": "可见", "类型": "逻辑型", "通道": "自身",
           "默认值": true, "分组": "通用", "可设计": true,
           "可写": true, "声明于": "绘制组件基类"}],
        "后段": [
          {"名": "选中", "类型": "逻辑型", "通道": "自身",
           "默认值": false, "分组": "状态", "可设计": true,
           "可写": true, "声明于": "绘制组件基类"},
          {"名": "绑定进度", "类型": "小数", "通道": "自身",
           "默认值": 0.0, "分组": "动画", "可设计": true,
           "可写": true, "声明于": "绘制组件基类"}]},
      "绘制库": {"tokens": {"light": {"primary": "#2F6FEDFF"}},
                 "textStyles": {"button-text": {"fontSize": 16}}},
      "组件注册表": [
        {"种": "瘦按钮", "名": "瘦按钮", "分组": "绘制",
         "父类": "绘制组件基类", "容器": false, "可拖放": true,
         "公共属性段": ["前段", "后段"],
         "属性schema": [
           {"名": "文字", "类型": "文本", "通道": "自身",
            "默认值": "确定", "分组": "绘制", "可设计": true,
            "可写": true, "声明于": "瘦按钮"}],
         "事件集": [],
         "默认属性": {"宽度": 160, "高度": 72, "可见": true},
         "绘制预览": {"schema": "drawlib-preview/1.3",
           "designSize": [160, 72],
           "layers": [
             {"id": "shape", "kind": "path",
              "顶点引用": [1, 2, 2],
              "顶点变换": [0.5, 10, 2, -4],
              "fill": {"token": "primary"}, "opacity": 1},
             {"id": "label", "kind": "text", "rect": [30, 24, 100, 24],
              "content": "内部文字", "opacity": 1}]}}]})JSON";
    const char* kSlimSource = R"TIE(包名 绘制.瘦库

类 瘦按钮 : 绘制组件基类
	方法 填顶点1()
		变量 顶点别名 : 小数[] = 顶点表1
		顶点别名[0] = 0.0
		顶点别名[1] = 0.0
		顶点别名[2] = 1.0
		顶点别名[3] = 1.0
		顶点别名[4] = 20.0
		顶点别名[5] = 10.0
		顶点别名[6] = 40.0
		顶点别名[7] = 20.0
	结束 方法
	方法 刷新当前表1()
		变量 顶点别名 : 小数[] = 顶点表1
		顶点别名[4] = 999.0
	结束 方法
结束 类
)TIE";
    std::string slim_error;
    CHECK(!LoadComponentMetadata("瘦库", kSlimMeta, &slim_error),
          "slim: dangling vertex ref refused without 组件.t");
    CHECK(slim_error.find("顶点引用无法重建") != std::string::npos,
          "slim: dangling ref named");
    CHECK(LoadComponentMetadata("瘦库", kSlimMeta, &slim_error,
                                kSlimSource),
          "slim: loads with component source");
    const auto slim_width = FindProp("瘦按钮", "宽度", false, "");
    CHECK(slim_width && slim_width->default_value &&
              slim_width->default_value->integer == 160,
          "slim: common 前段 width default from 默认属性");
    CHECK(FindProp("瘦按钮", "可见", false, "").has_value() &&
              FindProp("瘦按钮", "文字", false, "").has_value() &&
              FindProp("瘦按钮", "选中", false, "").has_value() &&
              FindProp("瘦按钮", "绑定进度", false, "").has_value(),
          "slim: 前段+diff+后段 props merged");
    const std::string slim_scene = PreviewForKind("瘦按钮").scene_json;
    CHECK(slim_scene.find("\"points\":[[20,16],[30,36]]") !=
                  std::string::npos &&
              slim_scene.find("顶点引用") == std::string::npos,
          "slim: points rebuilt with inverse transform");
    CHECK(slim_scene.find("\"tokens\"") != std::string::npos &&
              slim_scene.find("\"textStyles\"") != std::string::npos,
          "slim: envelope tokens/textStyles injected");
    ClearComponentMetadata("瘦库");
    // Old form: inline points + full 属性schema, no source.
    const char* kOldMeta = R"JSON({
      "schema版本": 1,
      "组件注册表": [
        {"种": "旧按钮", "名": "旧按钮", "分组": "绘制",
         "父类": "绘制组件基类", "容器": false, "可拖放": true,
         "属性schema": [
           {"名": "宽度", "类型": "小数", "通道": "自身",
            "默认值": 160, "分组": "通用", "可设计": true,
            "可写": true, "声明于": "绘制组件基类"}],
         "事件集": [],
         "绘制预览": {"schema": "drawlib-preview/1.3",
           "designSize": [160, 72],
           "tokens": {"light": {"primary": "#2F6FEDFF"}},
           "layers": [
             {"id": "shape", "kind": "path",
              "points": [[1, 2], [3, 4]], "opacity": 1}]}}]})JSON";
    CHECK(LoadComponentMetadata("旧库", kOldMeta, &slim_error),
          "slim: old inline metadata loads without source");
    CHECK(PreviewForKind("旧按钮").scene_json.find(
              "\"points\":[[1,2],[3,4]]") != std::string::npos,
          "slim: old inline points preserved");
    ClearComponentMetadata("旧库");
    // Data-driven form (2026-12-26): packed vertex string +
    // template-translated copy rebuild the same points.
    const char* kPackedSource = R"TIE(包名 绘制.瘦库

类 瘦按钮 : 绘制组件基类
	方法 填顶点0()
		描述填顶点(0, [[0,0,1,1,20,10,40,20]])
	结束 方法
	方法 填顶点1()
		填顶点0()
		描述填顶点模板(1, 0, 0.0, 56.0)
	结束 方法
结束 类
)TIE";
    CHECK(LoadComponentMetadata("瘦库", kSlimMeta, &slim_error,
                                kPackedSource),
          "packed: loads with data-driven component source");
    CHECK(PreviewForKind("瘦按钮").scene_json.find(
              "\"points\":[[20,128],[30,148]]") !=
              std::string::npos,
          "packed: template copy points rebuilt with offset");
    ClearComponentMetadata("瘦库");
  }

  // ---- manual leaf projection (leaf 懒创建 residual) ----
  {
    const char* kManual = R"TIE(类 启动窗口 : 窗口
	@组件配置(根布局 = 真, {宽度 = -1, 高度 = -1})
	变量 线性布局1: 线性布局
	@组件配置(父布局 = 线性布局1, {内容 = [[声明按钮]]})
	变量 按钮1: 按钮
	变量 提示: 文本框
	变量 计数: 整数
	事件 启动窗口:创建完毕()
		变量 临时: 按钮
		提示.内容 = [[手动提示]]
		临时.内容 = [[临时按钮]]
		线性布局1.添加组件(提示)
		线性布局1.添加组件(临时)
	结束 事件
结束 类
)TIE";
    Document doc = Document::Parse(kManual);
    const Node* hint = doc.FindNode("提示");
    CHECK(hint && hint->manual && hint->kind == "文本框" &&
              hint->parent_id == "线性布局1",
          "manual: field leaf projected with parent");
    CHECK(hint && hint->Get("内容") &&
              hint->Get("内容")->text == "手动提示",
          "manual: property write projected");
    const Node* temp = doc.FindNode("临时");
    CHECK(temp && temp->manual && temp->parent_id == "线性布局1",
          "manual: local leaf projected");
    CHECK(!doc.FindNode("计数"), "manual: non-component var ignored");
    CHECK(doc.Root() && doc.Root()->id == "线性布局1",
          "manual: root unchanged");
    CHECK(doc.Emit() == kManual,
          "manual: emit byte-identical (never emitted)");
    CHECK(doc.EmitVerified().has_value(),
          "manual: verified round-trip reproduces projection");
    const MeasureResult mm = Measure(doc, 400, 800);
    const MeasuredNode* mh = mm.Find("提示");
    CHECK(mh && mh->rect.w > 0 && mh->rect.h > 0,
          "manual: attached leaf measured for preview");
    std::string merr;
    CHECK(!doc.SetProp("提示", "内容", Value::TextOf("x"), false,
                       &merr) &&
              merr.find("手动创建") != std::string::npos,
          "manual: set prop refused by name");
    CHECK(!doc.RemoveNode("提示", &merr),
          "manual: remove refused");
    CHECK(!doc.RemoveNode("线性布局1", &merr),
          "manual: removing parent with manual child refused");
    CHECK(!doc.MoveNode("提示", "", -1, &merr),
          "manual: move refused");
    CHECK(!doc.RenameNode("提示", "提示2", &merr),
          "manual: rename refused");
    // Declared edits still work and keep the projection.
    CHECK(doc.SetProp("按钮1", "内容", Value::TextOf("改名")),
          "manual: declared edit still works");
    const auto emitted = doc.EmitVerified(&merr);
    CHECK(emitted &&
              emitted->find("变量 提示: 文本框") != std::string::npos &&
              emitted->find("@组件配置(父布局 = 线性布局1, {内容 = "
                            "[[手动提示]]})") == std::string::npos,
          "manual: edit emit keeps code, no duplicate declaration");
  }

  std::printf("designer tests: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
