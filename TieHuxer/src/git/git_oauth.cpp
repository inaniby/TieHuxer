#include "git_oauth.h"

#include "../core/plugin_json.h"

namespace tiehuxer::git_oauth {
namespace {

using core::plugin::Json;
using core::plugin::ParseJson;
using core::plugin::SerializeJson;

std::string Trim(const std::string& text) {
  const std::size_t begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return "";
  const std::size_t end = text.find_last_not_of(" \t\r\n");
  return text.substr(begin, end - begin + 1);
}

// application/x-www-form-urlencoded component encoding.
std::string FormEncode(const std::string& value) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : value) {
    const bool unreserved = (c >= 'A' && c <= 'Z') ||
                            (c >= 'a' && c <= 'z') ||
                            (c >= '0' && c <= '9') || c == '-' ||
                            c == '_' || c == '.' || c == '~';
    if (unreserved) {
      out += static_cast<char>(c);
    } else if (c == ' ') {
      out += '+';
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 0xF];
    }
  }
  return out;
}

std::string FormBody(
    std::initializer_list<std::pair<const char*, std::string>>
        fields) {
  std::string body;
  for (const auto& [key, value] : fields) {
    if (!body.empty()) body += '&';
    body += key;
    body += '=';
    body += FormEncode(value);
  }
  return body;
}

const Json* Field(const Json& object, const char* key) {
  const Json* value = object.Find(key);
  return value;
}

std::string StringField(const Json& object, const char* key) {
  const Json* value = Field(object, key);
  return value && value->IsString() ? value->str : "";
}

std::int64_t IntField(const Json& object, const char* key,
                      std::int64_t fallback) {
  const Json* value = Field(object, key);
  if (value && value->IsInt()) return value->integer;
  if (value && value->IsNumber())
    return static_cast<std::int64_t>(value->number);
  return fallback;
}

// Named Chinese text for GitHub OAuth error codes.  The raw code
// stays in the message for diagnosis; it never contains secrets.
std::string NamedError(const std::string& code,
                       const std::string& description) {
  std::string text;
  if (code == "access_denied") {
    text = "已在 GitHub 拒绝授权";
  } else if (code == "expired_token") {
    text = "授权码已过期，请重新开始授权";
  } else if (code == "incorrect_device_code") {
    text = "授权码无效，请重新开始授权";
  } else if (code == "incorrect_client_credentials") {
    text = "Client ID 不正确，请核对 GitHub OAuth App 设置";
  } else if (code == "device_flow_disabled") {
    text = "该 OAuth App 未开启 Device Flow，请在 GitHub 应用设置中启用";
  } else if (code == "unsupported_grant_type") {
    text = "GitHub 不支持此授权方式";
  } else if (code == "bad_refresh_token") {
    text = "GitHub 授权已失效，请重新授权";
  } else if (code.empty()) {
    text = "GitHub 返回了无法识别的响应";
  } else {
    text = "GitHub 授权失败（" + code + "）";
  }
  if (!description.empty() && code != "access_denied" &&
      code != "expired_token") {
    text += "：" + description;
  }
  return text;
}

}  // namespace

std::string ResolveClientId(const std::string& typed,
                            const std::string& saved) {
  const std::string typed_id = Trim(typed);
  if (!typed_id.empty()) return typed_id;
  const std::string saved_id = Trim(saved);
  if (!saved_id.empty()) return saved_id;
  return kDefaultClientId;
}

std::string ValidateClientId(const std::string& client_id) {
  const std::string id = Trim(client_id);
  if (id.empty()) return "Client ID 不能为空";
  if (id.find_first_of(" \t\r\n") != std::string::npos)
    return "Client ID 不能包含空格";
  return "";
}

FormRequest BuildDeviceCodeRequest(const std::string& client_id,
                                   const std::string& scope) {
  return {kDeviceCodeUrl,
          FormBody({{"client_id", Trim(client_id)},
                    {"scope", scope}})};
}

FormRequest BuildTokenPollRequest(const std::string& client_id,
                                  const std::string& device_code) {
  return {kAccessTokenUrl,
          FormBody({{"client_id", Trim(client_id)},
                    {"device_code", device_code},
                    {"grant_type", kGrantTypeDeviceCode}})};
}

