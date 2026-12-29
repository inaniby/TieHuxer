#pragma once

// TieHuxer Git OAuth 二期: GitHub Device Flow (RFC 8628) pure
// protocol logic.  No HuxerUI / HTTP dependency: the page builds
// requests here, sends them through Core HttpClient, and feeds
// response bodies back for parsing, so tests/git_tests.cpp
// host-tests the whole flow against mock endpoint bodies.
//
// Why Device Flow: no client secret ever ships in the app (the
// OAuth App's client_id is a public identifier; the official
// TieHuxer app's id is compiled in as the default below and the
// user may override it with their own OAuth App's id), no custom
// URL scheme / deep-link registration, and the user authorizes
// on github.com in their own browser session.  The obtained
// access token lands in the same SecureStorage slot as a manual
// PAT (git-token:<host>), so transfers need no second path.
//
// Tokens are secrets: nothing here logs, and parse results carry
// the token only in the success struct for the caller to vault.

#include <cstdint>
#include <string>

namespace tiehuxer::git_oauth {

// GitHub endpoints (github.com only this phase; GHES device flow
// lives under https://<host>/login/... and is out of scope).
inline constexpr const char* kDeviceCodeUrl =
    "https://github.com/login/device/code";
inline constexpr const char* kAccessTokenUrl =
    "https://github.com/login/oauth/access_token";
inline constexpr const char* kGrantTypeDeviceCode =
    "urn:ietf:params:oauth:grant-type:device_code";

// Official TieHuxer OAuth App (Device Flow enabled, no client
// secret generated).  client_id is a public identifier, safe to
// compile in; it only names the app on GitHub's consent page.
// Users may override it by filling their own OAuth App's id.
inline constexpr const char* kDefaultClientId =
    "Ov23liyL0W1FBMm4LzPQ";

// Effective client_id: what the user typed wins, then the
// vaulted override from a previous authorization, then the
// compiled-in official default (so authorization works with
// the field left empty).
std::string ResolveClientId(const std::string& typed,
                            const std::string& saved);

// Minimal scopes: repo = private+public read/write (what push
// needs); public_repo = public only.  Nothing else is requested
// (no user/workflow/delete scopes).
inline constexpr const char* kScopeRepo = "repo";
inline constexpr const char* kScopePublicRepo = "public_repo";

// HTTPS git username paired with an OAuth token (GitHub accepts
// this literal; the token identifies the account).
inline constexpr const char* kGitUsername = "x-access-token";

struct FormRequest {
  std::string url;
  std::string body;  // application/x-www-form-urlencoded
};

// client_id validation: trimmed, no whitespace.  "" when valid.
// A client_id is public, but it is still never probed/logged.
std::string ValidateClientId(const std::string& client_id);

// POST /login/device/code body: client_id + scope.
FormRequest BuildDeviceCodeRequest(const std::string& client_id,
                                   const std::string& scope);

// POST /login/oauth/access_token (device_code grant) body.
FormRequest BuildTokenPollRequest(const std::string& client_id,
                                  const std::string& device_code);

// POST /login/oauth/access_token (refresh_token grant) body.
// Only for expiring-token OAuth Apps; plain device-flow tokens
// do not expire and never carry a refresh token.
FormRequest BuildRefreshRequest(const std::string& client_id,
                                const std::string& refresh_token);

struct DeviceCode {
  std::string device_code;       // secret-ish: never display/log
  std::string user_code;         // shown to the user to type
  std::string verification_uri;  // https://github.com/login/device
  std::int64_t expires_in = 0;   // seconds
  std::int64_t interval = 5;     // min poll interval, seconds
};

struct DeviceCodeResult {
  bool ok = false;
  DeviceCode value;
  std::string error;  // named Chinese reason when !ok
};

// Parses a device/code response body (JSON, Accept:
// application/json).  Error bodies ({"error": ...}) and malformed
// bodies become named failures, never a half-filled DeviceCode.
DeviceCodeResult ParseDeviceCodeResponse(const std::string& body);

enum class PollOutcome {
  Pending,    // authorization_pending: keep polling
  SlowDown,   // slow_down: interval += 5s, keep polling
  Authorized, // access_token present
  Denied,     // access_denied: user refused
  Expired,    // expired_token: restart the flow
  Failed,     // any other named error
};

struct TokenGrant {
  std::string access_token;
  std::string token_type;  // "bearer"
  std::string scope;       // granted scope string as returned
  std::int64_t expires_in = 0;        // 0 = does not expire
  std::string refresh_token;          // "" when not expiring
  std::int64_t refresh_expires_in = 0;
};

struct PollResult {
  PollOutcome outcome = PollOutcome::Failed;
  TokenGrant grant;    // valid when outcome == Authorized
  std::string error;   // named Chinese reason for Denied/Expired/Failed
  // True when the body could not be understood at all (proxy
  // HTML, truncated JSON, grant without a token): the poll
  // step retries these like transport failures instead of
  // ending the flow on one garbled response.
  bool retryable = false;
};

// Parses an access_token response body.  GitHub returns HTTP 200
// with {"error": "authorization_pending"} while waiting, so the
// body, not the status, decides.
PollResult ParseTokenResponse(const std::string& body);

// Poll scheduling state machine.  Times are caller-supplied
// monotonic seconds so host tests drive it without sleeping.
struct PollSession {
  std::int64_t interval = 5;     // current min interval
  std::int64_t deadline = 0;     // start + expires_in
  std::int64_t next_poll_at = 0;

