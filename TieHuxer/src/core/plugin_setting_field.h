#pragma once

// String-setting edit-field synchronization (plugin settings UI,
// 2026-12-26 audit). Pure decision, host-tested; plugin_page.cpp
// owns the TextField state and applies the result.
//
// synced = last effective value the field was known to match.
// current = effective value now (after save / external change).
// field_text = what the field shows now (may be unsaved typing).
//
// Rules:
//  - Field already shows current: it is clean; advance synced to
//    current. Without this, synced stayed at the pre-save value
//    forever after the first save: a later external change never
//    refreshed the clean field, and typing the old value back
//    made the field look clean against the stale synced, so the
//    next rebuild clobbered the in-progress typing.
//  - Field still shows synced but current moved (external
//    change, clean field): reset the field to current.
//  - Otherwise the user is mid-edit: never touch the field or
//    synced.
#include <cstdint>
#include <string>

namespace tiehuxer::core::plugin {

struct SettingFieldSync {
  bool reset_to_current = false;
  std::string synced;
};

inline SettingFieldSync SyncSettingField(const std::string& field_text,
                                         const std::string& synced,
                                         const std::string& current) {
  if (field_text == current) return {false, current};
  if (field_text == synced && synced != current) {
    return {true, current};
  }
  return {false, synced};
}

// Integer-setting direct edit (2026-12-28 anchor1228 residual):
// the settings UI was a +-1 stepper with a non-editable value, so
// a large-range setting (dex_budget_bytes default 1048576) could
// not be moved to a small value from the UI at all. The field is
// now directly editable like string settings; parsing is strict
// and named, range-checked against the declared min/max (the
// same bounds ValidateSettingValue enforces on save, surfaced
// here before the save round-trip so the message names the
// field). Pure, host-tested; plugin_page.cpp owns the field.
struct IntegerSettingParse {
  bool ok = false;
  std::int64_t value = 0;
  std::string error;  // named, empty when ok
};

inline IntegerSettingParse ParseIntegerSetting(
    const std::string& key, const std::string& text, bool has_min,
    std::int64_t min_value, bool has_max, std::int64_t max_value) {
  IntegerSettingParse out;
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end &&
         (text[begin] == ' ' || text[begin] == '\t')) {
    ++begin;
  }
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
    --end;
  }
  if (begin == end) {
    out.error = "设置「" + key + "」不能为空，须填整数";
    return out;
  }
  bool negative = false;
  std::size_t i = begin;
  if (text[i] == '+' || text[i] == '-') {
    negative = text[i] == '-';
    ++i;
  }
  if (i == end) {
    out.error = "设置「" + key + "」不是整数：" + text;
    return out;
  }
  // Accumulate unsigned with overflow check against int64 range.
  const unsigned long long limit =
      negative ? 9223372036854775808ULL : 9223372036854775807ULL;
  unsigned long long acc = 0;
  for (; i < end; ++i) {
    const char c = text[i];
    if (c < '0' || c > '9') {
      out.error = "设置「" + key + "」不是整数：" + text;
      return out;
    }
    const unsigned digit = static_cast<unsigned>(c - '0');
    if (acc > (limit - digit) / 10ULL) {
      out.error = "设置「" + key + "」超出整数范围：" + text;
      return out;
    }
    acc = acc * 10ULL + digit;
  }
  std::int64_t value = 0;
  if (negative) {
    value = acc == 9223372036854775808ULL
                ? (-9223372036854775807LL - 1)
                : -static_cast<std::int64_t>(acc);
  } else {
    value = static_cast<std::int64_t>(acc);
  }
  if (has_min && value < min_value) {
    out.error = "设置「" + key + "」小于下限 " +
                std::to_string(min_value) + "：" + text;
    return out;
  }
  if (has_max && value > max_value) {
    out.error = "设置「" + key + "」大于上限 " +
                std::to_string(max_value) + "：" + text;
    return out;
  }
  out.ok = true;
  out.value = value;
  return out;
}

// Stepper increment for the +- buttons beside the editable
// field: magnitude-scaled so large values move in useful jumps
// (1048576 steps by 100000) while small values keep +-1. When a
// declared range is narrower than the magnitude step, the range
// wins (a 0..10 setting never steps by more than 1... range/10,
// at least 1).
inline std::int64_t IntegerSettingStep(std::int64_t value, bool has_min,
                                       std::int64_t min_value,
                                       bool has_max,
                                       std::int64_t max_value) {
  unsigned long long magnitude =
      value < 0 ? static_cast<unsigned long long>(-(value + 1)) + 1ULL
                : static_cast<unsigned long long>(value);
  std::int64_t step = 1;
  while (magnitude >= 100ULL && step < 1000000000LL) {
    magnitude /= 10ULL;
    step *= 10LL;
  }
  if (has_min && has_max && max_value > min_value) {
    // Range in unsigned arithmetic: max-min can overflow int64
    // for a full-range declaration.
    const unsigned long long range =
        static_cast<unsigned long long>(max_value) -
        static_cast<unsigned long long>(min_value);
    unsigned long long range_step = range / 10ULL;
    if (range_step < 1ULL) range_step = 1ULL;
    if (range_step < static_cast<unsigned long long>(step)) {
      step = static_cast<std::int64_t>(range_step);
    }
  }
  return step;
}

// Stepper result clamped to the declared range (no overflow:
// step is positive and bounded by IntegerSettingStep).
inline std::int64_t StepIntegerSetting(std::int64_t value,
                                       std::int64_t delta, bool has_min,
                                       std::int64_t min_value,
                                       bool has_max,
                                       std::int64_t max_value) {
  std::int64_t next = value;
  if (delta > 0) {
    next = value > 9223372036854775807LL - delta
               ? 9223372036854775807LL
               : value + delta;
  } else if (delta < 0) {
    next = value < (-9223372036854775807LL - 1) - delta
               ? (-9223372036854775807LL - 1)
               : value + delta;
  }
  if (has_min && next < min_value) next = min_value;
  if (has_max && next > max_value) next = max_value;
  return next;
}

}  // namespace tiehuxer::core::plugin