FormRequest BuildRefreshRequest(const std::string& client_id,
                                const std::string& refresh_token) {
  return {kAccessTokenUrl,
          FormBody({{"client_id", Trim(client_id)},
                    {"grant_type", "refresh_token"},
                    {"refresh_token", refresh_token}})};
}

DeviceCodeResult ParseDeviceCodeResponse(const std::string& body) {
  DeviceCodeResult result;
  const auto parsed = ParseJson(body);
  if (!parsed.ok || !parsed.value.IsObject()) {
    result.error = "GitHub 返回了无法识别的响应";
    return result;
  }
  const Json& object = parsed.value;
  const std::string error = StringField(object, "error");
  if (!error.empty()) {
    result.error =
        NamedError(error, StringField(object, "error_description"));
    return result;
  }
  DeviceCode code;
  code.device_code = StringField(object, "device_code");
  code.user_code = StringField(object, "user_code");
  code.verification_uri = StringField(object, "verification_uri");
  code.expires_in = IntField(object, "expires_in", 0);
  code.interval = IntField(object, "interval", 5);
  if (code.device_code.empty() || code.user_code.empty() ||
      code.verification_uri.empty() || code.expires_in <= 0) {
    result.error = "GitHub 授权响应缺少必要字段";
    return result;
  }
  if (code.interval < 1) code.interval = 1;
  result.ok = true;
  result.value = std::move(code);
  return result;
}

PollResult ParseTokenResponse(const std::string& body) {
  PollResult result;
  const auto parsed = ParseJson(body);
  if (!parsed.ok || !parsed.value.IsObject()) {
    result.error = "GitHub 返回了无法识别的响应";
    result.retryable = true;
    return result;
  }
  const Json& object = parsed.value;
  const std::string error = StringField(object, "error");
  if (!error.empty()) {
    if (error == "authorization_pending") {
      result.outcome = PollOutcome::Pending;
    } else if (error == "slow_down") {
      result.outcome = PollOutcome::SlowDown;
    } else if (error == "access_denied") {
      result.outcome = PollOutcome::Denied;
      result.error = NamedError(error, "");
    } else if (error == "expired_token") {
      result.outcome = PollOutcome::Expired;
      result.error = NamedError(error, "");
    } else {
      result.outcome = PollOutcome::Failed;
      result.error = NamedError(
          error, StringField(object, "error_description"));
    }
    return result;
  }
  TokenGrant grant;
  grant.access_token = StringField(object, "access_token");
  grant.token_type = StringField(object, "token_type");
  grant.scope = StringField(object, "scope");
  grant.expires_in = IntField(object, "expires_in", 0);
  grant.refresh_token = StringField(object, "refresh_token");
  grant.refresh_expires_in =
      IntField(object, "refresh_token_expires_in", 0);
  if (grant.access_token.empty()) {
    result.error = "GitHub 授权响应缺少访问令牌";
    result.retryable = true;
    return result;
  }
  result.outcome = PollOutcome::Authorized;
  result.grant = std::move(grant);
  return result;
}

PollSession StartPollSession(const DeviceCode& code,
                             std::int64_t now) {
  PollSession session;
  session.interval = code.interval < 1 ? 1 : code.interval;
  session.deadline = now + code.expires_in;
  // First poll only after one interval (GitHub rate-limits
  // faster polling with slow_down).
  session.next_poll_at = now + session.interval;
  return session;
}

std::int64_t PollSession::WaitSeconds(std::int64_t now) const {
  if (now >= deadline) return -1;
  if (next_poll_at <= now) return 0;
  const std::int64_t wait = next_poll_at - now;
  // Never sleep past the deadline: wake to report expiry.
  return wait < deadline - now ? wait : deadline - now;
}

bool PollSession::OnOutcome(PollOutcome outcome, std::int64_t now) {
  switch (outcome) {
    case PollOutcome::Pending:
      break;
    case PollOutcome::SlowDown:
      interval += 5;
      break;
    default:
      return false;
  }
  if (now >= deadline) return false;
  next_poll_at = now + interval;
  return next_poll_at < deadline;
}

