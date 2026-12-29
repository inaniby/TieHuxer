#include "git_core.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <system_error>

namespace tiehuxer::git_core {
namespace {

bool StartsWith(const std::string& text, const char* prefix) {
  const std::string p(prefix);
  return text.size() >= p.size() && text.compare(0, p.size(), p) == 0;
}

}  // namespace

bool IsHiddenPath(const std::string& path) {
  return path == ".git" || StartsWith(path, ".git/") ||
         path == "build" || StartsWith(path, "build/") ||
         path == ".cache" || StartsWith(path, ".cache/") ||
         path == ".tiecode" || StartsWith(path, ".tiecode/");
}

std::string DefaultGitignore() {
  return ".cache\n.tiecode\n/build\n/绳包/安卓基本库\n/绳包/Linux基本库\n"
         "/绳包/网页基本库\n";
}

ChangeKind Classify(const StatusEntry& entry) {
  if (entry.conflicted) return ChangeKind::Conflicted;
  if (entry.untracked) return ChangeKind::Untracked;
  if (entry.deleted && !entry.staged) return ChangeKind::Deleted;
  if (entry.staged && !entry.unstaged) return ChangeKind::Staged;
  return ChangeKind::Modified;
}

const char* ChangeLabel(ChangeKind kind) {
  switch (kind) {
    case ChangeKind::Staged: return "已暂存";
    case ChangeKind::Modified: return "已修改";
    case ChangeKind::Untracked: return "未跟踪";
    case ChangeKind::Deleted: return "已删除";
    case ChangeKind::Conflicted: return "冲突";
  }
  return "已修改";
}

StatusCounts CountStatus(const std::vector<StatusEntry>& entries) {
  StatusCounts counts;
  for (const StatusEntry& e : entries) {
    if (e.ignored || IsHiddenPath(e.path)) continue;
    if (e.conflicted) {
      ++counts.conflicted;
      continue;
    }
    if (e.staged) ++counts.staged;
    if (e.untracked) {
      ++counts.untracked;
    } else if (e.unstaged) {
      ++counts.unstaged;
    }
  }
  return counts;
}

StatusGroups GroupStatus(const std::vector<StatusEntry>& entries) {
  StatusGroups groups;
  for (const StatusEntry& e : entries) {
    if (e.ignored || IsHiddenPath(e.path)) continue;
    if (e.staged && !e.conflicted) groups.staged.push_back(e);
    if (e.unstaged || e.untracked || e.conflicted) {
      groups.worktree.push_back(e);
    }
  }
  const auto by_path = [](const StatusEntry& a, const StatusEntry& b) {
    return a.path < b.path;
  };
  std::sort(groups.staged.begin(), groups.staged.end(), by_path);
  std::sort(groups.worktree.begin(), groups.worktree.end(), by_path);
  return groups;
}

std::string BranchDisplayName(const std::string& reference) {
  const std::string prefix = "refs/heads/";
  if (StartsWith(reference, prefix.c_str())) {
    return reference.substr(prefix.size());
  }
  const std::string remotes = "refs/remotes/";
  if (StartsWith(reference, remotes.c_str())) {
    return reference.substr(remotes.size());
  }
  return reference;
}

std::string HeadBranchName(const std::string& reference) {
  return BranchDisplayName(reference);
}

std::string ShortOid(const std::string& hex) {
  return hex.size() > 8 ? hex.substr(0, 8) : hex;
}

std::string Trim(const std::string& text) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return "";
  const std::size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

std::string ValidateBranchName(const std::string& name) {
  const std::string n = Trim(name);
  if (n.empty()) return "分支名不能为空";
  if (n == "HEAD") return "分支名不能是 HEAD";
  if (n.front() == '-' || n.front() == '/' || n.front() == '.') {
    return "分支名不能以 - / . 开头";
  }
  if (n.back() == '/' || n.back() == '.') {
    return "分支名不能以 / . 结尾";
  }
  if (n.find("..") != std::string::npos ||
      n.find("//") != std::string::npos ||
      n.find("@{") != std::string::npos ||
      n.find("/.") != std::string::npos ||
      n.find(".lock") != std::string::npos) {
    return "分支名包含不允许的组合";
  }
  for (const char c : n) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u < 0x20 || u == 0x7f || c == ' ' || c == '~' || c == '^' ||
        c == ':' || c == '?' || c == '*' || c == '[' || c == '\\') {
      return "分支名包含不允许的字符";
    }
  }
  return "";
}

