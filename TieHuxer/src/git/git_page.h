#pragma once

// TieHuxer P4-G1 Git local page: right-drawer tool page content
// (original fragment_domain_right_git form, dumped 2026-12-21 from
// the original APK: 初始化 / Git账号信息 / 远程仓库地址 / 本地分支 /
// 远程分支 arrow rows, 提交·推送·拉取 105dp cards, Git-知识学习 row)
// with the G1 local sections under it: 变更 (status + file-level
// stage/unstage + diff), 历史 (paged commit list + commit diff),
// 分支 (list / switch / create).  Engine: official Lib-Git
// (fafac0d, libgit2 v1.9.7 + mbedTLS 3.6.7).  P4-G2 remote:
// 远程仓库地址 (origin + SecureStorage token, None tier) /
// 克隆 / 远程分支 (fetch) / 推送 / 拉取 (fast-forward only);
// failures surface plainly, never fake success.
// Pure presentation/validation logic lives in git_core (host
// tested); this file is UI + Lib-Git glue only.
// P4-G3 advanced: 高级 section (merge/rebase onto a branch,
// conflict resolution with continue/skip/abort, stash
// save/apply/pop/drop, blame) + hunk-level staging in the diff
// view.  Abort/drop are two-step confirms; a conflicting stash
// pop keeps the stash (Lib-Git guarantee).
//
// Integration into app.cpp (all edits marked Git G1):
//   1. #include "git/git_page.h" + alias git_page; git::Install in
//      application_hooks.
//   2. Model gains git_page state; the right-drawer Git tab builds
//      BuildGitPage with the current project synced in, and the
//      dots-menu Git item triggers a refresh on open.

#include <huxerui/git.h>
#include <huxerui/securestorage.h>
#include <huxerui/huxerui.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "git_core.h"

namespace tiehuxer::git_page {

// Theme values copied from app.cpp's Palette at the call site.
struct GitPageTheme {
  huxerui::Color background;
  huxerui::Color surface;
  huxerui::Color text;
  huxerui::Color text_secondary;
  huxerui::Color muted;
  huxerui::Color primary;
  huxerui::Color on_primary;
  huxerui::Color divider;
  huxerui::Color negative;
  huxerui::Color negative_text;
  huxerui::Color success;
  huxerui::Color fail;
  bool dark = false;
};

struct DiffLineView {
  int kind = 0;  // 0 context / 1 added / 2 deleted / 3 marker
  std::string text;
};

// One diff hunk as shown; id is the Lib-Git selection id scoped
// to the FileDiff the staging snapshot came from.
struct DiffHunkView {
  std::uint32_t id = 0;
  std::string header;
  std::vector<DiffLineView> lines;
};

struct GitPageState {
  std::string project_path;
  std::string project_name;
  // App-private data dir; clone staging lives here because
  // /sdcard FUSE refuses the directory rename Lib-Git uses to
  // publish a clone next to its destination.
  std::string data_dir;

  bool busy = false;
  std::string busy_label;
  std::string message;
  bool message_error = false;
  // Probe line for device verification (logcat via app callback).
  std::function<void(const std::string&)> on_probe;
  void Probe(const std::string& event) {
    if (on_probe) on_probe(event);
  }

  bool loaded = false;      // first refresh finished for project
  bool is_repo = false;
  std::string work_dir;
  std::string head_branch;  // display name; "" when detached/none
  bool head_detached = false;
  bool head_unborn = false;
  std::string head_oid;     // full hex, "" when unborn
  std::string upstream;     // display name or ""
  std::string remote_url;   // origin fetch URL or ""
  std::string identity_name;
  std::string identity_email;

  std::vector<git_core::StatusEntry> files;
  std::vector<huxerui::git::BranchInfo> branches;
  std::vector<huxerui::git::CommitSummary> history;
  bool history_exhausted = false;

  int section = 0;  // 0 变更 / 1 历史 / 2 分支 / 3 高级
  // P4-G3: persisted merge/rebase/... operation (conflicts to
  // resolve) and the stash stack, refreshed with the page.
  std::optional<huxerui::git::OperationSnapshot> operation;
  std::vector<huxerui::git::StashInfo> stashes;
  bool stash_include_untracked = false;
  // Two-step confirms for destructive actions (abort discards
  // conflicted work, stash drop is unrecoverable).
  bool confirm_abort = false;
  int confirm_drop_stash = -1;
  // Blame result for one path (HEAD version).
  std::string blame_path;
  std::vector<huxerui::git::BlameHunk> blame_rows;
  bool show_identity = false;
  bool show_commit = false;
  // P4-G2 remote: expandable 远程仓库地址 / 远程分支 sections.
  bool show_remote = false;
  bool show_remote_branches = false;
  // Token vault status for the current remote host.  The token
  // itself is only preloaded into memory right before a transfer
  // (never displayed, never probed/logged).
  bool token_saved = false;
  std::string token_username;
  // OAuth 二期 (GitHub Device Flow): the saved token came from
  // OAuth (meta present in vault), a user-override public
  // client_id may be saved (empty = compiled-in official
  // TieHuxer app id), and an in-flight device authorization
  // (user_code is display material; device_code never leaves
  // the polling coroutine).
  bool token_is_oauth = false;
  // GitHub-slot token status, independent of the remote host:
  // authorization is usable before a remote is set, so the
  // OAuth block and the token line must not read 未保存 just
  // because no remote exists yet (device 2026-12-29: two
  // authorizations looked lost for exactly this reason).
  bool github_token_saved = false;
  bool github_token_is_oauth = false;
  std::string oauth_client_id;
  bool oauth_public_only = false;
  bool oauth_polling = false;
  std::string oauth_user_code;
  std::string oauth_verification_uri;
  // Status line rendered inside the OAuth block itself (the
  // page message row sits below the 提交/推送/拉取 cards, off
  // screen while the remote section is open): requesting /
  // waiting / retrying / success / named failure all land here
  // and stay until the next authorization starts.
  std::string oauth_status;
  bool oauth_status_error = false;
  std::uint64_t oauth_seq = 0;  // cancel/supersede polling
  std::size_t ahead = 0;
  std::size_t behind = 0;
  bool ahead_behind_known = false;
  // SecureStorage service handle, refreshed on every page build
  // (UseService is composable-scoped); refresh/transfers use it
  // when present.
  std::shared_ptr<huxerui::securestorage::SecureStorage> storage;