PollStep StepPoll(PollSession& session,
                  const std::string& transport_error,
                  const std::string& body, std::int64_t now,
                  int transport_failures) {
  PollStep step;
  step.transport_failures = transport_failures;
  if (now >= session.deadline) {
    step.result.outcome = PollOutcome::Expired;
    step.result.error = "授权码已过期，请重新开始授权";
    step.status = step.result.error;
    return step;
  }
  if (transport_error.empty()) {
    step.result = ParseTokenResponse(body);
  }
  const bool retryable =
      !transport_error.empty() || step.result.retryable;
  if (retryable) {
    const std::string cause = transport_error.empty()
                                  ? step.result.error
                                  : transport_error;
    const int failures = transport_failures + 1;
    step.transport_failures = failures;
    // Backoff: interval, 2x, 4x, then capped at 30s; a retry
    // that cannot start before the deadline ends the flow with
    // the last cause named, never a silent reset.
    std::int64_t backoff =
        session.interval << (failures - 1 < 2 ? failures - 1 : 2);
    if (backoff > 30) backoff = 30;
    if (backoff < session.interval) backoff = session.interval;
    if (now + backoff >= session.deadline) {
      step.result.outcome = PollOutcome::Failed;
      step.result.error =
          "网络异常，授权未完成（已重试 " +
          std::to_string(failures) + " 次）：" + cause +
          "，请重新开始授权";
      step.status = step.result.error;
      return step;
    }
    session.next_poll_at = now + backoff;
    step.action = PollAction::Continue;
    step.status = "网络异常，正在重试（第 " +
                  std::to_string(failures) + " 次）：" + cause;
    return step;
  }
  step.transport_failures = 0;
  if (step.result.outcome == PollOutcome::Authorized) {
    step.action = PollAction::Authorized;
    step.status = "GitHub 授权成功，正在保存令牌…";
    return step;
  }
  if (step.result.outcome == PollOutcome::Pending ||
      step.result.outcome == PollOutcome::SlowDown) {
    if (!session.OnOutcome(step.result.outcome, now)) {
      step.result.outcome = PollOutcome::Expired;
      step.result.error = "授权码已过期，请重新开始授权";
      step.status = step.result.error;
      return step;
    }
    step.action = PollAction::Continue;
    step.status = "等待授权中…（授权后自动保存令牌）";
    return step;
  }
  // Denied / Expired / named Failed: terminal, reason on screen.
  step.status = step.result.error.empty()
                    ? "GitHub 授权失败，请重新开始授权"
                    : step.result.error;
  if (step.result.error.empty()) step.result.error = step.status;
  return step;
}

std::string SerializeTokenMeta(const TokenMeta& meta) {
  Json object = Json::Object();
  object.Set("kind", Json::String(meta.kind));
  object.Set("scope", Json::String(meta.scope));
  object.Set("obtained_at", Json::Int(meta.obtained_at));
  object.Set("expires_in", Json::Int(meta.expires_in));
  if (!meta.refresh_token.empty())
    object.Set("refresh_token", Json::String(meta.refresh_token));
  return SerializeJson(object);
}

bool ParseTokenMeta(const std::string& text, TokenMeta& meta) {
  const auto parsed = ParseJson(text);
  if (!parsed.ok || !parsed.value.IsObject()) return false;
  TokenMeta out;
  out.kind = StringField(parsed.value, "kind");
  out.scope = StringField(parsed.value, "scope");
  out.obtained_at = IntField(parsed.value, "obtained_at", 0);
  out.expires_in = IntField(parsed.value, "expires_in", 0);
  out.refresh_token = StringField(parsed.value, "refresh_token");
  if (out.kind.empty()) return false;
  meta = std::move(out);
  return true;
}

bool MetaExpired(const TokenMeta& meta, std::int64_t now_unix) {
  if (meta.expires_in <= 0 || meta.obtained_at <= 0) return false;
  return now_unix + 60 >= meta.obtained_at + meta.expires_in;
}

}  // namespace tiehuxer::git_oauth