std::string ValidateCommitMessage(const std::string& message) {
  if (Trim(message).empty()) return "提交说明不能为空";
  return "";
}

std::string ValidateIdentity(const std::string& name,
                             const std::string& email) {
  if (Trim(name).empty()) return "提交者名称不能为空";
  const std::string e = Trim(email);
  const std::size_t at = e.find('@');
  if (at == std::string::npos || at == 0 || at + 1 >= e.size() ||
      e.find(' ') != std::string::npos ||
      e.find('@', at + 1) != std::string::npos) {
    return "提交者邮箱格式不正确";
  }
  return "";
}

std::string FormatCommitTime(long long unix_seconds) {
  if (unix_seconds <= 0) return "";
  const std::time_t t = static_cast<std::time_t>(unix_seconds);
  std::tm local{};
#if defined(_WIN32)
  localtime_s(&local, &t);
#else
  localtime_r(&t, &local);
#endif
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d",
                local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                local.tm_hour, local.tm_min);
  return buffer;
}

bool OpQueue::RequestRefresh() {
  if (busy) {
    refresh_pending = true;
    return false;
  }
  busy = true;
  return true;
}

bool OpQueue::RequestWrite(const std::string& label) {
  if (busy) {
    queued_write_labels.push_back(label);
    return false;
  }
  busy = true;
  return true;
}

OpQueue::Next OpQueue::Advance(std::string* label) {
  if (!queued_write_labels.empty()) {
    if (label) *label = queued_write_labels.front();
    queued_write_labels.erase(queued_write_labels.begin());
    return Next::Write;
  }
  if (refresh_pending) {
    refresh_pending = false;
    return Next::Refresh;
  }
  busy = false;
  return Next::Done;
}

void OpQueue::Clear() {
  busy = false;
  refresh_pending = false;
  queued_write_labels.clear();
}

// ---- P4-G2 remote ----

namespace {

// "https://host/path" -> {"https", "host/path"}; no scheme -> {"", url}.
struct UrlParts {
  std::string scheme;
  std::string rest;  // after "://"
};
UrlParts SplitUrl(const std::string& url) {
  const std::size_t pos = url.find("://");
  if (pos == std::string::npos) return {"", url};
  return {url.substr(0, pos), url.substr(pos + 3)};
}

std::string AuthorityOf(const std::string& rest) {
  const std::size_t slash = rest.find('/');
  return slash == std::string::npos ? rest : rest.substr(0, slash);
}

}  // namespace

std::string ValidateRemoteUrl(const std::string& url) {
  const std::string u = Trim(url);
  if (u.empty()) return "远程地址不能为空";
  if (u.find_first_of(" \t\r\n") != std::string::npos) {
    return "远程地址不能包含空格";
  }
  // scp-like SSH form git@github.com:owner/repo.git
  const std::size_t at = u.find('@');
  const std::size_t colon = u.find(':');
  if (at != std::string::npos && colon != std::string::npos &&
      at < colon && u.find("://") == std::string::npos) {
    return "SSH 地址暂不支持，请用 HTTPS 地址加访问令牌";
  }
  const UrlParts parts = SplitUrl(u);
  if (parts.scheme.empty()) {
    if (u.front() == '/') return "";  // local absolute path
    return "地址须以 https:// 或 file:// 开头（本地仓库可用绝对路径）";
  }
  if (parts.scheme == "ssh" || parts.scheme == "git+ssh") {
    return "SSH 地址暂不支持，请用 HTTPS 地址加访问令牌";
  }
  if (parts.scheme == "git") {
    return "git:// 协议暂不支持，请用 HTTPS 地址";
  }
  if (parts.scheme == "file") {
    if (parts.rest.empty() || parts.rest.front() != '/') {
      return "file:// 地址须是绝对路径，如 file:///sdcard/repo.git";
    }
    return "";
  }
  if (parts.scheme != "https" && parts.scheme != "http") {
    return "不支持的地址协议：" + parts.scheme;
  }
  const std::string authority = AuthorityOf(parts.rest);
  if (authority.empty()) return "远程地址缺少主机名";
  if (authority.find('@') != std::string::npos) {
    return "地址里不要带账号或令牌，令牌填在下方令牌框（安全存储）";
  }
  const std::size_t slash = parts.rest.find('/');
  if (slash == std::string::npos || slash + 1 >= parts.rest.size()) {
    return "远程地址缺少仓库路径";
  }
  return "";
}

