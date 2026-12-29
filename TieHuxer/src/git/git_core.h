#pragma once

// TieHuxer P4-G1 Git local: pure presentation/validation logic for
// the right-drawer Git page (src/git/git_page.*).  No Lib-Git or
// HuxerUI dependency so tests/git_tests.cpp host-tests it directly.
// The engine is the official Lib-Git (fafac0d); this layer only
// classifies what the page shows and validates what it sends.

#include <cstddef>
#include <string>
#include <vector>

namespace tiehuxer::git_core {

// Mirror of the fields of huxerui::git::FileStatus the page uses.
struct StatusEntry {
  std::string path;
  bool staged = false;
  bool unstaged = false;
  bool untracked = false;
  bool ignored = false;
  bool conflicted = false;
  bool deleted = false;
};

// Paths that never belong in the change list even when the project
// has no .gitignore yet: the repository itself plus TieHuxer build
// outputs (original template .gitignore covers .cache/.tiecode/
// /build; see reference/INVENTORY.md §4).
bool IsHiddenPath(const std::string& path);

// .gitignore written on 初始化 when the project has none (original
// template lines; the rope-library line is project-type specific,
// so the generic form keeps both basic-library dirs out).
std::string DefaultGitignore();

enum class ChangeKind { Staged, Modified, Untracked, Deleted, Conflicted };

ChangeKind Classify(const StatusEntry& entry);
const char* ChangeLabel(ChangeKind kind);

struct StatusCounts {
  std::size_t staged = 0;
  std::size_t unstaged = 0;  // modified + deleted (tracked)
  std::size_t untracked = 0;
  std::size_t conflicted = 0;
  std::size_t Total() const {
    return staged + unstaged + untracked + conflicted;
  }
};

// Counts over visible (non-hidden, non-ignored) entries.  A file
// both staged and unstaged counts in both, matching git status.
StatusCounts CountStatus(const std::vector<StatusEntry>& entries);

// Visible entries split for display: staged group first, then the
// worktree group; each group sorted by path.  A both-sides file
// appears in both groups (stage/unstage act per side).
struct StatusGroups {
  std::vector<StatusEntry> staged;
  std::vector<StatusEntry> worktree;
};
StatusGroups GroupStatus(const std::vector<StatusEntry>& entries);

// "refs/heads/feature/x" -> "feature/x"; other refs unchanged.
std::string BranchDisplayName(const std::string& reference);
// HEAD reference -> branch name; detached/unborn handled by caller
// kind, this only strips the prefix.  "" stays "".
std::string HeadBranchName(const std::string& reference);

std::string ShortOid(const std::string& hex);  // first 8 chars

// Branch name validation mirroring git check-ref-format's rules
// that matter for a typed name.  Returns "" when valid, else a
// Chinese reason for inline display.
std::string ValidateBranchName(const std::string& name);

// Commit message: trimmed non-empty.  Returns "" when valid.
std::string ValidateCommitMessage(const std::string& message);
std::string Trim(const std::string& text);

// Identity: name non-empty, email contains '@' with text both
// sides and no spaces.  Returns "" when valid.
std::string ValidateIdentity(const std::string& name,
                             const std::string& email);

// "2026-12-21 18:40" in local time from unix seconds; "" for <=0.
std::string FormatCommitTime(long long unix_seconds);

// Operation serialization for the Git page (device 2026-12-21/22:
// identity intermittently showed 未初始化 and saves did not land).
// Refresh/write coroutines used to run concurrently: a refresh
// started before 初始化 could finish after it and overwrite
// is_repo/repo with its stale repo=0 result, and a write tapped
// while busy was silently dropped.  Policy: one op at a time
// (a write includes its trailing refresh); writes queue FIFO and
// are never dropped; refresh requests while busy coalesce into
// one trailing refresh.
struct OpQueue {
  bool busy = false;
  bool refresh_pending = false;
  std::vector<std::string> queued_write_labels;

