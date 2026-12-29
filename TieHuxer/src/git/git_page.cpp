// TieHuxer P4-G1 Git local page.  See git_page.h for the form
// evidence (original fragment_domain_right_git) and scope.  All
// repository work goes through the official Lib-Git service on
// its worker threads; completions resume on the UI thread through
// the caller's TaskScope.  Writes follow the library's review
// model: commit carries the status token, switch carries the
// observed HEAD, stale reviews surface as a refresh prompt.
#include "git_page.h"

#include "../core/csc_state.h"  // CSC_ID (debug-only identifiers)
#include "git_oauth.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <utility>

namespace tiehuxer::git_page {
namespace ss = huxerui::securestorage;
namespace {

using namespace huxerui;
namespace git = huxerui::git;
namespace core = tiehuxer::git_core;
namespace oauth = tiehuxer::git_oauth;
using StatePtr = std::shared_ptr<GitPageState>;

// 编译式控屏 P0: CSC_ID literals exist only in debug builds.
std::optional<std::string> CscIdentifier(const char* identifier) {
  if (!identifier || !identifier[0]) return std::nullopt;
  return std::string(identifier);
}
// Dynamic identifier (branch/path/index suffix).  The prefix is
// a CSC_ID literal: empty in release, so the whole identifier
// vanishes there instead of leaking the suffix alone.
std::string DynIdentifier(const char* csc_prefix,
                          const std::string& suffix) {
  if (!csc_prefix || !csc_prefix[0]) return "";
  return std::string(csc_prefix) + suffix;
}
using Bump = std::function<void()>;

TextStyle Style(float size, Color color, bool bold = false) {
  TextStyle style;
  style.font = Font::System(size);
  style.foreground = color;
  if (bold) style.font = Font::System(size).WithWeight(FontWeight::Bold);
  return style;
}

TextStyle MonoStyle(float size, Color color) {
  TextStyle style;
  style.font = Font::Monospace(size);
  style.foreground = color;
  return style;
}

float LabelWidth(const std::string& label, float ascii = 8.0F,
                 float wide = 15.0F) {
  float width = 0.0F;
  for (std::size_t i = 0; i < label.size();) {
    const unsigned char c = static_cast<unsigned char>(label[i]);
    const std::size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    width += len == 1 ? ascii : wide;
    i += len;
  }
  return width;
}

template <typename F>
View PillButton(const GitPageTheme& p, const std::string& label,
                bool primary, F on_click,
                const char* identifier = "") {
  return Row{Text(label).Style(
      Style(14.0F, primary ? p.on_primary : p.text, primary))}
      .With(Frame{.width = LabelWidth(label) + 36.0F, .height = 36.0F},
            Padding(EdgeInsets{6.0F, 16.0F, 6.0F, 16.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            MainAlign(MainAxisAlignment::Center),
            Background{primary ? p.primary : p.negative},
            CornerRadius(18.0F),
            Semantics{.label = label,
                      .identifier = CscIdentifier(identifier)})
      .OnClick(std::move(on_click))
      .Key(label);
}

template <typename F>
View SmallButton(const GitPageTheme& p, const std::string& label,
                 F on_click, const char* identifier = "") {
  return Row{Text(label).Style(Style(13.0F, p.primary))}
      .With(Frame{.width = LabelWidth(label, 7.0F, 13.0F) + 24.0F,
                  .height = 32.0F},
            Padding(EdgeInsets{4.0F, 12.0F, 4.0F, 12.0F}),
            CrossAlign(CrossAxisAlignment::Center),
            MainAlign(MainAxisAlignment::Center),
            Background{p.negative}, CornerRadius(16.0F),
            Semantics{.label = label,
                      .identifier = CscIdentifier(identifier)})
      .OnClick(std::move(on_click))
      .Key(label);
}

// Original TextArrowItemView row (widget_text_arrow_item: 60dp,
// title 16 bold + optional subtitle 14 secondary, right value +
// arrow).  Used for 初始化/Git账号信息/远程仓库地址/本地分支/
// 远程分支/Git-知识学习 exactly as the original page stacks them.
template <typename F>
View ArrowRow(const GitPageTheme& p, const std::string& title,
              const std::string& subtitle, const std::string& value,
              F on_click, const char* identifier = "") {
  std::vector<View> left;
  left.push_back(Text(title).Style(Style(16.0F, p.text, true)));
  if (!subtitle.empty()) {
    left.push_back(
        Text(subtitle).Style(Style(14.0F, p.text_secondary)));
  }
  return Row{Column(std::move(left))
                 .With(Spacing(2.0F), Grow(),
                       CrossAlign(CrossAxisAlignment::Stretch)),
             Text(value).Style(Style(14.0F, p.text_secondary)),
             Text("›").Style(Style(18.0F, p.muted))}
      .With(Frame{.height = 60.0F},
            Padding(EdgeInsets{0.0F, 15.0F, 0.0F, 15.0F}),
            Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center),
            Background{p.surface},
            Semantics{.label = title,
                      .identifier = CscIdentifier(identifier)})
      .OnClick(std::move(on_click))
      .Key(title);
}

std::string ErrorText(const git::GitError& error) {
  switch (error.code) {
    case git::ErrorCode::StaleSnapshot:
      return "状态已变化，请刷新后重试";
    case git::ErrorCode::LocalChangesWouldBeOverwritten:
      return "本地修改会被覆盖，已取消操作";
    case git::ErrorCode::NotFound:
      return "未找到仓库";
    case git::ErrorCode::AlreadyExists:
      return "已存在";
    case git::ErrorCode::PermissionDenied:
      return "没有权限访问仓库文件";
    case git::ErrorCode::Conflict:
      return "存在冲突，请先处理冲突文件";
    case git::ErrorCode::AuthenticationRequired:
      return "远程需要凭据：请保存访问令牌后重试";
    case git::ErrorCode::NonFastForward:
      return "与远程分叉（非快进），已取消操作";
    case git::ErrorCode::NoUpstream:
      return "当前分支没有对应的远程分支";
    case git::ErrorCode::TrustFailed:
      return "远程证书校验失败";
    case git::ErrorCode::Network:
      return error.message.empty() ? "无法连接远程仓库"
                                   : "无法连接远程仓库：" + error.message;
    default:
      return error.message.empty() ? "Git 操作失败" : error.message;
  }
}

std::string ReportText(const git::WriteReport& report) {
  if (report.issue) return ErrorText(*report.issue);
  return "Git 操作失败";
}

// ---- P4-G2 remote helpers ----
// Token vault: Lib-SecureStorage scope "git", keys per host.
// UserVerification::None tier (P4-3): no biometric prompt, the
// host Activity is not a FragmentActivity.  The token is read
// into memory only right before a transfer and handed to Lib-Git
// through its CredentialProvider; it is never displayed, probed
// or logged, and never embedded in the remote URL/.git/config.
std::string TokenKey(const std::string& host) {
  return "git-token:" + host;
}
std::string UsernameKey(const std::string& host) {
  return "git-username:" + host;
}
std::string OAuthMetaKey(const std::string& host) {
  return "git-oauth-meta:" + host;
}
std::string OAuthClientIdKey(const std::string& host) {
  return "git-oauth-client-id:" + host;
}

// OAuth 二期: one form POST through Core HttpClient, JSON back.
// Returns "" body + named error on transport failure.  Bodies
// carry device_code/refresh_token, so they are never probed.
struct FormPostResult {
  std::string body;
  std::string error;
};
Task<FormPostResult> PostOAuthForm(oauth::FormRequest request) {
  FormPostResult out;
  try {
    HttpClient http;
    auto response = co_await http.SendAsync(HttpRequest{
        .url = request.url,
        .method = HttpMethod::Post,
        .headers =
            {
                {"Accept", "application/json"},
                {"Content-Type",
                 "application/x-www-form-urlencoded"},
            },
        .body = HttpBody(request.body),
        .timeout = std::chrono::seconds(30),
        .max_response_bytes = 64 * 1024,
    });
    if (!response.Succeeded()) {
      out.error = "无法连接 GitHub：" + response.Error().message;
      co_return out;
    }
    auto body = co_await response.Value().ReadStringAsync();
    if (!body.Succeeded()) {
      out.error = "读取 GitHub 响应失败";
      co_return out;
    }
    out.body = body.Value();
  } catch (const std::exception& e) {
    out.error = std::string("无法连接 GitHub：") + e.what();
  }
  co_return out;
}

std::int64_t NowUnix() {
  return static_cast<std::int64_t>(std::time(nullptr));
}
std::int64_t NowMonoSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct CredentialCache {
  std::string username;
  std::string token;
  bool offered = false;
};

// GitService whose provider answers one UserPassword challenge
// with the preloaded token.  A rejected credential is never
// re-offered (that would loop); the transfer then surfaces a
// manual challenge, which RunTransfer declines plainly so the
// outcome reports AuthenticationRequired instead of hanging.
git::GitService MakeRemoteService(
    std::shared_ptr<CredentialCache> cache) {
  return git::GitService(
      [cache](const git::CredentialRequest& request)
          -> std::optional<git::Credential> {
        if (cache->token.empty() || cache->offered ||
            request.challenge.rejected ||
            !(request.challenge.allowed &
              static_cast<unsigned>(
                  git::CredentialKind::UserPassword))) {
          return std::nullopt;
        }
        cache->offered = true;
        git::Credential credential;
        credential.kind = git::CredentialKind::UserPassword;
        credential.username = cache->username;
        credential.secret = cache->token;
        return credential;
      });
}

// Preload username+token for the URL's host (https/http only).
Task<std::shared_ptr<CredentialCache>> PreloadCredential(
    StatePtr state, std::string url) {
  auto cache = std::make_shared<CredentialCache>();
  const std::string host = core::RemoteHost(url);
  if (host.empty() || !state->storage) co_return cache;
  auto vault = state->storage->WithScope("git");
  auto token = co_await vault.ReadAsync(TokenKey(host));
  if (token.Succeeded() && token.Value().has_value()) {
    cache->token = std::string(token.Value()->AsUtf8View());
  }
  auto username = co_await vault.ReadAsync(UsernameKey(host));
  if (username.Succeeded() && username.Value().has_value()) {
    cache->username = std::string(username.Value()->AsUtf8View());
  }
  // OAuth expiring tokens: refresh before the transfer when the
  // vaulted meta says the access token is past expiry.  Plain
  // device-flow tokens never expire (expires_in == 0) and manual
  // PATs have no meta, so both skip this entirely.
  auto meta_text = co_await vault.ReadAsync(OAuthMetaKey(host));
  oauth::TokenMeta meta;
  if (meta_text.Succeeded() && meta_text.Value().has_value() &&
      oauth::ParseTokenMeta(
          std::string(meta_text.Value()->AsUtf8View()), meta) &&
      meta.kind == "oauth-device" &&
      oauth::MetaExpired(meta, NowUnix()) &&
      !meta.refresh_token.empty()) {
    auto client = co_await vault.ReadAsync(OAuthClientIdKey(host));
    const std::string client_id = oauth::ResolveClientId(
        "",
        client.Succeeded() && client.Value().has_value()
            ? std::string(client.Value()->AsUtf8View())
            : "");
    if (!client_id.empty()) {
      auto posted = co_await PostOAuthForm(
          oauth::BuildRefreshRequest(client_id, meta.refresh_token));
      const oauth::PollResult refreshed =
          posted.error.empty()
              ? oauth::ParseTokenResponse(posted.body)
              : oauth::PollResult{};
      if (refreshed.outcome == oauth::PollOutcome::Authorized) {
        ss::WriteOptions options;
        options.verification = ss::UserVerification::None;
        co_await vault.WriteAsync(
            TokenKey(host),
            ss::SecretBytes::FromUtf8(
                refreshed.grant.access_token),
            options);
        oauth::TokenMeta next;
        next.kind = "oauth-device";
        next.scope = refreshed.grant.scope.empty()
                         ? meta.scope
                         : refreshed.grant.scope;
        next.obtained_at = NowUnix();
        next.expires_in = refreshed.grant.expires_in;
        next.refresh_token = refreshed.grant.refresh_token.empty()
                                 ? meta.refresh_token
                                 : refreshed.grant.refresh_token;
        co_await vault.WriteAsync(
            OAuthMetaKey(host),
            ss::SecretBytes::FromUtf8(
                oauth::SerializeTokenMeta(next)),
            options);
        cache->token = refreshed.grant.access_token;
        cache->username = oauth::kGitUsername;
        state->Probe("git_oauth refreshed=1 host=" + host);
      } else {
        // Expired and unrefreshable: do not offer the dead token;
        // the transfer surfaces AuthenticationRequired and the
        // page message names the fix.
        cache->token.clear();
        state->SetMessage(
            refreshed.error.empty()
                ? "GitHub 授权已过期且刷新失败，请重新授权"
                : refreshed.error,
            true);
        state->Probe("git_oauth refreshed=0 host=" + host);
      }
    }
  }
  co_return cache;
}

// Drive one transfer to completion: progress into the busy
// label, manual auth challenges declined (the provider already
// offered the saved token, or there is none to offer).
template <typename Outcome>
Task<Outcome> RunTransfer(StatePtr state, TaskScope tasks, Bump bump,
                          git::Transfer<Outcome> transfer,
                          std::string label) {
  auto subscription = transfer.Observe(
      tasks, [state, bump, label, transfer](
                 git::TransferSnapshot snapshot) {
        state->busy_label = label + " " +
                            core::TransferProgressText(
                                static_cast<int>(snapshot.phase),
                                snapshot.completed, snapshot.total,
                                snapshot.bytes);
        if (snapshot.authentication) {
          state->Probe(
              "git_auth challenge rejected=" +
              std::string(snapshot.authentication->rejected ? "1"
                                                             : "0"));
          (void)transfer.AnswerAuth(snapshot.authentication->id,
                                    std::nullopt);
        }
        bump();
      });
  Outcome outcome = co_await transfer.WaitAsync();
  co_return outcome;
}

std::string RemoteErrorText(const git::WriteReport& report) {
  if (!report.issue) return "远程操作失败";
  switch (report.issue->code) {
    case git::ErrorCode::AuthenticationRequired:
      return "远程需要凭据：请在「远程仓库地址」里重新 GitHub 授权或保存访问令牌后重试（授权可能已失效/被撤销）";
    case git::ErrorCode::NonFastForward:
      return "远程有新提交且与本地分叉，已取消（请先拉取；合并在高级阶段）";
    case git::ErrorCode::NoUpstream:
      return "当前分支没有对应的远程分支，请先推送或获取远程更新";
    case git::ErrorCode::TrustFailed:
      return "远程证书校验失败，已取消连接";
    case git::ErrorCode::Network:
      return "无法连接远程仓库，请检查地址与网络：" +
             report.issue->message;
    case git::ErrorCode::Conflict:
      return "拉取产生冲突，已停在冲突状态，请处理冲突文件";
    default:
      return ErrorText(*report.issue);
  }
}

// Full refresh: discover (bounded to the project dir, so a parent
// repository never leaks in) -> open -> inspect/status/branches/
// identity/remotes/history.  Runs as one coroutine; generation
// guards against a project switch mid-flight.
Task<void> RefreshTask(StatePtr state, Bump bump,
                       std::uint64_t seq) {
  const std::uint64_t generation = state->generation;
  const std::string project = state->project_path;
  auto alive = [state, generation, project, seq] {
    return state->generation == generation &&
           state->project_path == project && state->op_seq == seq;
  };
  if (project.empty()) {
    state->loaded = true;
    bump();
    co_return;
  }
  git::GitService service;
  auto discovered = co_await service.DiscoverAsync(
      File(project), File(project));
  if (!alive()) co_return;
  if (!discovered.Succeeded()) {
    state->is_repo = false;
    state->repo.reset();
    state->operation.reset();
    state->stashes.clear();
    state->files.clear();
    state->branches.clear();
  state->history.clear();
    state->loaded = true;
    state->Probe("git_refresh repo=0 seq=" + std::to_string(seq) +
                 " project=" + project);
    bump();
    co_return;
  }
  auto opened = co_await service.OpenAsync(
      std::move(discovered).Value());
  if (!alive()) co_return;
  if (!opened.Succeeded()) {
    state->is_repo = false;
    state->loaded = true;
    state->SetMessage(ErrorText(opened.Error()), true);
    bump();
    co_return;
  }
  git::Repository repo = std::move(opened).Value();
  state->repo = repo;
  state->is_repo = true;

  auto snapshot = co_await repo.InspectAsync();
  if (!alive()) co_return;
  if (snapshot.Succeeded()) {
    const git::RepositorySnapshot& snap = snapshot.Value();
    state->work_dir =
        snap.work_directory ? snap.work_directory->Path() : project;
    state->head_state = snap.head;
    state->head_detached = snap.head.kind == git::HeadKind::Detached;
    state->head_unborn = snap.head.kind == git::HeadKind::Unborn;
    state->head_branch = state->head_detached
                             ? ""
                             : core::HeadBranchName(snap.head.reference);
    state->head_oid = snap.head.target ? snap.head.target->hex : "";
    state->upstream =
        snap.upstream ? core::BranchDisplayName(*snap.upstream) : "";
  }

  auto status = co_await repo.StatusAsync();
  if (!alive()) co_return;
  if (status.Succeeded()) {
    const git::StatusSnapshot& snap = status.Value();
    state->head_state = snap.head;
    state->commit_token = snap.commit;
    state->files.clear();
    for (const git::FileStatus& f : snap.files) {
      state->files.push_back(core::StatusEntry{
          f.path, f.staged, f.unstaged, f.untracked, f.ignored,
          f.conflicted, f.deleted});
    }
  }

  auto branches = co_await repo.ListBranchesAsync();
  if (!alive()) co_return;
  if (branches.Succeeded()) {
    state->branches = std::move(branches).Value();
  }

  auto identity = co_await repo.ReadIdentityAsync();
  if (!alive()) co_return;
  if (identity.Succeeded() && identity.Value().has_value()) {
    state->identity_name = identity.Value()->name;
    state->identity_email = identity.Value()->email;
  } else {
    state->identity_name.clear();
    state->identity_email.clear();
  }

  auto remotes = co_await repo.ListRemotesAsync();
  if (!alive()) co_return;
  state->remote_url.clear();
  if (remotes.Succeeded()) {
    for (const git::RemoteInfo& remote : remotes.Value()) {
      if (remote.name == "origin") {
        state->remote_url = remote.fetch_url;
        break;
      }
    }
    if (state->remote_url.empty() && !remotes.Value().empty()) {
      state->remote_url = remotes.Value().front().fetch_url;
    }
  }

    // P4-G2: ahead/behind vs the upstream tracking branch, and
  // token-vault status for the remote host (existence only).
  state->ahead_behind_known = false;
  state->ahead = state->behind = 0;
  if (!state->upstream.empty() && !state->head_oid.empty()) {
    for (const git::BranchInfo& branch : state->branches) {
      if (branch.remote && branch.name == state->upstream) {
        auto reach = co_await repo.CompareReachabilityAsync(
            git::ObjectId{state->head_oid}, branch.target);
        if (!alive()) co_return;
        if (reach.Succeeded()) {
          state->ahead = reach.Value().ahead;
          state->behind = reach.Value().behind;
          state->ahead_behind_known = true;
        }
        break;
      }
    }
  }
  state->token_saved = false;
  state->token_username.clear();
  state->token_is_oauth = false;
  state->github_token_saved = false;
  state->github_token_is_oauth = false;
  {
    // Client id and the GitHub token slot are read regardless
    // of the current remote, so the OAuth block is usable and
    // truthful before a remote is set; the remote-host token
    // status below still follows the remote.
    if (state->storage) {
      auto vault = state->storage->WithScope("git");
      auto client =
          co_await vault.ReadAsync(OAuthClientIdKey("github.com"));
      if (!alive()) co_return;
      state->oauth_client_id =
          client.Succeeded() && client.Value().has_value()
              ? std::string(client.Value()->AsUtf8View())
              : "";
      auto github_token =
          co_await vault.ContainsAsync(TokenKey("github.com"));
      if (!alive()) co_return;
      if (github_token.Succeeded())
        state->github_token_saved = github_token.Value();
      auto github_meta =
          co_await vault.ContainsAsync(OAuthMetaKey("github.com"));
      if (!alive()) co_return;
      if (github_meta.Succeeded())
        state->github_token_is_oauth = github_meta.Value();
    }
    const std::string host = core::RemoteHost(state->remote_url);
    if (!host.empty() && state->storage) {
      auto vault = state->storage->WithScope("git");
      auto contains = co_await vault.ContainsAsync(TokenKey(host));
      if (!alive()) co_return;
      if (contains.Succeeded()) state->token_saved = contains.Value();
      auto username = co_await vault.ReadAsync(UsernameKey(host));
      if (!alive()) co_return;
      if (username.Succeeded() && username.Value().has_value()) {
        state->token_username =
            std::string(username.Value()->AsUtf8View());
      }
      auto meta = co_await vault.ContainsAsync(OAuthMetaKey(host));
      if (!alive()) co_return;
      if (meta.Succeeded()) state->token_is_oauth = meta.Value();
    }
  }

  // P4-G3: persisted operation (merge/rebase conflicts) and the
  // stash stack, so the 高级 section and conflict banner are
  // truthful after every write's trailing refresh.
  state->operation.reset();
  {
    auto operation = co_await repo.ReadOperationAsync();
    if (!alive()) co_return;
    if (operation.Succeeded() && operation.Value().has_value()) {
      state->operation = operation.Value();
    }
  }
  state->stashes.clear();
  {
    auto stashes = co_await repo.ListStashesAsync();
    if (!alive()) co_return;
    if (stashes.Succeeded()) {
      state->stashes = std::move(stashes).Value();
    }
  }

  state->history.clear();
  state->history_cursor.reset();
  state->history_exhausted = true;
  if (!state->head_oid.empty()) {
    auto cursor = co_await repo.OpenHistoryAsync();
    if (!alive()) co_return;
    if (cursor.Succeeded()) {
      state->history_cursor = std::make_shared<git::HistoryCursor>(
          std::move(cursor).Value());
      auto page = co_await state->history_cursor->NextAsync(30);
      if (!alive()) co_return;
      if (page.Succeeded()) {
        state->history = page.Value().commits;
        state->history_exhausted = page.Value().exhausted;
      }
    }
  }

  state->loaded = true;
  const core::StatusCounts counts = core::CountStatus(state->files);
  state->Probe("git_refresh repo=1 seq=" + std::to_string(seq) +
               " branch=" + state->head_branch +
               " identity=" + state->identity_name +
               " staged=" + std::to_string(counts.staged) +
               " unstaged=" + std::to_string(counts.unstaged) +
               " untracked=" + std::to_string(counts.untracked) +
               " history=" + std::to_string(state->history.size()) +
               " branches=" + std::to_string(state->branches.size()) +
               " remote=" +
               (state->remote_url.empty() ? std::string("0")
                                          : std::string("1")) +
               " token_saved=" + (state->token_saved ? "1" : "0") +
               " op=" +
               (state->operation
                    ? core::OperationKindLabel(
                          static_cast<int>(state->operation->kind)) +
                          ":" +
                          std::to_string(
                              state->operation->conflicts.size())
                    : std::string("none")) +
               " stash=" + std::to_string(state->stashes.size()));
  bump();
}

// Serialized op drain: one op at a time, a write includes its
// trailing refresh (busy covers both, so no concurrent refresh
// can overwrite fresh state with a stale repo=0/identity read),
// queued writes run FIFO, refresh requests coalesce.  See
// git_core::OpQueue for the policy and its host tests.
Task<void> DrainOps(StatePtr state, Bump bump,
                    std::optional<GitPageState::PendingWrite> first) {
  std::optional<GitPageState::PendingWrite> current =
      std::move(first);
  while (true) {
    if (current) {
      state->busy_label = current->label;
      state->Probe("git_op run " + current->label);
      bump();
      co_await current->work(state);
      current.reset();
    } else {
      state->busy_label = "正在读取仓库…";
      bump();
    }
    state->ops.SatisfyRefresh();
    const std::uint64_t seq = ++state->op_seq;
    co_await RefreshTask(state, bump, seq);
    std::string label;
    const core::OpQueue::Next next = state->ops.Advance(&label);
    if (next == core::OpQueue::Next::Done) break;
    if (next == core::OpQueue::Next::Write) {
      if (!state->pending_writes.empty()) {
        current = std::move(state->pending_writes.front());
        state->pending_writes.pop_front();
      }
    }
  }
  state->busy = false;
  state->busy_label.clear();
  bump();
}

void LaunchRefresh(StatePtr state, TaskScope tasks, Bump bump) {
  if (!state->ops.RequestRefresh()) {
    state->Probe("git_op refresh_coalesced");
    return;
  }
  state->busy = true;
  tasks.Launch([state, bump]() -> Task<void> {
    co_await DrainOps(state, bump, std::nullopt);
  });
  bump();
}

// Run one write, then refresh so status/token/HEAD are re-read.
// While another op runs the write queues FIFO (never dropped:
// device identity save tapped during the post-init refresh used
// to vanish silently).
template <typename Work>
void LaunchWrite(StatePtr state, TaskScope tasks, Bump bump,
                 std::string label, Work work) {
  GitPageState::PendingWrite pending{
      label,
      [work = std::move(work)](StatePtr s) mutable -> Task<void> {
        co_await work(s);
      }};
  if (!state->ops.RequestWrite(label)) {
    state->Probe("git_op queued " + label);
    state->pending_writes.push_back(std::move(pending));
    bump();
    return;
  }
  state->busy = true;
  tasks.Launch([state, bump,
                pending = std::move(pending)]() mutable
                   -> Task<void> {
    co_await DrainOps(state, bump, std::move(pending));
  });
  bump();
}

void ClearDiff(StatePtr state) {
  state->diff_title.clear();
  state->diff_lines.clear();
  state->diff_hunks.clear();
  state->diff_staging = {};
}

void FillDiff(StatePtr state, const git::FileDiff& diff,
              bool staged_side) {
  state->diff_lines.clear();
  state->diff_hunks.clear();
  state->diff_truncated = diff.truncated;
  // Hunk staging token: only an eligible complete worktree/
  // staged diff carries one; commit diffs stay read-only.
  state->diff_staging = diff.staging;
  state->diff_staged_side = staged_side;
  for (const git::DiffHunk& hunk : diff.hunks) {
    DiffHunkView view;
    view.id = hunk.id;
    view.header = hunk.header;
    if (!hunk.header.empty()) {
      state->diff_lines.push_back(DiffLineView{3, hunk.header});
    }
    for (const git::DiffLine& line : hunk.lines) {
      const int kind = line.kind == git::LineKind::Added     ? 1
                       : line.kind == git::LineKind::Deleted ? 2
                       : line.kind == git::LineKind::Marker  ? 3
                                                             : 0;
      std::string text = line.text;
      while (!text.empty() &&
             (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
      }
      view.lines.push_back(DiffLineView{kind, text});
      state->diff_lines.push_back(
          DiffLineView{kind, std::move(text)});
    }
    state->diff_hunks.push_back(std::move(view));
  }
  if (state->diff_lines.empty()) {
    state->diff_lines.push_back(DiffLineView{3, "（无文本差异）"});
  }
}

// Shared merge/rebase/continue/skip outcome handling: a
// conflicting integration leaves a persisted operation (not a
// silent half-state); the trailing refresh re-reads it into
// the conflict UI.  Probe carries ok/conflict for judging.
void ApplyIntegration(StatePtr state, const std::string& probe_name,
                      const std::string& action_label,
                      const git::IntegrationOutcome& outcome) {
  const bool has_operation = outcome.operation.has_value();
  const std::size_t conflicts =
      has_operation ? outcome.operation->conflicts.size() : 0;
  const bool ok = outcome.report.Succeeded() && !has_operation;
  const auto text = core::IntegrationOutcomeText(
      action_label, outcome.report.Succeeded(), has_operation,
      conflicts,
      outcome.commit ? core::ShortOid(outcome.commit->hex) : "",
      outcome.report.issue ? ErrorText(*outcome.report.issue) : "");
  state->SetMessage(text.text, text.error);
  state->Probe(probe_name + " ok=" + (ok ? "1" : "0") +
               " conflict=" + std::to_string(conflicts) +
               (outcome.commit
                    ? " oid=" + core::ShortOid(outcome.commit->hex)
                    : ""));
  if (has_operation) state->section = 3;
}

// libgit2 ownership validation (safe.directory) cannot pass on
// Android shared storage: /sdcard is a FUSE view whose reported
// owner never matches the app uid, so InitAsync/OpenAsync fail
// with GIT_EOWNER (device 2026-12-21: 初始化 -> PermissionDenied
// on /sdcard/AsterIDE/Projects/<name>).  Projects live in the
// user's own AsterIDE tree, so disable the check process-wide.
// Lib-Git exposes no option for this; call the libgit2 global
// directly (GIT_OPT_SET_OWNER_VALIDATION = 36 in libgit2 1.9.7
// git2/common.h, pinned by CMakeLists).
extern "C" int git_libgit2_opts(int option, ...);
void DisableOwnerValidationOnce() {
  static const bool once = [] {
    git_libgit2_opts(36 /*GIT_OPT_SET_OWNER_VALIDATION*/, 0);
    return true;
  }();
  (void)once;
}


}  // namespace

std::shared_ptr<GitPageState> MakeGitPageState() {
  DisableOwnerValidationOnce();
  return std::make_shared<GitPageState>();
}

void RefreshGitPage(std::shared_ptr<GitPageState> state,
                    huxerui::TaskScope tasks,
                    std::function<void()> bump) {
  LaunchRefresh(std::move(state), tasks, std::move(bump));
}

[[huxerui::composable]]
huxerui::View BuildGitPage(const GitPageTheme& p,
                           std::shared_ptr<GitPageState> state,
                           std::function<void()> bump) {
  auto tasks = UseTaskScope();
  auto commit_value = UseState(TextEditingValue{});
  auto branch_value = UseState(TextEditingValue{});
  auto identity_name_value = UseState(TextEditingValue{});
  auto identity_email_value = UseState(TextEditingValue{});
  auto remote_url_value = UseState(TextEditingValue{});
  auto username_value = UseState(TextEditingValue{});
  auto token_value = UseState(TextEditingValue{});
  auto clone_url_value = UseState(TextEditingValue{});
  auto oauth_client_value = UseState(TextEditingValue{});
  auto stash_value = UseState(TextEditingValue{});
  auto blame_value = UseState(TextEditingValue{});
  auto op_message_value = UseState(TextEditingValue{});
  state->storage = UseService<ss::SecureStorage>();

  const core::StatusCounts counts = core::CountStatus(state->files);
  const core::StatusGroups groups = core::GroupStatus(state->files);
  std::vector<View> rows;

  auto notice = [state, bump](std::string text, bool error) {
    state->SetMessage(std::move(text), error);
    state->Probe("git_notice " + state->message);
    bump();
  };

  // ---- original rows (fragment_domain_right_git order) ----
  rows.push_back(ArrowRow(
      p, "初始化",
      state->is_repo ? "" : "不初始化功能无法正常使用",
      state->is_repo ? "已初始化" : "未初始化",
      [state, tasks, bump, notice] {
        if (state->project_path.empty()) {
          notice("请先打开工程", true);
          return;
        }
        if (state->is_repo) {
          LaunchRefresh(state, tasks, bump);
          return;
        }
        LaunchWrite(state, tasks, bump, "正在初始化仓库…",
                    [](StatePtr s) -> Task<void> {
                      git::GitService service;
                      auto repo = co_await service.InitAsync(
                          File(s->project_path));
                      if (!repo.Succeeded()) {
                        s->Probe("git_init fail code=" +
                                 std::to_string(
                                     static_cast<int>(
                                         repo.Error().code)) +
                                 " libgit2=" +
                                 std::to_string(
                                     repo.Error().libgit2_code) +
                                 " " + repo.Error().message);
                        s->SetMessage(ErrorText(repo.Error()), true);
                        co_return;
                      }
                      // Original template .gitignore, only when
                      // the project has none (never overwrite).
                      const std::filesystem::path ignore =
                          std::filesystem::path(s->project_path) /
                          ".gitignore";
                      std::error_code ec;
                      if (!std::filesystem::exists(ignore, ec)) {
                        std::ofstream out(ignore);
                        out << core::DefaultGitignore();
                      }
                      s->SetMessage("仓库已初始化", false);
                      s->Probe("git_init ok");
                    });
      },
      CSC_ID("csc-git-init-row")));
  const std::string account_value =
      state->identity_name.empty()
          ? "未设置"
          : state->identity_name + " <" + state->identity_email + ">";
  rows.push_back(ArrowRow(p, "Git账号信息", "", account_value,
                          [state, bump, identity_name_value,
                           identity_email_value] {
                            identity_name_value =
                                TextEditingValue::FromText(
                                    state->identity_name);
                            identity_email_value =
                                TextEditingValue::FromText(
                                    state->identity_email);
                            state->show_identity =
                                !state->show_identity;
                            bump();
                          },
                          CSC_ID("csc-git-identity-row")));
  if (state->show_identity) {
    auto field = [&p](State<TextEditingValue> value,
                      const std::string& placeholder,
                      const char* identifier) {
      return TextField(value)
          .Placeholder(placeholder)
          .Variant(TextFieldVariant::Outlined)
          .OnChanged([value](const TextEditingValue& next) {
            value = next;
          })
          .With(Frame{.height = 40.0F},
                Semantics{.label = placeholder,
                          .identifier =
                              CscIdentifier(identifier)});
    };
    rows.push_back(
        Column{Text("提交者信息（写入本仓库配置）")
                   .Style(Style(14.0F, p.text, true)),
               field(identity_name_value, "提交者名称",
                     CSC_ID("csc-git-identity-name")),
               field(identity_email_value, "提交者邮箱",
                     CSC_ID("csc-git-identity-email")),
               Row{PillButton(p, "保存账号信息", true,
                              [state, tasks, bump, notice,
                               identity_name_value,
                               identity_email_value] {
                                if (!state->repo) {
                                  notice("请先初始化仓库", true);
                                  return;
                                }
                                const std::string name = core::Trim(
                                    identity_name_value->text);
                                const std::string email = core::Trim(
                                    identity_email_value->text);
                                const std::string error =
                                    core::ValidateIdentity(name, email);
                                if (!error.empty()) {
                                  notice(error, true);
                                  return;
                                }
                                LaunchWrite(
                                    state, tasks, bump, "正在保存…",
                                    [name, email](StatePtr s)
                                        -> Task<void> {
                                      git::Signature sig;
                                      sig.name = name;
                                      sig.email = email;
                                      auto out =
                                          co_await s->repo
                                              ->SetIdentityAsync(sig);
                                      s->SetMessage(
                                          out.report.Succeeded()
                                              ? "账号信息已保存"
                                              : ReportText(out.report),
                                          !out.report.Succeeded());
                                      s->Probe(
                                          std::string(
                                              "git_identity ok=") +
                                          (out.report.Succeeded()
                                               ? "1"
                                               : "0") +
                                          " name=" + name);
                                      if (out.report.Succeeded()) {
                                        s->show_identity = false;
                                      }
                                    });
                              },
                              CSC_ID("csc-git-identity-save"))}
                   .With(Spacing(10.0F))}
            .With(Spacing(8.0F), Padding(15.0F),
                  CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface})
            .Key("git-identity"));
  }
  // ---- P4-G2 remote rows ----
  rows.push_back(ArrowRow(
      p, "远程仓库地址", "",
      state->remote_url.empty()
          ? "未设置"
          : core::SanitizeRemoteUrl(state->remote_url),
      [state, bump, remote_url_value, username_value] {
        remote_url_value = TextEditingValue::FromText(
            core::SanitizeRemoteUrl(state->remote_url));
        username_value =
            TextEditingValue::FromText(state->token_username);
        state->show_remote = !state->show_remote;
        bump();
      },
      CSC_ID("csc-git-remote-row")));
  if (state->show_remote) {
    auto field = [&p](State<TextEditingValue> value,
                      const std::string& placeholder,
                      const char* identifier, bool secure = false) {
      auto f = TextField(value)
                   .Placeholder(placeholder)
                   .Variant(TextFieldVariant::Outlined)
                   .OnChanged([value](const TextEditingValue& next) {
                     value = next;
                   })
                   .With(Frame{.height = 40.0F},
                         Semantics{.label = placeholder,
                                   .identifier =
                                       CscIdentifier(identifier)});
      return secure ? std::move(f).Secure() : std::move(f);
    };
    const std::string host = core::RemoteHost(state->remote_url);
    std::vector<View> remote_rows;
    remote_rows.push_back(Text("远程仓库（origin）")
                              .Style(Style(14.0F, p.text, true)));
    remote_rows.push_back(field(
        remote_url_value,
        "远程地址，如 https://github.com/用户/仓库.git",
        CSC_ID("csc-git-remote-url")));
    remote_rows.push_back(
        Row{PillButton(
                p, "保存远程地址", true,
                [state, tasks, bump, notice, remote_url_value] {
                  if (!state->repo) {
                    notice("请先初始化仓库（或用下方克隆）", true);
                    return;
                  }
                  const std::string url =
                      core::Trim(remote_url_value->text);
                  const std::string error =
                      core::ValidateRemoteUrl(url);
                  if (!error.empty()) {
                    notice(error, true);
                    return;
                  }
                  const bool exists = !state->remote_url.empty();
                  LaunchWrite(
                      state, tasks, bump, "正在保存远程…",
                      [url, exists](StatePtr s) -> Task<void> {
                        auto out = exists
                                       ? co_await s->repo
                                             ->SetRemoteUrlAsync(
                                                 "origin", url)
                                       : co_await s->repo
                                             ->AddRemoteAsync(
                                                 "origin", url);
                        s->SetMessage(
                            out.report.Succeeded()
                                ? "远程地址已保存"
                                : ReportText(out.report),
                            !out.report.Succeeded());
                        s->Probe(std::string("git_remote ok=") +
                                 (out.report.Succeeded() ? "1" : "0"));
                      });
                },
                CSC_ID("csc-git-remote-save")),
            PillButton(p, "删除远程", false,
                       [state, tasks, bump, notice] {
                         if (!state->repo ||
                             state->remote_url.empty()) {
                           notice("尚未设置远程", true);
                           return;
                         }
                         LaunchWrite(
                             state, tasks, bump, "正在删除远程…",
                             [](StatePtr s) -> Task<void> {
                               auto out = co_await s->repo
                                              ->DeleteRemoteAsync(
                                                  "origin");
                               s->SetMessage(
                                   out.report.Succeeded()
                                       ? "远程已删除"
                                       : ReportText(out.report),
                                   !out.report.Succeeded());
                               s->Probe(
                                   std::string("git_remote_delete ok=") +
                                   (out.report.Succeeded() ? "1"
                                                           : "0"));
                             });
                       })}
            .With(Spacing(10.0F)));
    remote_rows.push_back(
        Text(state->token_saved
                 ? "访问令牌：已保存" +
                       (host.empty() ? std::string()
                                     : "（" + host + "）") +
                       "，安全存储、不回显"
                 : state->github_token_saved
                       ? "访问令牌：已保存（github.com），安全存储、"
                         "不回显；设置 GitHub 远程仓库后用于推送/拉取"
                       : "访问令牌：未保存（HTTPS 推送/拉取需要）")
            .Style(Style(12.0F, p.text_secondary)));
    remote_rows.push_back(field(username_value, "账号名（令牌所属账号）",
                                CSC_ID("csc-git-token-username")));
    remote_rows.push_back(field(token_value, "访问令牌（保存后不回显）",
                                CSC_ID("csc-git-token"), true));
    remote_rows.push_back(
        Row{PillButton(
                p, "保存令牌", true,
                [state, tasks, bump, notice, remote_url_value,
                 username_value, token_value] {
                  const std::string url =
                      core::Trim(remote_url_value->text).empty()
                          ? state->remote_url
                          : core::Trim(remote_url_value->text);
                  const std::string host = core::RemoteHost(url);
                  if (host.empty()) {
                    notice("先填 HTTPS 远程地址，令牌按主机保存",
                           true);
                    return;
                  }
                  const std::string token =
                      core::Trim(token_value->text);
                  const std::string error =
                      core::ValidateToken(token);
                  if (!error.empty()) {
                    notice(error, true);
                    return;
                  }
                  if (!state->storage) {
                    notice("安全存储不可用", true);
                    return;
                  }
                  const std::string username =
                      core::Trim(username_value->text);
                  LaunchWrite(
                      state, tasks, bump, "正在保存令牌…",
                      [host, username, token,
                       token_value](StatePtr s) -> Task<void> {
                        auto vault = s->storage->WithScope("git");
                        ss::WriteOptions options;
                        options.verification =
                            ss::UserVerification::None;
                        auto out = co_await vault.WriteAsync(
                            TokenKey(host),
                            ss::SecretBytes::FromUtf8(token), options);
                        if (out.Succeeded() && !username.empty()) {
                          co_await vault.WriteAsync(
                              UsernameKey(host),
                              ss::SecretBytes::FromUtf8(username),
                              options);
                        }
                        if (out.Succeeded()) {
                          // Manual PAT replaces any OAuth grant.
                          co_await vault.DeleteAsync(
                              OAuthMetaKey(host));
                        }
                        s->SetMessage(
                            out.Succeeded()
                                ? "令牌已保存到安全存储"
                                : "令牌保存失败：" +
                                      out.Error().message,
                            !out.Succeeded());
                        s->Probe(std::string("git_token saved=") +
                                 (out.Succeeded() ? "1" : "0") +
                                 " host=" + host);
                        if (out.Succeeded()) {
                          token_value = TextEditingValue{};
                        }
                      });
                },
                CSC_ID("csc-git-token-save")),
            PillButton(p, "清除令牌", false,
                       [state, tasks, bump, notice] {
                         // No remote yet: clearing still reaches
                         // the GitHub slot (OAuth logout).
                         std::string host =
                             core::RemoteHost(state->remote_url);
                         if (host.empty() &&
                             state->github_token_saved)
                           host = "github.com";
                         if (host.empty() || !state->storage) {
                           notice("没有可清除的令牌", true);
                           return;
                         }
                         LaunchWrite(
                             state, tasks, bump, "正在清除令牌…",
                             [host](StatePtr s) -> Task<void> {
                               auto vault =
                                   s->storage->WithScope("git");
                               auto out = co_await vault.DeleteAsync(
                                   TokenKey(host));
                               co_await vault.DeleteAsync(
                                   UsernameKey(host));
                               co_await vault.DeleteAsync(
                                   OAuthMetaKey(host));
                               s->SetMessage(
                                   out.Succeeded() ? "令牌已清除"
                                                   : "令牌清除失败",
                                   !out.Succeeded());
                               s->Probe(
                                   std::string("git_token cleared=") +
                                   (out.Succeeded() ? "1" : "0"));
                             });
                       }, CSC_ID("csc-git-token-clear"))}
            .With(Spacing(10.0F)));

    // ---- OAuth 二期: GitHub Device Flow ----
    remote_rows.push_back(Text("GitHub 授权（OAuth 设备码）")
                              .Style(Style(14.0F, p.text, true)));
    remote_rows.push_back(
        Text(state->github_token_is_oauth
                 ? "当前令牌来自 GitHub 授权（安全存储、不回显）；"
                   "清除令牌即登出本机，彻底撤销请到 GitHub 设置"
                   "的 Authorized OAuth Apps 里撤销"
                 : "免手填令牌：已内置官方 TieHuxer 应用，点开始"
                   "授权后在浏览器输入设备码即可；也可填自己的 "
                   "OAuth App Client ID（公开标识，不是密钥，"
                   "需开启 Device Flow）覆盖")
            .Style(Style(12.0F, p.text_secondary)));
    remote_rows.push_back(field(
        oauth_client_value,
        state->oauth_client_id.empty()
            ? "Client ID（留空用官方 TieHuxer 应用）"
            : "Client ID 已保存（重新填写可更换）",
        CSC_ID("csc-git-oauth-client-id")));
    if (state->oauth_polling && !state->oauth_user_code.empty()) {
      remote_rows.push_back(
          Text("在浏览器打开 " + state->oauth_verification_uri +
               " 输入设备码：")
              .Style(Style(13.0F, p.text)));
      remote_rows.push_back(Text(state->oauth_user_code)
                                .Style(MonoStyle(24.0F, p.primary)));
    }
    if (!state->oauth_status.empty()) {
      remote_rows.push_back(
          Text(state->oauth_status)
              .Style(Style(12.0F, state->oauth_status_error
                                      ? p.fail
                                      : p.text_secondary))
              .With(Semantics{.label = "GitHub授权状态：" +
                                       state->oauth_status}));
    }
    remote_rows.push_back(
        Row{PillButton(
                p, state->oauth_polling ? "取消授权" : "开始授权", true,
                [state, tasks, bump, notice, oauth_client_value] {
                  if (state->oauth_polling) {
                    ++state->oauth_seq;
                    state->oauth_polling = false;
                    state->oauth_user_code.clear();
                    state->oauth_status = "已取消 GitHub 授权";
                    state->oauth_status_error = false;
                    notice("已取消 GitHub 授权", false);
                    return;
                  }
                  if (!state->storage) {
                    notice("安全存储不可用", true);
                    return;
                  }
                  const std::string client_id =
                      oauth::ResolveClientId(
                          oauth_client_value->text,
                          state->oauth_client_id);
                  const std::string error =
                      oauth::ValidateClientId(client_id);
                  if (!error.empty()) {
                    notice("Client ID 格式不对（公开标识，"
                           "不能包含空格）",
                           true);
                    return;
                  }
                  const std::string scope =
                      state->oauth_public_only
                          ? oauth::kScopePublicRepo
                          : oauth::kScopeRepo;
                  const std::uint64_t seq = ++state->oauth_seq;
                  state->oauth_polling = true;
                  state->oauth_user_code.clear();
                  state->oauth_status =
                      "正在向 GitHub 请求设备码…";
                  state->oauth_status_error = false;
                  state->Probe("git_oauth oauth_start scope=" + scope);
                  bump();
                  tasks.Launch([state, tasks, bump, client_id,
                                scope, seq]() -> Task<void> {
                    auto finish = [state, bump, seq](
                                      std::string text, bool error) {
                      if (state->oauth_seq != seq) return;
                      state->oauth_polling = false;
                      state->oauth_user_code.clear();
                      // The result stays inside the OAuth
                      // block, where the user is looking; the
                      // page message row is off screen here.
                      state->oauth_status = text;
                      state->oauth_status_error = error;
                      state->SetMessage(std::move(text), error);
                      state->Probe(
                          std::string("git_oauth oauth_finish ok=") +
                          (error ? "0" : "1"));
                      bump();
                    };
                    // Persist a user override client_id for
                    // refresh; the compiled-in default needs no
                    // vault copy (ResolveClientId falls back).
                    if (client_id != oauth::kDefaultClientId) {
                      auto vault =
                          state->storage->WithScope("git");
                      ss::WriteOptions options;
                      options.verification =
                          ss::UserVerification::None;
                      co_await vault.WriteAsync(
                          OAuthClientIdKey("github.com"),
                          ss::SecretBytes::FromUtf8(client_id),
                          options);
                      state->oauth_client_id = client_id;
                    }
                    auto posted = co_await PostOAuthForm(
                        oauth::BuildDeviceCodeRequest(client_id,
                                                      scope));
                    if (state->oauth_seq != seq) co_return;
                    if (!posted.error.empty()) {
                      finish(posted.error, true);
                      co_return;
                    }
                    const auto device =
                        oauth::ParseDeviceCodeResponse(posted.body);
                    if (!device.ok) {
                      finish(device.error, true);
                      co_return;
                    }
                    state->oauth_user_code = device.value.user_code;
                    state->oauth_verification_uri =
                        device.value.verification_uri;
                    state->oauth_status =
                        "等待授权中…（授权后自动保存令牌）";
                    state->oauth_status_error = false;
                    state->Probe("git_oauth device_code shown");
                    bump();
                    oauth::PollSession session =
                        oauth::StartPollSession(device.value,
                                                NowMonoSeconds());
                    int transport_failures = 0;
                    while (true) {
                      const std::int64_t wait =
                          session.WaitSeconds(NowMonoSeconds());
                      if (wait < 0) {
                        finish("授权码已过期，请重新开始授权", true);
                        co_return;
                      }
                      if (wait > 0) {
                        co_await Delay(
                            std::chrono::seconds(wait));
                        if (state->oauth_seq != seq) co_return;
                        continue;
                      }
                      auto poll = co_await PostOAuthForm(
                          oauth::BuildTokenPollRequest(
                              client_id, device.value.device_code));
                      if (state->oauth_seq != seq) co_return;
                      // Transport failures and garbled bodies
                      // retry with backoff until the deadline;
                      // only a named OAuth error finishes, and
                      // every step updates the in-block status.
                      const oauth::PollStep step = oauth::StepPoll(
                          session, poll.error, poll.body,
                          NowMonoSeconds(), transport_failures);
                      transport_failures = step.transport_failures;
                      const oauth::PollResult& result = step.result;
                      if (step.action ==
                          oauth::PollAction::Continue) {
                        if (transport_failures > 0) {
                          state->Probe(
                              "git_oauth poll_retry count=" +
                              std::to_string(transport_failures));
                        }
                        if (state->oauth_status != step.status) {
                          state->oauth_status = step.status;
                          state->oauth_status_error =
                              transport_failures > 0;
                          bump();
                        }
                        continue;
                      }
                      if (step.action ==
                          oauth::PollAction::Authorized) {
                        auto vault =
                            state->storage->WithScope("git");
                        ss::WriteOptions options;
                        options.verification =
                            ss::UserVerification::None;
                        auto out = co_await vault.WriteAsync(
                            TokenKey("github.com"),
                            ss::SecretBytes::FromUtf8(
                                result.grant.access_token),
                            options);
                        if (!out.Succeeded()) {
                          finish("令牌保存失败：" +
                                     out.Error().message,
                                 true);
                          co_return;
                        }
                        auto user_out = co_await vault.WriteAsync(
                            UsernameKey("github.com"),
                            ss::SecretBytes::FromUtf8(
                                oauth::kGitUsername),
                            options);
                        if (!user_out.Succeeded()) {
                          finish("令牌保存失败（账号名）：" +
                                     user_out.Error().message,
                                 true);
                          co_return;
                        }
                        oauth::TokenMeta meta;
                        meta.kind = "oauth-device";
                        meta.scope = result.grant.scope.empty()
                                         ? scope
                                         : result.grant.scope;
                        meta.obtained_at = NowUnix();
                        meta.expires_in = result.grant.expires_in;
                        meta.refresh_token =
                            result.grant.refresh_token;
                        auto meta_out = co_await vault.WriteAsync(
                            OAuthMetaKey("github.com"),
                            ss::SecretBytes::FromUtf8(
                                oauth::SerializeTokenMeta(meta)),
                            options);
                        if (!meta_out.Succeeded()) {
                          finish("令牌保存失败（授权元数据）：" +
                                     meta_out.Error().message,
                                 true);
                          co_return;
                        }
                        // Read back existence before claiming
                        // success: a vault write that did not
                        // land must not read as 已保存.
                        auto landed = co_await vault.ContainsAsync(
                            TokenKey("github.com"));
                        if (!landed.Succeeded() ||
                            !landed.Value()) {
                          finish(
                              "令牌保存失败：安全存储回读不到令牌，"
                              "请重新开始授权",
                              true);
                          co_return;
                        }
                        state->github_token_saved = true;
                        state->github_token_is_oauth = true;
                        if (core::RemoteHost(state->remote_url)
                                .empty() ||
                            core::RemoteHost(state->remote_url) ==
                                "github.com") {
                          state->token_saved = true;
                          state->token_is_oauth = true;
                          state->token_username =
                              oauth::kGitUsername;
                        }
                        state->Probe(
                            "git_oauth oauth_authorized scope=" +
                            meta.scope);
                        finish("GitHub 授权成功，令牌已保存到安全存储",
                               false);
                        LaunchRefresh(state, tasks, bump);
                        co_return;
                      }
                      // Finished: named reason in-block.
                      finish(step.status, true);
                      co_return;
                    }
                  });
                },
                CSC_ID("csc-git-oauth-start")),
            PillButton(
                p,
                state->oauth_public_only ? "仅公开仓库 ✓"
                                         : "仅公开仓库",
                false,
                [state, bump] {
                  state->oauth_public_only =
                      !state->oauth_public_only;
                  bump();
                },
                CSC_ID("csc-git-oauth-public-only"))}
            .With(Spacing(10.0F)));
    remote_rows.push_back(
        Text(state->oauth_public_only
                 ? "授权范围 public_repo：仅公开仓库读写"
                 : "授权范围 repo：公开与私有仓库读写（推送私有仓库需要）")
            .Style(Style(12.0F, p.text_secondary)));
    remote_rows.push_back(Text("克隆远程仓库到工程目录")
                              .Style(Style(14.0F, p.text, true)));
    remote_rows.push_back(field(
        clone_url_value, "克隆地址（https:// 或 file://）",
        CSC_ID("csc-git-clone-url")));
    remote_rows.push_back(Row{PillButton(
        p, "克隆", true,
        [state, tasks, bump, notice, clone_url_value] {
          const std::string url = core::Trim(clone_url_value->text);
          const std::string error = core::ValidateRemoteUrl(url);
          if (!error.empty()) {
            notice(error, true);
            return;
          }
          if (state->project_path.empty()) {
            notice("请先打开一个工程，克隆落在工程目录旁", true);
            return;
          }
          const std::string name = core::CloneDirName(url);
          if (name.empty()) {
            notice("无法从地址得出目录名", true);
            return;
          }
          const std::filesystem::path dest =
              std::filesystem::path(state->project_path)
                  .parent_path() /
              name;
          std::error_code ec;
          if (std::filesystem::exists(dest, ec)) {
            notice("目录已存在：" + dest.string(), true);
            return;
          }
          const std::string data_dir = state->data_dir;
          LaunchWrite(
              state, tasks, bump, "正在克隆…",
              [url, dest, name, data_dir, tasks,
               bump](StatePtr s) -> Task<void> {
                // Lib-Git publishes by renaming a staging dir
                // next to the destination; /sdcard FUSE refuses
                // directory rename (EPERM, device 2026-12-22).
                // Clone into app-private staging, then copy the
                // tree file by file into the projects folder.
                namespace fs = std::filesystem;
                std::error_code ec;
                fs::path staging_root =
                    data_dir.empty()
                        ? fs::temp_directory_path(ec)
                        : fs::path(data_dir) / "git-clone-staging";
                fs::create_directories(staging_root, ec);
                const fs::path staging = staging_root / name;
                fs::remove_all(staging, ec);
                auto cleanup = [&] {
                  std::error_code ignored;
                  fs::remove_all(staging, ignored);
                };
                auto cache = co_await PreloadCredential(s, url);
                git::GitService service = MakeRemoteService(cache);
                git::CloneRequest request{url,
                                          File(staging.string())};
                auto started = service.StartClone(request);
                if (!started.Succeeded()) {
                  s->SetMessage(ErrorText(started.Error()), true);
                  s->Probe("git_clone ok=0 code=" +
                           std::to_string(static_cast<int>(
                               started.Error().code)));
                  cleanup();
                  co_return;
                }
                auto outcome = co_await RunTransfer(
                    s, tasks, bump, std::move(started).Value(),
                    "克隆");
                bool ok = outcome.report.Succeeded();
                std::string message =
                    ok ? "已克隆到 " + dest.string() +
                             "，回工程列表打开"
                       : RemoteErrorText(outcome.report);
                if (ok) {
                  std::string copy_error;
                  if (!core::CopyTree(staging.string(),
                                      dest.string(), copy_error)) {
                    ok = false;
                    message = "克隆完成但写入工程目录失败：" +
                              copy_error;
                  }
                }
                cleanup();
                s->SetMessage(message, !ok);
                s->Probe(std::string("git_clone ok=") +
                         (ok ? "1" : "0") + " dest=" + dest.string() +
                         (outcome.report.issue
                              ? " code=" +
                                    std::to_string(static_cast<int>(
                                        outcome.report.issue->code)) +
                                    " lg2=" +
                                    std::to_string(outcome.report
                                                       .issue
                                                       ->libgit2_code)
                              : ""));
              });
        },
        CSC_ID("csc-git-clone"))}
                              .With(Spacing(10.0F)));
    rows.push_back(Column(std::move(remote_rows))
                       .With(Spacing(8.0F), Padding(15.0F),
                             CrossAlign(CrossAxisAlignment::Stretch),
                             Background{p.surface})
                       .Key("git-remote"));
  }
  rows.push_back(ArrowRow(
      p, "本地分支", "",
      !state->is_repo        ? "未初始化"
      : state->head_detached ? "游离 HEAD"
      : state->head_branch.empty() ? "master"
                                   : state->head_branch,
      [state, bump] {
        state->section = 2;
        bump();
      }));
  rows.push_back(ArrowRow(
      p, "远程分支", "",
      state->upstream.empty()
          ? "未设置"
          : state->upstream +
                (state->ahead_behind_known
                     ? " · " + core::AheadBehindText(state->ahead,
                                                     state->behind)
                     : ""),
      [state, bump] {
        state->show_remote_branches = !state->show_remote_branches;
        bump();
      },
      CSC_ID("csc-git-remote-branches-row")));
  if (state->show_remote_branches) {
    std::vector<View> branch_rows;
    branch_rows.push_back(
        Row{PillButton(
            p, "获取远程更新", true,
            [state, tasks, bump, notice] {
              if (!state->repo) {
                notice("请先初始化仓库", true);
                return;
              }
              if (state->remote_url.empty()) {
                notice("请先在「远程仓库地址」设置远程", true);
                return;
              }
              const std::string url = state->remote_url;
              LaunchWrite(
                  state, tasks, bump, "正在获取远程更新…",
                  [url, tasks, bump](StatePtr s) -> Task<void> {
                    auto cache = co_await PreloadCredential(s, url);
                    git::GitService service =
                        MakeRemoteService(cache);
                    git::FetchRequest request;
                    request.remote = "origin";
                    auto started =
                        service.StartFetch(*s->repo, request);
                    if (!started.Succeeded()) {
                      s->SetMessage(ErrorText(started.Error()), true);
                      s->Probe("git_fetch ok=0");
                      co_return;
                    }
                    auto outcome = co_await RunTransfer(
                        s, tasks, bump, std::move(started).Value(),
                        "获取");
                    const bool ok = outcome.report.Succeeded();
                    s->SetMessage(
                        ok ? "已获取远程更新（" +
                                 std::to_string(
                                     outcome.updated_references
                                         .size()) +
                                 " 个引用更新）"
                           : RemoteErrorText(outcome.report),
                        !ok);
                    s->Probe(std::string("git_fetch ok=") +
                             (ok ? "1" : "0") + " updated=" +
                             std::to_string(
                                 outcome.updated_references.size()));
                  });
            },
            CSC_ID("csc-git-fetch"))}
            .With(Spacing(10.0F)));
    bool any_remote = false;
    for (const git::BranchInfo& branch : state->branches) {
      if (!branch.remote) continue;
      any_remote = true;
      branch_rows.push_back(
          Row{Text(branch.name).Style(Style(14.0F, p.text)).With(Grow()),
              Text(core::ShortOid(branch.target.hex))
                  .Style(Style(12.0F, p.text_secondary))}
              .With(Spacing(8.0F),
                    Padding(EdgeInsets{6.0F, 0.0F, 6.0F, 0.0F}),
                    CrossAlign(CrossAxisAlignment::Center),
                    Semantics{.label = "远程分支 " + branch.name})
              .Key("remote-branch:" + branch.name));
    }
    if (!any_remote) {
      branch_rows.push_back(
          Text("暂无远程分支，点「获取远程更新」拉取引用")
              .Style(Style(13.0F, p.text_secondary)));
    }
    rows.push_back(Column(std::move(branch_rows))
                       .With(Spacing(8.0F), Padding(15.0F),
                             CrossAlign(CrossAxisAlignment::Stretch),
                             Background{p.surface})
                       .Key("git-remote-branches"));
  }

  // ---- original action cards: 提交 / 推送 / 拉取 (105dp) ----
  auto action_card = [&p](const std::string& label, auto on_click,
                          const char* identifier = "") {
    return Column{Text(label).Style(Style(16.0F, p.text, true))}
        .With(Grow(), Frame{.height = 105.0F},
              CrossAlign(CrossAxisAlignment::Center),
              MainAlign(MainAxisAlignment::Center),
              Background{p.surface}, CornerRadius(15.0F),
              Semantics{.label = label,
                        .identifier = CscIdentifier(identifier)})
        .OnClick(std::move(on_click))
        .Key(label);
  };
  rows.push_back(
      Row{action_card("提交", [state, bump, notice] {
            if (!state->is_repo) {
              notice("请先初始化仓库", true);
              return;
            }
            state->section = 0;
            state->show_commit = true;
            bump();
          }),
          action_card("推送", [state, tasks, bump, notice] {
            if (!state->repo) {
              notice("请先初始化仓库", true);
              return;
            }
            if (state->remote_url.empty()) {
              notice("请先在「远程仓库地址」设置远程", true);
              return;
            }
            if (state->head_branch.empty() ||
                state->head_oid.empty()) {
              notice("尚无提交或处于游离 HEAD，无法推送", true);
              return;
            }
            const std::string url = state->remote_url;
            const std::string branch = state->head_branch;
            const std::string oid = state->head_oid;
            LaunchWrite(
                state, tasks, bump, "正在推送…",
                [url, branch, oid, tasks, bump](StatePtr s)
                    -> Task<void> {
                  auto cache = co_await PreloadCredential(s, url);
                  git::GitService service = MakeRemoteService(cache);
                  git::PushRequest request;
                  request.remote = "origin";
                  git::PushUpdate update;
                  update.source = git::ObjectId{oid};
                  update.destination = "refs/heads/" + branch;
                  request.updates.push_back(update);
                  auto started =
                      service.StartPush(*s->repo, request);
                  if (!started.Succeeded()) {
                    s->SetMessage(ErrorText(started.Error()), true);
                    s->Probe("git_push ok=0");
                    co_return;
                  }
                  auto outcome = co_await RunTransfer(
                      s, tasks, bump, std::move(started).Value(),
                      "推送");
                  bool ok = outcome.report.Succeeded();
                  std::string text;
                  bool error = !ok;
                  if (!outcome.report.Succeeded()) {
                    text = RemoteErrorText(outcome.report);
                    error = true;
                  } else if (!outcome.references.empty()) {
                    const auto summary = core::PushOutcomeText(
                        branch,
                        static_cast<int>(
                            outcome.references.front().status),
                        outcome.references.front().diagnostic);
                    text = summary.text;
                    error = summary.error;
                    ok = ok && !summary.error;
                  } else {
                    text = ok ? "已推送 " + branch + " 到远程"
                              : RemoteErrorText(outcome.report);
                  }
                  if (ok) {
                    // Record upstream so 拉取/领先落后有据可依;
                    // failure here does not undo the push.
                    co_await s->repo->SetUpstreamAsync(
                        branch, "origin/" + branch);
                  }
                  s->SetMessage(text, error);
                  s->Probe(std::string("git_push ok=") +
                           (ok ? "1" : "0") + " branch=" + branch);
                });
          }, CSC_ID("csc-git-push")),
          action_card("拉取", [state, tasks, bump, notice] {
            if (!state->repo) {
              notice("请先初始化仓库", true);
              return;
            }
            if (state->remote_url.empty()) {
              notice("请先在「远程仓库地址」设置远程", true);
              return;
            }
            if (state->head_branch.empty()) {
              notice("游离 HEAD 无法拉取，请先切换到分支", true);
              return;
            }
            const std::string url = state->remote_url;
            const std::string branch = state->head_branch;
            const git::HeadState expected = state->head_state;
            LaunchWrite(
                state, tasks, bump, "正在拉取…",
                [url, branch, expected, tasks, bump](StatePtr s)
                    -> Task<void> {
                  auto cache = co_await PreloadCredential(s, url);
                  git::GitService service = MakeRemoteService(cache);
                  git::PullRequest request;
                  request.fetch.remote = "origin";
                  request.expected = expected;
                  request.upstream_ref =
                      "refs/remotes/origin/" + branch;
                  request.mode = git::PullMode::FastForwardOnly;
                  auto started =
                      service.StartPull(*s->repo, request);
                  if (!started.Succeeded()) {
                    s->SetMessage(ErrorText(started.Error()), true);
                    s->Probe("git_pull ok=0");
                    co_return;
                  }
                  auto outcome = co_await RunTransfer(
                      s, tasks, bump, std::move(started).Value(),
                      "拉取");
                  const bool ok = outcome.report.Succeeded();
                  std::string text;
                  if (ok) {
                    const bool moved =
                        outcome.integration &&
                        outcome.integration->commit.has_value();
                    text = moved ? "已拉取并快进到 " +
                                       core::ShortOid(
                                           outcome.integration
                                               ->commit->hex)
                                 : "已是最新，无需拉取";
                    co_await s->repo->SetUpstreamAsync(
                        branch, "origin/" + branch);
                  } else {
                    text = RemoteErrorText(outcome.report);
                  }
                  s->SetMessage(text, !ok);
                  s->Probe(std::string("git_pull ok=") +
                           (ok ? "1" : "0") + " branch=" + branch);
                });
          }, CSC_ID("csc-git-pull"))}
          .With(Spacing(10.0F),
                Padding(EdgeInsets{10.0F, 5.0F, 10.0F, 5.0F}),
                CrossAlign(CrossAxisAlignment::Stretch)));

  if (!state->message.empty()) {
    rows.push_back(Text(state->message)
                       .Style(Style(13.0F, state->message_error
                                               ? p.fail
                                               : p.success))
                       .With(Padding(EdgeInsets{4.0F, 15.0F, 4.0F,
                                                15.0F}),
                             Semantics{.label = "Git提示：" +
                                                state->message}));
  }
  if (state->busy) {
    rows.push_back(Text(state->busy_label)
                       .Style(Style(13.0F, p.text_secondary))
                       .With(Padding(EdgeInsets{4.0F, 15.0F, 4.0F,
                                                15.0F})));
  }

  if (state->is_repo && state->operation) {
    const std::string banner =
        core::OperationKindLabel(
            static_cast<int>(state->operation->kind)) +
        "进行中：" +
        std::to_string(state->operation->conflicts.size()) +
        " 个冲突文件待解决，点此处理";
    rows.push_back(
        Row{Text(banner).Style(Style(14.0F, p.fail, true)).With(Grow()),
            Text("›").Style(Style(18.0F, p.muted))}
            .With(Padding(EdgeInsets{10.0F, 15.0F, 10.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface},
                  Semantics{.label = banner,
                            .identifier = CscIdentifier(
                                CSC_ID("csc-git-op-banner"))})
            .OnClick([state, bump] {
              state->section = 3;
              bump();
            })
            .Key("git-op-banner"));
  }

  if (state->project_path.empty()) {
    rows.push_back(Text("打开工程后可使用 Git 本地功能")
                       .Style(Style(14.0F, p.text_secondary))
                       .With(Padding(15.0F)));
  } else if (state->loaded && !state->is_repo) {
    rows.push_back(
        Column{Text("当前工程尚未初始化 Git 仓库")
                   .Style(Style(15.0F, p.text, true)),
               Text("点上方「初始化」后可查看变更、暂存、提交、"
                    "历史与分支。")
                   .Style(Style(13.0F, p.text_secondary))}
            .With(Spacing(6.0F), Padding(15.0F),
                  CrossAlign(CrossAxisAlignment::Stretch),
                  Background{p.surface})
            .Key("git-uninitialized"));
  } else if (state->is_repo) {
    // ---- section tabs ----
    auto tab = [&p, state, bump](const std::string& label, int index,
                                 const char* identifier) {
      const bool selected = state->section == index;
      return Row{Text(label).Style(Style(
                     15.0F, selected ? p.primary : p.text_secondary,
                     selected))}
          .With(Grow(), Frame{.height = 44.0F},
                CrossAlign(CrossAxisAlignment::Center),
                MainAlign(MainAxisAlignment::Center),
                Semantics{.label = label + "页签",
                          .identifier = CscIdentifier(identifier)})
          .OnClick([state, bump, index] {
            state->section = index;
            bump();
          })
          .Key(label);
    };
    rows.push_back(
        Row{tab("变更（" + std::to_string(counts.Total()) + "）", 0,
                CSC_ID("csc-git-tab-changes")),
            tab("历史", 1, CSC_ID("csc-git-tab-history")),
            tab("分支", 2, CSC_ID("csc-git-tab-branches")),
            tab("高级", 3, CSC_ID("csc-git-tab-advanced")),
            SmallButton(p, "刷新",
                        [state, tasks, bump] {
                          LaunchRefresh(state, tasks, bump);
                        },
                        CSC_ID("csc-git-refresh"))}
            .With(Padding(EdgeInsets{0.0F, 10.0F, 0.0F, 10.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface}));

    if (state->section == 0) {
      // ---- 变更: staged group, worktree group, diff, commit ----
      auto file_row = [&p, state, tasks, bump](
                          const core::StatusEntry& entry, bool staged_side) {
        const core::ChangeKind kind = core::Classify(entry);
        const std::string badge =
            staged_side ? "已暂存" : core::ChangeLabel(kind);
        const Color badge_color =
            kind == core::ChangeKind::Conflicted ? p.fail
            : staged_side                        ? p.success
            : kind == core::ChangeKind::Untracked ? p.muted
                                                  : p.primary;
        const std::string path = entry.path;
        std::vector<View> cells;
        cells.push_back(
            Text(badge).Style(Style(12.0F, badge_color, true)));
        cells.push_back(Text(path)
                            .Style(Style(14.0F, p.text))
                            .With(Grow()));
        cells.push_back(SmallButton(
            p, staged_side ? "取消暂存" : "暂存",
            [state, tasks, bump, path, staged_side] {
              if (!state->repo) return;
              LaunchWrite(state, tasks, bump,
                          staged_side ? "正在取消暂存…" : "正在暂存…",
                          [path, staged_side](StatePtr s)
                              -> Task<void> {
                            auto out = staged_side
                                           ? co_await s->repo
                                                 ->UnstageFilesAsync(
                                                     {path})
                                           : co_await s->repo
                                                 ->StageFilesAsync(
                                                     {path});
                            s->SetMessage(
                                out.report.Succeeded()
                                    ? (staged_side ? "已取消暂存 "
                                                   : "已暂存 ") +
                                          path
                                    : ReportText(out.report),
                                !out.report.Succeeded());
                            s->Probe(std::string("git_stage ") +
                                     (staged_side ? "unstage " : "stage ") +
                                     path + " ok=" +
                                     (out.report.Succeeded() ? "1" : "0"));
                          });
            }));
        return Row(std::move(cells))
            .With(Spacing(8.0F),
                  Padding(EdgeInsets{6.0F, 15.0F, 6.0F, 15.0F}),
                  CrossAlign(CrossAxisAlignment::Center),
                  Background{p.surface},
                  Semantics{
                      .label = "变更文件 " + path,
                      .identifier = CscIdentifier(
                          DynIdentifier(
                              CSC_ID("csc-git-file-"),
                              (staged_side ? "staged:" : "worktree:") +
                                  path)
                              .c_str())})
            .OnClick([state, tasks, bump, path, staged_side] {
              if (!state->repo) return;
              state->diff_path = path;
              state->diff_title =
                  std::string(staged_side ? "已暂存差异 " : "工作区差异 ") +
                  path;
              LaunchWrite(state, tasks, bump, "正在读取差异…",
                          [path, staged_side](StatePtr s)
                              -> Task<void> {
                            git::PatchQuery query;
                            query.comparison.kind =
                                staged_side ? git::DiffKind::Staged
                                            : git::DiffKind::Worktree;
                            query.path = path;
                            auto diff =
                                co_await s->repo->ReadPatchAsync(query);
                            if (diff.Succeeded()) {
                              FillDiff(s, diff.Value(), staged_side);
                              s->Probe("git_diff " + path + " lines=" +
                                       std::to_string(
                                           s->diff_lines.size()));
                            } else {
                              s->SetMessage(ErrorText(diff.Error()),
                                            true);
                            }
                          });
            })
            .Key((staged_side ? "staged:" : "worktree:") + path);
      };

      if (groups.staged.empty() && groups.worktree.empty()) {
        rows.push_back(Text("工作区干净，没有变更")
                           .Style(Style(14.0F, p.text_secondary))
                           .With(Padding(15.0F), Background{p.surface}));
      }
      if (!groups.staged.empty()) {
        rows.push_back(
            Row{Text("已暂存（" +
                     std::to_string(groups.staged.size()) + "）")
                    .Style(Style(14.0F, p.text, true))
                    .With(Grow()),
                SmallButton(p, "全部取消暂存",
                            [state, tasks, bump, groups] {
                              std::vector<std::string> paths;
                              for (const auto& e : groups.staged) {
                                paths.push_back(e.path);
                              }
                              LaunchWrite(
                                  state, tasks, bump, "正在取消暂存…",
                                  [paths](StatePtr s) -> Task<void> {
                                    auto out = co_await s->repo
                                                   ->UnstageFilesAsync(
                                                       paths);
                                    s->SetMessage(
                                        out.report.Succeeded()
                                            ? "已全部取消暂存"
                                            : ReportText(out.report),
                                        !out.report.Succeeded());
                                  });
                            })}
                .With(Padding(EdgeInsets{8.0F, 15.0F, 4.0F, 15.0F}),
                      CrossAlign(CrossAxisAlignment::Center)));
        for (const core::StatusEntry& e : groups.staged) {
          rows.push_back(file_row(e, true));
        }
      }
      if (!groups.worktree.empty()) {
        rows.push_back(
            Row{Text("未暂存（" +
                     std::to_string(groups.worktree.size()) + "）")
                    .Style(Style(14.0F, p.text, true))
                    .With(Grow()),
                SmallButton(p, "全部暂存",
                            [state, tasks, bump, groups] {
                              std::vector<std::string> paths;
                              for (const auto& e : groups.worktree) {
                                if (!e.conflicted) {
                                  paths.push_back(e.path);
                                }
                              }
                              LaunchWrite(
                                  state, tasks, bump, "正在暂存…",
                                  [paths](StatePtr s) -> Task<void> {
                                    auto out = co_await s->repo
                                                   ->StageFilesAsync(
                                                       paths);
                                    s->SetMessage(
                                        out.report.Succeeded()
                                            ? "已全部暂存"
                                            : ReportText(out.report),
                                        !out.report.Succeeded());
                                  });
                            }, CSC_ID("csc-git-stage-all"))}
                .With(Padding(EdgeInsets{8.0F, 15.0F, 4.0F, 15.0F}),
                      CrossAlign(CrossAxisAlignment::Center)));
        for (const core::StatusEntry& e : groups.worktree) {
          rows.push_back(file_row(e, false));
        }
      }

      if (!state->diff_title.empty()) {
        std::vector<View> diff_rows;
        diff_rows.push_back(
            Text(state->diff_title +
                 (state->diff_truncated ? "（已截断）" : ""))
                .Style(Style(14.0F, p.text, true)));
        const bool can_stage_hunks = state->diff_staging.IsValid();
        if (can_stage_hunks) {
          diff_rows.push_back(
              Text(state->diff_staged_side
                       ? "可按块取消暂存，工作区文件不变"
                       : "可按块暂存，工作区文件不变")
                  .Style(Style(12.0F, p.text_secondary)));
        }
        auto diff_line = [&p](const DiffLineView& line) {
          const Color color = line.kind == 1   ? p.success
                              : line.kind == 2 ? p.fail
                              : line.kind == 3 ? p.muted
                                               : p.text_secondary;
          const char* prefix = line.kind == 1   ? "+ "
                               : line.kind == 2 ? "- "
                                                : "  ";
          return Text(std::string(prefix) + line.text)
              .Style(MonoStyle(12.0F, color));
        };
        if (state->diff_hunks.empty()) {
          for (const DiffLineView& line : state->diff_lines) {
            diff_rows.push_back(diff_line(line));
          }
        }
        for (const DiffHunkView& hunk : state->diff_hunks) {
          if (can_stage_hunks) {
            const std::uint32_t hunk_id = hunk.id;
            const bool staged_side = state->diff_staged_side;
            const std::string path = state->diff_path;
            diff_rows.push_back(
                Row{Text(hunk.header)
                        .Style(MonoStyle(12.0F, p.muted))
                        .With(Grow()),
                    SmallButton(
                        p, core::HunkStageLabel(staged_side),
                        [state, tasks, bump, hunk_id, staged_side,
                         path] {
                          if (!state->repo ||
                              !state->diff_staging.IsValid()) {
                            return;
                          }
                          const git::StagingSnapshot snapshot =
                              state->diff_staging;
                          LaunchWrite(
                              state, tasks, bump,
                              staged_side ? "正在取消暂存此块…"
                                          : "正在暂存此块…",
                              [snapshot, hunk_id, staged_side,
                               path](StatePtr s) -> Task<void> {
                                git::PatchSelectionRequest request;
                                request.action =
                                    staged_side
                                        ? git::PatchAction::Unstage
                                        : git::PatchAction::Stage;
                                request.snapshot = snapshot;
                                request.hunks = {hunk_id};
                                auto out = co_await s->repo
                                               ->ApplySelectionAsync(
                                                   request);
                                const bool ok =
                                    out.report.Succeeded();
                                s->SetMessage(
                                    ok ? std::string(
                                             staged_side
                                                 ? "已取消暂存此块 "
                                                 : "已暂存此块 ") +
                                             path
                                       : ReportText(out.report),
                                    !ok);
                                s->Probe(
                                    std::string("git_hunk ") +
                                    (staged_side ? "unstage "
                                                 : "stage ") +
                                    path + " ok=" +
                                    (ok ? "1" : "0"));
                                // Snapshot is single-use: the
                                // index moved, re-read the diff
                                // for the next hunk.
                                if (ok) ClearDiff(s);
                              });
                        },
                        DynIdentifier(
                            CSC_ID("csc-git-hunk-"),
                            std::string(staged_side ? "unstage-"
                                                    : "stage-") +
                                std::to_string(hunk_id))
                            .c_str())}
                    .With(Spacing(8.0F),
                          CrossAlign(CrossAxisAlignment::Center)));
          } else if (!hunk.header.empty()) {
            diff_rows.push_back(
                Text(hunk.header).Style(MonoStyle(12.0F, p.muted)));
          }
          for (const DiffLineView& line : hunk.lines) {
            diff_rows.push_back(diff_line(line));
          }
        }
        rows.push_back(Column(std::move(diff_rows))
                           .With(Spacing(2.0F), Padding(15.0F),
                                 CrossAlign(
                                     CrossAxisAlignment::Stretch),
                                 Background{p.surface})
                           .Key("git-diff"));
      }

      // Commit box (提交 card expands it; also always reachable
      // when something is staged).
      if (state->show_commit || counts.staged > 0) {
        rows.push_back(
            Column{
                Text("提交已暂存变更（" +
                     std::to_string(counts.staged) + " 个文件）")
                    .Style(Style(14.0F, p.text, true)),
                TextField(commit_value)
                    .Placeholder("提交说明")
                    .Variant(TextFieldVariant::Outlined)
                    .OnChanged([commit_value](
                                   const TextEditingValue& next) {
                      commit_value = next;
                    })
                    .With(Frame{.height = 40.0F},
                          Semantics{
                              .label = "提交说明",
                              .identifier = CscIdentifier(
                                  CSC_ID("csc-git-commit-message"))}),
                Text(state->identity_name.empty()
                         ? "尚未设置提交者信息，点上方「Git账号信息」设置"
                         : "提交者：" + state->identity_name + " <" +
                               state->identity_email + ">")
                    .Style(Style(12.0F, p.text_secondary)),
                Row{PillButton(
                    p, "提交", true,
                    [state, tasks, bump, notice, commit_value, counts] {
                      if (!state->repo) return;
                      if (counts.staged == 0) {
                        notice("没有已暂存的变更，先暂存文件", true);
                        return;
                      }
                      const std::string message =
                          core::Trim(commit_value->text);
                      const std::string error =
                          core::ValidateCommitMessage(message);
                      if (!error.empty()) {
                        notice(error, true);
                        return;
                      }
                      if (state->identity_name.empty()) {
                        notice("请先设置 Git账号信息", true);
                        state->show_identity = true;
                        bump();
                        return;
                      }
                      LaunchWrite(state, tasks, bump, "正在提交…",
                                  [message, commit_value](StatePtr s)
                                      -> Task<void> {
                                    git::CommitRequest request;
                                    request.expected = s->commit_token;
                                    request.message = message;
                                    auto out = co_await s->repo
                                                   ->CommitAsync(
                                                       request);
                                    if (out.report.Succeeded() &&
                                        out.created_commit) {
                                      s->SetMessage(
                                          "已提交 " +
                                              core::ShortOid(
                                                  out.created_commit
                                                      ->hex) +
                                              " " + message,
                                          false);
                                      s->Probe(
                                          "git_commit ok oid=" +
                                          core::ShortOid(
                                              out.created_commit->hex));
                                      commit_value = TextEditingValue{};
                                      s->show_commit = false;
                                      ClearDiff(s);
                                    } else {
                                      s->SetMessage(
                                          ReportText(out.report),
                                          true);
                                      s->Probe("git_commit fail");
                                    }
                                  });
                    }, CSC_ID("csc-git-commit"))}
                    .With(Spacing(10.0F))}
                .With(Spacing(8.0F), Padding(15.0F),
                      CrossAlign(CrossAxisAlignment::Stretch),
                      Background{p.surface})
                .Key("git-commit"));
      }
    } else if (state->section == 1) {
      // ---- 历史 ----
      if (state->history.empty()) {
        rows.push_back(Text("暂无提交历史")
                           .Style(Style(14.0F, p.text_secondary))
                           .With(Padding(15.0F), Background{p.surface}));
      }
      for (const git::CommitSummary& commit : state->history) {
        const std::string oid = commit.id.hex;
        const long long when =
            std::chrono::duration_cast<std::chrono::seconds>(
                commit.committed_at.time_since_epoch())
                .count();
        std::vector<View> cells;
        cells.push_back(
            Text(commit.subject.empty() ? "（无说明）" : commit.subject)
                .Style(Style(15.0F, p.text, true)));
        cells.push_back(
            Text(core::ShortOid(oid) + " · " + commit.author.name +
                 " · " + core::FormatCommitTime(when))
                .Style(Style(12.0F, p.text_secondary)));
        rows.push_back(
            Column(std::move(cells))
                .With(Spacing(3.0F),
                      Padding(EdgeInsets{10.0F, 15.0F, 10.0F, 15.0F}),
                      CrossAlign(CrossAxisAlignment::Stretch),
                      Background{p.surface},
                      Semantics{.label = "提交 " + commit.subject})
                .OnClick([state, tasks, bump, oid] {
                  if (!state->repo) return;
                  if (state->history_commit_oid == oid) {
                    state->history_commit_oid.clear();
                    state->history_commit_files.clear();
                    bump();
                    return;
                  }
                  LaunchWrite(state, tasks, bump, "正在读取提交…",
                              [oid](StatePtr s) -> Task<void> {
                                git::DiffQuery query;
                                query.kind = git::DiffKind::Commit;
                                query.commit = git::ObjectId{oid};
                                auto diff = co_await s->repo
                                                ->SummarizeDiffAsync(
                                                    query);
                                if (diff.Succeeded()) {
                                  s->history_commit_oid = oid;
                                  s->history_commit_files.clear();
                                  for (const git::FileDelta& f :
                                       diff.Value().files) {
                                    s->history_commit_files.push_back(
                                        f.new_path.empty()
                                            ? f.old_path
                                            : f.new_path);
                                  }
                                  s->Probe(
                                      "git_history_commit oid=" +
                                      core::ShortOid(oid) + " files=" +
                                      std::to_string(
                                          s->history_commit_files
                                              .size()));
                                } else {
                                  s->SetMessage(
                                      ErrorText(diff.Error()), true);
                                }
                              });
                })
                .Key("commit:" + oid));
        if (state->history_commit_oid == oid) {
          for (const std::string& path :
               state->history_commit_files) {
            rows.push_back(
                Row{Text(path).Style(Style(14.0F, p.text)).With(Grow()),
                    Text("差异").Style(Style(13.0F, p.primary))}
                    .With(Padding(
                              EdgeInsets{8.0F, 15.0F, 8.0F, 30.0F}),
                          CrossAlign(CrossAxisAlignment::Center),
                          Background{p.surface},
                          Semantics{.label = "提交文件 " + path})
                    .OnClick([state, tasks, bump, oid, path] {
                      if (!state->repo) return;
                      state->diff_path = path;
                      state->diff_title =
                          "提交 " + core::ShortOid(oid) + " 差异 " + path;
                      LaunchWrite(state, tasks, bump, "正在读取差异…",
                                  [oid, path](StatePtr s)
                                      -> Task<void> {
                                    git::PatchQuery query;
                                    query.comparison.kind =
                                        git::DiffKind::Commit;
                                    query.comparison.commit =
                                        git::ObjectId{oid};
                                    query.path = path;
                                    auto diff = co_await s->repo
                                                    ->ReadPatchAsync(
                                                        query);
                                    if (diff.Succeeded()) {
                                      FillDiff(s, diff.Value(), false);
                                      s->section = 0;
                                    } else {
                                      s->SetMessage(
                                          ErrorText(diff.Error()),
                                          true);
                                    }
                                  });
                    })
                    .Key("commit-file:" + oid + ":" + path));
          }
        }
      }
      if (!state->history_exhausted && state->history_cursor) {
        rows.push_back(
            Row{PillButton(p, "加载更多历史", false,
                           [state, tasks, bump] {
                             LaunchWrite(state, tasks, bump,
                                         "正在读取历史…",
                                         [](StatePtr s) -> Task<void> {
                                           if (!s->history_cursor) {
                                             co_return;
                                           }
                                           auto page =
                                               co_await s->history_cursor
                                                   ->NextAsync(30);
                                           if (page.Succeeded()) {
                                             s->history.insert(
                                                 s->history.end(),
                                                 page.Value()
                                                     .commits.begin(),
                                                 page.Value()
                                                     .commits.end());
                                             s->history_exhausted =
                                                 page.Value().exhausted;
                                           }
                                         });
                           })}
                .With(Padding(15.0F),
                      MainAlign(MainAxisAlignment::Center)));
      }
    } else if (state->section == 2) {
      // ---- 分支 ----
      bool any_local = false;
      for (const git::BranchInfo& branch : state->branches) {
        if (branch.remote) continue;
        any_local = true;
        const std::string name = branch.name;
        std::vector<View> cells;
        cells.push_back(Text((branch.is_head ? "● " : "") + name)
                            .Style(Style(15.0F,
                                         branch.is_head ? p.primary
                                                        : p.text,
                                         branch.is_head))
                            .With(Grow()));
        cells.push_back(
            Text(core::ShortOid(branch.target.hex))
                .Style(Style(12.0F, p.text_secondary)));
        if (!branch.is_head) {
          cells.push_back(SmallButton(
              p, "切换", [state, tasks, bump, name] {
                if (!state->repo) return;
                const git::HeadState expected = state->head_state;
                LaunchWrite(state, tasks, bump, "正在切换分支…",
                            [name, expected](StatePtr s)
                                -> Task<void> {
                              auto out = co_await s->repo->SwitchAsync(
                                  name, expected);
                              s->SetMessage(
                                  out.report.Succeeded()
                                      ? "已切换到分支 " + name
                                      : ReportText(out.report),
                                  !out.report.Succeeded());
                              s->Probe("git_switch " + name + " ok=" +
                                       (out.report.Succeeded() ? "1"
                                                               : "0"));
                              if (out.report.Succeeded()) {
                                ClearDiff(s);
                              }
                            });
              },
              DynIdentifier(CSC_ID("csc-git-switch-"), name)
                  .c_str()));
        }
        rows.push_back(Row(std::move(cells))
                           .With(Spacing(8.0F),
                                 Padding(EdgeInsets{8.0F, 15.0F, 8.0F,
                                                    15.0F}),
                                 CrossAlign(CrossAxisAlignment::Center),
                                 Background{p.surface},
                                 Semantics{.label = "分支 " + name})
                           .Key("branch:" + name));
      }
      if (!any_local) {
        rows.push_back(Text(state->head_unborn
                                ? "尚无提交，首次提交后可新建分支"
                                : "暂无本地分支")
                           .Style(Style(14.0F, p.text_secondary))
                           .With(Padding(15.0F), Background{p.surface}));
      }
      rows.push_back(
          Column{Text("新建分支（基于当前 HEAD）")
                     .Style(Style(14.0F, p.text, true)),
                 TextField(branch_value)
                     .Placeholder("分支名，如 feature/demo")
                     .Variant(TextFieldVariant::Outlined)
                     .OnChanged([branch_value](
                                    const TextEditingValue& next) {
                       branch_value = next;
                     })
                     .With(Frame{.height = 40.0F},
                           Semantics{
                               .label = "分支名",
                               .identifier = CscIdentifier(
                                   CSC_ID("csc-git-branch-name"))}),
                 Row{PillButton(
                         p, "新建分支", true,
                         [state, tasks, bump, notice, branch_value] {
                           if (!state->repo) return;
                           const std::string name =
                               core::Trim(branch_value->text);
                           const std::string error =
                               core::ValidateBranchName(name);
                           if (!error.empty()) {
                             notice(error, true);
                             return;
                           }
                           if (state->head_oid.empty()) {
                             notice("尚无提交，首次提交后可新建分支",
                                    true);
                             return;
                           }
                           const std::string oid = state->head_oid;
                           LaunchWrite(
                               state, tasks, bump, "正在新建分支…",
                               [name, oid, branch_value](StatePtr s)
                                   -> Task<void> {
                                 auto out =
                                     co_await s->repo->CreateBranchAsync(
                                         name, git::ObjectId{oid});
                                 s->SetMessage(
                                     out.report.Succeeded()
                                         ? "已新建分支 " + name
                                         : ReportText(out.report),
                                     !out.report.Succeeded());
                                 s->Probe("git_branch_create " + name +
                                          " ok=" +
                                          (out.report.Succeeded()
                                               ? "1"
                                               : "0"));
                                 if (out.report.Succeeded()) {
                                   branch_value = TextEditingValue{};
                                 }
                               });
                         },
                         CSC_ID("csc-git-branch-create")),
                     PillButton(
                         p, "新建并切换", false,
                         [state, tasks, bump, notice, branch_value] {
                           if (!state->repo) return;
                           const std::string name =
                               core::Trim(branch_value->text);
                           const std::string error =
                               core::ValidateBranchName(name);
                           if (!error.empty()) {
                             notice(error, true);
                             return;
                           }
                           if (state->head_oid.empty()) {
                             notice("尚无提交，首次提交后可新建分支",
                                    true);
                             return;
                           }
                           const std::string oid = state->head_oid;
                           const git::HeadState expected =
                               state->head_state;
                           LaunchWrite(
                               state, tasks, bump, "正在新建分支…",
                               [name, oid, expected, branch_value](
                                   StatePtr s) -> Task<void> {
                                 auto created =
                                     co_await s->repo->CreateBranchAsync(
                                         name, git::ObjectId{oid});
                                 if (!created.report.Succeeded()) {
                                   s->SetMessage(
                                       ReportText(created.report),
                                       true);
                                   co_return;
                                 }
                                 auto switched =
                                     co_await s->repo->SwitchAsync(
                                         name, expected);
                                 s->SetMessage(
                                     switched.report.Succeeded()
                                         ? "已新建并切换到分支 " + name
                                         : ReportText(switched.report),
                                     !switched.report.Succeeded());
                                 s->Probe(
                                     "git_branch_create_switch " + name +
                                     " ok=" +
                                     (switched.report.Succeeded()
                                          ? "1"
                                          : "0"));
                                 if (switched.report.Succeeded()) {
                                   branch_value = TextEditingValue{};
                                 }
                               });
                         },
                         CSC_ID("csc-git-branch-create-switch"))}
                     .With(Spacing(10.0F))}
              .With(Spacing(8.0F), Padding(15.0F),
                    CrossAlign(CrossAxisAlignment::Stretch),
                    Background{p.surface})
              .Key("git-new-branch"));
    } else {
      // ---- 高级 (P4-G3): operation/conflict, merge/rebase,
      // stash, blame.  All engine work is Lib-Git; destructive
      // actions (abort, stash drop) are two-step confirms.
      auto adv_field = [&p](State<TextEditingValue> value,
                            const std::string& placeholder,
                            const char* identifier) {
        return TextField(value)
            .Placeholder(placeholder)
            .Variant(TextFieldVariant::Outlined)
            .OnChanged([value](const TextEditingValue& next) {
              value = next;
            })
            .With(Frame{.height = 40.0F},
                  Semantics{.label = placeholder,
                            .identifier =
                                CscIdentifier(identifier)});
      };

      if (state->operation) {
        const git::OperationSnapshot op = *state->operation;
        const std::string kind_label =
            core::OperationKindLabel(static_cast<int>(op.kind));
        std::vector<View> op_rows;
        op_rows.push_back(
            Text(kind_label + "进行中" +
                 (op.step_count > 0
                      ? "（第 " + std::to_string(op.step + 1) + "/" +
                            std::to_string(op.step_count) + " 步）"
                      : ""))
                .Style(Style(15.0F, p.fail, true)));
        if (op.conflicts.empty()) {
          op_rows.push_back(
              Text("冲突已全部解决，可继续完成" + kind_label)
                  .Style(Style(13.0F, p.success)));
        }
        for (std::size_t i = 0; i < op.conflicts.size(); ++i) {
          const git::ConflictEntry& conflict = op.conflicts[i];
          const std::string path = conflict.path;
          const std::string idx = std::to_string(i);
          op_rows.push_back(
              Text(path + " · " +
                   core::ConflictShapeText(
                       conflict.base.has_value(),
                       conflict.ours.has_value(),
                       conflict.theirs.has_value()))
                  .Style(Style(14.0F, p.text, true)));
          auto resolve_button = [&](const std::string& label,
                                    git::Resolution resolution,
                                    const std::string& id_suffix) {
            return SmallButton(
                p, label,
                [state, tasks, bump, path, resolution, label] {
                  if (!state->repo || !state->operation) return;
                  const git::OperationVersion version =
                      state->operation->version;
                  LaunchWrite(
                      state, tasks, bump, "正在解决冲突…",
                      [version, path, resolution, label](
                          StatePtr s) -> Task<void> {
                        git::ResolveRequest request;
                        request.expected = version;
                        request.path = path;
                        request.resolution = resolution;
                        auto out = co_await s->repo
                                       ->ResolveConflictAsync(
                                           request);
                        const bool ok = out.report.Succeeded();
                        s->SetMessage(
                            ok ? "已解决冲突 " + path + "（" +
                                     label + "）"
                               : ReportText(out.report),
                            !ok);
                        s->Probe(std::string("git_resolve ") +
                                 path + " ok=" + (ok ? "1" : "0"));
                      });
                },
                DynIdentifier(CSC_ID("csc-git-resolve-"),
                              id_suffix + "-" + idx)
                    .c_str());
          };
          std::vector<View> buttons;
          if (conflict.ours) {
            buttons.push_back(resolve_button(
                "用我的", git::Resolution::Ours, "ours"));
          }
          if (conflict.theirs) {
            buttons.push_back(resolve_button(
                "用对方的", git::Resolution::Theirs, "theirs"));
          }
          buttons.push_back(resolve_button(
              "用当前文件", git::Resolution::Worktree, "worktree"));
          buttons.push_back(resolve_button(
              "删除此文件", git::Resolution::Remove, "remove"));
          op_rows.push_back(
              Row(std::move(buttons)).With(Spacing(8.0F)));
        }
        op_rows.push_back(adv_field(
            op_message_value, "继续时的提交说明（可空）",
            CSC_ID("csc-git-op-message")));
        std::vector<View> op_buttons;
        op_buttons.push_back(PillButton(
            p, "继续" + kind_label, true,
            [state, tasks, bump, notice, op_message_value] {
              if (!state->repo || !state->operation) return;
              if (!state->operation->conflicts.empty()) {
                notice("还有冲突未解决，先逐个解决再继续", true);
                return;
              }
              const git::OperationVersion version =
                  state->operation->version;
              const std::string message =
                  core::Trim(op_message_value->text);
              const std::string label =
                  core::OperationKindLabel(
                      static_cast<int>(state->operation->kind));
              LaunchWrite(
                  state, tasks, bump, "正在继续" + label + "…",
                  [version, message, label](StatePtr s)
                      -> Task<void> {
                    auto out = co_await s->repo->ContinueAsync(
                        version,
                        message.empty()
                            ? std::nullopt
                            : std::optional<std::string>(message));
                    ApplyIntegration(s, "git_continue", label, out);
                  });
            },
            CSC_ID("csc-git-op-continue")));
        if (op.can_skip) {
          op_buttons.push_back(PillButton(
              p, "跳过此步", false,
              [state, tasks, bump] {
                if (!state->repo || !state->operation) return;
                const git::OperationVersion version =
                    state->operation->version;
                LaunchWrite(
                    state, tasks, bump, "正在跳过此步…",
                    [version](StatePtr s) -> Task<void> {
                      auto out =
                          co_await s->repo->SkipAsync(version);
                      ApplyIntegration(s, "git_skip", "变基", out);
                    });
              },
              CSC_ID("csc-git-op-skip")));
        }
        op_buttons.push_back(PillButton(
            p, state->confirm_abort ? "确认中止（丢弃冲突修改）"
                                    : "中止" + kind_label,
            false,
            [state, tasks, bump, notice] {
              if (!state->repo || !state->operation) return;
              if (!state->confirm_abort) {
                state->confirm_abort = true;
                notice("中止将丢弃冲突中的修改、恢复到操作前，"
                       "再点一次确认",
                       true);
                return;
              }
              state->confirm_abort = false;
              const git::OperationVersion version =
                  state->operation->version;
              const std::string label =
                  core::OperationKindLabel(
                      static_cast<int>(state->operation->kind));
              LaunchWrite(
                  state, tasks, bump, "正在中止" + label + "…",
                  [version, label](StatePtr s) -> Task<void> {
                    auto out = co_await s->repo->AbortAsync(
                        version, true);
                    const bool ok = out.report.Succeeded();
                    s->SetMessage(
                        ok ? "已中止" + label + "，已恢复到操作前"
                           : ReportText(out.report),
                        !ok);
                    s->Probe(std::string("git_abort ok=") +
                             (ok ? "1" : "0"));
                    if (ok) ClearDiff(s);
                  });
            },
            CSC_ID("csc-git-op-abort")));
        op_rows.push_back(
            Row(std::move(op_buttons)).With(Spacing(10.0F)));
        rows.push_back(Column(std::move(op_rows))
                           .With(Spacing(8.0F), Padding(15.0F),
                                 CrossAlign(
                                     CrossAxisAlignment::Stretch),
                                 Background{p.surface})
                           .Key("git-operation"));
      }

      // Merge / rebase onto another branch.
      {
        std::vector<View> merge_rows;
        merge_rows.push_back(
            Text("合并 / 变基（当前分支：" +
                 (state->head_branch.empty() ? std::string("游离 HEAD")
                                            : state->head_branch) +
                 "）")
                .Style(Style(14.0F, p.text, true)));
        merge_rows.push_back(
            Text("合并把对方分支合进来；变基把当前分支的提交"
                 "重放到对方分支之上。工作区不干净时会被拒绝，"
                 "冲突停在上方逐个解决。")
                .Style(Style(12.0F, p.text_secondary)));
        bool any_target = false;
        for (const git::BranchInfo& branch : state->branches) {
          if (branch.is_head) continue;
          any_target = true;
          const std::string name = branch.name;
          const std::string oid = branch.target.hex;
          auto integrate = [state, tasks, bump, notice, name,
                            oid](bool rebase) {
            if (!state->repo) return;
            if (state->operation) {
              notice("已有操作进行中，先解决冲突或中止", true);
              return;
            }
            if (state->head_oid.empty()) {
              notice("尚无提交，无法合并/变基", true);
              return;
            }
            const git::HeadState expected = state->head_state;
            const std::string label = rebase ? "变基" : "合并";
            LaunchWrite(
                state, tasks, bump,
                "正在" + label + " " + name + "…",
                [name, oid, expected, rebase, label](StatePtr s)
                    -> Task<void> {
                  auto out =
                      rebase
                          ? co_await s->repo->RebaseAsync(
                                git::ObjectId{oid}, expected)
                          : co_await s->repo->MergeAsync(
                                git::ObjectId{oid}, expected);
                  ApplyIntegration(
                      s, rebase ? "git_rebase" : "git_merge",
                      label + " " + name, out);
                  if (out.report.Succeeded() &&
                      !out.operation.has_value()) {
                    ClearDiff(s);
                  }
                });
          };
          merge_rows.push_back(
              Row{Text(name).Style(Style(14.0F, p.text)).With(Grow()),
                  Text(core::ShortOid(oid))
                      .Style(Style(12.0F, p.text_secondary)),
                  SmallButton(p, "合并",
                              [integrate] { integrate(false); },
                              DynIdentifier(CSC_ID("csc-git-merge-"),
                                            name)
                                  .c_str()),
                  SmallButton(p, "变基到此",
                              [integrate] { integrate(true); },
                              DynIdentifier(CSC_ID("csc-git-rebase-"),
                                            name)
                                  .c_str())}
                  .With(Spacing(8.0F),
                        Padding(EdgeInsets{6.0F, 0.0F, 6.0F, 0.0F}),
                        CrossAlign(CrossAxisAlignment::Center),
                        Semantics{.label = "合并目标 " + name})
                  .Key("integrate:" + name));
        }
        if (!any_target) {
          merge_rows.push_back(
              Text("暂无其他分支，先在「分支」页新建分支")
                  .Style(Style(13.0F, p.text_secondary)));
        }
        rows.push_back(Column(std::move(merge_rows))
                           .With(Spacing(8.0F), Padding(15.0F),
                                 CrossAlign(
                                     CrossAxisAlignment::Stretch),
                                 Background{p.surface})
                           .Key("git-merge-rebase"));
      }

      // Stash.
      {
        std::vector<View> stash_rows;
        stash_rows.push_back(Text("贮藏（暂存当前修改）")
                                 .Style(Style(14.0F, p.text, true)));
        stash_rows.push_back(adv_field(
            stash_value, "贮藏说明（可空）",
            CSC_ID("csc-git-stash-message")));
        stash_rows.push_back(
            Row{PillButton(
                    p, "保存贮藏", true,
                    [state, tasks, bump, notice, stash_value] {
                      if (!state->repo) return;
                      if (state->operation) {
                        notice("操作进行中，不能贮藏", true);
                        return;
                      }
                      const std::string message =
                          core::Trim(stash_value->text);
                      const bool untracked =
                          state->stash_include_untracked;
                      LaunchWrite(
                          state, tasks, bump, "正在保存贮藏…",
                          [message, untracked, stash_value](
                              StatePtr s) -> Task<void> {
                            auto out = co_await s->repo
                                           ->SaveStashAsync(
                                               message, untracked);
                            const bool ok =
                                out.report.Succeeded();
                            s->SetMessage(
                                ok ? "已保存贮藏，工作区已还原"
                                   : ReportText(out.report),
                                !ok);
                            s->Probe(
                                std::string("git_stash_save ok=") +
                                (ok ? "1" : "0"));
                            if (ok) {
                              stash_value = TextEditingValue{};
                              ClearDiff(s);
                            }
                          });
                    },
                    CSC_ID("csc-git-stash-save")),
                PillButton(
                    p,
                    state->stash_include_untracked
                        ? "包含未跟踪：开"
                        : "包含未跟踪：关",
                    false,
                    [state, bump] {
                      state->stash_include_untracked =
                          !state->stash_include_untracked;
                      bump();
                    },
                    CSC_ID("csc-git-stash-untracked"))}
                .With(Spacing(10.0F)));
        if (state->stashes.empty()) {
          stash_rows.push_back(
              Text("暂无贮藏").Style(
                  Style(13.0F, p.text_secondary)));
        }
        for (const git::StashInfo& stash : state->stashes) {
          const git::StashInfo entry = stash;
          const std::string idx = std::to_string(stash.index);
          auto apply_stash = [state, tasks, bump, entry](bool pop) {
            if (!state->repo) return;
            LaunchWrite(
                state, tasks, bump,
                pop ? "正在弹出贮藏…" : "正在应用贮藏…",
                [entry, pop](StatePtr s) -> Task<void> {
                  auto out = co_await s->repo->ApplyStashAsync(
                      entry, false, pop);
                  const bool ok = out.report.Succeeded();
                  s->SetMessage(
                      ok ? (pop ? "已弹出贮藏 " : "已应用贮藏 ") +
                               core::StashLabel(entry.index,
                                                entry.message)
                         : ReportText(out.report) +
                               (pop ? "（贮藏已保留）" : ""),
                      !ok);
                  s->Probe(std::string("git_stash_") +
                           (pop ? "pop" : "apply") + " ok=" +
                           (ok ? "1" : "0"));
                  if (ok) ClearDiff(s);
                });
          };
          stash_rows.push_back(
              Column{
                  Text(core::StashLabel(stash.index, stash.message) +
                       " · " + core::ShortOid(stash.id.hex))
                      .Style(Style(14.0F, p.text)),
                  Row{SmallButton(
                          p, "应用",
                          [apply_stash] { apply_stash(false); },
                          DynIdentifier(
                              CSC_ID("csc-git-stash-apply-"), idx)
                              .c_str()),
                      SmallButton(
                          p, "弹出",
                          [apply_stash] { apply_stash(true); },
                          DynIdentifier(
                              CSC_ID("csc-git-stash-pop-"), idx)
                              .c_str()),
                      SmallButton(
                          p,
                          state->confirm_drop_stash ==
                                  static_cast<int>(stash.index)
                              ? "确认删除"
                              : "删除",
                          [state, tasks, bump, notice, entry] {
                            if (!state->repo) return;
                            if (state->confirm_drop_stash !=
                                static_cast<int>(entry.index)) {
                              state->confirm_drop_stash =
                                  static_cast<int>(entry.index);
                              notice("删除贮藏不可恢复，"
                                     "再点一次确认",
                                     true);
                              return;
                            }
                            state->confirm_drop_stash = -1;
                            LaunchWrite(
                                state, tasks, bump, "正在删除贮藏…",
                                [entry](StatePtr s)
                                    -> Task<void> {
                                  auto out =
                                      co_await s->repo
                                          ->DropStashAsync(entry);
                                  const bool ok =
                                      out.report.Succeeded();
                                  s->SetMessage(
                                      ok ? "已删除贮藏 " +
                                               core::StashLabel(
                                                   entry.index,
                                                   entry.message)
                                         : ReportText(out.report),
                                      !ok);
                                  s->Probe(
                                      std::string(
                                          "git_stash_drop ok=") +
                                      (ok ? "1" : "0"));
                                });
                          },
                          DynIdentifier(
                              CSC_ID("csc-git-stash-drop-"), idx)
                              .c_str())}
                      .With(Spacing(8.0F))}
                  .With(Spacing(4.0F),
                        Padding(EdgeInsets{6.0F, 0.0F, 6.0F, 0.0F}),
                        CrossAlign(CrossAxisAlignment::Stretch),
                        Semantics{.label = "贮藏 " +
                                           core::StashLabel(
                                               stash.index,
                                               stash.message)})
                  .Key("stash:" + stash.id.hex));
        }
        rows.push_back(Column(std::move(stash_rows))
                           .With(Spacing(8.0F), Padding(15.0F),
                                 CrossAlign(
                                     CrossAxisAlignment::Stretch),
                                 Background{p.surface})
                           .Key("git-stash"));
      }

      // Blame.
      {
        std::vector<View> blame_rows;
        blame_rows.push_back(Text("溯源（每行来自哪个提交）")
                                 .Style(Style(14.0F, p.text, true)));
        blame_rows.push_back(adv_field(
            blame_value, "文件路径，如 源代码/初始代码.t",
            CSC_ID("csc-git-blame-path")));
        blame_rows.push_back(
            Row{PillButton(
                p, "查看溯源", true,
                [state, tasks, bump, notice, blame_value] {
                  if (!state->repo) return;
                  const std::string path =
                      core::Trim(blame_value->text);
                  if (path.empty()) {
                    notice("先填文件路径", true);
                    return;
                  }
                  LaunchWrite(
                      state, tasks, bump, "正在溯源…",
                      [path](StatePtr s) -> Task<void> {
                        auto out =
                            co_await s->repo->BlameAsync(path);
                        if (out.Succeeded()) {
                          s->blame_path = path;
                          s->blame_rows =
                              std::move(out).Value();
                          s->SetMessage(
                              "已溯源 " + path + "（" +
                                  std::to_string(
                                      s->blame_rows.size()) +
                                  " 段）",
                              false);
                          s->Probe("git_blame " + path +
                                   " hunks=" +
                                   std::to_string(
                                       s->blame_rows.size()));
                        } else {
                          s->blame_path.clear();
                          s->blame_rows.clear();
                          s->SetMessage(
                              "溯源失败：" +
                                  ErrorText(out.Error()) +
                                  "（路径须为已提交文件）",
                              true);
                          s->Probe("git_blame " + path + " fail");
                        }
                      });
                },
                CSC_ID("csc-git-blame"))}
                .With(Spacing(10.0F)));
        if (!state->blame_path.empty()) {
          blame_rows.push_back(
              Text(state->blame_path)
                  .Style(Style(13.0F, p.text_secondary)));
          for (const git::BlameHunk& hunk : state->blame_rows) {
            blame_rows.push_back(
                Text(core::BlameLineText(
                         hunk.first_line, hunk.line_count,
                         core::ShortOid(hunk.commit.hex),
                         hunk.author.name))
                    .Style(MonoStyle(12.0F, p.text_secondary)));
          }
          if (state->blame_rows.empty()) {
            blame_rows.push_back(
                Text("（空文件，无溯源段）")
                    .Style(Style(13.0F, p.text_secondary)));
          }
        }
        rows.push_back(Column(std::move(blame_rows))
                           .With(Spacing(6.0F), Padding(15.0F),
                                 CrossAlign(
                                     CrossAxisAlignment::Stretch),
                                 Background{p.surface})
                           .Key("git-blame"));
      }
    }
  }

  rows.push_back(ArrowRow(p, "Git-知识学习", "", "",
                          [notice] {
                            notice("Git-知识学习暂未接入", false);
                          }));

  return ScrollView(Column(std::move(rows))
                        .With(Spacing(5.0F),
                              CrossAlign(CrossAxisAlignment::Stretch),
                              Background{p.background}))
      .With(Grow(), Background{p.background});
}

}  // namespace tiehuxer::git_page