bool RemoteNeedsCredential(const std::string& url) {
  const UrlParts parts = SplitUrl(Trim(url));
  return parts.scheme == "https" || parts.scheme == "http";
}

std::string RemoteHost(const std::string& url) {
  const UrlParts parts = SplitUrl(Trim(url));
  if (parts.scheme != "https" && parts.scheme != "http") return "";
  std::string authority = AuthorityOf(parts.rest);
  const std::size_t at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  const std::size_t port = authority.rfind(':');
  if (port != std::string::npos) authority = authority.substr(0, port);
  return authority;
}

std::string SanitizeRemoteUrl(const std::string& url) {
  const UrlParts parts = SplitUrl(url);
  if (parts.scheme.empty()) return url;
  const std::string authority = AuthorityOf(parts.rest);
  const std::size_t at = authority.rfind('@');
  if (at == std::string::npos) return url;
  return parts.scheme + "://" + authority.substr(at + 1) +
         parts.rest.substr(authority.size());
}

std::string CloneDirName(const std::string& url) {
  std::string u = Trim(url);
  while (!u.empty() && u.back() == '/') u.pop_back();
  const std::size_t slash = u.rfind('/');
  std::string name =
      slash == std::string::npos ? u : u.substr(slash + 1);
  const std::size_t colon = name.rfind(':');
  if (colon != std::string::npos) name = name.substr(colon + 1);
  const std::string suffix = ".git";
  if (name.size() > suffix.size() &&
      name.compare(name.size() - suffix.size(), suffix.size(),
                   suffix) == 0) {
    name = name.substr(0, name.size() - suffix.size());
  }
  if (name == "." || name == "..") return "";
  for (const char c : name) {
    if (c == '/' || c == '\\') return "";
  }
  return name;
}

std::string ValidateToken(const std::string& token) {
  const std::string t = Trim(token);
  if (t.empty()) return "令牌不能为空";
  if (t.find_first_of(" \t\r\n") != std::string::npos) {
    return "令牌不能包含空格";
  }
  return "";
}