  // Seconds to wait before the next poll at `now`; -1 when the
  // device code has expired and polling must stop.
  std::int64_t WaitSeconds(std::int64_t now) const;
  // Records a poll outcome at `now`: slow_down grows the
  // interval by 5s (RFC 8628 §3.5 / GitHub), pending keeps it.
  // Returns false when polling is over (authorized/denied/
  // expired/failed or past deadline).
  bool OnOutcome(PollOutcome outcome, std::int64_t now);
};

PollSession StartPollSession(const DeviceCode& code,
                             std::int64_t now);

// One poll step: folds a transport outcome (error text, or a
// response body when the transport succeeded) into the session.
// Device evidence 2026-12-29: two authorizations succeeded on
// github.com but the page silently reset to 开始授权 — a single
// transport failure ended polling, and the named finish message
// rendered outside the remote section where the user was
// looking.  Transport failures and unparseable bodies therefore
// retry with backoff until the device-code deadline, every
// step carries a status line for the OAuth block itself, and
// only a named OAuth error (denied/expired/other) or the
// deadline finishes the flow, always with a named reason.
enum class PollAction { Continue, Authorized, Finished };

struct PollStep {
  PollAction action = PollAction::Finished;
  PollResult result;  // parsed body result when there was one
  int transport_failures = 0;  // consecutive, for the next step
  std::string status;  // line to show inside the OAuth block
};

PollStep StepPoll(PollSession& session,
                  const std::string& transport_error,
                  const std::string& body, std::int64_t now,
                  int transport_failures);

// ---- token metadata (vaulted next to the token) ----
// Stored as JSON under git-oauth-meta:<host> in the same
// SecureStorage scope.  Carries the refresh token when present,
// so it is vault-only material: never displayed or probed.
struct TokenMeta {
  std::string kind;  // "oauth-device" | "pat"
  std::string scope;
  std::int64_t obtained_at = 0;  // unix seconds
  std::int64_t expires_in = 0;   // 0 = does not expire
  std::string refresh_token;
};

std::string SerializeTokenMeta(const TokenMeta& meta);
// False on malformed input (caller treats as no metadata).
bool ParseTokenMeta(const std::string& text, TokenMeta& meta);

// True when the access token is past its expiry (60s skew) and
// a refresh should be attempted before a transfer.
bool MetaExpired(const TokenMeta& meta, std::int64_t now_unix);

}  // namespace tiehuxer::git_oauth
