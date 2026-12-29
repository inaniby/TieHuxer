// TieHuxer P4-G1 Git local tests: pure presentation/validation
// logic (src/git/git_core) plus source-wiring assertions that the
// page/engine integration stays in place (Lib-Git link, offline
// pre-seed, licenses staging, drawer entry).  The engine itself
// was probe-verified on host (research/P4-LIBGIT-PROBE.md); the
// on-device behaviour is covered by tools/vd-git1221.py, not here.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/git/git_core.h"
#include "../src/git/git_oauth.h"

using namespace tiehuxer::git_core;
namespace oauth = tiehuxer::git_oauth;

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

static std::string ReadFile(const std::string& path) {
  std::ifstream in(path);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

static bool Contains(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

int main(int argc, char** argv) {
  const std::string root = argc > 1 ? argv[1] : ".";

  // ---- hidden paths / default .gitignore ----
  CHECK(IsHiddenPath(".git"), "hidden .git");
  CHECK(IsHiddenPath(".git/index.lock"), "hidden .git child");
  CHECK(IsHiddenPath("build/outputs/app.apk"), "hidden build");
  CHECK(IsHiddenPath(".cache/x"), "hidden .cache");
  CHECK(IsHiddenPath(".tiecode/x"), "hidden .tiecode");
  CHECK(!IsHiddenPath("源代码/初始代码.t"), "source visible");
  CHECK(!IsHiddenPath("buildx/a.t"), "buildx visible");
  CHECK(!IsHiddenPath(".gitignore"), ".gitignore visible");
  const std::string ignore = DefaultGitignore();
  CHECK(Contains(ignore, ".cache\n"), "gitignore .cache");
  CHECK(Contains(ignore, "/build\n"), "gitignore /build");
  CHECK(Contains(ignore, "/绳包/安卓基本库"), "gitignore rope lib");

  // ---- classify / counts / groups ----
  const std::vector<StatusEntry> entries = {
      {"a.t", true, false, false, false, false, false},    // staged
      {"b.t", false, true, false, false, false, false},    // modified
      {"c.t", false, false, true, false, false, false},    // untracked
      {"d.t", true, true, false, false, false, false},     // both sides
      {"e.t", false, true, false, false, false, true},     // deleted
      {"f.t", false, false, false, false, true, false},    // conflicted
      {"build/x.apk", false, false, true, false, false, false},
      {"g.t", false, false, false, true, false, false},    // ignored
  };
  CHECK(Classify(entries[0]) == ChangeKind::Staged, "classify staged");
  CHECK(Classify(entries[1]) == ChangeKind::Modified, "classify modified");
  CHECK(Classify(entries[2]) == ChangeKind::Untracked, "classify untracked");
  CHECK(Classify(entries[4]) == ChangeKind::Deleted, "classify deleted");
  CHECK(Classify(entries[5]) == ChangeKind::Conflicted, "classify conflict");
  CHECK(std::string(ChangeLabel(ChangeKind::Staged)) == "已暂存",
        "label staged");
  CHECK(std::string(ChangeLabel(ChangeKind::Untracked)) == "未跟踪",
        "label untracked");
  const StatusCounts counts = CountStatus(entries);
  CHECK(counts.staged == 2, "count staged (a+d)");
  CHECK(counts.unstaged == 3, "count unstaged (b+d+e)");
  CHECK(counts.untracked == 1, "count untracked (build hidden)");
  CHECK(counts.conflicted == 1, "count conflicted");
  CHECK(counts.Total() == 7, "count total");
  const StatusGroups groups = GroupStatus(entries);
  CHECK(groups.staged.size() == 2, "group staged size");
  CHECK(groups.worktree.size() == 5, "group worktree size");
  CHECK(groups.staged[0].path == "a.t" && groups.staged[1].path == "d.t",
        "group staged sorted");
  CHECK(groups.worktree[0].path == "b.t", "group worktree sorted");

  // ---- names / oid ----
  CHECK(BranchDisplayName("refs/heads/feature/x") == "feature/x",
        "branch display");
  CHECK(BranchDisplayName("refs/remotes/origin/main") == "origin/main",
        "remote display");
  CHECK(BranchDisplayName("main") == "main", "plain branch");
  CHECK(HeadBranchName("refs/heads/master") == "master", "head branch");
  CHECK(HeadBranchName("") == "", "head empty");
  CHECK(ShortOid("0123456789abcdef") == "01234567", "short oid");
  CHECK(ShortOid("abc") == "abc", "short oid short");

  // ---- validation ----
  CHECK(ValidateBranchName("feature/demo-1").empty(), "branch ok");
  CHECK(ValidateBranchName("修复/闪退").empty(), "branch cjk ok");
  CHECK(!ValidateBranchName("").empty(), "branch empty");
  CHECK(!ValidateBranchName("HEAD").empty(), "branch HEAD");
  CHECK(!ValidateBranchName("-x").empty(), "branch dash");
  CHECK(!ValidateBranchName("a..b").empty(), "branch dots");
  CHECK(!ValidateBranchName("a b").empty(), "branch space");
  CHECK(!ValidateBranchName("a~1").empty(), "branch tilde");
  CHECK(!ValidateBranchName("x.lock").empty(), "branch lock");
  CHECK(!ValidateBranchName("a/").empty(), "branch trailing slash");
  CHECK(ValidateCommitMessage("修复闪退").empty(), "message ok");
  CHECK(!ValidateCommitMessage("  \n ").empty(), "message blank");
  CHECK(Trim("  x \n") == "x", "trim");
  CHECK(ValidateIdentity("nanib", "inanib@163.com").empty(), "identity ok");
  CHECK(!ValidateIdentity("", "a@b.c").empty(), "identity no name");
  CHECK(!ValidateIdentity("n", "no-at").empty(), "identity no at");
  CHECK(!ValidateIdentity("n", "@b.c").empty(), "identity empty local");
  CHECK(!ValidateIdentity("n", "a@").empty(), "identity empty domain");
  CHECK(!ValidateIdentity("n", "a b@c.d").empty(), "identity space");
  CHECK(FormatCommitTime(0).empty(), "time zero");
  CHECK(FormatCommitTime(1766320000).size() == 16, "time format");

  // ---- op serialization (identity race regression) ----
  {
    OpQueue q;
    std::string label;
    CHECK(q.RequestRefresh(), "op refresh starts drain");
    CHECK(!q.RequestRefresh(), "op refresh coalesces while busy");
    CHECK(!q.RequestWrite("init"), "op write queues while busy");
    CHECK(!q.RequestWrite("identity"),
          "op second write queues FIFO");
    // Refresh finishes: queued writes run before the coalesced
    // refresh (each write's trailing refresh satisfies it).
    CHECK(q.Advance(&label) == OpQueue::Next::Write &&
              label == "init",
          "op advance runs queued init");
    q.SatisfyRefresh();
    CHECK(q.Advance(&label) == OpQueue::Next::Write &&
              label == "identity",
          "op advance runs queued identity");
    q.SatisfyRefresh();
    CHECK(q.Advance(&label) == OpQueue::Next::Done && !q.busy,
          "op drain done clears busy");
    CHECK(q.RequestWrite("commit"), "op write starts when idle");
    CHECK(!q.RequestRefresh(), "op refresh coalesces during write");
    CHECK(q.Advance(&label) == OpQueue::Next::Refresh,
          "op coalesced refresh runs after write");
    CHECK(q.Advance(&label) == OpQueue::Next::Done,
          "op done after refresh");
    q.RequestWrite("x");
    q.RequestWrite("y");
    q.Clear();
    CHECK(!q.busy && q.queued_write_labels.empty() &&
              !q.refresh_pending,
          "op clear resets");
  }

  // ---- wiring assertions (engine + pipeline + entry) ----
  const std::string cmake = ReadFile(root + "/CMakeLists.txt");
  CHECK(Contains(cmake, "HuxerUI::Git"), "cmake links Lib-Git");
  CHECK(Contains(cmake, "FETCHCONTENT_SOURCE_DIR_LIBGIT2"),
        "cmake pre-seeds libgit2");
  CHECK(Contains(cmake, "FETCHCONTENT_SOURCE_DIR_MBEDTLS"),
        "cmake pre-seeds mbedtls");
  const std::string build = ReadFile(root + "/tools/build-apk.sh");
  CHECK(Contains(build, "assets/licenses"), "licenses staged");
  CHECK(Contains(build, "libgit2-COPYING"), "libgit2 license staged");
  CHECK(Contains(build, "mbedtls-LICENSE"), "mbedtls license staged");
  CHECK(Contains(build, "--v1-signing-enabled true"),
        "v1 signing kept");
  const std::string app = ReadFile(root + "/src/app.cpp");
  CHECK(Contains(app, "git::Install"), "app installs Git service");
  CHECK(Contains(app, "BuildGitPage"), "app builds Git page");
  CHECK(!Contains(app, "Git 工具页暂未接入"), "placeholder removed");
  const std::string page = ReadFile(root + "/src/git/git_page.cpp");
  for (const char* needle :
       {"初始化", "Git账号信息", "远程仓库地址", "本地分支", "远程分支",
        "提交", "推送", "拉取", "Git-知识学习", "DiscoverAsync",
        "InitAsync", "StatusAsync", "StageFilesAsync",
        "UnstageFilesAsync", "ReadPatchAsync", "CommitAsync",
        "OpenHistoryAsync", "ListBranchesAsync", "SwitchAsync",
        "CreateBranchAsync", "SetIdentityAsync"}) {
    CHECK(Contains(page, needle),
          (std::string("git page has ") + needle).c_str());
  }
  // ---- P4-G2 remote core ----
  CHECK(ValidateRemoteUrl("https://github.com/a/b.git").empty(),
        "https url ok");
  CHECK(ValidateRemoteUrl("https://gitee.com/a/b").empty(),
        "https url no .git ok");
  CHECK(ValidateRemoteUrl("file:///sdcard/r.git").empty(),
        "file url ok");
  CHECK(ValidateRemoteUrl("/sdcard/AsterIDE/r.git").empty(),
        "local path ok");
  CHECK(!ValidateRemoteUrl("").empty(), "empty url rejected");
  CHECK(!ValidateRemoteUrl("github.com/a/b").empty(),
        "schemeless rejected");
  CHECK(Contains(ValidateRemoteUrl("git@github.com:a/b.git"), "SSH"),
        "scp ssh rejected plainly");
  CHECK(Contains(ValidateRemoteUrl("ssh://git@github.com/a/b.git"),
                 "SSH"),
        "ssh url rejected plainly");
  CHECK(!ValidateRemoteUrl("git://github.com/a/b.git").empty(),
        "git protocol rejected");
  CHECK(Contains(
            ValidateRemoteUrl("https://user:tok@github.com/a/b.git"),
            "令牌"),
        "embedded credential rejected");
  CHECK(!ValidateRemoteUrl("https://github.com").empty(),
        "missing repo path rejected");
  CHECK(!ValidateRemoteUrl("https://github.com/").empty(),
        "empty repo path rejected");
  CHECK(!ValidateRemoteUrl("file://relative/r.git").empty(),
        "relative file url rejected");
  CHECK(!ValidateRemoteUrl("https://github.com/a b.git").empty(),
        "space in url rejected");
  CHECK(RemoteNeedsCredential("https://github.com/a/b.git"),
        "https needs credential");
  CHECK(!RemoteNeedsCredential("file:///sdcard/r.git"),
        "file needs no credential");
  CHECK(!RemoteNeedsCredential("/sdcard/r.git"),
        "local path needs no credential");
  CHECK(RemoteHost("https://github.com/a/b.git") == "github.com",
        "host parsed");
  CHECK(RemoteHost("https://git.example.com:8443/a/b.git") ==
            "git.example.com",
        "host strips port");
  CHECK(RemoteHost("file:///sdcard/r.git").empty(), "file host empty");
  CHECK(SanitizeRemoteUrl("https://user:tok@github.com/a/b.git") ==
            "https://github.com/a/b.git",
        "sanitize strips userinfo");
  CHECK(SanitizeRemoteUrl("https://github.com/a/b.git") ==
            "https://github.com/a/b.git",
        "sanitize clean url unchanged");
  CHECK(CloneDirName("https://github.com/a/MyApp.git") == "MyApp",
        "clone dir from https");
  CHECK(CloneDirName("file:///sdcard/r.git/") == "r",
        "clone dir trailing slash");
  CHECK(CloneDirName("/sdcard/repos/demo") == "demo",
        "clone dir local");
  CHECK(CloneDirName("https://github.com/a/") == "a",
        "clone dir owner only");
  CHECK(ValidateToken("ghp_abc123").empty(), "token ok");
  CHECK(!ValidateToken("").empty(), "empty token rejected");
  CHECK(!ValidateToken("a b").empty(), "token with space rejected");
  CHECK(Contains(TransferProgressText(2, 50, 100, 0), "50%"),
        "progress percent");
  CHECK(Contains(TransferProgressText(1, 0, 0, 0), "连接"),
        "progress connecting");
  CHECK(Contains(TransferProgressText(7, 0, 0, 0), "凭据"),
        "progress awaiting auth");
  CHECK(Contains(TransferProgressText(2, 0, 0, 2048), "KB"),
        "progress bytes");
  CHECK(AheadBehindText(0, 0) == "与远程一致", "ahead behind even");
  CHECK(Contains(AheadBehindText(2, 0), "领先 2"), "ahead text");
  CHECK(Contains(AheadBehindText(0, 3), "落后 3"), "behind text");
  CHECK(Contains(AheadBehindText(1, 1), "领先 1"), "both text");
  CHECK(!PushOutcomeText("master", 0, "").error, "push updated ok");
  CHECK(!PushOutcomeText("master", 1, "").error, "push uptodate ok");
  CHECK(PushOutcomeText("master", 2, "").error, "push rejected err");
  CHECK(Contains(PushOutcomeText("master", 2, "").text, "先拉取"),
        "push rejected says pull first");
  CHECK(PushOutcomeText("master", 4, "").error, "push unknown err");

  // ---- CopyTree (clone publish off /sdcard FUSE) ----
  {
    namespace fs = std::filesystem;
    const fs::path base = fs::temp_directory_path() /
                          "tiehuxer-copytree-test";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base / "src/.git/refs", ec);
    fs::create_directories(base / "src/源代码", ec);
    { std::ofstream(base / "src/seed.txt") << "seed-v1\n"; }
    { std::ofstream(base / "src/.git/refs/master") << "abc\n"; }
    { std::ofstream(base / "src/源代码/初始代码.t") << "类\n"; }
    fs::create_symlink("seed.txt", base / "src/link.txt", ec);
    std::string error;
    CHECK(CopyTree((base / "src").string(),
                   (base / "dst").string(), error),
          "copytree ok");
    CHECK(ReadFile((base / "dst/seed.txt").string()) == "seed-v1\n",
          "copytree file content");
    CHECK(ReadFile((base / "dst/.git/refs/master").string()) ==
              "abc\n",
          "copytree nested .git");
    CHECK(fs::exists(base / "dst/源代码/初始代码.t"),
          "copytree utf8 path");
    CHECK(ReadFile((base / "dst/link.txt").string()) == "seed-v1\n",
          "copytree symlink resolves");
    CHECK(!CopyTree((base / "src").string(),
                    (base / "dst").string(), error),
          "copytree refuses existing dest");
    CHECK(!CopyTree((base / "missing").string(),
                    (base / "dst2").string(), error),
          "copytree refuses missing source");
    CHECK(!fs::exists(base / "dst2"), "copytree no partial dest");
    fs::remove_all(base, ec);
  }

  // ---- G2 wiring assertions ----
  CHECK(Contains(cmake, "HuxerUI::SecureStorage"),
        "cmake links Lib-SecureStorage");
  CHECK(Contains(app, "securestorage::Install"),
        "app installs SecureStorage");
  CHECK(Contains(build, "SecureStorageModule.java"),
        "build dexes SecureStorage module");
  CHECK(Contains(build, "androidx"), "build dexes androidx deps");
  for (const char* needle :
       {"StartFetch", "StartPush", "StartPull", "StartClone",
        "AddRemoteAsync", "SetRemoteUrlAsync", "AnswerAuth",
        "UserVerification::None", "git_push ok=", "git_pull ok=",
        "git_fetch ok=", "git_clone ok=", "git_token saved=",
        "git-clone-staging", "CopyTree"}) {
    CHECK(Contains(page, needle),
          (std::string("git page G2 has ") + needle).c_str());
  }
  CHECK(!Contains(page, "将在远程阶段开放"),
        "G2 placeholder notices gone");
  // Identity-race regression: no silent busy-drop, serialized
  // drain with seq-guarded refresh (old code FAILs these).
  CHECK(!Contains(page, "if (state->busy) return;"),
        "git ops never silently dropped while busy");
  CHECK(Contains(page, "DrainOps"), "git ops serialized drain");
  CHECK(Contains(page, "git_op queued"), "git queued write probe");
  CHECK(Contains(page, "git_identity ok="), "git identity probe");
  CHECK(Contains(page, "state->op_seq == seq"),
        "git stale refresh dropped by seq");
  CHECK(!Contains(page, "拉取将在远程阶段开放"), "pull real in G2");

  // ---- P4-G3 advanced core ----
  CHECK(OperationKindLabel(0) == "合并", "op merge label");
  CHECK(OperationKindLabel(1) == "变基", "op rebase label");
  CHECK(OperationKindLabel(2) == "拣选提交", "op cherry label");
  CHECK(OperationKindLabel(9) == "Git 操作", "op other label");
  {
    const OutcomeText ok =
        IntegrationOutcomeText("合并 feature", true, false, 0,
                               "abc12345", "");
    CHECK(!ok.error && Contains(ok.text, "abc12345"),
          "integration ok text");
    const OutcomeText conflict = IntegrationOutcomeText(
        "合并 feature", false, true, 2, "", "ignored");
    CHECK(conflict.error && Contains(conflict.text, "2 个文件") &&
              Contains(conflict.text, "中止"),
          "integration conflict text");
    const OutcomeText fail = IntegrationOutcomeText(
        "变基 master", false, false, 0, "", "本地修改会被覆盖");
    CHECK(fail.error && Contains(fail.text, "覆盖"),
          "integration fail diagnostic");
    const OutcomeText bare =
        IntegrationOutcomeText("合并 x", false, false, 0, "", "");
    CHECK(bare.error && Contains(bare.text, "失败"),
          "integration bare fail");
  }
  CHECK(Contains(ConflictShapeText(true, true, true), "双方都修改"),
        "conflict both modified");
  CHECK(Contains(ConflictShapeText(true, false, true), "我方已删除"),
        "conflict ours deleted");
  CHECK(Contains(ConflictShapeText(true, true, false), "对方已删除"),
        "conflict theirs deleted");
  CHECK(Contains(ConflictShapeText(false, false, false), "双方都删除"),
        "conflict both deleted");
  CHECK(StashLabel(0, "wip") == "stash@{0} · wip", "stash label");
  CHECK(Contains(StashLabel(2, "  "), "无说明"), "stash empty label");
  CHECK(Contains(BlameLineText(3, 3, "abc12345", "nanib"), "3–5"),
        "blame range");
  CHECK(Contains(BlameLineText(1, 1, "abc12345", ""), "第 1 行"),
        "blame single");
  CHECK(std::string(HunkStageLabel(false)) == "暂存此块",
        "hunk stage label");
  CHECK(std::string(HunkStageLabel(true)) == "取消暂存此块",
        "hunk unstage label");

  // ---- G3 wiring assertions ----
  for (const char* needle :
       {"MergeAsync", "RebaseAsync", "ReadOperationAsync",
        "ResolveConflictAsync", "ContinueAsync", "SkipAsync",
        "AbortAsync", "ListStashesAsync", "SaveStashAsync",
        "ApplyStashAsync", "DropStashAsync", "BlameAsync",
        "ApplySelectionAsync", "git_merge ok=", "git_rebase ok=",
        "git_resolve ", "git_continue ok=", "git_abort ok=",
        "git_stash_save ok=", "git_stash_drop ok=", "git_blame ",
        "git_hunk ", "高级", "冲突", "贮藏", "溯源", "暂存此块"}) {
    // Probe lines are built as probe_name + " ok=" in
    // ApplyIntegration, so check the bare probe name there.
    const std::string probe = needle;
    const std::string bare =
        probe.size() > 4 &&
                probe.compare(probe.size() - 4, 4, " ok=") == 0
            ? probe.substr(0, probe.size() - 4)
            : probe;
    CHECK(Contains(page, bare),
          (std::string("git page G3 has ") + needle).c_str());
  }
  // Destructive actions stay two-step confirms.
  CHECK(Contains(page, "confirm_abort"), "abort two-step confirm");
  CHECK(Contains(page, "confirm_drop_stash"),
        "stash drop two-step confirm");
  CHECK(Contains(page, "贮藏已保留"),
        "conflicting stash pop keeps stash notice");

  // ---- OAuth 二期: GitHub Device Flow (mock endpoint bodies) ----
  CHECK(oauth::ValidateClientId(" Iv1.abc123 ").empty(),
        "oauth client id ok");
  CHECK(!oauth::ValidateClientId("").empty(), "oauth client id empty");
  CHECK(!oauth::ValidateClientId("a b").empty(),
        "oauth client id space");
  // Official TieHuxer OAuth App id compiled in as default:
  // typed override wins, then saved override, then default.
  CHECK(oauth::ValidateClientId(oauth::kDefaultClientId).empty(),
        "oauth default client id valid");
  CHECK(oauth::ResolveClientId("", "") ==
            oauth::kDefaultClientId,
        "oauth resolve default");
  CHECK(oauth::ResolveClientId("", " saved.id ") == "saved.id",
        "oauth resolve saved override");
  CHECK(oauth::ResolveClientId(" typed.id ", "saved.id") ==
            "typed.id",
        "oauth resolve typed override");
  CHECK(oauth::ResolveClientId("  ", "  ") ==
            oauth::kDefaultClientId,
        "oauth resolve blank falls to default");
  {
    const auto def = oauth::BuildDeviceCodeRequest(
        oauth::ResolveClientId("", ""), oauth::kScopeRepo);
    CHECK(Contains(def.body, oauth::kDefaultClientId) &&
              !Contains(def.body, "secret"),
          "oauth default device body no secret");
  }
  {
    const auto req =
        oauth::BuildDeviceCodeRequest(" Iv1.abc ", oauth::kScopeRepo);
    CHECK(req.url == oauth::kDeviceCodeUrl, "oauth device url");
    CHECK(req.body == "client_id=Iv1.abc&scope=repo",
          "oauth device body");
    const auto pub = oauth::BuildDeviceCodeRequest(
        "Iv1.abc", oauth::kScopePublicRepo);
    CHECK(Contains(pub.body, "scope=public_repo"),
          "oauth public scope");
    // No client secret anywhere in any request body.
    CHECK(!Contains(req.body, "secret"), "oauth no secret device");
    const auto poll =
        oauth::BuildTokenPollRequest("Iv1.abc", "dc+/= x");
    CHECK(poll.url == oauth::kAccessTokenUrl, "oauth token url");
    CHECK(Contains(poll.body, "device_code=dc%2B%2F%3D+x"),
          "oauth form encoding");
    CHECK(Contains(poll.body,
                   "grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-"
                   "type%3Adevice_code"),
          "oauth grant type");
    CHECK(!Contains(poll.body, "secret"), "oauth no secret poll");
    const auto refresh =
        oauth::BuildRefreshRequest("Iv1.abc", "rfr_1");
    CHECK(Contains(refresh.body, "grant_type=refresh_token") &&
              Contains(refresh.body, "refresh_token=rfr_1"),
          "oauth refresh body");
  }
  {
    const auto ok = oauth::ParseDeviceCodeResponse(
        R"({"device_code":"dc1","user_code":"WDJB-MJHT",)"
        R"("verification_uri":"https://github.com/login/device",)"
        R"("expires_in":900,"interval":5})");
    CHECK(ok.ok && ok.value.user_code == "WDJB-MJHT" &&
              ok.value.expires_in == 900 && ok.value.interval == 5,
          "oauth device code parse");
    const auto disabled = oauth::ParseDeviceCodeResponse(
        R"({"error":"device_flow_disabled",)"
        R"("error_description":"Device Flow must be enabled"})");
    CHECK(!disabled.ok && Contains(disabled.error, "Device Flow"),
          "oauth device flow disabled named");
    const auto bad_client = oauth::ParseDeviceCodeResponse(
        R"({"error":"incorrect_client_credentials"})");
    CHECK(!bad_client.ok && Contains(bad_client.error, "Client ID"),
          "oauth bad client named");
    CHECK(!oauth::ParseDeviceCodeResponse("not json").ok,
          "oauth device malformed");
    CHECK(!oauth::ParseDeviceCodeResponse(R"({"user_code":"X"})").ok,
          "oauth device missing fields");
  }
  {
    using oauth::PollOutcome;
    CHECK(oauth::ParseTokenResponse(
              R"({"error":"authorization_pending"})")
                  .outcome == PollOutcome::Pending,
          "oauth pending");
    CHECK(oauth::ParseTokenResponse(R"({"error":"slow_down"})")
                  .outcome == PollOutcome::SlowDown,
          "oauth slow down");
    const auto denied = oauth::ParseTokenResponse(
        R"({"error":"access_denied"})");
    CHECK(denied.outcome == PollOutcome::Denied &&
              Contains(denied.error, "拒绝"),
          "oauth denied named");
    const auto expired = oauth::ParseTokenResponse(
        R"({"error":"expired_token"})");
    CHECK(expired.outcome == PollOutcome::Expired &&
              Contains(expired.error, "过期"),
          "oauth expired named");
    const auto grant = oauth::ParseTokenResponse(
        R"({"access_token":"gho_mock","token_type":"bearer",)"
        R"("scope":"repo"})");
    CHECK(grant.outcome == PollOutcome::Authorized &&
              grant.grant.access_token == "gho_mock" &&
              grant.grant.expires_in == 0 &&
              grant.grant.refresh_token.empty(),
          "oauth grant parse");
    const auto expiring = oauth::ParseTokenResponse(
        R"({"access_token":"gho_mock2","token_type":"bearer",)"
        R"("scope":"repo","expires_in":28800,)"
        R"("refresh_token":"ghr_mock",)"
        R"("refresh_token_expires_in":15897600})");
    CHECK(expiring.outcome == PollOutcome::Authorized &&
              expiring.grant.expires_in == 28800 &&
              expiring.grant.refresh_token == "ghr_mock",
          "oauth expiring grant parse");
    CHECK(oauth::ParseTokenResponse("{}").outcome ==
              PollOutcome::Failed,
          "oauth empty token body failed");
    CHECK(oauth::ParseTokenResponse("<html>").outcome ==
              PollOutcome::Failed,
          "oauth html token body failed");
  }
  {
    // Poll scheduling: interval honored, slow_down +5s, deadline
    // stops polling (timeout), terminal outcomes stop at once.
    oauth::DeviceCode code;
    code.device_code = "dc";
    code.user_code = "UC";
    code.verification_uri = "https://github.com/login/device";
    code.expires_in = 900;
    code.interval = 5;
    auto session = oauth::StartPollSession(code, 1000);
    CHECK(session.WaitSeconds(1000) == 5, "oauth first wait");
    CHECK(session.WaitSeconds(1005) == 0, "oauth poll due");
    CHECK(session.OnOutcome(oauth::PollOutcome::Pending, 1005),
          "oauth pending continues");
    CHECK(session.WaitSeconds(1005) == 5, "oauth pending interval");
    CHECK(session.OnOutcome(oauth::PollOutcome::SlowDown, 1010),
          "oauth slow_down continues");
    CHECK(session.interval == 10, "oauth slow_down +5");
    CHECK(session.WaitSeconds(1010) == 10, "oauth slow wait");
    CHECK(!session.OnOutcome(oauth::PollOutcome::Denied, 1020),
          "oauth denied stops");
    auto late = oauth::StartPollSession(code, 0);
    CHECK(late.WaitSeconds(900) == -1, "oauth deadline timeout");
    CHECK(!late.OnOutcome(oauth::PollOutcome::Pending, 898),
          "oauth no poll fits before deadline");
    CHECK(late.WaitSeconds(898) == 2, "oauth wait capped at deadline");
    CHECK(!late.OnOutcome(oauth::PollOutcome::Pending, 900),
          "oauth pending past deadline stops");
  }
  {
    // Poll step (device 2026-12-29 regression): pending ->
    // authorized lands; one transport failure or garbled body
    // retries with backoff instead of ending the flow; retry
    // exhaustion at the deadline and named OAuth errors finish
    // with the reason in the status line, never silently.
    using oauth::PollAction;
    oauth::DeviceCode code;
    code.device_code = "dc";
    code.user_code = "UC";
    code.verification_uri = "https://github.com/login/device";
    code.expires_in = 900;
    code.interval = 5;
    auto session = oauth::StartPollSession(code, 1000);
    auto step = oauth::StepPoll(
        session, "", R"({"error":"authorization_pending"})", 1005,
        0);
    CHECK(step.action == PollAction::Continue &&
              step.transport_failures == 0 &&
              Contains(step.status, "等待授权"),
          "oauth step pending continues");
    step = oauth::StepPoll(session, "无法连接 GitHub：timeout", "",
                           1010, step.transport_failures);
    CHECK(step.action == PollAction::Continue &&
              step.transport_failures == 1 &&
              Contains(step.status, "重试") &&
              session.next_poll_at == 1015,
          "oauth step transport retry backoff");
    step = oauth::StepPoll(session, "", "<html>proxy</html>", 1015,
                           step.transport_failures);
    CHECK(step.action == PollAction::Continue &&
              step.transport_failures == 2 &&
              session.next_poll_at == 1025,
          "oauth step garbled body retry");
    step = oauth::StepPoll(
        session, "",
        R"({"access_token":"gho_mock","token_type":"bearer",)"
        R"("scope":"repo"})",
        1025, step.transport_failures);
    CHECK(step.action == PollAction::Authorized &&
              step.result.grant.access_token == "gho_mock" &&
              step.transport_failures == 0,
          "oauth step pending retry authorized");
    auto denied_session = oauth::StartPollSession(code, 0);
    step = oauth::StepPoll(denied_session, "",
                           R"({"error":"access_denied"})", 5, 0);
    CHECK(step.action == PollAction::Finished &&
              Contains(step.status, "拒绝"),
          "oauth step denied named finish");
    auto late_session = oauth::StartPollSession(code, 0);
    step = oauth::StepPoll(late_session, "无法连接 GitHub：down",
                           "", 898, 3);
    CHECK(step.action == PollAction::Finished &&
              Contains(step.status, "网络异常") &&
              Contains(step.status, "重试"),
          "oauth step retry deadline named finish");
    CHECK(oauth::ParseTokenResponse("<html>").retryable &&
              oauth::ParseTokenResponse("{}").retryable &&
              !oauth::ParseTokenResponse(
                   R"({"error":"access_denied"})")
                   .retryable,
          "oauth retryable classification");
  }
  {
    oauth::TokenMeta meta;
    meta.kind = "oauth-device";
    meta.scope = "repo";
    meta.obtained_at = 10000;
    meta.expires_in = 28800;
    meta.refresh_token = "ghr_mock";
    oauth::TokenMeta round;
    CHECK(oauth::ParseTokenMeta(oauth::SerializeTokenMeta(meta),
                                round) &&
              round.kind == "oauth-device" &&
              round.refresh_token == "ghr_mock",
          "oauth meta round trip");
    CHECK(!oauth::ParseTokenMeta("junk", round), "oauth meta junk");
    CHECK(!oauth::MetaExpired(meta, 10000 + 28800 - 3600),
          "oauth meta not expired");
    CHECK(oauth::MetaExpired(meta, 10000 + 28800 - 30),
          "oauth meta expired with skew");
    meta.expires_in = 0;
    CHECK(!oauth::MetaExpired(meta, 999999999),
          "oauth non-expiring meta");
  }
  // Wiring: page drives Device Flow through Core HttpClient and
  // vaults into the same token slot as a manual PAT.
  for (const char* needle :
       {"git_oauth", "BuildDeviceCodeRequest",
        "ParseTokenResponse", "HttpClient", "git-oauth-meta:",
        "git-oauth-client-id:", "kGitUsername", "GitHub 授权",
        "oauth_start", "oauth_authorized",
        // 2026-12-29 device regression: in-block status,
        // GitHub-slot status without a remote, poll retry,
        // vault read-back before claiming 已保存.
        "oauth_status", "github_token_saved", "StepPoll",
        "poll_retry", "oauth_finish", "回读不到令牌"}) {
    CHECK(Contains(page, needle),
          (std::string("git page oauth has ") + needle).c_str());
  }
  CHECK(!Contains(page, "client_secret"),
        "oauth no client secret in page");

  std::printf("git tests: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
