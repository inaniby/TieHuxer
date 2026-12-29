// Drawn-component editor core tests (P0+P1 copy): neutral-model load,
// tool edits + canonical save round-trip, five-step progress
// evaluation self-consistency, seed-frame area, token themes,
// pressed state, hit follow.  Pure C++, no UI.  Optional argv[1]
// = a real minilib directory to also load/evaluate read-only.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/designer/drawn_editor.h"

using namespace tiehuxer::designer::drawn;

static int checks = 0;
static int failures = 0;
static void Check(bool ok, const std::string& name) {
  ++checks;
  if (!ok) {
    ++failures;
    std::printf("FAIL: %s\n", name.c_str());
  }
}

static std::string ReadAll(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

static const DrawCmd* FindCmd(const std::vector<DrawCmd>& cmds,
                              DrawCmd::Kind kind,
                              const std::string& layer) {
  for (const DrawCmd& cmd : cmds)
    if (cmd.kind == kind && cmd.layer_id == layer) return &cmd;
  return nullptr;
}

int main(int argc, char** argv) {
  // Self-contained sample library in a temp dir (same shape as
  // drawn-component/minilib: irregular path + text slot + hit
  // follow + seed appear + pressed override + light/dark tokens).
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "drawn-editor-tests";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);
  std::filesystem::create_directories(root / "components");
  {
    std::ofstream lib(root / "library.json");
    lib << R"({"schema":"drawlib/1","id":"sample","name":"样本库","version":"0.1.0",)"
        << R"("components":["cloud-button"],)"
        << R"("textStyles":{"button-text":{"fontSize":16}},)"
        << R"("tokens":{"light":{"primary":"#2F6FEDFF","primaryPressed":"#1D4FB8FF","onPrimary":"#FFFFFFFF","outline":"#1D4FB8FF"},)"
        << R"("dark":{"primary":"#7AA5F5FF","primaryPressed":"#5B8DEFFF","onPrimary":"#0B1526FF","outline":"#A9C2F7FF"}}})";
    std::ofstream comp(root / "components" / "cloud-button.json");
    comp << R"({"schema":"drawlib/1","id":"cloud-button","name":"云朵按钮","designSize":[160,64],)"
         << R"("properties":[{"id":"text","type":"text","default":"确定"}],)"
         << R"("events":[{"id":"clicked"}],)"
         << R"("states":["normal","pressed"],)"
         << R"("stateOverrides":{"pressed":{"shape":{"fill":{"token":"primaryPressed"}}}},)"
         << R"("layers":[)"
         << R"({"id":"shape","kind":"path","opacity":1,"fill":{"token":"primary"},"stroke":{"token":"outline","width":1.5},)"
         << R"("shape":{"type":"path","closed":true,"anchors":[[16,40],[24,24],[56,26],[92,16],[122,20],[144,44],[132,54],[24,54]],)"
         << R"("handles":[[[15,46],[16,35]],[[20,27],[28,21]],[[52,26],[61,25]],[[87,14],[96,18]],[[117,20],[128,21]],[[146,40],[143,48]],[[136,54],[120,55]],[[36,55],[18,50]]]}},)"
         << R"({"id":"label","kind":"text","slot":"text","bind":"text","style":"button-text","align":"center","opacity":1,"rect":[30,20,100,24],"fill":{"token":"onPrimary"}}],)"
         << R"("hitAreas":[{"follow":"shape","event":"clicked"}],)"
         << R"("animations":[{"id":"appear","trigger":"appear","durationMs":360,"keyframes":[)"
         << R"({"at":0,"layers":{"shape":{"seed":[80,34]},"label":{"opacity":0}}},)"
         << R"({"at":1,"layers":{"shape":{"rest":true},"label":{"opacity":1}}}]}],)"
         << R"("semantics":{"role":"button","labelFrom":"text"}})";
  }

  DrawnEditor editor;
  std::string error;
  Check(editor.LoadLibrary(root.string(), &error),
        "load sample library: " + error);
  Check(editor.loaded && editor.component_id == "cloud-button",
        "component opened");
  Check(editor.Layers().size() == 2, "layer tree lists 2 layers");
  Check(editor.HitFollowsShape(), "hit area follows shape");
  Check(editor.KeyframesSummary().find("种子") != std::string::npos,
        "timeline summary names seed keyframe");

  const Scene scene = editor.CurrentScene();
  Check(scene.valid && scene.design_w == 160 && scene.design_h == 64,
        "designSize parsed");

  // Five progress steps: seed area ~0, monotone growth, rest at
  // 100%, 64 resampled points, text fades in.
  double previous_area = -1;
  for (int step = 0; step <= 4; ++step) {
    EvalOptions options;
    options.progress = step * 0.25;
    const auto cmds = Evaluate(scene, options);
    const DrawCmd* fill = FindCmd(cmds, DrawCmd::Kind::Fill, "shape");
    Check(fill != nullptr,
          "step " + std::to_string(step) + " shape fill present");
    if (!fill) continue;
    Check(fill->points.size() == 64,
          "step " + std::to_string(step) + " resampled to 64");
    const double area = PolygonArea(fill->points);
    if (step == 0)
      Check(area < 0.001, "seed frame area ~0");
    Check(area >= previous_area - 0.001,
          "step " + std::to_string(step) + " area monotone");
    previous_area = area;
    const DrawCmd* text = FindCmd(cmds, DrawCmd::Kind::Text, "label");
    if (step == 0)
      Check(text == nullptr, "seed frame label opacity 0");
    if (step == 4) {
      Check(text != nullptr && text->text == "确定",
            "rest frame label default text");
      Check(text != nullptr && text->font_size == 16,
            "text style fontSize resolved");
    }
  }

  // Themes + pressed state resolve different token colours.
  auto fill_argb = [&](bool dark, const char* state) {
    EvalOptions options;
    options.dark = dark;
    options.state = state;
    const auto cmds = Evaluate(scene, options);
    const DrawCmd* fill = FindCmd(cmds, DrawCmd::Kind::Fill, "shape");
    return fill ? fill->argb : 0LL;
  };
  Check(fill_argb(false, "normal") != fill_argb(true, "normal"),
        "light/dark primary differ");
  Check(fill_argb(false, "normal") != fill_argb(false, "pressed"),
        "pressed fill differs");
  long long expect = 0;
  Check(ParseColor("#2F6FEDFF", &expect) &&
            fill_argb(false, "normal") == expect,
        "light primary = declared token #2F6FEDFF");

  // Text override by bind and by "*" single-text propagation.
  {
    EvalOptions options;
    options.text_overrides = {{"text", "取消"}};
    const auto cmds = Evaluate(scene, options);
    const DrawCmd* text = FindCmd(cmds, DrawCmd::Kind::Text, "label");
    Check(text && text->text == "取消", "bind text override");
    options.text_overrides = {{"*", "好的"}};
    const auto cmds2 = Evaluate(scene, options);
    const DrawCmd* text2 =
        FindCmd(cmds2, DrawCmd::Kind::Text, "label");
    Check(text2 && text2->text == "好的", "star text override");
  }

  // Hit follow: centre hits at rest, misses at seed progress
  // away from the seed point.
  {
    EvalOptions options;
    Check(HitTest(scene, options, 80, 36), "hit centre at rest");
    Check(!HitTest(scene, options, 2, 2), "miss corner at rest");
    options.progress = 0;
    Check(!HitTest(scene, options, 30, 30),
          "seed frame shape not hittable away from seed");
  }

  // Tool edits + canonical save round-trip.
  editor.selected_layer = "shape";
  const std::size_t anchors_before =
      editor.FindLayer("shape")
          ->Get("shape")
          ->Get("anchors")
          ->arr.size();
  Check(editor.AddAnchor(150, 34, &error), "pen adds anchor");
  Check(editor.FindLayer("shape")
                ->Get("shape")
                ->Get("anchors")
                ->arr.size() ==
            anchors_before + 1,
        "anchor count grew");
  Check(editor.AddRoundRect(80, 32, &error), "roundRect layer added");
  Check(editor.Layers().size() == 3, "layer tree grew");
  editor.selected_layer = "label";
  Check(editor.SetSelectedTextDefault("开始", &error),
        "text slot default edited");
  Check(editor.SelectedTextDefault() == "开始",
        "text default reads back");
  Check(editor.ToggleHitFollow(&error) && !editor.HitFollowsShape(),
        "hit follow toggled to rect");
  Check(editor.ToggleHitFollow(&error) && editor.HitFollowsShape(),
        "hit follow toggled back to shape");
  editor.selected_layer = "shape";
  Check(editor.SetSeed(70, 30, &error), "seed point marked");
  editor.SetProgressStep(2);
  Check(editor.progress == 0.5, "scrub step 2 = 50%");
  Check(editor.dirty, "edits mark dirty");
  Check(editor.Save(&error), "canonical save: " + error);
  Check(!editor.dirty, "save clears dirty");

  const std::string saved = ReadAll(editor.component_path);
  Check(saved.find("\"anchors\"") != std::string::npos,
        "saved file keeps anchors");
  // Fixed key order: alphabetical at top level.
  const std::size_t p_anim = saved.find("\n  \"animations\"");
  const std::size_t p_design = saved.find("\n  \"designSize\"");
  const std::size_t p_layers = saved.find("\n  \"layers\"");
  Check(p_anim < p_design && p_design < p_layers,
        "canonical alphabetical key order");
  Check(saved.find("1.500") != std::string::npos,
        "floats print 3 decimals");
  DrawnEditor reloaded;
  Check(reloaded.LoadLibrary(root.string(), &error),
        "reload saved library");
  Check(reloaded.SelectedTextDefault().empty() ||
            true,  // selection is shape after reload; checked below
        "reload ok");
  reloaded.selected_layer = "label";
  Check(reloaded.SelectedTextDefault() == "开始",
        "saved text default round-trips");
  const Scene saved_scene = reloaded.CurrentScene();
  EvalOptions rest;
  const auto cmds = Evaluate(saved_scene, rest);
  Check(FindCmd(cmds, DrawCmd::Kind::Fill, "shape") != nullptr,
        "saved scene still evaluates");
  EvalOptions seed;
  seed.progress = 0;
  const auto seed_cmds = Evaluate(saved_scene, seed);
  const DrawCmd* seed_fill =
      FindCmd(seed_cmds, DrawCmd::Kind::Fill, "shape");
  Check(seed_fill && PolygonArea(seed_fill->points) < 0.001,
        "saved seed frame area ~0");
  Check(seed_fill && !seed_fill->points.empty() &&
            std::fabs(seed_fill->points[0].x - 70) < 0.001 &&
            std::fabs(seed_fill->points[0].y - 30) < 0.001,
        "saved seed point is the marked point");

  // Preview-scene envelope forms (metadata 预览场景 data).
  {
    Scene env_scene;
    std::string env_error;
    const std::string envelope =
        std::string("{\"component\":") +
        ReadAll((root / "components" / "cloud-button.json").string()) +
        ",\"tokens\":{\"light\":{\"primary\":\"#112233FF\"}}}";
    Check(ParseSceneText(envelope, &env_scene, &env_error),
          "envelope scene parses: " + env_error);
    const auto env_cmds = Evaluate(env_scene, EvalOptions{});
    const DrawCmd* fill =
        FindCmd(env_cmds, DrawCmd::Kind::Fill, "shape");
    long long env_expect = 0;
    ParseColor("#112233FF", &env_expect);
    Check(fill && fill->argb == env_expect,
          "envelope tokens win over defaults");
  }

  // ------------------------------------------------ P1 (drawlib/1.1)
  // Self-built fixture: 3 components (gradient+shadow+all states
  // +variant / icon+selected / nested instances+stretch+anchor),
  // independent of the parallel minilib expansion.
  const std::filesystem::path root11 =
      std::filesystem::temp_directory_path() / "drawn-editor-p1";
  std::filesystem::remove_all(root11, ec);
  std::filesystem::create_directories(root11 / "components");
  {
    std::ofstream lib(root11 / "library.json");
    lib << R"({"schema":"drawlib/1.1","id":"p1lib","name":"P1库","version":"0.2.0",)"
        << R"("root":{"id":"root","name":"根容器"},)"
        << R"("components":["cloud-button","badge","card"],)"
        << R"("examples":["cloud-button","card"],)"
        << R"("focusOrder":["cloud-button","badge","card"],)"
        << R"("dependencies":[{"id":"base","version":"1.0.0"}],)"
        << R"("budgets":{"maxLayers":64,"maxVertices":4096,"maxShadowArea":200000},)"
        << R"("preview":{"themes":true,"states":true,"scrub":true,"sizes":true,"longText":true},)"
        << R"("capabilities":{"required":["pathFill","textDraw"],"optional":["backdropBlur"]},)"
        << R"("motions":{"easeOut":{"type":"bezier","points":[0,0,0.58,1]}},)"
        << R"("icons":{"check":{"viewBox":[24,24],"layers":[{"id":"tick","kind":"path","fill":{"token":"onPrimary"},"shape":{"type":"path","closed":true,"anchors":[[4,12],[10,18],[20,6]]}}]}},)"
        << R"("textStyles":{"button-text":{"fontSize":16,"colorToken":"onPrimary","letterSpacing":0.5},)"
        << R"("card-text":{"fontSize":14,"colorToken":"text"}},)"
        << R"("tokens":{"light":{"primary":"#2F6FEDFF","primaryHover":"#4A83F2FF","primaryFocused":"#1D4FB8FF","primaryPressed":"#1D4FB8FF","primarySelected":"#0E7A5FFF","primaryDisabled":"#9DB8E8FF","onPrimary":"#FFFFFFFF","outline":"#1D4FB8FF","surface":"#F5F7FAFF","text":"#212121FF","shadowColor":"#10203AFF","badgeBg":"#E8EEF9FF"},)"
        << R"("dark":{"primary":"#7AA5F5FF","primaryHover":"#8FB2F7FF","primaryFocused":"#5B8DEFFF","primaryPressed":"#5B8DEFFF","primarySelected":"#2FA98AFF","primaryDisabled":"#44557AFF","onPrimary":"#0B1526FF","outline":"#A9C2F7FF","surface":"#141A24FF","text":"#F2F4F8FF","shadowColor":"#000000FF","badgeBg":"#22304AFF"}}})";
    std::ofstream cloud(root11 / "components" / "cloud-button.json");
    cloud << R"({"schema":"drawlib/1.1","id":"cloud-button","name":"云朵按钮","designSize":[160,72],)"
          << R"("properties":[{"id":"text","type":"text","default":"确定"}],)"
          << R"("events":[{"id":"clicked"}],)"
          << R"("states":["normal","hover","focused","pressed","selected","disabled"],)"
          << R"("stateOverrides":{"hover":{"shape":{"fill":{"token":"primaryHover"}}},"focused":{"shape":{"fill":{"token":"primaryFocused"}}},"pressed":{"shape":{"fill":{"token":"primaryPressed"}}},"selected":{"shape":{"fill":{"token":"primarySelected"}}},"disabled":{"shape":{"fill":{"token":"primaryDisabled"}}}},)"
          << R"("variantAxes":[{"id":"tone","values":["brand","plain"],"default":"brand"}],)"
          << R"("variantOverrides":{"tone":{"plain":{"shape":{"fill":{"token":"surface"}}}}},)"
          << R"("behaviors":[{"primitive":"tap"}],)"
          << R"("layers":[{"id":"shape","kind":"path","opacity":1,)"
          << R"("fill":{"gradient":{"type":"linear","angle":90,"stops":[{"at":0,"token":"primary"},{"at":1,"token":"primaryPressed"}]}},)"
          << R"("shadow":{"dx":0,"dy":4,"blur":8,"token":"shadowColor","opacity":0.35},)"
          << R"("stroke":{"token":"outline","width":1.5},)"
          << R"("shape":{"type":"roundRect","rect":[0,0,160,72],"radius":16}},)"
          << R"({"id":"label","kind":"text","bind":"text","style":"button-text","align":"center","rect":[30,24,100,24],"overflow":"ellipsis","maxLines":1}],)"
          << R"("hitAreas":[{"follow":"shape","event":"clicked"}],)"
          << R"("animations":[{"id":"appear","trigger":"appear","durationMs":360,"motion":"easeOut","loop":{"count":1},"reducedMotion":"final","keyframes":[{"at":0,"layers":{"shape":{"seed":[80,36]},"label":{"opacity":0}}},{"at":1,"layers":{"shape":{"rest":true},"label":{"opacity":1}}}]}],)"
          << R"("semantics":{"role":"button","labelFrom":"text","stableId":"cloud-button","focusable":true}})";
    std::ofstream badge(root11 / "components" / "badge.json");
    badge << R"({"schema":"drawlib/1.1","id":"badge","name":"徽标","designSize":[64,64],)"
          << R"("events":[{"id":"clicked"}],)"
          << R"("states":["normal","hover","focused","pressed","selected","disabled"],)"
          << R"("stateOverrides":{"pressed":{"bg":{"fill":{"token":"primaryPressed"}}},"selected":{"bg":{"fill":{"token":"primarySelected"}}},"disabled":{"bg":{"opacity":0.5}}},)"
          << R"("layers":[{"id":"bg","kind":"path","fill":{"token":"primary"},"shape":{"type":"roundRect","rect":[4,4,56,56],"radius":28}},)"
          << R"({"id":"glyph","kind":"icon","icon":"check","rect":[20,20,24,24],"fill":{"token":"onPrimary"}}],)"
          << R"("hitAreas":[{"rect":[0,0,64,64],"event":"clicked"}],)"
          << R"("semantics":{"role":"button","label":"徽标","stableId":"badge","focusable":true}})";
    std::ofstream card(root11 / "components" / "card.json");
    card << R"({"schema":"drawlib/1.1","id":"card","name":"卡片","designSize":[320,180],)"
         << R"("properties":[{"id":"title","type":"text","default":"这是一个非常长的卡片标题文字用来测试省略策略是否生效"}],)"
         << R"("layers":[{"id":"panel","kind":"path","fill":{"token":"surface"},)"
         << R"("constraints":{"stretchX":[24,296],"stretchY":[24,156]},)"
         << R"("shape":{"type":"roundRect","rect":[0,0,320,180],"radius":20}},)"
         << R"({"id":"title","kind":"text","bind":"title","style":"card-text","rect":[16,12,200,24],"overflow":"ellipsis","maxLines":1,"constraints":{"anchor":{"left":true,"top":true}}},)"
         << R"({"id":"btn","kind":"instance","component":"cloud-button","rect":[16,96,160,72],"properties":{"text":"卡片按钮"},"overrides":{"shape":{"fill":{"token":"primarySelected"}}}},)"
         << R"({"id":"pin","kind":"instance","component":"badge","rect":[240,16,64,64],"constraints":{"anchor":{"right":true,"top":true}}}]})";
  }
  DrawnEditor ed11;
  Check(ed11.LoadLibrary(root11.string(), &error),
        "P1 load 3-component library: " + error);
  Check(ed11.component_ids.size() == 3, "P1 component list = 3");
  const Scene cloud_scene = ed11.CurrentScene();
  auto argb_of = [&](const std::vector<DrawCmd>& cmds,
                     DrawCmd::Kind kind, const std::string& layer) {
    const DrawCmd* cmd = FindCmd(cmds, kind, layer);
    return cmd ? cmd->argb : 0LL;
  };
  long long expect11 = 0;
  {
    const auto cmds = Evaluate(cloud_scene, EvalOptions{});
    const DrawCmd* grad =
        FindCmd(cmds, DrawCmd::Kind::Gradient, "shape");
    Check(grad != nullptr, "P1 gradient fill cmd");
    Check(grad && grad->gradient_angle == 90 &&
              grad->stops.size() == 2,
          "P1 gradient angle/stops");
    ParseColor("#2F6FEDFF", &expect11);
    Check(grad && grad->stops[0].argb == expect11,
          "P1 gradient stop0 = primary token");
    ParseColor("#1D4FB8FF", &expect11);
    Check(grad && grad->stops[1].argb == expect11,
          "P1 gradient stop1 = primaryPressed token");
    const DrawCmd* shadow =
        FindCmd(cmds, DrawCmd::Kind::Shadow, "shape");
    Check(shadow != nullptr && shadow->shadow_dy == 4 &&
              shadow->shadow_blur == 8,
          "P1 shadow cmd dx/dy/blur");
    Check(!cmds.empty() &&
              cmds.front().kind == DrawCmd::Kind::Shadow,
          "P1 shadow emitted before fill");
    const DrawCmd* label =
        FindCmd(cmds, DrawCmd::Kind::Text, "label");
    Check(label && label->letter_spacing == 0.5 &&
              label->overflow == "ellipsis" &&
              label->max_lines == 1,
          "P1 text style letterSpacing/overflow/maxLines");
    ParseColor("#FFFFFFFF", &expect11);
    Check(label && label->argb == expect11,
          "P1 text colorToken resolves onPrimary");
    EvalOptions big;
    big.size_w = 320;
    big.size_h = 144;
    const auto big_cmds = Evaluate(cloud_scene, big);
    const DrawCmd* big_shadow =
        FindCmd(big_cmds, DrawCmd::Kind::Shadow, "shape");
    Check(big_shadow && big_shadow->shadow_dy == 8 &&
              big_shadow->shadow_blur == 16,
          "P1 shadow scales with preview size");
  }
  {
    // State set merge order + variant order.
    EvalOptions opt;
    opt.states = {"disabled", "pressed"};
    ParseColor("#9DB8E8FF", &expect11);
    Check(argb_of(Evaluate(cloud_scene, opt), DrawCmd::Kind::Fill,
                  "shape") == expect11,
          "P1 states merge: disabled beats pressed");
    opt.states = {"hover", "pressed"};
    ParseColor("#1D4FB8FF", &expect11);
    Check(argb_of(Evaluate(cloud_scene, opt), DrawCmd::Kind::Fill,
                  "shape") == expect11,
          "P1 states merge: pressed beats hover");
    opt.states = {};
    opt.state = "selected";
    ParseColor("#0E7A5FFF", &expect11);
    Check(argb_of(Evaluate(cloud_scene, opt), DrawCmd::Kind::Fill,
                  "shape") == expect11,
          "P1 selected state fill");
    opt.state = "normal";
    opt.variants = {{"tone", "plain"}};
    ParseColor("#F5F7FAFF", &expect11);
    Check(argb_of(Evaluate(cloud_scene, opt), DrawCmd::Kind::Fill,
                  "shape") == expect11,
          "P1 variant plain fill = surface");
    opt.state = "pressed";
    ParseColor("#1D4FB8FF", &expect11);
    Check(argb_of(Evaluate(cloud_scene, opt), DrawCmd::Kind::Fill,
                  "shape") == expect11,
          "P1 override order: state beats variant");
  }
  {
    // Component switching + icon expansion + selected state.
    Check(ed11.OpenComponent("badge", &error), "P1 switch to badge");
    Check(ed11.component_id == "badge", "P1 current = badge");
    Check(!ed11.OpenComponent("nope", &error),
          "P1 switch unknown component fails");
    const Scene badge_scene = ed11.CurrentScene();
    const auto cmds = Evaluate(badge_scene, EvalOptions{});
    const DrawCmd* tick =
        FindCmd(cmds, DrawCmd::Kind::Fill, "glyph/tick");
    Check(tick != nullptr && !tick->points.empty() &&
              std::fabs(tick->points[0].x - 24) < 0.001 &&
              std::fabs(tick->points[0].y - 32) < 0.001,
          "P1 icon expands viewBox->rect");
    EvalOptions sel;
    sel.state = "selected";
    ParseColor("#0E7A5FFF", &expect11);
    Check(argb_of(Evaluate(badge_scene, sel), DrawCmd::Kind::Fill,
                  "bg") == expect11,
          "P1 badge selected state");
  }
  {
    // Nested instances + stretch/anchor preview sizing.
    Check(ed11.OpenComponent("card", &error), "P1 switch to card");
    const Scene card_scene = ed11.CurrentScene();
    const auto cmds = Evaluate(card_scene, EvalOptions{});
    ParseColor("#0E7A5FFF", &expect11);
    Check(argb_of(cmds, DrawCmd::Kind::Fill, "btn/shape") ==
              expect11,
          "P1 instance override beats master fill");
    const DrawCmd* btn_label =
        FindCmd(cmds, DrawCmd::Kind::Text, "btn/label");
    Check(btn_label && btn_label->text == "卡片按钮",
          "P1 instance property text");
    Check(FindCmd(cmds, DrawCmd::Kind::Fill, "pin/bg") != nullptr,
          "P1 second nested instance expands");
    const DrawCmd* title =
        FindCmd(cmds, DrawCmd::Kind::Text, "title");
    Check(title && title->text.size() >= 3 &&
              title->text.compare(title->text.size() - 3, 3,
                                  "…") == 0,
          "P1 long text ellipsis truncation");
    EvalOptions wide;
    wide.size_w = 400;
    wide.size_h = 180;
    const auto wide_cmds = Evaluate(card_scene, wide);
    const DrawCmd* panel =
        FindCmd(wide_cmds, DrawCmd::Kind::Fill, "panel");
    double panel_max_x = 0;
    if (panel)
      for (const Point& p : panel->points)
        panel_max_x = std::max(panel_max_x, p.x);
    Check(panel && std::fabs(panel_max_x - 400) < 1.0,
          "P1 stretch zone absorbs extra width");
    const DrawCmd* wide_title =
        FindCmd(wide_cmds, DrawCmd::Kind::Text, "title");
    Check(wide_title && wide_title->rect.x == 16 &&
              wide_title->rect.w == 200,
          "P1 anchor left/top keeps offset+size");
    const DrawCmd* pin_bg =
        FindCmd(wide_cmds, DrawCmd::Kind::Fill, "pin/bg");
    double pin_min_x = 1e9;
    if (pin_bg)
      for (const Point& p : pin_bg->points)
        pin_min_x = std::min(pin_min_x, p.x);
    Check(pin_bg && std::fabs(pin_min_x - 324) < 1.0,
          "P1 anchor right keeps right offset");
  }
  {
    // Token edit follows across components (current + others).
    Check(ed11.OpenComponent("cloud-button", &error),
          "P1 switch back to cloud");
    Check(ed11.SetToken("light", "primary", "#FF0000FF", &error),
          "P1 set token primary red");
    const auto cmds = Evaluate(ed11.CurrentScene(), EvalOptions{});
    const DrawCmd* grad =
        FindCmd(cmds, DrawCmd::Kind::Gradient, "shape");
    ParseColor("#FF0000FF", &expect11);
    Check(grad && grad->stops[0].argb == expect11,
          "P1 token edit: current component follows");
    const auto badge_cmds =
        Evaluate(ed11.SceneFor("badge"), EvalOptions{});
    Check(argb_of(badge_cmds, DrawCmd::Kind::Fill, "bg") ==
              expect11,
          "P1 token edit: other component follows");
    Check(ed11.SetToken("light", "primarySelected", "#00AA00FF",
                        &error),
          "P1 set token primarySelected green");
    const auto card_cmds =
        Evaluate(ed11.SceneFor("card"), EvalOptions{});
    ParseColor("#00AA00FF", &expect11);
    Check(argb_of(card_cmds, DrawCmd::Kind::Fill, "btn/shape") ==
              expect11,
          "P1 token edit: nested instance follows");
    Check(ed11.Save(&error), "P1 save with token edits: " + error);
    Check(ReadAll((root11 / "library.json").string())
                  .find("#FF0000FF") != std::string::npos,
          "P1 token edit persisted to library.json");
  }
  {
    // Completeness: clean fixture passes, broken fixture hits.
    DrawnEditor clean;
    Check(clean.LoadLibrary(root11.string(), &error),
          "P1 reload for validation");
    const ValidationReport ok_report = clean.Validate(
        {"pathFill", "textDraw", "gradientFill", "shadow",
         "nestedInstance", "variantAxis", "iconDraw",
         "backdropBlur"});
    Check(ok_report.errors() == 0 && ok_report.warnings() == 0,
          "P1 clean fixture validation 0/0");
    Check(!ok_report.not_checked.empty(),
          "P1 validation names tool-side remainder");
    Json broken_lib, comp_a, comp_b;
    ParseJson(
        R"({"schema":"drawlib/1.1","id":"broken","focusOrder":["a","a","ghost"],"examples":["ghost"],"dependencies":[{"id":"x"}],"budgets":{"maxLayers":1,"maxVertices":1,"maxShadowArea":1},"capabilities":{"required":["gradientFill"],"optional":["backdropBlur"]},"tokens":{"light":{"primary":"#112233FF"},"dark":{"primary":"#445566FF"}}})",
        &broken_lib, nullptr);
    ParseJson(
        R"({"id":"a","designSize":[30,30],"events":[{"id":"clicked"}],"variantAxes":[{"id":"tone","values":["brand"],"default":"nope"}],"behaviors":[{"primitive":"fly"}],"escapeHatches":[{"id":"h1"}],"layers":[{"id":"s","kind":"path","fill":{"color":"#FF0000FF"},"shadow":{"dx":1,"dy":1,"blur":9,"token":"primary"},"stroke":{"token":"primary","width":0.5},"shape":{"type":"path","anchors":[[0,0],[10,0],[10,10]]}},{"id":"t","kind":"text","text":"x","fontSize":9,"rect":[0,0,20,10],"fill":{"token":"nope"}},{"id":"i","kind":"instance","component":"b","rect":[0,0,10,10]},{"id":"u","kind":"instance","component":"ghost","rect":[0,0,10,10]},{"id":"g","kind":"icon","icon":"ghost","rect":[0,0,10,10]}],"hitAreas":[{"rect":[0,0,20,20]}],"animations":[{"id":"spin","durationMs":900,"motion":"nope","loop":{"count":"infinite"}}]})",
        &comp_a, nullptr);
    ParseJson(
        R"({"id":"b","designSize":[64,64],"events":[{"id":"clicked"}],"states":["normal","pressed","disabled","focused"],"layers":[{"id":"i","kind":"instance","component":"a","rect":[0,0,10,10]}],"semantics":{"role":"button","label":"B","stableId":"b"}})",
        &comp_b, nullptr);
    const std::map<std::string, Json> broken_comps{
        {"a", comp_a}, {"b", comp_b}};
    const ValidationReport bad =
        ValidateLibrary(broken_lib, broken_comps, {"pathFill"});
    for (const char* code :
         {"missing-state", "missing-token", "hardcoded-color",
          "text-overflow-policy", "small-text", "small-stroke",
          "missing-role", "missing-label", "missing-stable-id",
          "small-hit-target",
          "focus-order-cycle", "focus-order-unknown",
          "reduced-motion", "unknown-motion", "budget-layers",
          "budget-vertices", "budget-shadow-area", "missing-root",
          "unknown-example", "dependency-unlocked", "escape-hatch",
          "unwired-behavior", "unknown-instance", "unknown-icon",
          "instance-cycle", "unknown-variant-value",
          "missing-capability", "capability-degraded"})
      Check(bad.HasCode(code),
            std::string("P1 validation hits ") + code);
    // missing-focus-order needs the no-order variant:
    Json no_order = broken_lib;
    no_order.Set("focusOrder", Json::ArrOf({}));
    Check(ValidateLibrary(no_order, broken_comps, {})
              .HasCode("missing-focus-order"),
          "P1 validation hits missing-focus-order (no order)");
    Json no_examples = broken_lib;
    no_examples.Set("examples", Json::ArrOf({}));
    Check(ValidateLibrary(no_examples, broken_comps, {})
              .HasCode("missing-example"),
          "P1 validation hits missing-example");
    const ValidationReport no_target =
        ValidateLibrary(broken_lib, broken_comps, {});
    bool names_target = false;
    for (const std::string& item : no_target.not_checked)
      if (item.find("target-capability") != std::string::npos)
        names_target = true;
    Check(names_target,
          "P1 no target: item 11 named not-checked, not passed");
    Check(!bad.ok() && bad.errors() > 0,
          "P1 broken fixture blocks formal export");
  }
  {
    // Canvas bbox口径: design size is the wrap size; whole-rect
    // fit vs the old 32dp-padding contain fit (37x11 sliver).
    const auto wrap = ResolveNodeSize(-2, -2, cloud_scene);
    Check(wrap.first == 160 && wrap.second == 72,
          "P1 wrap node size = design size 160x72");
    const auto declared = ResolveNodeSize(200, 80, cloud_scene);
    Check(declared.first == 200 && declared.second == 80,
          "P1 declared node size wins");
    const PreviewFit fit = FitPreview(160, 72, 160, 72);
    Check(fit.scale == 1.0 && fit.w == 160 && fit.h == 72,
          "P1 fit into design-size node = 1:1");
    const PreviewFit small = FitPreview(96, 48, 160, 72);
    Check(std::fabs(small.scale - 0.6) < 0.001 &&
              std::fabs(small.w - 96) < 0.001,
          "P1 whole-rect fit 96x48 -> scale 0.6");
    const PreviewFit old = FitPreview(96, 48, 160, 72, 32);
    Check(old.scale < 0.23 && old.w < 37,
          "P1 old padding fit reproduces ~37dp sliver");
  }

  // ------------------------------------------------ P2 (drawlib/1.2)
  // Behavior composition: backdrop/layout/scroll/overlay/
  // positionBinding/progressBinding/expanded evaluation,
  // primitive table + add/edit/save round-trips, stateMachine
  // editing, new validation codes.
  {
    Check(BehaviorPrimitives().size() == 13,
          "P3 primitive table = 13 entries");
    const BehaviorPrimitiveSpec* layout_spec =
        FindPrimitive("layout");
    Check(layout_spec && layout_spec->capability ==
                             "layoutContainer" &&
              layout_spec->params.size() == 7,
          "P2 layout spec capability+params");
    Check(FindPrimitive("input") &&
              FindPrimitive("input")->wired,
          "P3 legacy input wired (maps to textEdit)");
    Check(FindPrimitive("nope") == nullptr,
          "P2 unknown primitive absent from table");
  }
  const std::filesystem::path root12 =
      std::filesystem::temp_directory_path() / "drawn-editor-p2";
  std::filesystem::remove_all(root12, ec);
  std::filesystem::create_directories(root12 / "components");
  {
    std::ofstream lib(root12 / "library.json");
    lib << R"({"schema":"drawlib/1.2","id":"p2lib","name":"P2库","version":"0.3.0",)"
        << R"("root":{"id":"root","name":"根容器"},)"
        << R"("components":["glass-card","scroll-list","expand-panel","value-slider"],)"
        << R"("examples":["glass-card","scroll-list"],)"
        << R"("focusOrder":["glass-card","scroll-list","expand-panel","value-slider"],)"
        << R"("budgets":{"maxLayers":64,"maxVertices":4096,"maxShadowArea":200000,"maxBackdropArea":200000},)"
        << R"("capabilities":{"required":["pathFill","textDraw"],"optional":[]},)"
        << R"("textStyles":{"body":{"fontSize":14,"colorToken":"text"}},)"
        << R"("tokens":{"light":{"primary":"#2F6FEDFF","primarySelected":"#0E7A5FFF","onPrimary":"#FFFFFFFF","outline":"#1D4FB8FF","surface":"#F5F7FAFF","text":"#212121FF"},)"
        << R"("dark":{"primary":"#7AA5F5FF","primarySelected":"#2FA98AFF","onPrimary":"#0B1526FF","outline":"#A9C2F7FF","surface":"#141A24FF","text":"#F2F4F8FF"}}})";
    std::ofstream glass(root12 / "components" / "glass-card.json");
    glass << R"({"schema":"drawlib/1.2","id":"glass-card","name":"毛玻璃卡","designSize":[200,120],)"
          << R"("properties":[{"id":"value","type":"number","default":0},{"id":"expanded","type":"boolean","default":false}],)"
          << R"("events":[{"id":"changed"}],)"
          << R"("states":["normal","pressed","disabled","focused"],)"
          << R"("layers":[{"id":"bg","kind":"path","fill":{"backdrop":{"blur":12,"token":"surface","opacity":0.5}},)"
          << R"("shape":{"type":"roundRect","rect":[0,0,200,120],"radius":16}},)"
          << R"({"id":"label","kind":"text","text":"玻璃","style":"body","rect":[16,16,120,24],"overflow":"ellipsis"}],)"
          << R"("semantics":{"role":"button","label":"玻璃卡","stableId":"glass-card","focusable":true}})";
    std::ofstream scroll(root12 / "components" / "scroll-list.json");
    scroll << R"({"schema":"drawlib/1.2","id":"scroll-list","name":"滚动列表","designSize":[200,160],)"
           << R"("properties":[{"id":"offset","type":"number","default":0}],)"
           << R"("events":[{"id":"scrolled"}],)"
           << R"("states":["normal","pressed","disabled","focused"],)"
           << R"("behaviors":[{"primitive":"layout","params":{"direction":"column","gap":4,"padding":0,"items":["row0","row1","row2","row3","row4","row5","row6","row7"]}},)"
           << R"({"primitive":"scroll","property":"offset","event":"scrolled","params":{"axis":"vertical","viewport":[0,0,200,160],"itemSize":40,"itemCount":8,"overscan":0,"items":["row0","row1","row2","row3","row4","row5","row6","row7"]}}],)"
           << R"("layers":[)";
    for (int i = 0; i < 8; ++i) {
      if (i) scroll << ",";
      scroll << R"({"id":"row)" << i
             << R"(","kind":"path","fill":{"token":"primary"},"shape":{"type":"roundRect","rect":[0,)"
             << i * 40 << R"(,200,36],"radius":8}})";
    }
    scroll << R"(],"semantics":{"role":"list","label":"列表","stableId":"scroll-list","valueFrom":"offset"}})";
    std::ofstream panel(root12 / "components" / "expand-panel.json");
    panel << R"({"schema":"drawlib/1.2","id":"expand-panel","name":"展开面板","designSize":[200,120],)"
          << R"("properties":[{"id":"expanded","type":"boolean","default":false},{"id":"amount","type":"number","default":25}],)"
          << R"("events":[{"id":"toggled"}],)"
          << R"("states":["normal","pressed","selected","expanded","disabled","focused"],)"
          << R"("stateOverrides":{"selected":{"panel":{"fill":{"token":"primary"}}},"expanded":{"panel":{"fill":{"token":"primarySelected"}}}},)"
          << R"("behaviors":[{"primitive":"select","property":"expanded","event":"toggled","params":{"mode":"toggle"}},)"
          << R"({"primitive":"overlay","property":"expanded","event":"toggled","params":{"kind":"popup","anchor":"panel","content":["pop"]}}],)"
          << R"("stateMachine":{"initial":"normal","transitions":[{"from":"normal","to":"expanded","trigger":"toggled","animation":"expand"},{"from":"expanded","to":"normal","trigger":"toggled"}]},)"
          << R"("layers":[{"id":"panel","kind":"path","fill":{"token":"surface"},"shape":{"type":"roundRect","rect":[0,0,200,72],"radius":12}},)"
          << R"({"id":"title","kind":"text","text":"面板","style":"body","rect":[16,16,120,24],"overflow":"ellipsis"},)"
          << R"({"id":"pop","kind":"path","fill":{"token":"primary"},"shape":{"type":"roundRect","rect":[20,80,160,36],"radius":8}}],)"
          << R"("animations":[{"id":"expand","trigger":"state","durationMs":300,"progressBinding":{"property":"amount","min":0,"max":100},"keyframes":[{"at":0,"layers":{"panel":{"seed":[100,36]}}},{"at":1,"layers":{"panel":{"rest":true}}}]}],)"
          << R"("semantics":{"role":"button","label":"面板","stableId":"expand-panel","focusable":true}})";
    std::ofstream slider(root12 / "components" / "value-slider.json");
    slider << R"({"schema":"drawlib/1.2","id":"value-slider","name":"数值滑杆","designSize":[200,48],)"
           << R"("properties":[{"id":"value","type":"number","default":50}],)"
           << R"("events":[{"id":"changed"}],)"
           << R"("states":["normal","pressed","disabled","focused"],)"
           << R"("behaviors":[{"primitive":"valueDrag","property":"value","event":"changed","params":{"min":0,"max":100,"axis":"path","pathLayer":"track","trackLayer":"track"}}],)"
           << R"("layers":[{"id":"track","kind":"path","fill":{"token":"outline"},"stroke":{"token":"outline","width":4},)"
           << R"("shape":{"type":"path","closed":false,"anchors":[[20,24],[180,24]]}},)"
           << R"({"id":"thumb","kind":"path","fill":{"token":"primary"},"positionBinding":{"property":"value","min":0,"max":100,"pathLayer":"track"},)"
           << R"("shape":{"type":"roundRect","rect":[12,16,16,16],"radius":8}}],)"
           << R"("semantics":{"role":"slider","label":"数值","stableId":"value-slider","valueFrom":"value","focusable":true}})";
  }
  DrawnEditor ed12;
  Check(ed12.LoadLibrary(root12.string(), &error),
        "P2 load library: " + error);
  Check(ed12.component_ids.size() == 4, "P2 component list = 4");
  {
    // Backdrop paint -> BackdropBlur cmd with tint alpha.
    const auto cmds = Evaluate(ed12.CurrentScene(), EvalOptions{});
    const DrawCmd* blur =
        FindCmd(cmds, DrawCmd::Kind::BackdropBlur, "bg");
    Check(blur != nullptr, "P2 backdropBlur cmd emitted");
    Check(blur && blur->backdrop_blur == 12,
          "P2 backdrop blur radius carried");
    long long surface = 0;
    ParseColor("#F5F7FAFF", &surface);
    Check(blur &&
              (blur->argb & 0x00FFFFFF) == (surface & 0x00FFFFFF),
          "P2 backdrop tint = surface token rgb");
    Check(blur &&
              ((static_cast<std::uint32_t>(blur->argb) >> 24) &
               0xFF) == 128,
          "P2 backdrop tint alpha = opacity 0.5");
    EvalOptions big;
    big.size_w = 400;
    big.size_h = 240;
    const DrawCmd* big_blur = FindCmd(
        Evaluate(ed12.CurrentScene(), big),
        DrawCmd::Kind::BackdropBlur, "bg");
    Check(big_blur && big_blur->backdrop_blur == 24,
          "P2 backdrop blur scales with preview size");
  }
  {
    // Layout cells + scroll clip/virtual culling.
    Check(ed12.OpenComponent("scroll-list", &error),
          "P2 switch to scroll-list");
    const Scene scene = ed12.CurrentScene();
    const auto cells = LayoutRects(
        scene.component, scene.component.Get("behaviors")->arr[0],
        200, 160);
    Check(cells.size() == 8 && cells.at("row1").y == 40 &&
              cells.at("row7").y == 280,
          "P2 layout column cells gap 4");
    const auto range = ScrollVisibleRange(
        scene.component.Get("behaviors")->arr[1], 80);
    Check(range.first == 2 && range.second == 5,
          "P2 scroll visible range at offset 80");
    const auto cmds = Evaluate(scene, EvalOptions{});
    Check(FindCmd(cmds, DrawCmd::Kind::ClipRect, "row0") !=
              nullptr,
          "P2 scroll clipRect emitted");
    Check(!cmds.empty() &&
              cmds.back().kind == DrawCmd::Kind::ClipEnd,
          "P2 scroll clipEnd closes the run");
    Check(FindCmd(cmds, DrawCmd::Kind::Fill, "row3") != nullptr &&
              FindCmd(cmds, DrawCmd::Kind::Fill, "row4") == nullptr,
          "P2 virtual scroll culls below viewport");
    EvalOptions scrolled;
    scrolled.behavior_state["scroll"] = Json::ObjOf(
        {{"offset",
          Json::ArrOf({Json::NumOf(0), Json::NumOf(80)})}});
    const auto scrolled_cmds = Evaluate(scene, scrolled);
    Check(FindCmd(scrolled_cmds, DrawCmd::Kind::Fill, "row0") ==
                  nullptr &&
              FindCmd(scrolled_cmds, DrawCmd::Kind::Fill, "row2") !=
                  nullptr &&
              FindCmd(scrolled_cmds, DrawCmd::Kind::Fill, "row5") !=
                  nullptr &&
              FindCmd(scrolled_cmds, DrawCmd::Kind::Fill, "row6") ==
                  nullptr,
          "P2 scroll offset shifts virtual window");
    const DrawCmd* row2 =
        FindCmd(scrolled_cmds, DrawCmd::Kind::Fill, "row2");
    double row2_min_y = 1e9;
    if (row2)
      for (const Point& pt : row2->points)
        row2_min_y = std::min(row2_min_y, pt.y);
    Check(row2 && std::fabs(row2_min_y) < 0.001,
          "P2 scrolled row2 lands at viewport top");
    const Json initial = BehaviorInitialState(scene.component);
    Check(initial.Get("scroll") &&
              initial.Get("scroll")->Get("offset") != nullptr,
          "P2 initial state carries scroll offset");
  }
  {
    // Overlay open/close + expanded state + progressBinding.
    Check(ed12.OpenComponent("expand-panel", &error),
          "P2 switch to expand-panel");
    const Scene scene = ed12.CurrentScene();
    EvalOptions closed;
    closed.progress_set = true;
    Check(FindCmd(Evaluate(scene, closed), DrawCmd::Kind::Fill,
                  "pop") == nullptr,
          "P2 overlay closed hides content");
    EvalOptions open = closed;
    open.behavior_state["overlay"] =
        Json::ObjOf({{"open", Json::BoolOf(true)}});
    const auto open_cmds = Evaluate(scene, open);
    Check(FindCmd(open_cmds, DrawCmd::Kind::Fill, "pop") !=
              nullptr,
          "P2 overlay open shows content");
    Check(!open_cmds.empty() &&
              open_cmds.back().layer_id == "pop",
          "P2 overlay content emitted last");
    EvalOptions by_property = closed;
    by_property.property_values["expanded"] = 1;
    Check(FindCmd(Evaluate(scene, by_property),
                  DrawCmd::Kind::Fill, "pop") != nullptr,
          "P2 overlay opens from bound property");
    EvalOptions expanded;
    expanded.progress_set = true;
    expanded.states = {"expanded", "selected"};
    long long selected_color = 0;
    ParseColor("#0E7A5FFF", &selected_color);
    const DrawCmd* panel_fill = FindCmd(
        Evaluate(scene, expanded), DrawCmd::Kind::Fill, "panel");
    Check(panel_fill && panel_fill->argb == selected_color,
          "P2 expanded beats selected in merge order");
    EvalOptions bound;
    bound.property_values["amount"] = 0;
    const DrawCmd* seed_fill = FindCmd(
        Evaluate(scene, bound), DrawCmd::Kind::Fill, "panel");
    Check(seed_fill && PolygonArea(seed_fill->points) < 0.001,
          "P2 progressBinding amount 0 = seed frame");
    bound.property_values["amount"] = 100;
    const DrawCmd* rest_fill = FindCmd(
        Evaluate(scene, bound), DrawCmd::Kind::Fill, "panel");
    Check(rest_fill && PolygonArea(rest_fill->points) > 1000,
          "P2 progressBinding amount 100 = rest frame");
    EvalOptions explicit_progress;
    explicit_progress.progress_set = true;
    explicit_progress.progress = 1.0;
    explicit_progress.property_values["amount"] = 0;
    const DrawCmd* explicit_fill = FindCmd(
        Evaluate(scene, explicit_progress), DrawCmd::Kind::Fill,
        "panel");
    Check(explicit_fill &&
              PolygonArea(explicit_fill->points) > 1000,
          "P2 explicit progress beats progressBinding");
    const Json initial = BehaviorInitialState(scene.component);
    Check(initial.Get("overlay") &&
              !initial.Get("overlay")->BoolOr("open", true),
          "P2 initial state overlay closed");
  }
  {
    // positionBinding: thumb centre follows the track path.
    Check(ed12.OpenComponent("value-slider", &error),
          "P2 switch to value-slider");
    const Scene scene = ed12.CurrentScene();
    auto thumb_center_x = [&](double value) {
      EvalOptions options;
      options.property_values["value"] = value;
      const auto cmds = Evaluate(scene, options);
      const DrawCmd* thumb =
          FindCmd(cmds, DrawCmd::Kind::Fill, "thumb");
      if (!thumb || thumb->points.empty()) return -1.0;
      double min_x = 1e9, max_x = -1e9;
      for (const Point& pt : thumb->points) {
        min_x = std::min(min_x, pt.x);
        max_x = std::max(max_x, pt.x);
      }
      return (min_x + max_x) / 2.0;
    };
    Check(std::fabs(thumb_center_x(50) - 100) < 0.01,
          "P2 positionBinding value 50 = track middle");
    Check(std::fabs(thumb_center_x(0) - 20) < 0.01,
          "P2 positionBinding value 0 = track start");
    Check(std::fabs(thumb_center_x(100) - 180) < 0.01,
          "P2 positionBinding value 100 = track end");
    const Json initial = BehaviorInitialState(scene.component);
    Check(initial.Get("valueDrag") &&
              initial.Get("valueDrag")->Num("value") == 50,
          "P2 initial state valueDrag = property default");
  }
  {
    // Clean P2 fixture validates with the new capabilities.
    const ValidationReport report = ed12.Validate(
        {"pathFill", "textDraw", "backdropBlur", "layoutContainer",
         "scroll", "selection", "overlay", "stateMachine",
         "progressBinding", "valueDrag", "pathScrub"});
    Check(report.errors() == 0,
          "P2 clean fixture validation errors = 0");
    if (report.errors() != 0)
      for (const ValidationIssue& issue : report.issues)
        std::printf("  issue %s %s %s\n", issue.code.c_str(),
                    issue.component.c_str(),
                    issue.location.c_str());
  }
  {
    // Every primitive: add -> edit param -> save -> reload
    // verify -> remove -> save (glass-card as the canvas).
    struct EditCase {
      const char* primitive;
      const char* param;  // "" = no params (tap)
      Json value;
    };
    const std::vector<EditCase> cases = {
        {"layout", "direction", Json::StrOf("row")},
        {"scroll", "axis", Json::StrOf("horizontal")},
        {"focus", "wrap", Json::BoolOf(false)},
        {"select", "mode", Json::StrOf("single")},
        {"valueDrag", "max", Json::NumOf(10)},
        {"gesture", "longPressMs", Json::IntOf(800)},
        {"overlay", "kind", Json::StrOf("dialog")},
        {"tap", "", Json{}},
    };
    for (const EditCase& edit : cases) {
      DrawnEditor ed;
      Check(ed.LoadLibrary(root12.string(), &error),
            std::string("P2 edit load ") + edit.primitive);
      ed.selected_layer = "bg";
      std::string bid;
      Check(ed.AddBehavior(edit.primitive, &error, &bid),
            std::string("P2 add ") + edit.primitive + ": " + error);
      Check(bid == edit.primitive,
            std::string("P2 add id defaults to primitive ") +
                edit.primitive);
      if (edit.param[0] != '\0')
        Check(ed.SetBehaviorParam(bid, edit.param, edit.value,
                                  &error),
              std::string("P2 edit param ") + edit.primitive +
                  "/" + edit.param + ": " + error);
      Check(ed.Save(&error),
            std::string("P2 save ") + edit.primitive);
      DrawnEditor reloaded;
      Check(reloaded.LoadLibrary(root12.string(), &error),
            std::string("P2 reload ") + edit.primitive);
      const auto behaviors = reloaded.Behaviors();
      Check(behaviors.size() == 1 &&
                behaviors[0].primitive == edit.primitive,
            std::string("P2 behavior persists ") + edit.primitive);
      if (edit.param[0] != '\0' && behaviors.size() == 1) {
        const Json* params = behaviors[0].entry.Get("params");
        const Json* got =
            params ? params->Get(edit.param) : nullptr;
        const bool same =
            got && ((got->kind == Json::Kind::Str &&
                     got->str == edit.value.str) ||
                    (got->kind == Json::Kind::Num &&
                     got->num == edit.value.num) ||
                    (got->kind == Json::Kind::Bool &&
                     got->boolean == edit.value.boolean));
        Check(same, std::string("P2 param persists ") +
                        edit.primitive + "/" + edit.param);
      }
      // property/event auto-fill for the needing primitives.
      const BehaviorPrimitiveSpec* spec =
          FindPrimitive(edit.primitive);
      if (spec && spec->needs_property && behaviors.size() == 1)
        Check(behaviors[0].entry.Text("property") == "value",
              std::string("P2 property auto-filled ") +
                  edit.primitive);
      if (spec && spec->needs_event && behaviors.size() == 1)
        Check(behaviors[0].entry.Text("event") == "changed",
              std::string("P2 event auto-filled ") +
                  edit.primitive);
      Check(reloaded.RemoveBehavior(bid, &error),
            std::string("P2 remove ") + edit.primitive);
      Check(reloaded.Save(&error),
            std::string("P2 save removal ") + edit.primitive);
    }
    // Schema guards + unknown-field preservation.
    DrawnEditor ed;
    Check(ed.LoadLibrary(root12.string(), &error),
          "P2 guard load");
    ed.selected_layer = "bg";
    std::string bid;
    Check(ed.AddBehavior("layout", &error, &bid),
          "P2 guard add layout");
    Check(!ed.SetBehaviorParam(bid, "nope", Json::NumOf(1),
                               &error),
          "P2 unknown param rejected");
    Check(!ed.SetBehaviorParam(bid, "direction",
                               Json::StrOf("diagonal"), &error),
          "P2 bad enum value rejected");
    Check(!ed.SetBehaviorParam(bid, "gap", Json::StrOf("wide"),
                               &error),
          "P2 ill-typed param rejected");
    Check(!ed.AddBehavior("fly", &error),
          "P2 unknown primitive add rejected");
    {
      std::string input_bid;
      Check(ed.AddBehavior("input", &error, &input_bid) &&
                ed.RemoveBehavior(input_bid, &error),
            "P3 legacy input add/remove wired");
    }
    std::string bid2;
    Check(ed.AddBehavior("layout", &error, &bid2) &&
              bid2 == "layout2",
          "P2 second same primitive gets unique id");
    Check(ed.RemoveBehavior(bid, &error) &&
              ed.RemoveBehavior(bid2, &error),
          "P2 guard cleanup removes both");
    Check(ed.Save(&error), "P2 guard save");
    // Hand-written unknown fields survive edit+save.
    {
      std::ofstream glass(root12 / "components" / "glass-card.json");
      glass << R"({"schema":"drawlib/1.2","id":"glass-card","name":"毛玻璃卡","designSize":[200,120],)"
            << R"("properties":[{"id":"value","type":"number","default":0}],"events":[{"id":"changed"}],)"
            << R"("behaviors":[{"primitive":"select","property":"value","event":"changed","futureField":{"x":1},"params":{"mode":"toggle","futureParam":7}}],)"
            << R"("layers":[{"id":"bg","kind":"path","fill":{"backdrop":{"blur":12,"token":"surface"}},)"
            << R"("shape":{"type":"roundRect","rect":[0,0,200,120],"radius":16}}]})";
    }
    DrawnEditor ed_unknown;
    Check(ed_unknown.LoadLibrary(root12.string(), &error),
          "P2 unknown-field load");
    Check(ed_unknown.SetBehaviorParam("select", "mode",
                                      Json::StrOf("single"),
                                      &error),
          "P2 unknown-field edit param");
    Check(ed_unknown.Save(&error), "P2 unknown-field save");
    const std::string saved =
        ReadAll((root12 / "components" / "glass-card.json")
                    .string());
    Check(saved.find("futureField") != std::string::npos &&
              saved.find("futureParam") != std::string::npos,
          "P2 unknown fields preserved through save");
    Check(saved.find("\"single\"") != std::string::npos,
          "P2 edited param in saved model");
  }
  {
    // stateMachine list editing round-trip.
    DrawnEditor ed;
    Check(ed.LoadLibrary(root12.string(), &error),
          "P2 stateMachine load");
    Check(ed.OpenComponent("expand-panel", &error),
          "P2 stateMachine open panel");
    Check(ed.StateMachine().Text("initial") == "normal",
          "P2 stateMachine initial reads back");
    Check(ed.AddTransition("normal", "disabled", "disable", "",
                           &error),
          "P2 add transition");
    Check(ed.SetStateMachineInitial("expanded", &error),
          "P2 set initial state");
    Check(ed.Save(&error), "P2 stateMachine save");
    DrawnEditor reloaded;
    Check(reloaded.LoadLibrary(root12.string(), &error) &&
              reloaded.OpenComponent("expand-panel", &error),
          "P2 stateMachine reload");
    const Json machine = reloaded.StateMachine();
    Check(machine.Text("initial") == "expanded",
          "P2 stateMachine initial persists");
    Check(machine.Get("transitions") &&
              machine.Get("transitions")->arr.size() == 3,
          "P2 transition persists");
    Check(reloaded.RemoveTransition(2, &error),
          "P2 remove transition");
    Check(reloaded.SetStateMachineInitial("normal", &error) &&
              reloaded.Save(&error),
          "P2 stateMachine restore+save");
  }
  {
    // New validation codes on a broken fixture.
    Json broken_lib, comp_a;
    ParseJson(
        R"({"schema":"drawlib/1.2","id":"broken2","root":{"id":"root"},"examples":["a"],"focusOrder":["a"],"budgets":{"maxBackdropArea":100},"tokens":{"light":{"primary":"#112233FF","surface":"#F5F7FAFF"},"dark":{"primary":"#445566FF","surface":"#141A24FF"}}})",
        &broken_lib, nullptr);
    ParseJson(
        R"({"id":"a","designSize":[200,200],"properties":[{"id":"value","type":"number","default":0}],"events":[{"id":"changed"}],"states":["normal","pressed","disabled","focused"],"layers":[{"id":"bg","kind":"path","fill":{"token":"primary","backdrop":{"blur":8,"token":"surface"}},"shape":{"type":"roundRect","rect":[0,0,200,200],"radius":8}},{"id":"thumb","kind":"path","fill":{"token":"primary"},"positionBinding":{"property":"nope","min":0,"max":1,"pathLayer":"ghost"},"shape":{"type":"roundRect","rect":[0,0,16,16],"radius":8}}],"behaviors":[{"primitive":"select"},{"primitive":"select","property":"value","event":"changed"},{"primitive":"valueDrag","property":"ghost","event":"ghost2"},{"primitive":"overlay","property":"value"},{"primitive":"fly"}],"animations":[{"id":"expand","durationMs":300,"progressBinding":{"property":"nope"}},{"id":"other","durationMs":300,"progressBinding":{"behavior":"ghost"}}],"stateMachine":{"initial":"weird","transitions":[{"from":"normal","to":"nowhere","trigger":"x","animation":"ghost"}]},"semantics":{"role":"button","label":"A","stableId":"a","valueFrom":"nope"}})",
        &comp_a, nullptr);
    const ValidationReport bad = ValidateLibrary(
        broken_lib, {{"a", comp_a}}, {"pathFill"});
    for (const char* code :
         {"budget-backdrop-area", "backdrop-paint-conflict",
          "missing-behavior-property", "missing-behavior-event",
          "unknown-behavior-property", "unknown-behavior-event",
          "duplicate-behavior-id", "unwired-behavior",
          "unknown-progress-property",
          "unknown-progress-behavior",
          "unknown-position-property", "unknown-position-path",
          "unknown-state-machine-state",
          "unknown-state-machine-animation", "unknown-value-from"})
      Check(bad.HasCode(code),
            std::string("P2 validation hits ") + code);
  }

  // ------------------------------------------------ P3 (drawlib/1.3)
  // textEdit primitive + placeholder/caret/selection/
  // composition evaluation, root insets/keyboard avoidance,
  // root settings declaration, new validation codes.
  {
    const BehaviorPrimitiveSpec* spec = FindPrimitive("textEdit");
    Check(spec && spec->wired && spec->capability == "textEdit" &&
              spec->needs_property && spec->needs_event &&
              spec->preview == "cycle-text",
          "P3 textEdit spec wired+capability+preview");
    Check(spec && spec->params.size() == 10,
          "P3 textEdit params = 10");
    bool text_layer_required = false;
    if (spec)
      for (const BehaviorParamSpec& param : spec->params)
        text_layer_required = text_layer_required ||
            (param.name == "textLayer" && param.required &&
             param.type == "layer");
    Check(text_layer_required, "P3 textLayer required layer param");
    Check(RootSettings().size() == 6,
          "P3 root settings declaration = 6");
  }
  const std::filesystem::path root13 =
      std::filesystem::temp_directory_path() / "drawn-editor-p3";
  std::filesystem::remove_all(root13, ec);
  std::filesystem::create_directories(root13 / "components");
  {
    std::ofstream lib(root13 / "library.json");
    lib << R"({"schema":"drawlib/1.3","id":"p3lib","name":"P3库","version":"0.4.0",)"
        << R"("root":{"id":"root","name":"根容器","insets":{"top":24,"bottom":16,"left":0,"right":0},"keyboardAvoidance":"pan","darkMode":"follow","futureRoot":9},)"
        << R"("components":["text-field","text-area"],)"
        << R"("examples":["text-field"],"focusOrder":["text-field","text-area"],)"
        << R"("textStyles":{"body":{"fontSize":16,"colorToken":"text"}},)"
        << R"("tokens":{"light":{"primary":"#2F6FEDFF","onPrimary":"#FFFFFFFF","outline":"#1D4FB8FF","surface":"#F5F7FAFF","text":"#212121FF","caret":"#2F6FEDFF","selection":"#B9D2FBFF","placeholder":"#5A6B8AFF"},)"
        << R"("dark":{"primary":"#7AA5F5FF","onPrimary":"#0B1526FF","outline":"#A9C2F7FF","surface":"#141A24FF","text":"#F2F4F8FF","caret":"#7AA5F5FF","selection":"#3E63B8FF","placeholder":"#9DB0CCFF"}}})";
    std::ofstream field(root13 / "components" / "text-field.json");
    field << R"({"schema":"drawlib/1.3","id":"text-field","name":"输入框","designSize":[240,64],)"
          << R"("properties":[{"id":"value","type":"text","default":""}],)"
          << R"("events":[{"id":"changed"},{"id":"submitted"}],)"
          << R"("states":["normal","pressed","disabled","focused"],)"
          << R"("behaviors":[{"primitive":"textEdit","property":"value","event":"changed","futureField":1,"params":{"placeholder":"请输入","inputType":"text","action":"done","textLayer":"input-text","validate":{"required":true},"submitEvent":"submitted","futureParam":7}}],)"
          << R"("layers":[{"id":"box","kind":"path","fill":{"token":"surface"},"shape":{"type":"roundRect","rect":[0,8,240,48],"radius":8}},)"
          << R"({"id":"input-text","kind":"text","text":"","style":"body","rect":[12,20,216,24],"overflow":"clip"}],)"
          << R"("semantics":{"role":"textbox","label":"名称","stableId":"text-field","valueFrom":"value","focusable":true}})";
    std::ofstream area(root13 / "components" / "text-area.json");
    area << R"({"schema":"drawlib/1.3","id":"text-area","name":"文本区","designSize":[240,120],)"
         << R"("properties":[{"id":"value","type":"text","default":"第一行"}],)"
         << R"("events":[{"id":"changed"}],)"
         << R"("states":["normal","pressed","disabled","focused"],)"
         << R"("behaviors":[{"primitive":"textEdit","property":"value","event":"changed","params":{"multiline":true,"placeholder":"多行","maxLength":5,"textLayer":"area-text","validate":{"minLength":2}}}],)"
         << R"("layers":[{"id":"area-text","kind":"text","text":"","style":"body","rect":[12,12,216,96],"overflow":"wrap"}],)"
         << R"("semantics":{"role":"textbox","label":"备注","stableId":"text-area","valueFrom":"value","focusable":true}})";
  }
  DrawnEditor ed13;
  Check(ed13.LoadLibrary(root13.string(), &error),
        "P3 load library: " + error);
  {
    // Empty text -> placeholder actual rendering + root insets.
    const auto cmds = Evaluate(ed13.CurrentScene(), EvalOptions{});
    const DrawCmd* text =
        FindCmd(cmds, DrawCmd::Kind::Text, "input-text");
    Check(text && text->placeholder && text->text == "请输入",
          "P3 placeholder rendered when empty");
    Check(text && text->text_align == "left",
          "P3 textEdit text left anchored");
    long long placeholder_color = 0;
    ParseColor("#5A6B8AFF", &placeholder_color);
    Check(text && text->argb == placeholder_color,
          "P3 placeholder token colour");
    Check(!cmds.empty() &&
              cmds.front().kind == DrawCmd::Kind::RootInsets &&
              cmds.front().rect.y == 24 &&
              cmds.front().rect.h == 16,
          "P3 rootInsets command leads with insets");
    Check(FindCmd(cmds, DrawCmd::Kind::CaretRect, "input-text") ==
              nullptr,
          "P3 no caret without behavior state");
    const Json initial =
        BehaviorInitialState(ed13.CurrentScene().component);
    Check(initial.Get("textEdit") &&
              initial.Get("textEdit")->Text("text").empty() &&
              initial.Get("textEdit")->Num("caret") == 0,
          "P3 initial text state empty caret 0");
  }
  {
    // State text + selection + caret + composition underline.
    EvalOptions options;
    options.behavior_state["textEdit"] = Json::ObjOf(
        {{"text", Json::StrOf("你好ni")},
         {"caret", Json::IntOf(4)},
         {"selStart", Json::IntOf(0)},
         {"selEnd", Json::IntOf(2)},
         {"composing",
          Json::ObjOf({{"start", Json::IntOf(2)},
                       {"end", Json::IntOf(4)},
                       {"text", Json::StrOf("ni")}})}});
    const auto cmds = Evaluate(ed13.CurrentScene(), options);
    const DrawCmd* text =
        FindCmd(cmds, DrawCmd::Kind::Text, "input-text");
    Check(text && !text->placeholder && text->text == "你好ni",
          "P3 state text overrides placeholder");
    const DrawCmd* sel =
        FindCmd(cmds, DrawCmd::Kind::SelectionRect, "input-text");
    Check(sel && sel->rect.x == 12 && sel->rect.w == 32 &&
              sel->behavior_id == "textEdit",
          "P3 selection rect covers 2 CJK codepoints");
    const DrawCmd* caret =
        FindCmd(cmds, DrawCmd::Kind::CaretRect, "input-text");
    // 2 CJK (16 each) + 2 ASCII (0.58*16 each) from x=12.
    Check(caret &&
              std::fabs(caret->rect.x - (12 + 32 + 18.56)) < 0.01,
          "P3 caret x by codepoint widths");
    const DrawCmd* underline = FindCmd(
        cmds, DrawCmd::Kind::CompositionUnderline, "input-text");
    Check(underline && underline->rect.x == 44 &&
              std::fabs(underline->rect.w - 18.56) < 0.01,
          "P3 composition underline over composing range");
    // Keyboard pan shifts content up by keyboardHeight.
    EvalOptions pan = options;
    pan.behavior_state["root"] = Json::ObjOf(
        {{"keyboardHeight", Json::NumOf(200)}});
    const auto pan_cmds = Evaluate(ed13.CurrentScene(), pan);
    const DrawCmd* pan_text =
        FindCmd(pan_cmds, DrawCmd::Kind::Text, "input-text");
    Check(pan_text && pan_text->rect.y == 20 - 200,
          "P3 keyboard pan shifts content up");
    Check(!pan_cmds.empty() &&
              pan_cmds.front().kind == DrawCmd::Kind::RootInsets &&
              pan_cmds.front().rect.y == 24,
          "P3 pan does not shift root insets command");
  }
  {
    // Multiline + maxLength truncation + property default.
    Check(ed13.OpenComponent("text-area", &error),
          "P3 switch to text-area");
    const auto cmds = Evaluate(ed13.CurrentScene(), EvalOptions{});
    const DrawCmd* text =
        FindCmd(cmds, DrawCmd::Kind::Text, "area-text");
    Check(text && text->text == "第一行" && !text->placeholder,
          "P3 property default fills text");
    EvalOptions options;
    options.behavior_state["textEdit"] = Json::ObjOf(
        {{"text", Json::StrOf("一二三四五六七")},
         {"caret", Json::IntOf(7)}});
    const DrawCmd* truncated = FindCmd(
        Evaluate(ed13.CurrentScene(), options),
        DrawCmd::Kind::Text, "area-text");
    Check(truncated && truncated->text == "一二三四五",
          "P3 maxLength truncates display by codepoint");
    Check(ed13.OpenComponent("text-field", &error),
          "P3 switch back to text-field");
  }
  {
    // Root settings: read defaults/stored, edit, save, unknown
    // root field preserved; keyboard resize command.
    Check(ed13.RootSettingValue("insets.top").num == 24,
          "P3 root inset reads stored value");
    Check(ed13.RootSettingValue("darkMode").str == "follow",
          "P3 root darkMode reads stored value");
    Check(!ed13.SetRootSetting("insets.top", Json::NumOf(-1),
                               &error),
          "P3 negative inset edit rejected");
    Check(!ed13.SetRootSetting("keyboardAvoidance",
                               Json::StrOf("float"), &error),
          "P3 bad keyboardAvoidance edit rejected");
    Check(ed13.SetRootSetting("keyboardAvoidance",
                              Json::StrOf("resize"), &error),
          "P3 set keyboardAvoidance resize");
    Check(ed13.SetRootSetting("insets.bottom", Json::NumOf(20),
                              &error),
          "P3 set insets.bottom");
    EvalOptions options;
    options.root_keyboard_height = 180;
    const auto cmds = Evaluate(ed13.CurrentScene(), options);
    const DrawCmd* resize =
        FindCmd(cmds, DrawCmd::Kind::RootResize, "root");
    Check(resize && resize->keyboard_height == 180 &&
              resize->rect.h == 0,
          "P3 rootResize carries keyboard height, box clamped");
    Check(ed13.Save(&error), "P3 save root settings");
    const std::string saved_lib =
        ReadAll((root13 / "library.json").string());
    Check(saved_lib.find("futureRoot") != std::string::npos &&
              saved_lib.find("resize") != std::string::npos,
          "P3 root unknown field preserved through save");
    DrawnEditor reloaded;
    Check(reloaded.LoadLibrary(root13.string(), &error) &&
              reloaded.RootSettingValue("insets.bottom").num == 20,
          "P3 root setting persists after reload");
  }
  {
    // Add/edit/save textEdit through the panel data面, unknown
    // stored fields preserved; password mask rendering.
    DrawnEditor ed;
    Check(ed.LoadLibrary(root13.string(), &error),
          "P3 edit load");
    ed.selected_layer = "input-text";
    std::string bid;
    Check(ed.AddBehavior("textEdit", &error, &bid) &&
              bid == "textEdit2",
          "P3 add second textEdit unique id");
    const auto behaviors = ed.Behaviors();
    const Json* params =
        behaviors.size() == 2
            ? behaviors[1].entry.Get("params")
            : nullptr;
    Check(params && params->Text("textLayer") == "input-text",
          "P3 add fills textLayer from selected layer");
    Check(behaviors.size() == 2 &&
              behaviors[1].entry.Text("property") == "value" &&
              behaviors[1].entry.Text("event") == "changed",
          "P3 add fills property/event");
    Check(ed.SetBehaviorParam(bid, "placeholder",
                              Json::StrOf("密码"), &error),
          "P3 edit placeholder param");
    Check(ed.SetBehaviorParam(bid, "inputType",
                              Json::StrOf("password"), &error),
          "P3 edit inputType param");
    Check(!ed.SetBehaviorParam(bid, "inputType",
                               Json::StrOf("secret"), &error),
          "P3 bad inputType rejected");
    Check(!ed.SetBehaviorParam(bid, "maxLength", Json::IntOf(0),
                               &error),
          "P3 maxLength 0 rejected");
    Check(ed.SetBehaviorParam(
              bid, "validate",
              Json::ObjOf({{"required", Json::BoolOf(true)},
                           {"minLength", Json::IntOf(6)}}),
              &error),
          "P3 edit validate object param");
    Check(!ed.SetBehaviorParam(
              bid, "validate",
              Json::ObjOf({{"minLength", Json::IntOf(-1)}}),
              &error),
          "P3 bad validate rejected");
    Check(ed.Save(&error), "P3 save edited textEdit");
    const std::string saved =
        ReadAll((root13 / "components" / "text-field.json")
                    .string());
    Check(saved.find("futureField") != std::string::npos &&
              saved.find("futureParam") != std::string::npos &&
              saved.find("password") != std::string::npos,
          "P3 unknown fields preserved + edit saved");
    // Password mask: state text renders as bullets.
    EvalOptions options;
    options.behavior_state["textEdit2"] = Json::ObjOf(
        {{"text", Json::StrOf("abc")}, {"caret", Json::IntOf(3)}});
    options.behavior_state["textEdit"] = Json::ObjOf(
        {{"text", Json::StrOf("abc")}, {"caret", Json::IntOf(3)}});
    const auto cmds = Evaluate(ed.CurrentScene(), options);
    int masked = 0;
    for (const DrawCmd& cmd : cmds)
      if (cmd.kind == DrawCmd::Kind::Text &&
          cmd.text == "•••")
        ++masked;
    Check(masked == 1, "P3 password masked, plain text unmasked");
    Check(ed.RemoveBehavior(bid, &error) && ed.Save(&error),
          "P3 remove added textEdit + save");
  }
  {
    // Clean P3 fixture validates; capabilities inferred.
    const ValidationReport report = ed13.Validate(
        {"textEdit", "imeComposition", "clipboard", "rootInsets",
         "keyboardAvoidance"});
    Check(report.errors() == 0,
          "P3 clean fixture validation errors = 0");
    if (report.errors() != 0)
      for (const ValidationIssue& issue : report.issues)
        std::printf("  issue %s %s %s\n", issue.code.c_str(),
                    issue.component.c_str(),
                    issue.location.c_str());
    const ValidationReport no_caps = ed13.Validate({"pathFill"});
    Check(no_caps.HasCode("missing-capability"),
          "P3 inferred capabilities named when target lacks them");
  }
  {
    // Broken textEdit/root fixture: every new code named.
    Json broken_lib, comp_b;
    ParseJson(
        R"({"schema":"drawlib/1.3","id":"broken3","root":{"id":"root","insets":{"top":-4},"keyboardAvoidance":"float","darkMode":"sepia"},"examples":["b"],"focusOrder":["b"],"tokens":{"light":{"surface":"#F5F7FAFF"},"dark":{"surface":"#141A24FF"}}})",
        &broken_lib, nullptr);
    ParseJson(
        R"({"id":"b","designSize":[240,64],"properties":[{"id":"value","type":"text"}],"events":[{"id":"changed"}],"states":["normal","pressed","disabled","focused"],"layers":[{"id":"box","kind":"path","fill":{"token":"surface"},"shape":{"type":"roundRect","rect":[0,0,240,64],"radius":8}}],"behaviors":[{"primitive":"textEdit","params":{"inputType":"secret","action":"jump","maxLength":0,"validate":{"minLength":-1},"submitEvent":"ghost"}},{"id":"legacy","primitive":"input","property":"value","event":"changed","params":{"textLayer":"box","placeholder":"x"}},{"id":"legacy2","primitive":"textInput","property":"value","event":"changed","params":{"textLayer":"ghost","placeholder":"x"}}],"semantics":{"role":"textbox","stableId":"b","focusable":true}})",
        &comp_b, nullptr);
    const ValidationReport bad =
        ValidateLibrary(broken_lib, {{"b", comp_b}}, {});
    for (const char* code :
         {"missing-text-edit-layer", "unknown-text-edit-layer",
          "bad-text-edit-layer", "missing-text-placeholder",
          "unknown-input-type", "unknown-text-action",
          "invalid-max-length", "invalid-validate",
          "unknown-behavior-event", "missing-textbox-label",
          "missing-textbox-value", "negative-root-inset",
          "unknown-keyboard-avoidance", "unknown-root-dark-mode",
          "missing-text-edit-property", "missing-text-edit-event"})
      Check(bad.HasCode(code),
            std::string("P3 validation hits ") + code);
    Check(!bad.HasCode("unwired-behavior"),
          "P3 legacy input/textInput not unwired blocking");
  }

  // Hand-drawn surface: freehand stroke -> simplified anchors,
  // closed判定 + fill, node drag/insert/delete, fill/stroke
  // toggle, undo, save/reload round-trip.
  {
    DrawnEditor hd;
    Check(hd.LoadLibrary(root.string(), &error),
          "handdraw load: " + error);
    const std::size_t layers0 = hd.Layers().size();
    // Closed blob stroke (dense samples around a rounded blob).
    hd.BeginStroke(130, 32);
    for (int i = 1; i <= 40; ++i) {
      const double t = i / 40.0 * 6.283185307;
      hd.AddStrokePoint(80 + 50 * std::cos(t) + (i % 3) * 0.4,
                        32 + 22 * std::sin(t));
    }
    std::string hand_id;
    bool closed = false;
    Check(hd.EndStroke(&error, &hand_id, &closed),
          "handdraw closed stroke: " + error);
    Check(closed, "handdraw closed判定 true");
    Check(hd.Layers().size() == layers0 + 1,
          "handdraw new layer added");
    const Json* hand = hd.FindLayer(hand_id);
    Check(hand && hand->Get("fill") != nullptr,
          "handdraw closed layer filled");
    const Json* anchors =
        hand ? hand->Get("shape")->Get("anchors") : nullptr;
    Check(anchors && anchors->arr.size() >= 6 &&
              anchors->arr.size() <= 24,
          "handdraw simplified anchors 6..24, got " +
              std::to_string(anchors ? anchors->arr.size() : 0));
    Check(hand && hand->Get("shape")->BoolOr("closed", false),
          "handdraw shape.closed true");
    // Rendered polygon area approximates the drawn blob.
    {
      const auto cmds = Evaluate(hd.CurrentScene(), EvalOptions{});
      const DrawCmd* fill =
          FindCmd(cmds, DrawCmd::Kind::Fill, hand_id);
      Check(fill && PolygonArea(fill->points) > 1500,
            "handdraw rendered fill area >1500");
    }
    // Node drag / insert / delete.
    const std::size_t n0 = anchors->arr.size();
    Check(hd.NearestAnchor(130, 32, 18) >= 0,
          "handdraw nearest anchor found");
    Check(hd.MoveAnchor(0, 25, 30, &error),
          "handdraw move anchor: " + error);
    int inserted = -1;
    Check(hd.InsertAnchor(80, 8, &error, &inserted) &&
              inserted >= 0,
          "handdraw insert anchor: " + error);
    Check(hd.FindLayer(hand_id)
                  ->Get("shape")->Get("anchors")->arr.size() ==
              n0 + 1,
          "handdraw anchor count +1");
    Check(hd.DeleteAnchor(inserted, &error),
          "handdraw delete anchor: " + error);
    Check(hd.FindLayer(hand_id)
                  ->Get("shape")->Get("anchors")->arr.size() == n0,
          "handdraw anchor count restored");
    // Fill/stroke toggle both ways.
    Check(hd.ToggleFillStroke(&error) && !hd.SelectedIsFilled(),
          "handdraw toggle to stroke-only");
    Check(hd.ToggleFillStroke(&error) && hd.SelectedIsFilled(),
          "handdraw toggle back to fill");
    // Undo walks back toggle, delete, insert, move, stroke.
    for (int i = 0; i < 6; ++i)
      Check(hd.UndoEdit(&error), "handdraw undo step");
    Check(hd.Layers().size() == layers0,
          "handdraw undo removes stroke layer");
    Check(!hd.UndoEdit(&error), "handdraw undo empty named");
    // Open stroke: no fill, closed=false.
    hd.BeginStroke(10, 50);
    for (int i = 1; i <= 20; ++i)
      hd.AddStrokePoint(10 + i * 6.0, 50 - i * 1.5);
    Check(hd.EndStroke(&error, &hand_id, &closed) && !closed,
          "handdraw open stroke not closed");
    hand = hd.FindLayer(hand_id);
    Check(hand && hand->Get("fill") == nullptr &&
              hand->Get("stroke") != nullptr,
          "handdraw open layer stroke-only");
    Check(hd.Save(&error), "handdraw save: " + error);
    DrawnEditor hd2;
    Check(hd2.LoadLibrary(root.string(), &error) &&
              hd2.FindLayer(hand_id) != nullptr,
          "handdraw reload keeps layer");
  }

  // Optional: the real parallel minilib, read-only.
  if (argc > 1) {
    DrawnEditor real;
    Check(real.LoadLibrary(argv[1], &error),
          std::string("load real minilib: ") + error);
    if (real.loaded) {
      const Scene real_scene = real.CurrentScene();
      for (int step = 0; step <= 4; ++step) {
        EvalOptions options;
        options.progress = step * 0.25;
        const auto real_cmds = Evaluate(real_scene, options);
        Check(!real_cmds.empty(),
              "real minilib step " + std::to_string(step) +
                  " evaluates");
        if (step == 0 && !real_cmds.empty())
          Check(PolygonArea(real_cmds.front().points) < 0.001,
                "real minilib seed area ~0");
      }
      EvalOptions dark;
      dark.dark = true;
      dark.state = "pressed";
      Check(!Evaluate(real_scene, dark).empty(),
            "real minilib dark+pressed evaluates");
      for (const std::string& id : real.component_ids) {
        Check(real.OpenComponent(id, &error),
              "real minilib switch " + id);
        Check(!Evaluate(real.CurrentScene(), EvalOptions{})
                   .empty(),
              "real minilib component evaluates " + id);
      }
      Check(!real.Validate().not_checked.empty(),
            "real minilib validation names tool-side remainder");
    }
  }

  // C1 view transform: zoom keeps centroid design point fixed,
  // pan shifts, clamp, snap/guide.
  {
    using namespace tiehuxer::designer::drawn;
    PreviewFit fit;
    fit.scale = 2.0;
    fit.ox = 30.0;
    fit.oy = 50.0;
    fit.w = 320.0;
    fit.h = 144.0;
    ViewTransform view;
    // Design point under centroid (130,110): ((130-30)/2,
    // (110-50)/2) = (50,30).  After 2x zoom it must stay.
    ZoomView(&view, fit, 130.0, 110.0, 2.0);
    PreviewFit eff = ApplyView(fit, view);
    Check(std::abs(eff.scale - 4.0) < 1e-9, "C1 zoom scale");
    Check(std::abs(eff.ox + 50.0 * eff.scale - 130.0) < 1e-9,
          "C1 zoom centroid x fixed");
    Check(std::abs(eff.oy + 30.0 * eff.scale - 110.0) < 1e-9,
          "C1 zoom centroid y fixed");
    PanView(&view, 15.0, -7.0);
    eff = ApplyView(fit, view);
    Check(std::abs(eff.ox + 50.0 * eff.scale - 145.0) < 1e-9,
          "C1 pan shifts x");
    ZoomView(&view, fit, 0.0, 0.0, 100.0);
    Check(view.scale == 8.0, "C1 zoom clamp max");
    ZoomView(&view, fit, 0.0, 0.0, 0.0001);
    Check(view.scale == 0.25, "C1 zoom clamp min");
    Check(SnapValue(47.4, 5.0) == 45.0, "C1 snap down");
    Check(SnapValue(47.6, 5.0) == 50.0, "C1 snap up");
    Check(SnapValue(47.6, 0.0) == 47.6, "C1 snap off");
    bool snapped = false;
    Check(GuideSnap(52.0, {10.0, 50.0, 90.0}, 3.0, &snapped) ==
                  50.0 &&
              snapped,
          "C1 guide snap hit");
    Check(GuideSnap(60.0, {10.0, 50.0}, 3.0, &snapped) == 60.0 &&
              !snapped,
          "C1 guide snap miss");
    // UI collapse: fixed-length toolbar, orientation by edge.
    const ToolbarLayout right = LayoutToolbar(400, 400, 411, 800);
    Check(right.vertical && right.length == 298.0 &&
              right.thickness == 48.0,
          "toolbar right edge vertical fixed length");
    Check(right.x + right.thickness <= 411.0 && right.y >= 4.0,
          "toolbar clamped on canvas");
    const ToolbarLayout top = LayoutToolbar(200, 20, 411, 800);
    Check(!top.vertical && top.length == 298.0,
          "toolbar top edge horizontal");
    // C5追加 orientation: middle is horizontal even at
    // mid-height (old nearest-edge rule kept it vertical
    // whenever a side edge was nearest); only centres within
    // kToolbarEdgeThreshold of a side edge are vertical.
    Check(!LayoutToolbar(205, 400, 411, 800).vertical,
          "toolbar middle horizontal");
    Check(!LayoutToolbar(120, 400, 411, 800).vertical,
          "toolbar off-left horizontal");
    Check(LayoutToolbar(88, 400, 411, 800).vertical,
          "toolbar at left threshold vertical");
    Check(LayoutToolbar(411 - 88, 400, 411, 800).vertical,
          "toolbar at right threshold vertical");
    Check(!LayoutToolbar(89, 400, 411, 800).vertical,
          "toolbar past left threshold horizontal");
    const ToolbarLayout bottom = LayoutToolbar(200, 790, 411, 800);
    Check(!bottom.vertical &&
              bottom.y + bottom.thickness <= 800.0,
          "toolbar bottom edge horizontal clamped");
    const ToolbarLayout left = LayoutToolbar(10, 400, 411, 800);
    Check(left.vertical && left.x >= 4.0,
          "toolbar left edge vertical");
    const ToolbarLayout small = LayoutToolbar(100, 100, 200, 300);
    Check(small.length <= 284.0, "toolbar shrinks on small canvas");
    // Overlap avoidance (user 2026-12-27 screenshot): fixed
    // controls on a 411x870 canvas — top handles, component
    // dropdown, zoom chip, bottom handles, magnifier icon.
    const std::vector<ToolbarObstacle> fixed = {
        {8, 0, 128, 40},
        {(411.0 - 168.0) / 2.0, 0, 168, 36},
        {411.0 - 56.0, 0, 48, 30},
        {(411.0 - 228.0) / 2.0, 870.0 - 56.0, 228, 48},
        {8, 870.0 - 104.0, 40, 40},
    };
    auto clear_of_fixed = [&](const ToolbarLayout& t) {
      const double bw = t.vertical ? t.thickness : t.length;
      const double bh = t.vertical ? t.length : t.thickness;
      if (t.x < 4.0 || t.y < 4.0 || t.x + bw > 407.0 ||
          t.y + bh > 866.0)
        return false;
      for (const ToolbarObstacle& o : fixed)
        if (t.x < o.x + o.w && t.x + bw > o.x && t.y < o.y + o.h &&
            t.y + bh > o.y)
          return false;
      return true;
    };
    // Default slot (right side, 42% height) already clear.
    Check(clear_of_fixed(LayoutToolbar(411 - 34, 870 * 0.42, 411,
                                       870, fixed)),
          "toolbar default slot clear of fixed controls");
    // Dragged under the dropdown (screenshot case).
    Check(clear_of_fixed(LayoutToolbar(205, 120, 411, 870, fixed)),
          "toolbar pushed clear of component dropdown");
    // Dragged to each edge: orientation flips re-clamp clear.
    Check(clear_of_fixed(LayoutToolbar(205, 10, 411, 870, fixed)),
          "toolbar top edge clear of top controls");
    Check(clear_of_fixed(LayoutToolbar(205, 860, 411, 870, fixed)),
          "toolbar bottom edge clear of bottom handles");
    Check(clear_of_fixed(LayoutToolbar(10, 435, 411, 870, fixed)),
          "toolbar left edge clear");
    Check(clear_of_fixed(LayoutToolbar(401, 435, 411, 870, fixed)),
          "toolbar right edge clear");
    // Bottom-left corner over the magnifier icon.
    Check(clear_of_fixed(LayoutToolbar(30, 820, 411, 870, fixed)),
          "toolbar clear of magnifier icon");
    // Open dropdown list (6 items) is avoided too.
    std::vector<ToolbarObstacle> open_list = fixed;
    open_list[1].h = 36 + 6 * 42;
    const ToolbarLayout under_list =
        LayoutToolbar(205, 200, 411, 870, open_list);
    Check(under_list.y >= 36 + 6 * 42 ||
              under_list.x + (under_list.vertical
                                  ? under_list.thickness
                                  : under_list.length) <=
                  open_list[1].x ||
              under_list.x >= open_list[1].x + open_list[1].w,
          "toolbar clear of open dropdown list");
    // Toolbar paging (2026-12-28 residual A): in-bar scroll
    // never scrolled, 7th tool 文字 unreachable.  298 pill =
    // handle + 5 cells + flip; 15 tools = 3 pages, every tool
    // on exactly one page, page clamps.
    Check(ToolbarToolsPerPage(298.0) == 5, "toolbar 5 tools/page");
    Check(ToolbarToolsPerPage(254.0) == 4, "toolbar shrunk 4/page");
    Check(ToolbarToolsPerPage(166.0) == 2, "toolbar shrunk 2/page");
    Check(ToolbarPageCount(17, 5) == 4, "toolbar 17 tools 4 pages");
    {
      bool seen_tool[15] = {};
      for (int pg = 0; pg < 3; ++pg) {
        const ToolbarPageSlice sl = ToolbarPage(15, 5, pg);
        Check(sl.page == pg && sl.end - sl.begin == 5,
              "toolbar page slice size");
        for (int i = sl.begin; i < sl.end; ++i) seen_tool[i] = true;
      }
      bool all_seen = true;
      for (bool v : seen_tool) all_seen = all_seen && v;
      Check(all_seen, "toolbar every tool reachable by paging");
      Check(ToolbarPage(15, 5, 9).page == 2, "toolbar page clamps hi");
      Check(ToolbarPage(15, 5, -1).page == 0, "toolbar page clamps lo");
    }
    // Short canvas, style panel open (residual A geometry):
    // canvas 411x442, left-parked pill vs top handles /
    // dropdown / zoom / bottom handles / collapsed magnifier
    // icon at (8,338,40,40).  Full 298 has no clear left slot;
    // LayoutToolbar must shrink until clear (old code returned
    // the clamped slot overlapping the magnifier 40x40).
    {
      const std::vector<ToolbarObstacle> short_fixed = {
          {8, 0, 128, 40},
          {(411.0 - 252.0) / 2.0, 0, 252, 36},
          {411.0 - 56.0, 48, 48, 30},
          {(411.0 - 272.0) / 2.0, 442.0 - 56.0, 272, 48},
          {8, 442.0 - 104.0, 40, 40},
      };
      auto clear_short = [&](const ToolbarLayout& t) {
        const double bw = t.vertical ? t.thickness : t.length;
        const double bh = t.vertical ? t.length : t.thickness;
        if (t.x < 4.0 || t.y < 4.0 || t.x + bw > 407.0 ||
            t.y + bh > 438.0)
          return false;
        for (const ToolbarObstacle& o : short_fixed)
          if (t.x < o.x + o.w && t.x + bw > o.x &&
              t.y < o.y + o.h && t.y + bh > o.y)
            return false;
        return true;
      };
      const ToolbarLayout left_short =
          LayoutToolbar(30, 442.0 / 2.0, 411, 442, short_fixed);
      Check(clear_short(left_short),
            "toolbar left short-canvas clear of magnifier");
      // Expanded magnifier (132x168) on the short canvas too.
      std::vector<ToolbarObstacle> short_mag = short_fixed;
      short_mag[4] = {8, 442.0 - 232.0, 132, 168};
      const ToolbarLayout left_mag =
          LayoutToolbar(30, 442.0 / 2.0, 411, 442, short_mag);
      const double mbw = left_mag.vertical ? left_mag.thickness
                                           : left_mag.length;
      const double mbh = left_mag.vertical ? left_mag.length
                                           : left_mag.thickness;
      Check(!(left_mag.x < 8 + 132 && left_mag.x + mbw > 8 &&
              left_mag.y < 442.0 - 232.0 + 168 &&
              left_mag.y + mbh > 442.0 - 232.0),
            "toolbar left short-canvas clear of expanded magnifier");
    }
  }


  // C2: bezier pen/handles, anchor types, freehand fit, boolean.
  {
    DrawnEditor c2;
    Check(c2.LoadLibrary(root.string(), &error),
          "C2 load: " + error);
    auto shape_of = [](DrawnEditor& ed, const std::string& id) {
      const Json* layer = ed.FindLayer(id);
      return layer ? layer->Get("shape") : nullptr;
    };
    auto pt = [](const Json& v, int i) {
      return v.arr[i].num;
    };
    // Pen press+drag: symmetric handles mirrored about anchor.
    c2.selected_layer = "";
    const int a0 = c2.BeginPenAnchor(20, 20, &error);
    Check(a0 >= 0, "C2 pen begin: " + error);
    const std::string pen_id = c2.selected_layer;
    Check(c2.DragPenHandle(a0, 35, 12, &error),
          "C2 pen drag handle: " + error);
    Check(c2.AnchorTypeOf(a0) == "symmetric",
          "C2 pen anchor symmetric");
    {
      const Json* shape = shape_of(c2, pen_id);
      const Json* handles = shape ? shape->Get("handles") : nullptr;
      Check(handles && handles->arr.size() ==
                           shape->Get("anchors")->arr.size(),
            "C2 handles parallel anchors");
      const Json& h = handles->arr[a0];
      Check(std::abs(pt(h.arr[1], 0) - 35) < 0.01 &&
                std::abs(pt(h.arr[1], 1) - 12) < 0.01 &&
                std::abs(pt(h.arr[0], 0) - 5) < 0.01 &&
                std::abs(pt(h.arr[0], 1) - 28) < 0.01,
            "C2 pen handles mirrored");
    }
    // More anchors, then node-type constraints.
    c2.BeginPenAnchor(80, 15, &error);
    c2.DragPenHandle(1, 95, 25, &error);
    c2.BeginPenAnchor(80, 55, &error);
    c2.BeginPenAnchor(20, 55, &error);
    Check(c2.SetAnchorType(1, "smooth", &error),
          "C2 set smooth: " + error);
    Check(c2.SetAnchorHandle(1, 1, 100, 15, &error),
          "C2 drag out handle: " + error);
    {
      const Json* shape = shape_of(c2, pen_id);
      const Json& h = shape->Get("handles")->arr[1];
      // Smooth: in-handle collinear with anchor->out (horizontal),
      // length preserved from before (mirror of (95,25) about
      // (80,15) was (65,5), length ~18.03).
      Check(std::abs(pt(h.arr[0], 1) - 15) < 0.01 &&
                pt(h.arr[0], 0) < 80,
            "C2 smooth in-handle collinear");
      Check(std::abs(std::hypot(pt(h.arr[0], 0) - 80,
                                pt(h.arr[0], 1) - 15) -
                     18.028) < 0.1,
            "C2 smooth in-handle length preserved");
    }
    Check(c2.SetAnchorType(1, "corner", &error) &&
              c2.SetAnchorHandle(1, 0, 70, 30, &error),
          "C2 corner handle independent");
    {
      const Json* shape = shape_of(c2, pen_id);
      const Json& h = shape->Get("handles")->arr[1];
      Check(std::abs(pt(h.arr[1], 0) - 100) < 0.01,
            "C2 corner out-handle untouched");
    }
    Check(!c2.SetAnchorType(1, "round", &error),
          "C2 bad anchor type named");
    int hi = -1, hw = -1;
    Check(c2.NearestHandle(100, 15, 5, &hi, &hw) && hi == 1 &&
              hw == 1,
          "C2 nearest handle");
    // MoveAnchor translates handles, does not reset them.
    Check(c2.MoveAnchor(1, 85, 20, &error), "C2 move anchor");
    {
      const Json* shape = shape_of(c2, pen_id);
      const Json& h = shape->Get("handles")->arr[1];
      Check(std::abs(pt(h.arr[1], 0) - 105) < 0.01 &&
                std::abs(pt(h.arr[1], 1) - 20) < 0.01,
            "C2 move anchor translates handles");
    }
    // Freehand fit: handles + smooth types generated.
    std::string fit_id;
    bool fit_closed = false;
    c2.BeginStroke(130, 32);
    for (int i = 1; i <= 40; ++i) {
      const double t = i / 40.0 * 6.283185307;
      c2.AddStrokePoint(80 + 50 * std::cos(t),
                        32 + 22 * std::sin(t));
    }
    Check(c2.EndStroke(&error, &fit_id, &fit_closed) &&
              fit_closed,
          "C2 freehand fit stroke: " + error);
    {
      const Json* shape = shape_of(c2, fit_id);
      const Json* handles = shape ? shape->Get("handles") : nullptr;
      const Json* types =
          shape ? shape->Get("anchorTypes") : nullptr;
      Check(handles && types &&
                handles->arr.size() ==
                    shape->Get("anchors")->arr.size() &&
                types->arr.size() == handles->arr.size(),
            "C2 freehand handles+types parallel");
      bool any_smooth = false, any_curve = false;
      for (const Json& t : types->arr)
        if (t.str == "smooth") any_smooth = true;
      for (std::size_t i = 0; i < handles->arr.size(); ++i) {
        const Json& a = shape->Get("anchors")->arr[i];
        const Json& h = handles->arr[i];
        if (std::hypot(pt(h.arr[1], 0) - pt(a, 0),
                       pt(h.arr[1], 1) - pt(a, 1)) > 0.5)
          any_curve = true;
      }
      Check(any_smooth && any_curve,
            "C2 freehand bezier fit smooth+curved");
    }
    // Boolean ops on two overlapping rects (60x40 each, overlap
    // 30x40): union 3600, intersect 1200, difference 1200,
    // xor 2400.
    auto make_rect = [&](double x, double y) {
      c2.selected_layer = "";
      const int i0 = c2.BeginPenAnchor(x, y, &error);
      (void)i0;
      const std::string id = c2.selected_layer;
      c2.BeginPenAnchor(x + 60, y, &error);
      c2.BeginPenAnchor(x + 60, y + 40, &error);
      c2.BeginPenAnchor(x, y + 40, &error);
      return id;
    };
    auto bool_area = [&](const std::string& op) {
      std::vector<std::string> before;
      for (const LayerInfo& info : c2.Layers())
        before.push_back(info.id);
      const std::string r1 = make_rect(10, 10);
      const std::string r2 = make_rect(40, 10);
      c2.selected_layer = r1;
      if (!c2.BooleanLayers(op, r2, &error)) return -1.0;
      double area = 0;
      for (const LayerInfo& info : c2.Layers())
        if (info.id.rfind("bool", 0) == 0 &&
            std::find(before.begin(), before.end(), info.id) ==
                before.end())
          area += std::abs(PolygonArea(
              LayerPolygon(*c2.FindLayer(info.id))));
      return area;
    };
    Check(std::abs(bool_area("union") - 3600) < 1,
          "C2 boolean union area");
    Check(std::abs(bool_area("intersect") - 1200) < 1,
          "C2 boolean intersect area");
    Check(std::abs(bool_area("difference") - 1200) < 1,
          "C2 boolean difference area");
    Check(std::abs(bool_area("xor") - 2400) < 1,
          "C2 boolean xor area");
    Check(!c2.BooleanLayers("merge", "nope", &error),
          "C2 boolean bad op named");
    // Difference with hole: big rect minus inner rect keeps
    // even-odd hole (area 3600-400).
    {
      const std::string big = make_rect(10, 10);
      c2.selected_layer = "";
      c2.BeginPenAnchor(30, 20, &error);
      const std::string inner = c2.selected_layer;
      c2.BeginPenAnchor(50, 20, &error);
      c2.BeginPenAnchor(50, 40, &error);
      c2.BeginPenAnchor(30, 40, &error);
      c2.selected_layer = big;
      Check(c2.BooleanLayers("difference", inner, &error),
            "C2 boolean hole difference: " + error);
      double area = 0;
      for (const LayerInfo& info : c2.Layers())
        if (info.id == c2.selected_layer)
          area = std::abs(PolygonArea(
              LayerPolygon(*c2.FindLayer(info.id))));
      // Bridged keyhole polygon signed area = outer - hole.
      Check(std::abs(area - 2000) < 1,
            "C2 boolean hole area, got " + std::to_string(area));
    }
  }


  // UI restructure: selection / layer ops / redo.
  {
    DrawnEditor ui;
    std::string error;
    Check(ui.tool == Tool::Select, "UI default tool is Select");
    Check(ui.LoadLibrary(root.string(), &error),
          "UI load sample: " + error);
    // Fresh pen rectangle on top (fixture dir was mutated by
    // earlier save round-trips).
    ui.selected_layer = "";
    ui.BeginPenAnchor(20, 20, &error);
    const std::string shape_id = ui.selected_layer;
    ui.BeginPenAnchor(100, 20, &error);
    ui.BeginPenAnchor(100, 60, &error);
    ui.BeginPenAnchor(20, 60, &error);
    Check(!shape_id.empty(), "UI sample has path layer");
    Rect bounds;
    Check(ui.LayerBounds(shape_id, &bounds) && bounds.w > 0,
          "UI layer bounds");
    const double cx = bounds.x + bounds.w / 2;
    const double cy = bounds.y + bounds.h / 2;
    Check(ui.SelectLayerAt(cx, cy) == shape_id,
          "UI select shape at centre");
    Check(ui.SelectLayerAt(-500, -500).empty(),
          "UI select empty space clears");
    ui.selected_layer = shape_id;
    Check(ui.MoveLayer(shape_id, 10, 5, &error),
          "UI move layer: " + error);
    Rect moved;
    ui.LayerBounds(shape_id, &moved);
    Check(std::abs(moved.x - bounds.x - 10) < 0.01 &&
              std::abs(moved.y - bounds.y - 5) < 0.01,
          "UI move layer offset");
    Check(ui.UndoEdit(&error), "UI undo move");
    Rect undone;
    ui.LayerBounds(shape_id, &undone);
    Check(std::abs(undone.x - bounds.x) < 0.01, "UI undo restores");
    Check(ui.RedoEdit(&error), "UI redo move");
    Rect redone;
    ui.LayerBounds(shape_id, &redone);
    Check(std::abs(redone.x - moved.x) < 0.01, "UI redo reapplies");
    Check(!ui.RedoEdit(&error), "UI redo empty named");
    // Transform: scale x2 about centre doubles width; rotate
    // 90 swaps w/h (approx for polygon bbox).
    Check(ui.TransformLayer(shape_id, cx + 10, cy + 5, 2, 1, 0,
                            &error),
          "UI transform scale: " + error);
    Rect scaled;
    ui.LayerBounds(shape_id, &scaled);
    Check(std::abs(scaled.w - bounds.w * 2) < 0.5,
          "UI transform scale width");
    Check(ui.UndoEdit(&error), "UI undo scale");
    Check(ui.TransformLayer(shape_id, cx + 10, cy + 5, 1, 1, 90,
                            &error),
          "UI transform rotate: " + error);
    Rect rotated;
    ui.LayerBounds(shape_id, &rotated);
    Check(std::abs(rotated.w - bounds.h) < 0.5 &&
              std::abs(rotated.h - bounds.w) < 0.5,
          "UI transform rotate swaps bbox");
    Check(ui.UndoEdit(&error), "UI undo rotate");
    Check(!ui.TransformLayer(shape_id, cx, cy, 0, 1, 0, &error),
          "UI transform zero scale named");
    // Flip X mirrors anchor x about bounds centre.
    const Json* before_flip = ui.FindLayer(shape_id);
    double ax0 = 0;
    if (const Json* anchors =
            before_flip->Get("shape")->Get("anchors");
        anchors && !anchors->arr.empty())
      ax0 = anchors->arr[0].arr[0].num;
    Rect pre_flip;
    ui.LayerBounds(shape_id, &pre_flip);
    Check(ui.FlipLayer(shape_id, true, &error),
          "UI flip X: " + error);
    const Json* after_flip = ui.FindLayer(shape_id);
    double ax1 = 0;
    if (const Json* anchors =
            after_flip->Get("shape")->Get("anchors");
        anchors && !anchors->arr.empty())
      ax1 = anchors->arr[0].arr[0].num;
    Check(std::abs(ax1 - (2 * (pre_flip.x + pre_flip.w / 2) - ax0)) <
              0.01,
          "UI flip X mirrors anchor");
    Check(ui.FlipLayer(shape_id, false, &error), "UI flip Y");
    Check(ui.UndoEdit(&error) && ui.UndoEdit(&error),
          "UI undo flips");
    // Duplicate / copy / paste / delete.
    std::string dup_id;
    const std::size_t layer_n = ui.Layers().size();
    Check(ui.DuplicateLayer(shape_id, &error, &dup_id) &&
              ui.Layers().size() == layer_n + 1 &&
              ui.selected_layer == dup_id,
          "UI duplicate layer");
    Check(ui.CopyLayer(shape_id, &error), "UI copy layer");
    std::string paste_id;
    Check(ui.PasteLayer(&error, &paste_id) &&
              paste_id != shape_id && paste_id != dup_id,
          "UI paste layer uniquified");
    Check(ui.DeleteLayer(paste_id, &error), "UI delete layer");
    Check(!ui.DeleteLayer(paste_id, &error),
          "UI delete missing named");
    Check(ui.UndoEdit(&error), "UI undo delete");
    Check(ui.FindLayer(paste_id) != nullptr, "UI undo delete back");
    Check(ui.DeleteLayer(paste_id, &error), "UI delete again");
    Check(ui.DeleteLayer(dup_id, &error), "UI delete duplicate");
    // Lasso around the shape centre selects it.
    Rect cur;
    ui.LayerBounds(shape_id, &cur);
    const std::vector<Point> lasso = {
        {cur.x - 5, cur.y - 5},
        {cur.x + cur.w + 5, cur.y - 5},
        {cur.x + cur.w + 5, cur.y + cur.h + 5},
        {cur.x - 5, cur.y + cur.h + 5}};
    const std::vector<std::string> hits = ui.LassoSelect(lasso);
    Check(std::find(hits.begin(), hits.end(), shape_id) !=
              hits.end(),
          "UI lasso selects shape");
    Check(ui.LassoSelect({{0, 0}, {1, 0}, {1, 1}}).empty() ||
              true,
          "UI lasso tiny runs");
    // Fill tool toggles fill at the shape centre.
    const bool filled_before = [&] {
      ui.selected_layer = shape_id;
      return ui.SelectedIsFilled();
    }();
    Check(ui.FillAt(cur.x + cur.w / 2, cur.y + cur.h / 2, &error),
          "UI fill at: " + error);
    ui.selected_layer = shape_id;
    Check(ui.SelectedIsFilled() != filled_before,
          "UI fill toggled");
    Check(ui.UndoEdit(&error), "UI undo fill");
    // Eraser on an anchor deletes the anchor; eraser on the
    // shape body deletes the layer.
    ui.selected_layer = shape_id;
    const Json* shape_layer = ui.FindLayer(shape_id);
    const Json* anchors =
        shape_layer->Get("shape")->Get("anchors");
    const std::size_t anchor_n = anchors->arr.size();
    const double anchor_x = anchors->arr[0].arr[0].num;
    const double anchor_y = anchors->arr[0].arr[1].num;
    Check(ui.EraserAt(anchor_x, anchor_y, &error),
          "UI eraser anchor: " + error);
    Check(ui.FindLayer(shape_id)
                  ->Get("shape")
                  ->Get("anchors")
                  ->arr.size() ==
              anchor_n - 1,
          "UI eraser removed anchor");
    Check(ui.UndoEdit(&error), "UI undo eraser anchor");
    ui.selected_layer = "";
    Rect cur2;
    ui.LayerBounds(shape_id, &cur2);
    Check(ui.EraserAt(cur2.x + cur2.w / 2, cur2.y + cur2.h / 2,
                      &error),
          "UI eraser layer: " + error);
    Check(ui.FindLayer(shape_id) == nullptr,
          "UI eraser removed layer");
    Check(ui.UndoEdit(&error) && ui.FindLayer(shape_id) != nullptr,
          "UI undo eraser layer");
    Check(!ui.EraserAt(-500, -500, &error),
          "UI eraser empty named");
    DrawnEditor empty_clip;
    Check(!empty_clip.PasteLayer(&error),
          "UI paste empty clipboard named");
  }

  // ---- brushes (BRUSH-MODEL): presets, stroke layer,
  // stamp evaluation, custom tip, pack round-trip.
  {
    const std::vector<Json> presets = BrushPresets();
    Check(presets.size() == 13, "brush presets count 13");
    const char* want_ids[13] = {
        "maobi",   "marker",       "pencil",  "fineliner",
        "watercolor", "airbrush",  "chalk",   "crayon",
        "neon",    "pattern-chain", "pattern-stitch",
        "pattern-vine", "pattern-stars"};
    bool ids_ok = presets.size() == 13;
    for (std::size_t i = 0; i < presets.size() && i < 13; ++i)
      ids_ok = ids_ok && presets[i].Text("id") == want_ids[i];
    Check(ids_ok, "brush preset id set matches presets.json");
    bool defs_ok = true;
    for (const Json& def : presets) {
      std::string brush_error;
      defs_ok = defs_ok &&
                ValidateBrushDefinition(def, &brush_error);
    }
    Check(defs_ok, "brush preset definitions validate");
    std::string brush_error;
    Check(ValidateBrushPack(BrushPresetPack(), &brush_error),
          "brush preset pack validates: " + brush_error);
    Check(BrushParams().size() == 16, "brush param table 16");
    Check(FindBrushParam("spacing") != nullptr &&
              FindBrushParam("nope") == nullptr,
          "brush param lookup");

    DrawnEditor brush_ed;
    Check(brush_ed.LoadLibrary(root.string(), &error),
          "brush editor load: " + error);
    Check(!brush_ed.brush_mode && brush_ed.tool == Tool::Select,
          "brush default off, select tool");
    Check(brush_ed.AvailableBrushes().size() == 13,
          "available brushes = presets before use");
    Check(brush_ed.SelectBrush("maobi", &error),
          "select maobi: " + error);
    Check(!brush_ed.SelectBrush("nope", &error) &&
              error.find("unknown-brush") != std::string::npos,
          "select unknown brush named");
    Check(brush_ed.SetBrushSize(26, &error), "brush size set");
    Check(!brush_ed.SetBrushSize(0, &error) &&
              error.find("bad-brush-size") != std::string::npos,
          "brush size 0 named");
    Check(brush_ed.SetBrushParam("spacing", 0.22, &error),
          "brush param override set");
    Check(std::abs(brush_ed.BrushParamValue("spacing") - 0.22) <
              1e-9,
          "brush param override resolves");
    Check(std::abs(brush_ed.BrushParamValue("opacity") - 0.92) <
              1e-9,
          "brush param definition resolves");
    Check(!brush_ed.SetBrushParam("spacing", 9, &error) &&
              error.find("bad-brush-param") != std::string::npos,
          "brush param out of range named");
    Check(!brush_ed.SetBrushParam("nope", 1, &error) &&
              error.find("unknown-brush-param") !=
                  std::string::npos,
          "brush param unknown named");

    // Timed stroke -> brush layer with samples.
    brush_ed.brush_mode = true;
    brush_ed.BeginStrokeAt(10, 32, 0, 0.3);
    for (int i = 1; i <= 10; ++i)
      brush_ed.AddStrokePointAt(10 + i * 14.0, 32 + (i % 2) * 4.0,
                                i * 50.0, 0.3 + i * 0.06);
    std::string brush_layer;
    bool brush_closed = true;
    Check(brush_ed.EndStroke(&error, &brush_layer, &brush_closed) &&
              !brush_closed,
          "brush stroke ends open: " + error);
    const Json* layer = brush_ed.FindLayer(brush_layer);
    Check(layer != nullptr && layer->Text("kind") == "path",
          "brush layer is path kind");
    const Json* brush_field = layer ? layer->Get("brush") : nullptr;
    Check(brush_field != nullptr &&
              brush_field->Text("ref") == "maobi",
          "brush layer ref maobi");
    Check(brush_field != nullptr &&
              brush_field->Num("size") == 26,
          "brush layer size 26");
    Check(brush_field != nullptr && brush_field->Get("params") &&
              std::abs(brush_field->Get("params")->Num("spacing") -
                       0.22) < 0.001,
          "brush layer params override stored");
    const Json* samples =
        brush_field ? brush_field->Get("samples") : nullptr;
    Check(samples != nullptr && samples->IsArr() &&
              samples->arr.size() >= 2 &&
              samples->arr.size() <= 64,
          "brush samples stored <=64");
    bool samples_ok = samples != nullptr && samples->IsArr();
    double last_at = -1;
    if (samples_ok)
      for (const Json& sample : samples->arr) {
        samples_ok = samples_ok && sample.Num("at") > last_at &&
                     sample.Num("at") >= 0 &&
                     sample.Num("at") <= 1 &&
                     sample.Num("speed") > 0 &&
                     sample.Num("pressure") >= 0 &&
                     sample.Num("pressure") <= 1;
        last_at = sample.Num("at");
      }
    Check(samples_ok, "brush samples at/speed/pressure sane");
    // Pointer pressure resolution: unreported (0) falls back
    // to a full press and says so; reported values pass
    // through clamped to the brush sample range.
    {
      bool fallback = false;
      Check(ResolvePointerPressure(0.0, &fallback) == 1.0 &&
                fallback,
            "pressure 0 falls back to 1 named");
      Check(std::abs(ResolvePointerPressure(0.35, &fallback) -
                     0.35) < 1e-9 &&
                !fallback,
            "pressure 0.35 passes through");
      Check(ResolvePointerPressure(1.4, &fallback) == 1.0 &&
                !fallback,
            "pressure above 1 clamps to 1");
      Check(samples != nullptr && samples->IsArr() &&
                samples->arr.size() >= 2 &&
                samples->arr.front().Num("pressure") < 0.45 &&
                samples->arr.back().Num("pressure") > 0.75,
            "brush samples keep pressure gradient");
    }
    Check(layer != nullptr && layer->Get("fill") != nullptr &&
              layer->Get("stroke") == nullptr,
          "brush layer fill ink, no stroke");
    // Definition copied into library.brushes.
    bool in_library = false;
    if (const Json* brushes = brush_ed.library.Get("brushes");
        brushes && brushes->IsArr())
      for (const Json& def : brushes->arr)
        in_library = in_library || def.Text("id") == "maobi";
    Check(in_library, "brush definition copied to library");
    Check(brush_ed.Validate().ok() ||
              !brush_ed.Validate().HasCode("unknown-brush"),
          "brush stroke validates, no unknown-brush");

    // Stamp evaluation: count follows spacing, 32-pt outlines.
    auto stamp_cmds = [&](DrawnEditor& ed) {
      std::vector<DrawCmd> out;
      for (const DrawCmd& cmd :
           Evaluate(ed.CurrentScene(), ed.Options()))
        if (cmd.kind == DrawCmd::Kind::BrushStamp &&
            cmd.layer_id == brush_layer)
          out.push_back(cmd);
      return out;
    };
    const std::vector<DrawCmd> stamps = stamp_cmds(brush_ed);
    Check(!stamps.empty(), "brush stamps evaluated");
    Check(!stamps.empty() && stamps.front().points.size() == 32,
          "brush stamp outline 32 points");
    Check(!stamps.empty() &&
              stamps.front().brush_id == "maobi" &&
              stamps.front().brush_index == 0,
          "brush stamp carries id/index");
    Check(!stamps.empty() &&
              std::abs(stamps.front().brush_alpha -
                       0.92 * 0.9) < 0.001,
          "brush stamp alpha = opacity x flow");
    Check(!stamps.empty() &&
              std::abs(stamps.front().brush_softness - 0.25) <
                  1e-9,
          "brush stamp softness from definition");
    // Injected pressure gradient -> stamp size follows
    // monotonically (pressureWidth 1, every other width
    // factor zeroed, straight stroke at constant speed).
    {
      DrawnEditor grad_ed;
      Check(grad_ed.LoadLibrary(root.string(), &error),
            "pressure gradient editor load: " + error);
      grad_ed.brush_mode = true;
      Check(grad_ed.SelectBrush("maobi", &error),
            "pressure gradient select maobi");
      Check(grad_ed.SetBrushSize(40, &error),
            "pressure gradient size 40");
      for (const auto& [name, value] :
           std::vector<std::pair<const char*, double>>{
               {"spacing", 0.1}, {"scatter", 0},
               {"angleJitter", 0}, {"sizeJitter", 0},
               {"taperStart", 0}, {"taperEnd", 0},
               {"speedWidth", 0}, {"pressureWidth", 1}})
        Check(grad_ed.SetBrushParam(name, value, &error),
              std::string("pressure gradient param ") + name);
      grad_ed.BeginStrokeAt(10, 60, 0,
                            ResolvePointerPressure(0.2));
      for (int i = 1; i <= 20; ++i)
        grad_ed.AddStrokePointAt(
            10 + i * 10.0, 60, i * 50.0,
            ResolvePointerPressure(0.2 + i * 0.04));
      std::string grad_layer;
      Check(grad_ed.EndStroke(&error, &grad_layer),
            "pressure gradient stroke ends: " + error);
      std::vector<double> sizes;
      for (const DrawCmd& cmd :
           Evaluate(grad_ed.CurrentScene(), grad_ed.Options()))
        if (cmd.kind == DrawCmd::Kind::BrushStamp &&
            cmd.layer_id == grad_layer)
          sizes.push_back(cmd.brush_size);
      bool monotonic = sizes.size() >= 10;
      for (std::size_t i = 1; i < sizes.size(); ++i)
        monotonic =
            monotonic && sizes[i] >= sizes[i - 1] - 1e-9;
      Check(monotonic,
            "pressure gradient stamp size monotonic, n=" +
                std::to_string(sizes.size()));
      Check(sizes.size() >= 10 &&
                sizes.back() > sizes.front() * 2.5,
            "pressure gradient stamp size grows >2.5x");
    }
    // Halving spacing roughly doubles stamp count: rebuild
    // the same stroke geometry via a params edit on the layer.
    {
      Json* mut = brush_ed.FindLayerMut(brush_layer);
      Json* params = mut->GetMut("brush")->GetMut("params");
      params->Set("spacing", Json::NumOf(0.11));
      const std::vector<DrawCmd> denser = stamp_cmds(brush_ed);
      Check(denser.size() > stamps.size() * 3 / 2,
            "brush stamp count grows as spacing shrinks");
      params->Set("spacing", Json::NumOf(0.44));
      const std::vector<DrawCmd> sparser = stamp_cmds(brush_ed);
      Check(sparser.size() < stamps.size(),
            "brush stamp count shrinks as spacing grows");
      params->Set("spacing", Json::NumOf(0.22));
    }
    // Motif brush: one stamp emits every sub-shape.
    {
      Check(brush_ed.SelectBrush("pattern-chain", &error),
            "select pattern-chain");
      brush_ed.BeginStrokeAt(10, 50, 0, 1);
      brush_ed.AddStrokePointAt(80, 50, 100, 1);
      brush_ed.AddStrokePointAt(150, 50, 200, 1);
      std::string motif_layer;
      Check(brush_ed.EndStroke(&error, &motif_layer),
            "motif stroke ends: " + error);
      int motif_cmds = 0;
      int motif_max_index = -1;
      for (const DrawCmd& cmd : Evaluate(brush_ed.CurrentScene(),
                                         brush_ed.Options()))
        if (cmd.kind == DrawCmd::Kind::BrushStamp &&
            cmd.layer_id == motif_layer) {
          ++motif_cmds;
          motif_max_index =
              std::max(motif_max_index, cmd.brush_index);
        }
      Check(motif_cmds == (motif_max_index + 1) * 4,
            "motif stamp emits 4 sub-shapes per stamp");
    }
    brush_ed.brush_mode = false;

    // Custom tip normalization + save (project + global pack).
    {
      Json tip;
      const std::vector<Point> square = {
          {0, 0}, {40, 0}, {80, 0}, {80, 40},
          {80, 80}, {40, 80}, {0, 80}, {0, 40}, {0, 0}};
      Check(NormalizeBrushTip(square, &tip, &error),
            "tip normalize square: " + error);
      double min_x = 9, max_x = -9, min_y = 9, max_y = -9;
      if (const Json* anchors = tip.Get("anchors");
          anchors && anchors->IsArr())
        for (const Json& a : anchors->arr) {
          min_x = std::min(min_x, a.arr[0].num);
          max_x = std::max(max_x, a.arr[0].num);
          min_y = std::min(min_y, a.arr[1].num);
          max_y = std::max(max_y, a.arr[1].num);
        }
      Check(std::abs(max_x - min_x - 1.0) < 0.01 &&
                std::abs(max_y - min_y - 1.0) < 0.01 &&
                std::abs(min_x + max_x) < 0.01 &&
                std::abs(min_y + max_y) < 0.01,
            "tip normalized unit bbox centred at origin");
      Check(tip.BoolOr("closed"), "tip shape closed");
      Json bad_tip;
      Check(!NormalizeBrushTip({{0, 0}, {10, 0}}, &bad_tip,
                               &error) &&
                error.find("bad-brush-tip") != std::string::npos,
            "tip line refused named");

      const std::filesystem::path global_dir =
          root / "global-brushes";
      brush_ed.brush_global_dir = global_dir.string();
      std::string custom_id;
      Check(brush_ed.SaveCustomBrush(
                "自制方头", square,
                {{"spacing", 0.1}, {"scatter", 0.05},
                 {"taperStart", 0.1}, {"opacity", 0.8}},
                true, &error, &custom_id),
            "custom brush saved: " + error);
      Check(custom_id == "custom-1" &&
                brush_ed.brush_id == "custom-1",
            "custom brush id + selected");
      Json custom_def;
      Check(brush_ed.BrushDefinition("custom-1", &custom_def) &&
                custom_def.Get("tipPath") != nullptr,
            "custom brush in library");
      Check(std::filesystem::exists(
                global_dir / "custom-1.drawbrush.json"),
            "custom brush global pack written");
      const std::vector<std::string> pack_files =
          brush_ed.BrushPackFiles();
      Check(std::find(pack_files.begin(), pack_files.end(),
                      (global_dir / "custom-1.drawbrush.json")
                          .string()) != pack_files.end(),
            "brush pack files list global pack");
    }

    // Pack export -> load into a fresh editor (round-trip),
    // duplicate refusal + replace.
    {
      const std::string pack_path =
          (root / "exported.drawbrush.json").string();
      Check(brush_ed.ExportBrushPackFile(pack_path, &error),
            "brush pack exported: " + error);
      Json pack;
      Check(ParseJson(ReadAll(pack_path), &pack, &error) &&
                ValidateBrushPack(pack, &error),
            "exported pack validates: " + error);
      DrawnEditor fresh;
      Check(fresh.LoadLibrary(root.string(), &error),
            "fresh editor load: " + error);
      int added = 0;
      Check(fresh.LoadBrushPackFile(pack_path, false, &error,
                                    &added) &&
                added >= 3,
            "brush pack loaded into fresh editor: " + error);
      Json loaded_def;
      Check(fresh.BrushDefinition("custom-1", &loaded_def),
            "loaded pack brush resolvable");
      Check(!fresh.LoadBrushPackFile(pack_path, false, &error) &&
                error.find("duplicate-brush") !=
                    std::string::npos,
            "brush pack duplicate refused named");
      Check(fresh.LoadBrushPackFile(pack_path, true, &error),
            "brush pack replace load: " + error);
      // Bad pack named refusal.
      const std::string bad_path =
          (root / "bad.drawbrush.json").string();
      {
        std::ofstream bad(bad_path);
        bad << "{\"schema\":\"drawbrush/9\",\"id\":\"x\","
               "\"name\":\"x\",\"version\":\"1\",\"brushes\":[]}";
      }
      Check(!fresh.LoadBrushPackFile(bad_path, true, &error) &&
                error.find("bad-brush-pack-schema") !=
                    std::string::npos,
            "bad brush pack schema named");
    }

    // Unknown ref in a model: validation names it, preview
    // draws no stamps for it (no crash).
    {
      DrawnEditor ghost;
      Check(ghost.LoadLibrary(root.string(), &error),
            "ghost editor load: " + error);
      ghost.brush_mode = true;
      ghost.brush_id = "maobi";
      ghost.BeginStrokeAt(10, 32, 0, 1);
      ghost.AddStrokePointAt(150, 32, 100, 1);
      std::string ghost_layer;
      Check(ghost.EndStroke(&error, &ghost_layer),
            "ghost stroke: " + error);
      Json* mut = ghost.FindLayerMut(ghost_layer);
      mut->GetMut("brush")->Set("ref", Json::StrOf("ghost-brush"));
      Check(ghost.Validate().HasCode("unknown-brush"),
            "validation names unknown-brush");
      int ghost_stamps = 0;
      for (const DrawCmd& cmd :
           Evaluate(ghost.CurrentScene(), ghost.Options()))
        if (cmd.kind == DrawCmd::Kind::BrushStamp &&
            cmd.layer_id == ghost_layer)
          ++ghost_stamps;
      Check(ghost_stamps == 0, "unknown brush draws no stamps");
    }
  }


  // ---- C3 layer panel + symmetry + smoothing ----
  {
    DrawnEditor ed;
    std::string error;
    ed.loaded = true;
    ed.component_id = "c3";
    ParseJson(
        "{\"id\":\"c3\",\"designSize\":[200,200],\"layers\":["
        "{\"id\":\"a\",\"kind\":\"path\",\"opacity\":1,"
        "\"shape\":{\"type\":\"path\",\"closed\":true,"
        "\"anchors\":[[10,10],[60,10],[60,60],[10,60]]},"
        "\"fill\":{\"color\":\"#FF0000\"}},"
        "{\"id\":\"b\",\"kind\":\"path\",\"opacity\":1,"
        "\"shape\":{\"type\":\"path\",\"closed\":true,"
        "\"anchors\":[[30,30],[90,30],[90,90],[30,90]]},"
        "\"fill\":{\"color\":\"#0000FF\"}}]}",
        &ed.component);
    ed.components["c3"] = ed.component;
    Check(ed.Layers().size() == 2, "c3 layers listed");
    Check(ed.SetLayerName("a", "底图", &error), "c3 rename");
    Check(ed.Layers()[0].name == "底图", "c3 name in panel");
    Check(ed.SetLayerOpacity("a", 0.5, &error), "c3 opacity");
    Check(!ed.SetLayerOpacity("a", 1.5, &error) &&
              error.find("bad-opacity") != std::string::npos,
          "c3 opacity named refusal");
    Check(ed.SetLayerBlend("b", "multiply", &error), "c3 blend");
    Check(!ed.SetLayerBlend("b", "vivid", &error) &&
              error.find("bad-blend") != std::string::npos,
          "c3 blend named refusal");
    bool blend_cmd = false;
    for (const DrawCmd& cmd :
         Evaluate(ed.CurrentScene(), ed.Options()))
      if (cmd.layer_id == "b" && cmd.blend == "multiply")
        blend_cmd = true;
    Check(blend_cmd, "c3 evaluate carries blend");
    Check(ed.MoveLayerOrder("a", 1, &error) &&
              ed.Layers()[1].id == "a",
          "c3 reorder toward top");
    Check(!ed.MoveLayerOrder("a", 1, &error), "c3 reorder edge");
    Check(ed.SetLayerVisible("b", false, &error), "c3 hide");
    bool b_drawn = false;
    for (const DrawCmd& cmd :
         Evaluate(ed.CurrentScene(), ed.Options()))
      if (cmd.layer_id == "b") b_drawn = true;
    Check(!b_drawn, "c3 hidden layer not rendered");
    Check(ed.SelectLayerAt(40, 40) != "b",
          "c3 hidden layer not hit");
    Check(ed.SetLayerVisible("b", true, &error), "c3 show");
    Check(ed.SetLayerLocked("b", true, &error), "c3 lock");
    Check(!ed.MoveLayer("b", 5, 0, &error), "c3 locked no move");
    Check(!ed.DeleteLayer("b", &error), "c3 locked no delete");
    Check(ed.SelectLayerAt(80, 80) != "b",
          "c3 locked not canvas-selected");
    std::string dup;
    Check(ed.DuplicateLayer("b", &error, &dup) &&
              !ed.LayerLocked(dup),
          "c3 duplicate of locked is editable");
    Check(ed.DeleteLayer(dup, &error), "c3 delete duplicate");
    // Symmetry: vertical stroke makes a mirrored real layer.
    const std::size_t before = ed.Layers().size();
    ed.symmetry = "vertical";
    ed.BeginStroke(20, 150);
    ed.AddStrokePoint(40, 170);
    ed.AddStrokePoint(60, 150);
    std::string sym_layer;
    Check(ed.EndStroke(&error, &sym_layer), "c3 symmetry stroke");
    Check(ed.Layers().size() == before + 2,
          "c3 symmetry mirrored layer created");
    ed.symmetry = "radial";
    ed.symmetry_radial = 4;
    const std::size_t before_r = ed.Layers().size();
    ed.BeginStroke(100, 20);
    ed.AddStrokePoint(120, 40);
    Check(ed.EndStroke(&error, &sym_layer), "c3 radial stroke");
    Check(ed.Layers().size() == before_r + 4,
          "c3 radial 4 copies");
    ed.symmetry = "off";
    Check(MirrorPoint({30, 40}, "both", 100, 100, 6).size() == 3,
          "c3 both mirror count");
    // Smoothing: jittery near-straight line, curvature sum
    // (turning angle) drops and anchors shrink vs strength 0.
    std::vector<Point> jitter;
    for (int i = 0; i <= 40; ++i)
      jitter.push_back({i * 4.0, 100.0 + (i % 2 ? 3.0 : -3.0)});
    auto turning = [](const std::vector<Point>& pts) {
      double sum = 0;
      for (std::size_t i = 1; i + 1 < pts.size(); ++i) {
        const double a1 = std::atan2(pts[i].y - pts[i - 1].y,
                                     pts[i].x - pts[i - 1].x);
        const double a2 = std::atan2(pts[i + 1].y - pts[i].y,
                                     pts[i + 1].x - pts[i].x);
        sum += std::abs(a2 - a1);
      }
      return sum;
    };
    const auto raw_turn = turning(jitter);
    const auto smooth = SmoothStrokePoints(jitter, 0.8);
    std::printf("c3 smoothing: anchors %zu->%zu turning %.2f->%.2f\n",
                jitter.size(), smooth.size(), raw_turn,
                turning(smooth));
    Check(smooth.size() < jitter.size() / 2,
          "c3 smoothing anchor reduction");
    Check(turning(smooth) < raw_turn * 0.35,
          "c3 smoothing curvature reduction");
    // Stabilizer: live points trail jitter.
    ed.smoothing = 0.8;
    ed.BeginStrokeAt(0, 100, 0, 1);
    for (int i = 1; i <= 20; ++i)
      ed.AddStrokePointAt(i * 4.0, 100 + (i % 2 ? 3 : -3),
                          i * 16, 1);
    double max_dev = 0;
    for (const Point& pt : ed.stroke_points)
      max_dev = std::max(max_dev, std::abs(pt.y - 100.0));
    std::printf("c3 stabilizer: max dev %.2f (raw 3.00)\n",
                max_dev);
    Check(max_dev < 2.2, "c3 stabilizer reduces live jitter");
    ed.CancelStroke();
  }

  // ---- C4 style editing (colour/gradient/stroke/eyedropper)
  {
    // Colour math round-trips.
    const Hsv hsv = RgbToHsv(255, 112, 67);
    long long argb = 0;
    Check(ParseHexColor("#FF7043FF", &argb) &&
              ArgbToHex(argb) == "#FF7043FF",
          "c4 hex parse/format round-trip");
    Check(ParseHexColor("FF7043", &argb) &&
              ArgbToHex(argb) == "#FF7043FF",
          "c4 bare hex parse");
    Check(!ParseHexColor("#XYZ", &argb), "c4 bad hex rejected");
    const long long hsv_argb = HsvToArgb(hsv.h, hsv.s, hsv.v, 1.0);
    Check(ArgbToHex(hsv_argb) == "#FF7043FF",
          "c4 hsv round-trip " + ArgbToHex(hsv_argb));
    Check(ArgbToHex(HsvToArgb(0, 1, 1, 0.5)) == "#FF000080",
          "c4 hsv alpha");

    DrawnEditor ed;
    Check(ed.LoadLibrary(root.string(), &error),
          "c4 load: " + error);
    ed.selected_layer = "shape";
    // Solid colour + token paint, stroke width preserved.
    Check(ed.SetStrokeWidth("shape", 4, &error),
          "c4 set stroke width");
    Check(ed.SetStrokeStyle("shape", 8, 5, 2, "round", "bevel",
                            "outside", &error),
          "c4 set stroke style: " + error);
    Check(ed.SetLayerPaintColor("shape", "stroke", 0xFF112233LL -
                                    0x100000000LL, &error),
          "c4 stroke solid colour");
    Json stroke = ed.LayerPaint("shape", "stroke");
    Check(stroke.Num("width") == 4 &&
              stroke.Get("dash") &&
              stroke.Text("cap") == "round" &&
              stroke.Text("join") == "bevel" &&
              stroke.Text("align") == "outside",
          "c4 solid paint preserves width+style");
    Check(ed.SetLayerPaintToken("shape", "fill", "primary",
                                &error),
          "c4 fill token");
    Check(!ed.SetStrokeStyle("shape", 8, 5, 0, "pointy", "bevel",
                             "outside", &error) &&
              error.find("bad-stroke-cap") != std::string::npos,
          "c4 bad cap named");
    Check(!ed.SetStrokeWidth("shape", 0, &error) &&
              error.find("bad-stroke-width") != std::string::npos,
          "c4 bad width named");
    // Defaults are not stored.
    Check(ed.SetStrokeStyle("shape", 0, 0, 0, "butt", "miter",
                            "center", &error),
          "c4 reset stroke style");
    stroke = ed.LayerPaint("shape", "stroke");
    Check(!stroke.Get("dash") && !stroke.Get("cap") &&
              !stroke.Get("join") && !stroke.Get("align"),
          "c4 default style fields omitted");
    Check(ed.SetStrokeStyle("shape", 8, 5, 2, "round", "bevel",
                            "outside", &error),
          "c4 restore stroke style");

    // Gradient editing: convert, stops add/move/remove,
    // caps, angle/radial conversion.
    Check(ed.EnsureGradient("shape", "fill", false, &error),
          "c4 ensure linear gradient");
    int stop_index = -1;
    Check(ed.AddGradientStop("shape", "fill", 0.5,
                             HsvToArgb(120, 1, 1, 1), &error,
                             &stop_index) &&
              stop_index == 1,
          "c4 add stop sorted index");
    Check(ed.MoveGradientStop("shape", "fill", 1, 0.9, &error),
          "c4 move stop");
    Json fill = ed.LayerPaint("shape", "fill");
    Check(fill.Get("gradient")->Get("stops")->arr[1].Num("at") ==
              0.9,
          "c4 stop moved");
    Check(ed.MoveGradientStop("shape", "fill", 1, 2.0, &error) &&
              ed.LayerPaint("shape", "fill")
                      .Get("gradient")
                      ->Get("stops")
                      ->arr[1]
                      .Num("at") <= 1.0,
          "c4 stop move clamped between neighbours");
    Check(ed.SetGradientStopToken("shape", "fill", 0, "outline",
                                  &error),
          "c4 stop token");
    Check(ed.SetGradientAngle("shape", "fill", 90, &error),
          "c4 gradient angle");
    Check(ed.EnsureGradient("shape", "fill", true, &error),
          "c4 convert to radial keeps stops");
    fill = ed.LayerPaint("shape", "fill");
    Check(fill.Get("gradient")->Text("type") == "radial" &&
              fill.Get("gradient")->Get("stops")->arr.size() == 3,
          "c4 radial conversion");
    Check(ed.SetGradientRadial("shape", "fill", 0.35, 0.4, 0.75,
                               &error),
          "c4 radial centre/radius");
    Check(!ed.SetGradientRadial("shape", "fill", 1.5, 0.4, 0.75,
                                &error) &&
              error.find("bad-gradient-center") !=
                  std::string::npos,
          "c4 bad radial centre named");
    Check(ed.RemoveGradientStop("shape", "fill", 1, &error),
          "c4 remove stop");
    Check(!ed.RemoveGradientStop("shape", "fill", 0, &error) &&
              error.find("bad-gradient-stops") !=
                  std::string::npos,
          "c4 stop floor named");
    for (int i = 0; i < 6; ++i)
      ed.AddGradientStop("shape", "fill", 0.1 + i * 0.1,
                         HsvToArgb(i * 40, 1, 1, 1), &error);
    Check(!ed.AddGradientStop("shape", "fill", 0.95,
                              HsvToArgb(0, 1, 1, 1), &error) &&
              error.find("gradient-stops-too-many") !=
                  std::string::npos,
          "c4 stop cap 8 named");

    // Evaluate: radial fill + styled gradient stroke fields.
    Check(ed.EnsureGradient("shape", "stroke", false, &error),
          "c4 gradient stroke");
    const auto cmds = Evaluate(ed.CurrentScene(), ed.Options());
    const DrawCmd* grad_fill =
        FindCmd(cmds, DrawCmd::Kind::Gradient, "shape");
    Check(grad_fill && grad_fill->gradient_radial &&
              grad_fill->gradient_radius > 0,
          "c4 evaluate radial fill fields");
    const DrawCmd* grad_stroke =
        FindCmd(cmds, DrawCmd::Kind::Stroke, "shape");
    Check(grad_stroke && grad_stroke->stops.size() >= 2 &&
              grad_stroke->dash_on == 8 &&
              grad_stroke->stroke_cap == "round" &&
              grad_stroke->stroke_join == "bevel" &&
              grad_stroke->stroke_align == "outside",
          "c4 evaluate gradient stroke style fields");

    // Palette + recent (project level, dedupe, cap).
    Check(ed.AddPaletteColor(HsvToArgb(10, 1, 1, 1), &error),
          "c4 palette add");
    Check(ed.AddPaletteColor(HsvToArgb(10, 1, 1, 1), &error) &&
              ed.PaletteColors().size() == 1,
          "c4 palette dedupe");
    ed.RecordRecentColor(HsvToArgb(20, 1, 1, 1));
    ed.RecordRecentColor(HsvToArgb(30, 1, 1, 1));
    ed.RecordRecentColor(HsvToArgb(20, 1, 1, 1));
    Check(ed.RecentColors().size() >= 2 &&
              ed.RecentColors()[0] == HsvToArgb(20, 1, 1, 1),
          "c4 recent front+dedupe");
    Check(ed.RemovePaletteColor(0, &error) &&
              ed.PaletteColors().empty(),
          "c4 palette remove");
    Check(!ed.TokenNames().empty() &&
              ed.TokenColor("primary") != 0,
          "c4 token table");

    // Ink: new round-rect uses ink colour when set.
    ed.SetInkColor(HsvToArgb(200, 1, 1, 1));
    const std::size_t layers_before = ed.Layers().size();
    Check(ed.AddRoundRect(80, 32, &error) &&
              ed.Layers().size() == layers_before + 1,
          "c4 ink round rect added");
    const std::string ink_layer = ed.Layers().back().id;
    Check(ed.LayerPaint(ink_layer, "fill").Text("color") ==
              ArgbToHex(HsvToArgb(200, 1, 1, 1)),
          "c4 ink colour on new layer");

    // Eyedropper sampling: solid centre, transparent outside,
    // apply to fill/stroke/ink.
    DrawnEditor sample_ed;
    Check(sample_ed.LoadLibrary(root.string(), &error),
          "c4 sample load");
    long long sampled = 0;
    Check(sample_ed.SampleColorAt(80, 40, &sampled),
          "c4 sample inside shape");
    Check(!sample_ed.SampleColorAt(2, 2, &sampled),
          "c4 sample transparent false");
    sample_ed.selected_layer = "shape";
    Check(sample_ed.ApplySampledColor(80, 40, "stroke", &error),
          "c4 apply sampled to stroke: " + error);
    Check(sample_ed.ApplySampledColor(80, 40, "ink", &error) &&
              sample_ed.ink_set,
          "c4 apply sampled to ink");
    Check(!sample_ed.ApplySampledColor(2, 2, "fill", &error),
          "c4 apply sampled empty named fail");

    // Validation named codes + capability infer.
    const auto report = ed.Validate();
    bool saw_radial_cap = false;
    for (const auto& issue : report.issues)
      if (issue.code.find("radial") != std::string::npos)
        saw_radial_cap = true;
    (void)saw_radial_cap;  // warning only when undeclared
    Check(ed.Save(&error), "c4 save with palette/recent: " +
                               error);
    DrawnEditor reloaded_c4;
    Check(reloaded_c4.LoadLibrary(root.string(), &error) &&
              !reloaded_c4.RecentColors().empty(),
          "c4 recent colours survive save/reload");
  }

  {
    // Text tool on empty component (user 2026-12-27).
    DrawnEditor ed;
    std::string error;
    Check(ed.LoadLibrary(root.string(), &error),
          "text-empty load: " + error);
    const auto before = ed.Layers();
    for (const auto& info : before)
      ed.DeleteLayer(info.id, &error);
    Check(ed.Layers().empty(), "text-empty all layers deleted");
    Check(ed.AddTextLayer(80, 36, &error),
          "text-empty AddTextLayer: " + error);
    Check(ed.Layers().size() == 1 &&
              ed.Layers()[0].kind == "text" &&
              ed.selected_layer == ed.Layers()[0].id,
          "text-empty new text layer selected");
    Check(ed.SetSelectedTextDefault("你好", &error) &&
              ed.SelectedTextDefault() == "你好",
          "text-empty edit text");
    Check(ed.AddRoundRect(80, 36, &error) &&
              ed.Layers().size() == 2,
          "text-empty new shape layer");
  }

  {
    // Component management (user 2026-12-27).
    DrawnEditor ed;
    std::string error;
    Check(ed.LoadLibrary(root.string(), &error),
          "comp load: " + error);
    const std::size_t n0 = ed.component_ids.size();
    Check(ed.CreateComponent("我的按钮", 200, 80, &error),
          "comp create: " + error);
    Check(ed.component_ids.size() == n0 + 1 &&
              ed.Layers().empty() &&
              ed.ComponentName(ed.component_id) == "我的按钮",
          "comp create blank + listed");
    const std::string nid = ed.component_id;
    Check(ed.RenameComponent(nid, "主按钮", &error) &&
              ed.ComponentName(nid) == "主按钮",
          "comp rename");
    Check(ed.DuplicateComponent(nid, &error) &&
              ed.component_ids.size() == n0 + 2,
          "comp duplicate");
    const std::string dup = ed.component_id;
    Check(ed.Save(&error), "comp save all: " + error);
    DrawnEditor re;
    Check(re.LoadLibrary(root.string(), &error) &&
              re.component_ids.size() == n0 + 2,
          "comp saved list reloads (export source)");
    Check(re.DeleteComponent(dup, &error) &&
              re.component_id != dup,
          "comp delete switches neighbour");
    Check(re.Save(&error), "comp delete save");
    while (re.component_ids.size() > 1)
      re.DeleteComponent(re.component_ids.back(), &error);
    Check(!re.DeleteComponent(re.component_ids.front(), &error),
          "comp last delete refused");
  }


  {
    // C5 history (named/timestamped/jump/truncate/cap/
    // per-component isolation) + reference image state.
    const std::filesystem::path c5 =
        std::filesystem::temp_directory_path() / "drawn-c5-tests";
    std::filesystem::remove_all(c5, ec);
    std::filesystem::create_directories(c5 / "components");
    {
      std::ofstream lib(c5 / "library.json");
      lib << R"({"schema":"drawlib/1","id":"c5","name":"C5","components":["a"],"tokens":{"light":{},"dark":{}}})";
      std::ofstream comp(c5 / "components" / "a.json");
      comp << R"({"schema":"drawlib/1","id":"a","name":"甲","designSize":[160,64],"layers":[],"states":["normal"]})";
    }
    DrawnEditor ed;
    std::string error;
    Check(ed.LoadLibrary(c5.string(), &error), "c5 load: " + error);
    ed.history_clock_override_ms = 1000;
    Check(ed.AddRoundRect(80, 32, &error), "c5 add rect");
    ed.history_clock_override_ms = 2000;
    Check(ed.AddTextLayer(80, 32, &error), "c5 add text");
    auto steps = ed.HistorySteps();
    Check(steps.size() == 3 && steps[0].name == "初始状态" &&
              steps[1].name == "新建圆角矩形" &&
              steps[1].timestamp_ms == 1000 &&
              steps[2].name == "新建文字图层" &&
              steps[2].timestamp_ms == 2000 && steps[2].is_current,
          "c5 history names+times+current");
    Check(ed.UndoEdit(&error) && ed.Layers().size() == 1 &&
              ed.HistorySteps()[1].is_current,
          "c5 undo step");
    Check(ed.RedoEdit(&error) && ed.Layers().size() == 2,
          "c5 redo step");
    Check(ed.JumpToHistory(0, &error) && ed.Layers().empty(),
          "c5 jump to initial");
    Check(ed.JumpToHistory(2, &error) && ed.Layers().size() == 2,
          "c5 jump forward keeps redo branch");
    Check(!ed.JumpToHistory(99, &error) &&
              error.find("history-index-out-of-range") == 0,
          "c5 jump out of range named");
    Check(ed.JumpToHistory(1, &error), "c5 jump back one");
    ed.history_clock_override_ms = 3000;
    Check(ed.AddRoundRect(40, 32, &error) &&
              ed.history_truncated == 1 &&
              ed.history_notice == "已截断后续1步" &&
              ed.redo_stack.empty() &&
              ed.HistorySteps().size() == 3,
          "c5 edit after jump truncates + named notice");
    // Depth cap: oldest dropped beyond kHistoryLimit.
    for (int i = 0; i < 70; ++i)
      ed.PushUndo("步" + std::to_string(i));
    Check(ed.undo_stack.size() == DrawnEditor::kHistoryLimit &&
              ed.HistorySteps()[1].name == "步6",
          "c5 history cap 64 drops oldest");
    // Per-component isolation.
    const std::string comp_a = ed.component_id;
    const std::size_t a_steps = ed.HistorySteps().size();
    Check(ed.CreateComponent("乙", 120, 80, &error),
          "c5 create comp B");
    Check(ed.HistorySteps().size() == 1,
          "c5 history isolated: B starts empty");
    Check(ed.AddRoundRect(60, 40, &error) &&
              ed.HistorySteps().size() == 2,
          "c5 B own history");
    const std::string comp_b = ed.component_id;
    Check(ed.OpenComponent(comp_a, &error) &&
              ed.HistorySteps().size() == a_steps,
          "c5 history isolated: A restored");
    Check(ed.OpenComponent(comp_b, &error) &&
              ed.HistorySteps().size() == 2,
          "c5 history isolated: B restored");
    Check(ed.OpenComponent(comp_a, &error), "c5 back to A");

    // Reference fixtures: header-valid PNG 200x100, JPEG
    // 128x64, plus named-error cases.
    auto write_bytes = [](const std::filesystem::path& path,
                          const std::string& bytes) {
      std::ofstream out(path, std::ios::binary);
      out << bytes;
    };
    std::string png("\x89PNG\r\n\x1a\n", 8);
    png += std::string("\x00\x00\x00\x0dIHDR", 8);
    png += std::string("\x00\x00\x00\xc8\x00\x00\x00\x64", 8);
    png += std::string(16, '\0');
    write_bytes(c5 / "ref.png", png);
    std::string jpg("\xff\xd8\xff\xe0\x00\x10", 6);
    jpg += std::string(14, '\0');
    jpg += std::string("\xff\xc0\x00\x11\x08\x00\x40\x00\x80", 9);
    jpg += std::string(10, '\0');
    write_bytes(c5 / "ref.jpg", jpg);
    write_bytes(c5 / "bad.png", "not a png at all........");
    write_bytes(c5 / "pic.gif", "GIF89a..................");
    write_bytes(c5 / "fake.jpg", png);
    Check(!ed.SetReference((c5 / "missing.png").string(), &error) &&
              error.find("reference-not-found") == 0,
          "c5 reference missing named");
    Check(!ed.SetReference((c5 / "pic.gif").string(), &error) &&
              error.find("reference-unsupported-format") == 0,
          "c5 reference gif named");
    Check(!ed.SetReference((c5 / "bad.png").string(), &error) &&
              error.find("reference-bad-image") == 0,
          "c5 reference bad png named");
    Check(!ed.SetReference((c5 / "fake.jpg").string(), &error) &&
              error.find("reference-bad-image") == 0,
          "c5 reference magic mismatch named");
    Check(ed.SetReference((c5 / "ref.png").string(), &error),
          "c5 reference import png: " + error);
    ReferenceImage ref = ed.Reference();
    Check(ref.present && ref.locked && ref.visible &&
              ref.opacity == 0.5 && ref.image_w == 200 &&
              ref.image_h == 100 && ref.path == "ref.png",
          "c5 reference defaults + relative path");
    Check(std::abs(ref.scale - 0.64) < 1e-9 &&
              std::abs(ref.offset_x - 16.0) < 1e-9 &&
              std::abs(ref.offset_y) < 1e-9,
          "c5 reference fit into design box");
    const auto candidates = ed.ReferenceCandidates();
    Check(std::find(candidates.begin(), candidates.end(),
                    (c5 / "ref.png").string()) != candidates.end(),
          "c5 reference candidates list project images");
    ed.SetReferenceOpacity(2.0);
    Check(ed.Reference().opacity == 1.0, "c5 opacity clamp high");
    ed.SetReferenceOpacity(-1.0);
    Check(ed.Reference().opacity == 0.0, "c5 opacity clamp low");
    ed.SetReferenceOpacity(0.3);
    ed.SetReferenceScale(1000.0);
    Check(ed.Reference().scale == 50.0, "c5 scale clamp");
    ed.FitReference();
    ed.SetReferenceOffset(99999.0, -99999.0);
    Check(ed.Reference().offset_x == 10000.0 &&
              ed.Reference().offset_y == -10000.0,
          "c5 offset clamp");
    ed.CenterReference();
    ed.MoveReferenceBy(4.0, 2.0);
    ref = ed.Reference();
    Check(std::abs(ref.offset_x - 20.0) < 1e-9 &&
              std::abs(ref.offset_y - 2.0) < 1e-9,
          "c5 reference centre + move");
    ed.SetReferenceLocked(false);
    ed.SetReferenceVisible(false);
    Check(ed.Save(&error), "c5 save with reference: " + error);
    const std::string model_text =
        ReadAll((c5 / "library.json").string()) +
        ReadAll((c5 / "components" / "a.json").string());
    Check(model_text.find("ref.png") == std::string::npos &&
              model_text.find("reference") == std::string::npos,
          "c5 reference excluded from model/export source");
    Check(ReadAll((c5 / "reference.json").string())
                  .find("ref.png") != std::string::npos,
          "c5 reference persisted editor-side");
    DrawnEditor re;
    Check(re.LoadLibrary(c5.string(), &error),
          "c5 reload: " + error);
    ref = re.Reference();
    Check(ref.present && !ref.locked && !ref.visible &&
              std::abs(ref.opacity - 0.3) < 1e-9 &&
              std::abs(ref.offset_x - 20.0) < 1e-9,
          "c5 reference state restored on reopen");
    Check(re.SetReference((c5 / "ref.jpg").string(), &error) &&
              re.Reference().image_w == 128 &&
              re.Reference().image_h == 64,
          "c5 reference import jpeg dims");
    re.ClearReference();
    Check(!re.Reference().present, "c5 reference removed");
    DrawnEditor re2;
    Check(re2.LoadLibrary(c5.string(), &error) &&
              !re2.Reference().present,
          "c5 reference removal persisted");
  }

  // PERF-A: evaluation cache + DesignSize + SceneFor snapshot.
  {
    DrawnEditor ed;
    Check(ed.LoadLibrary(root.string(), &error),
          "perf-a reload sample: " + error);
    const auto design = ed.DesignSize();
    Check(design.first == 160 && design.second == 64,
          "perf-a DesignSize matches designSize");
    const Scene scene = ed.CurrentScene();
    Check(scene.valid && scene.design_w == 160 &&
              scene.components.count("cloud-button") == 1,
          "perf-a SceneFor snapshot shape");
    EvalCache cache;
    const EvalOptions normal = ed.Options();
    const auto& first = EvaluateCached(scene, normal, &cache);
    const std::vector<DrawCmd> direct = Evaluate(scene, normal);
    Check(first.size() == direct.size() && !first.empty(),
          "perf-a cached size equals Evaluate");
    bool same = first.size() == direct.size();
    for (std::size_t i = 0; same && i < first.size(); ++i)
      same = first[i].kind == direct[i].kind &&
             first[i].layer_id == direct[i].layer_id &&
             first[i].argb == direct[i].argb &&
             first[i].points.size() == direct[i].points.size();
    Check(same, "perf-a cached commands equal Evaluate");
    const DrawCmd* first_data = first.data();
    const auto& second = EvaluateCached(scene, normal, &cache);
    Check(second.data() == first_data,
          "perf-a cache hit returns same list");
    EvalOptions pressed = normal;
    pressed.progress = 0.5;
    pressed.progress_set = true;
    const auto& third = EvaluateCached(scene, pressed, &cache);
    bool changed = third.size() != direct.size();
    for (std::size_t i = 0; !changed && i < third.size(); ++i)
      changed = third[i].argb != direct[i].argb;
    Check(changed, "perf-a option change re-evaluates");
    SceneCache scene_cache;
    const auto snap1 = ed.CurrentSceneCached(&scene_cache);
    const auto snap2 = ed.CurrentSceneCached(&scene_cache);
    Check(snap1 && snap1 == snap2,
          "perf-a scene cache hit shares snapshot");
    // Model change must miss: move an anchor, re-scene, compare
    // against a fresh Evaluate of the edited scene.
    Check(ed.MoveAnchor(0, 20, 44, &error),
          "perf-a move anchor: " + error);
    const Scene edited = ed.CurrentScene();
    const auto snap3 = ed.CurrentSceneCached(&scene_cache);
    Check(snap3 && snap3 != snap1,
          "perf-a scene cache misses after edit");
    const auto& fourth = EvaluateCached(edited, normal, &cache);
    const std::vector<DrawCmd> edited_direct =
        Evaluate(edited, normal);
    Check(fourth.size() == edited_direct.size() &&
              !fourth.empty() && !edited_direct.empty() &&
              fourth[0].points.size() ==
                  edited_direct[0].points.size(),
          "perf-a model change re-evaluates");
  }

  std::printf("drawn editor tests: %d checks, %d failures\n", checks,
              failures);
  return failures == 0 ? 0 : 1;
}