std::string TransferProgressText(int phase, std::size_t completed,
                                 std::size_t total, std::size_t bytes) {
  const char* label = "正在传输…";
  switch (phase) {
    case 0: label = "排队等待…"; break;
    case 1: label = "正在连接远程…"; break;
    case 2: label = "正在接收…"; break;
    case 3: label = "正在打包…"; break;
    case 4: label = "正在发送…"; break;
    case 5: label = "正在更新引用…"; break;
    case 6: label = "正在检出文件…"; break;
    case 7: label = "等待凭据…"; break;
    case 8: label = "正在停止…"; break;
    case 9: label = "传输完成"; break;
    case 10: label = "正在读取凭据…"; break;
    default: break;
  }
  std::string text(label);
  if (total > 0 && (phase == 2 || phase == 4)) {
    const std::size_t pct =
        completed >= total ? 100 : completed * 100 / total;
    text += " " + std::to_string(pct) + "%（" +
            std::to_string(completed) + "/" + std::to_string(total) +
            "）";
  }
  if (bytes > 0) {
    char buffer[64];
    if (bytes >= 1024 * 1024) {
      std::snprintf(buffer, sizeof(buffer), " %.1f MB",
                    static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024) {
      std::snprintf(buffer, sizeof(buffer), " %.1f KB",
                    static_cast<double>(bytes) / 1024.0);
    } else {
      std::snprintf(buffer, sizeof(buffer), " %zu B", bytes);
    }
    text += buffer;
  }
  return text;
}

std::string AheadBehindText(std::size_t ahead, std::size_t behind) {
  if (ahead == 0 && behind == 0) return "与远程一致";
  std::string text;
  if (ahead > 0) text += "领先 " + std::to_string(ahead);
  if (behind > 0) {
    if (!text.empty()) text += " · ";
    text += "落后 " + std::to_string(behind);
  }
  return text;
}

OutcomeText PushOutcomeText(const std::string& branch, int status,
                            const std::string& diagnostic) {
  switch (status) {
    case 0:
      return {"已推送 " + branch + " 到远程", false};
    case 1:
      return {"远程已是最新，无需推送", false};
    case 2:
      return {"推送被远程拒绝（远程有新提交，请先拉取）" +
                  (diagnostic.empty() ? std::string()
                                      : "：" + diagnostic),
              true};
    case 3:
      return {"推送未执行", true};
    default:
      return {"推送结果未知，请获取远程更新后核对", true};
  }
}

bool CopyTree(const std::string& source, const std::string& dest,
              std::string& error) {
  namespace fs = std::filesystem;
  const fs::path src(source);
  const fs::path dst(dest);
  std::error_code ec;
  if (!fs::is_directory(src, ec)) {
    error = "克隆暂存目录不存在";
    return false;
  }
  if (fs::exists(dst, ec)) {
    error = "目录已存在：" + dest;
    return false;
  }
  auto fail = [&](const std::string& what,
                  const std::error_code& code) {
    error = what + "：" + code.message();
    std::error_code ignored;
    fs::remove_all(dst, ignored);
    return false;
  };
  if (!fs::create_directories(dst, ec) && ec) {
    return fail("无法创建目录 " + dest, ec);
  }
  fs::recursive_directory_iterator it(src, ec);
  if (ec) return fail("无法读取克隆内容", ec);
  for (const auto& entry : it) {
    // lexically_relative, not fs::relative: the latter resolves
    // symlinks, turning link.txt -> seed.txt into a self-loop
    // symlink named seed.txt at the destination.
    const fs::path rel = entry.path().lexically_relative(src);
    if (rel.empty()) return fail("无法读取克隆内容", ec);
    const fs::path target = dst / rel;
    if (entry.is_symlink(ec)) {
      const fs::path link = fs::read_symlink(entry.path(), ec);
      if (ec) return fail("无法读取链接 " + rel.string(), ec);
      fs::create_symlink(link, target, ec);
      if (ec) {
        // Shared storage refuses symlinks; copy the content the
        // link points at instead of failing the whole clone.
        ec.clear();
        if (!fs::copy_file(entry.path(), target, ec) && ec) {
          return fail("无法复制 " + rel.string(), ec);
        }
      }
    } else if (entry.is_directory(ec)) {
      if (!fs::create_directories(target, ec) && ec) {
        return fail("无法创建目录 " + rel.string(), ec);
      }
    } else if (entry.is_regular_file(ec)) {
      if (!fs::copy_file(entry.path(), target, ec) && ec) {
        return fail("无法复制 " + rel.string(), ec);
      }
      std::error_code ignored;
      fs::permissions(target, entry.status(ignored).permissions(),
                      fs::perm_options::replace, ignored);
    }
    // Other types (fifo/socket/device) never belong in a clone.
  }
  return true;
}

// ---- P4-G3 advanced ----

std::string OperationKindLabel(int kind) {
  switch (kind) {
    case 0:
      return "合并";
    case 1:
      return "变基";
    case 2:
      return "拣选提交";
    case 3:
      return "还原提交";
    default:
      return "Git 操作";
  }
}

OutcomeText IntegrationOutcomeText(const std::string& action_label,
                                   bool succeeded,
                                   bool has_operation,
                                   std::size_t conflict_count,
                                   const std::string& commit_short,
                                   const std::string& diagnostic) {
  if (has_operation) {
    return {action_label + "产生冲突（" +
                std::to_string(conflict_count) +
                " 个文件），请在「高级」页解决后继续，或中止恢复",
            true};
  }
  if (succeeded) {
    return {commit_short.empty()
                ? action_label + "已完成"
                : action_label + "已完成（" + commit_short + "）",
            false};
  }
  return {diagnostic.empty() ? action_label + "失败" : diagnostic,
          true};
}

std::string ConflictShapeText(bool has_base, bool has_ours,
                              bool has_theirs) {
  (void)has_base;
  if (has_ours && has_theirs) return "双方都修改了此文件";
  if (!has_ours && has_theirs) return "我方已删除、对方修改了此文件";
  if (has_ours && !has_theirs) return "对方已删除、我方修改了此文件";
  return "双方都删除了此文件";
}

std::string StashLabel(std::size_t index,
                       const std::string& message) {
  return "stash@{" + std::to_string(index) + "} · " +
         (Trim(message).empty() ? std::string("（无说明）")
                                : Trim(message));
}

std::string BlameLineText(std::size_t first_line,
                          std::size_t line_count,
                          const std::string& commit_short,
                          const std::string& author) {
  std::string text = "第 " + std::to_string(first_line);
  if (line_count > 1) {
    text += "–" + std::to_string(first_line + line_count - 1);
  }
  text += " 行 · " + commit_short;
  if (!author.empty()) text += " · " + author;
  return text;
}

const char* HunkStageLabel(bool staged_side) {
  return staged_side ? "取消暂存此块" : "暂存此块";
}

}  // namespace tiehuxer::git_core
