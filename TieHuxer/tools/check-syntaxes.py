#!/usr/bin/env python3
# Syntax/provider regression checks (2026-12-20 round D): bracket
# rules + embedded @code grammars in tiecode.json, java/cpp syntax
# resources present, and the three full-text-copy eliminations in
# app/completion/sweetline provider stay eliminated. Host-only,
# no SweetLine link: token-level behaviour is probed separately
# against the SweetLine prebuilt when the grammars change.
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHECKS = 0
FAILURES = []


def check(name, ok):
    global CHECKS
    CHECKS += 1
    if not ok:
        FAILURES.append(name)
        print(f"FAIL {name}")


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


tie = json.loads(read("resources/raw/syntaxes/tiecode.json"))
java = json.loads(read("resources/raw/syntaxes/java.json"))
cpp = json.loads(read("resources/raw/syntaxes/cpp.json"))

check("java syntax name", java.get("name") == "java")
check("cpp syntax name", cpp.get("name") == "cpp")
check("tiecode bracketRules pairs ()[]{} only",
      tie.get("bracketRules", {}).get("pairs") == [
          {"start": "(", "end": ")"},
          {"start": "[", "end": "]"},
          {"start": "{", "end": "}"}])
check("tiecode has no scopeRules", "scopeRules" not in tie)
check("tiecode delimited all skipInScope+skipInBracket",
      len(tie["delimited"]) == 5 and all(
          d.get("skipInScope") is True and d.get("skipInBracket") is True
          for d in tie["delimited"]))

states = tie["states"]


def imports(state):
    return [r.get("importSyntax") for r in states[state]
            if "importSyntax" in r]


check("singleLineEmbedCode imports java only",
      imports("singleLineEmbedCode") == ["java"])
check("multiLineEmbedCode imports java only",
      imports("multiLineEmbedCode") == ["java"])
check("multiLineEmbedCodeCpp imports cpp only",
      imports("multiLineEmbedCodeCpp") == ["cpp"])
for state in ("singleLineEmbedCode", "multiLineEmbedCode",
              "multiLineEmbedCodeCpp"):
    rules = states[state]
    ref_at = next(i for i, r in enumerate(rules)
                  if r.get("include") == "embedCodeReferenceRules")
    imp_at = next(i for i, r in enumerate(rules)
                  if "importSyntax" in r)
    check(f"{state} #reference rules before import", ref_at < imp_at)

default = states["default"]
jni_at = next(i for i, r in enumerate(default)
              if r.get("state") == "multiLineEmbedCodeCpp")
bare_at = next(i for i, r in enumerate(default)
               if r.get("state") == "multiLineEmbedCode")
check("@code(jni|header) rule before bare @code", jni_at < bare_at)
check("@code(jni|header) pattern names both params",
      "jni|header" in default[jni_at]["pattern"])

app = read("src/app.cpp")
check("app OpenFile uses GetByteLength not GetText().size()",
      "document.GetByteLength() ==" in app
      and "document.GetText().size()" not in app)
check("app passes java+cpp syntax resources",
      app.count("syntaxes_java_json") == 2
      and app.count("syntaxes_cpp_json") == 2)

completion = read("src/editor/completion_provider.cpp")
gate = completion.find("document_.GetByteLength() <= 1024 * 1024")
copy = completion.find("const std::string text = document_.GetText();")
check("completion byte-length gate before full-text copy",
      0 <= gate < copy)
# P1 incremental completion: fingerprint gate instead of per-request
# full-text copy+FNV, index rebuild only on symbol change, 绳包
# recursive scan behind cheap stamp + deep backstop.
check("completion fingerprint gate before full-text copy",
      0 <= completion.find("DocumentFingerprint(document_") < copy
      and "document_hash_" not in completion)
check("completion index rebuild gated on file_version",
      "index_file_version_ != file_version_" in completion
      and "CandidatesEqual(symbols, file_cache_)" in completion)
check("completion rope cheap stamp + deep backstop",
      "rope_cheap_stamp_" in completion
      and "kDeepBackstop" in completion
      and completion.count("recursive_directory_iterator") == 1)

provider = read("src/editor/sweetline_provider.cpp")
check("provider zero-copy SnapshotLineSource over COW snapshot",
      "class SnapshotLineSource" in provider
      and "createAnalyzer(syntax, source, config)" in provider)
check("provider has no full-text GetText copy",
      ".GetText()" not in provider)
check("provider always worker, no UI-thread inline path",
      "inline_fast_path" not in provider
      and "worker_.Run(" in provider)
check("provider staged publish with budgets+cancel",
      "queryHighlight(exp_start" in provider
      and "sl::Budget{0, 0, 6000, &cancelled}" in provider
      and "advanceHighlight(vis_end" in provider)
check("provider max_line_bytes=16384",
      "config.max_line_bytes = 16384;" in provider
      and "config.max_line_bytes = 0;" not in provider)
check("provider explicit tab_size=4",
      "config.tab_size = 4;" in provider)
check("provider advertises BracketGuide",
      "Type::BracketGuide" in provider)
check("provider synthesizes bracket_guides ReplaceAll",
      "rich.bracket_guides.mode = ce::ApplyMode::ReplaceAll;" in provider)
check("provider queryBracketPairs passes Budget",
      "sl::Budget bracket_budget" in provider
      and provider.count("bracket_budget);") == 1)
macro = provider.find('defineMacro("ANDROID")')
java_c = provider.find("compileJson(java_syntax_json)")
cpp_c = provider.find("compileJson(cpp_syntax_json)")
tie_c = provider.find("compileJson(syntax_json)")
check("provider defineMacro ANDROID, java+cpp compile before tiecode",
      0 <= macro < java_c < tie_c and 0 <= cpp_c < tie_c)

# P1 rich decoupling: coalesced debounce off the stage-1 worker,
# structure-neutral edits keep whole-doc caches, per-doc LRU.
check("provider rich decoupled+coalesced debounce",
      "ScheduleRich(std::move(job))" in provider
      and "kRichDebounce" in provider
      and "perf_rich_skipped" in provider)
check("provider structure-neutral keeps fold/guide caches",
      "IsStructureNeutral(context.text_changes)" in provider)
check("provider per-document LRU cache",
      "kMaxCachedDocuments = 4" in provider
      and "SelectDoc(context, current)" in provider)

# P3: viewport-scoped guides (no whole-document bracket scan),
# tab-return preservation via extended fingerprint.
check("provider no whole-document bracket query",
      "queryBracketPairs(\n          0, total_lines" not in provider
      and "need_whole_bracket" not in provider
      and "BuildBracketGuides(bracket_buf, context.document)" in provider)
check("provider tab-return extended fingerprint preserve",
      "preserved_return" in provider
      and "ExtendedFingerprint(context.document)" in provider
      and "perf_tab_preserved" in provider)

print(f"syntax checks: {CHECKS} checks, {len(FAILURES)} failures")
sys.exit(1 if FAILURES else 0)