  // Selected diff (file row or history commit file).
  std::string diff_path;
  std::string diff_title;
  std::vector<DiffLineView> diff_lines;
  std::vector<DiffHunkView> diff_hunks;
  bool diff_truncated = false;
  // Hunk staging (P4-G3): snapshot from the shown FileDiff;
  // valid only for worktree/staged diffs, cleared after use so
  // a stale selection can never be applied twice.
  huxerui::git::StagingSnapshot diff_staging;
  bool diff_staged_side = false;
  // History commit expanded: its changed files.
  std::string history_commit_oid;
  std::vector<std::string> history_commit_files;

  // Lib-Git handles kept across refreshes.  The commit token is
  // the reviewed HEAD/index pair from the last status read; a
  // stale token makes CommitAsync reject, which the page surfaces
  // as "状态已变化，请刷新" rather than committing blind.
  std::optional<huxerui::git::Repository> repo;
  huxerui::git::HeadState head_state;
  huxerui::git::CommitPrecondition commit_token;
  std::shared_ptr<huxerui::git::HistoryCursor> history_cursor;
  std::uint64_t generation = 0;  // drops stale async completions
  // Op serialization (see git_core::OpQueue): writes queue FIFO
  // instead of dropping while busy, refreshes coalesce, and
  // op_seq makes a superseded refresh drop its state writes.
  git_core::OpQueue ops;
  std::uint64_t op_seq = 0;
  struct PendingWrite {
    std::string label;
    std::function<huxerui::Task<void>(
        std::shared_ptr<GitPageState>)>
        work;
  };
  std::deque<PendingWrite> pending_writes;

  void SetMessage(std::string text, bool error) {
    message = std::move(text);
    message_error = error;
  }
  void ResetForProject(std::string path, std::string name) {
    project_path = std::move(path);
    project_name = std::move(name);
    loaded = false;
    is_repo = false;
    work_dir.clear();
    head_branch.clear();
    head_detached = head_unborn = false;
    head_oid.clear();
    upstream.clear();
    remote_url.clear();
    identity_name.clear();
    identity_email.clear();
    files.clear();
    branches.clear();
    history.clear();
    history_exhausted = false;
    section = 0;
    show_identity = show_commit = false;
    show_remote = show_remote_branches = false;
    token_saved = false;
    token_username.clear();
    token_is_oauth = false;
    github_token_saved = false;
    github_token_is_oauth = false;
    ++oauth_seq;  // a project switch cancels in-flight polling
    oauth_polling = false;
    oauth_user_code.clear();
    oauth_verification_uri.clear();
    oauth_status.clear();
    oauth_status_error = false;
    ++oauth_seq;
    ahead = behind = 0;
    ahead_behind_known = false;
    diff_path.clear();
    diff_title.clear();
    diff_lines.clear();
    diff_hunks.clear();
    diff_staging = {};
    operation.reset();
    stashes.clear();
    confirm_abort = false;
    confirm_drop_stash = -1;
    blame_path.clear();
    blame_rows.clear();
    history_commit_oid.clear();
    history_commit_files.clear();
    repo.reset();
    ops.Clear();
    pending_writes.clear();
    busy = false;
    busy_label.clear();
    ++op_seq;
    commit_token = {};
    history_cursor.reset();
    ++generation;
  }
};

std::shared_ptr<GitPageState> MakeGitPageState();

// Kick a refresh for the state's project (discover -> status /
// branches / identity / remotes / history page 1).  Safe to call
// on every drawer open; a busy page ignores re-entry.
void RefreshGitPage(std::shared_ptr<GitPageState> state,
                    huxerui::TaskScope tasks,
                    std::function<void()> bump);

[[huxerui::composable]]
huxerui::View BuildGitPage(const GitPageTheme& theme,
                           std::shared_ptr<GitPageState> state,
                           std::function<void()> bump);

}  // namespace tiehuxer::git_page