  // True: caller starts the drain loop now.  False: coalesced.
  bool RequestRefresh();
  // True: caller starts the drain loop with this write now.
  // False: queued FIFO behind the running op.
  bool RequestWrite(const std::string& label);
  // A trailing refresh is about to run; it satisfies any refresh
  // requested while the write was in flight.
  void SatisfyRefresh() { refresh_pending = false; }
  enum class Next { Done, Refresh, Write };
  // Current op (write + trailing refresh, or refresh) finished:
  // what runs next.  Done clears busy.
  Next Advance(std::string* label);
  void Clear();
};

// ---- P4-G2 remote ----

// Remote URL validation for the 远程仓库地址 / 克隆 fields.
// Accepted: https://host/path, http://host/path, file:///abs/path
// and plain absolute local paths (/sdcard/...).  SSH forms are
// rejected plainly (Lib-Git build has SSH off; token over HTTPS is
// the G2 credential route).  Embedded credentials
// (https://user:token@host) are rejected: the token belongs in
// SecureStorage, never in .git/config or a displayed URL.
// Returns "" when valid, else a Chinese reason.
std::string ValidateRemoteUrl(const std::string& url);

// True for https/http URLs (credential may be asked); false for
// file:// and local paths.
bool RemoteNeedsCredential(const std::string& url);

// Host part of an https/http URL ("github.com"), "" otherwise.
// Used as the SecureStorage key suffix so tokens stay per-host.
std::string RemoteHost(const std::string& url);

// Display form with any userinfo stripped (defense in depth: a
// remote configured elsewhere may embed credentials; the page
// must never echo them).
std::string SanitizeRemoteUrl(const std::string& url);

// Directory name a clone lands in: last path segment without a
// trailing ".git"; "" when nothing usable remains.
std::string CloneDirName(const std::string& url);

// Token field validation: trimmed non-empty, no whitespace.
// Returns "" when valid.  The token itself is never logged.
std::string ValidateToken(const std::string& token);

// Transfer progress line for the busy label, from Lib-Git
// TransferSnapshot counters mirrored as plain values.
// phase: 0 Queued 1 Connecting 2 Receiving 3 Packing 4 Sending
// 5 UpdatingReferences 6 CheckingOut 7 AwaitingAuthentication
// 8 Stopping 9 Finished 10 ResolvingCredentials (enum order).
std::string TransferProgressText(int phase, std::size_t completed,
                                 std::size_t total, std::size_t bytes);

// Ahead/behind summary vs upstream for the 远程分支 row value.
std::string AheadBehindText(std::size_t ahead, std::size_t behind);

// Push per-ref status summary.  status mirrors Lib-Git
// RefPushStatus order: 0 Updated 1 UpToDate 2 Rejected
// 3 NotAttempted 4 Unknown.  Returns {text, is_error}.
struct OutcomeText {
  std::string text;
  bool error = false;
};
OutcomeText PushOutcomeText(const std::string& branch, int status,
                            const std::string& diagnostic);

// Recursive copy of a cloned tree into its final home.  Lib-Git
// publishes a clone by renaming a staging directory next to the
// destination; Android shared storage (/sdcard FUSE) refuses
// directory rename with EPERM ("Publish cloned repository:
// Operation not permitted", device 2026-12-22), so the page
// clones into app-private staging and copies file by file.
// Destination must not exist.  On failure the partial destination
// is removed and `error` carries the reason; symlinks are
// recreated, falling back to copying the target's content when
// the destination filesystem refuses links.
bool CopyTree(const std::string& source, const std::string& dest,
              std::string& error);

// ---- P4-G3 advanced: merge/rebase/conflict/stash/blame/hunk ----

// Operation kind mirrors Lib-Git OperationKind order:
// 0 Merge 1 Rebase 2 CherryPick 3 Revert 4 Other.
std::string OperationKindLabel(int kind);

// Integration (merge/rebase/continue/skip) result line.  A
// conflicting integration is not a plain failure: it leaves a
// persisted operation the conflict UI can resolve or abort, so
// the text says so and `error` stays true (attention needed).
// commit_short is the resulting commit's short oid or "".
OutcomeText IntegrationOutcomeText(const std::string& action_label,
                                   bool succeeded,
                                   bool has_operation,
                                   std::size_t conflict_count,
                                   const std::string& commit_short,
                                   const std::string& diagnostic);

// Conflict shape from the three index stages' presence.
std::string ConflictShapeText(bool has_base, bool has_ours,
                              bool has_theirs);

// Stash row label: "stash@{0} · 说明" (empty message -> 无说明).
std::string StashLabel(std::size_t index, const std::string& message);

// Blame range line: "第 3–5 行 · abc12345 · 作者".
std::string BlameLineText(std::size_t first_line,
                          std::size_t line_count,
                          const std::string& commit_short,
                          const std::string& author);

// Hunk staging button label for the diff view.
const char* HunkStageLabel(bool staged_side);

}  // namespace tiehuxer::git_core
