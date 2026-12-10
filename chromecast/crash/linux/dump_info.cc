// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/crash/linux/dump_info.h"

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/containers/fixed_flat_map.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "base/types/expected_macros.h"
#include "base/values.h"

namespace chromecast {

namespace {

const int kNumRequiredParams = 4;

constexpr char kNameKey[] = "name";
constexpr char kDumpTimeKey[] = "dump_time";
constexpr char kDumpKey[] = "dump";
constexpr char kUptimeKey[] = "uptime";
constexpr char kLogfileKey[] = "logfile";
constexpr char kAttachmentsKey[] = "attachments";
constexpr char kSuffixKey[] = "suffix";
constexpr char kPrevAppNameKey[] = "prev_app_name";
constexpr char kCurAppNameKey[] = "cur_app_name";
constexpr char kLastAppNameKey[] = "last_app_name";
constexpr char kReleaseVersionKey[] = "release_version";
constexpr char kBuildNumberKey[] = "build_number";
constexpr char kReasonKey[] = "reason";
constexpr char kStadiaSessionIdKey[] = "stadia_session_id";
constexpr char kCrashProductNameKey[] = "crash_product_name";
constexpr char kExecNameKey[] = "exec_name";
constexpr char kSignatureKey[] = "signature";
constexpr char kExtraInfoKey[] = "extra_info";

// CastLite specific data
constexpr char kComments[] = "comments";
constexpr char kJsEngine[] = "js_engine";
constexpr char kJsBuildLabel[] = "js_build_label";
constexpr char kJsExceptionCategory[] = "js_exception_category";
constexpr char kJsExceptionDetails[] = "js_exception_details";
constexpr char kJsExceptionSignature[] = "js_exception_signature";
constexpr char kJsErrorAppKey[] = "js_error_app";
constexpr char kPreviousLogFileKey[] = "previous_logfile";
constexpr char kBackgroundAppsKey[] = "background_apps";
constexpr char kServerUrl[] = "server_url";

// Optional string fields of a dump entry and the `MinidumpParams` member each
// one is stored in.
constexpr auto kOptionalStringParams =
    base::MakeFixedFlatMap<std::string_view, std::string MinidumpParams::*>({
        {kSuffixKey, &MinidumpParams::suffix},
        {kPrevAppNameKey, &MinidumpParams::previous_app_name},
        {kCurAppNameKey, &MinidumpParams::current_app_name},
        {kLastAppNameKey, &MinidumpParams::last_app_name},
        {kReleaseVersionKey, &MinidumpParams::cast_release_version},
        {kBuildNumberKey, &MinidumpParams::cast_build_number},
        {kReasonKey, &MinidumpParams::reason},
        {kStadiaSessionIdKey, &MinidumpParams::stadia_session_id},
        {kExecNameKey, &MinidumpParams::exec_name},
        {kSignatureKey, &MinidumpParams::signature},
        {kExtraInfoKey, &MinidumpParams::extra_info},
        {kCrashProductNameKey, &MinidumpParams::crash_product_name},
        {kComments, &MinidumpParams::comments},
        {kJsEngine, &MinidumpParams::js_engine},
        {kJsBuildLabel, &MinidumpParams::js_build_label},
        {kJsExceptionCategory, &MinidumpParams::js_exception_category},
        {kJsExceptionDetails, &MinidumpParams::js_exception_details},
        {kJsExceptionSignature, &MinidumpParams::js_exception_signature},
        {kJsErrorAppKey, &MinidumpParams::js_error_app},
        {kPreviousLogFileKey, &MinidumpParams::previous_logfile},
        {kBackgroundAppsKey, &MinidumpParams::background_apps},
        {kServerUrl, &MinidumpParams::server_url},
    });

}  // namespace

DumpInfo::DumpInfo(const base::Value* entry) : valid_(ParseEntry(entry)) {}

DumpInfo::DumpInfo(const std::string& crashed_process_dump,
                   const std::string& crashed_process_logfile,
                   const base::Time& dump_time,
                   const MinidumpParams& params,
                   const std::vector<std::string>* attachments)
    : crashed_process_dump_(crashed_process_dump),
      logfile_(crashed_process_logfile),
      dump_time_(dump_time),
      params_(params),
      valid_(true) {
  if (attachments) {
    attachments_ = *attachments;
  }
}

DumpInfo::~DumpInfo() {}

base::Value DumpInfo::GetAsValue() const {
  base::DictValue result;

  base::Time::Exploded exploded;
  dump_time_.LocalExplode(&exploded);
  result.Set(
      kDumpTimeKey,
      base::StringPrintf("%04d-%02d-%02d %02d:%02d:%02d", exploded.year,
                         exploded.month, exploded.day_of_month, exploded.hour,
                         exploded.minute, exploded.second));

  result.Set(kDumpKey, crashed_process_dump_);
  std::string uptime = base::NumberToString(params_.process_uptime);
  result.Set(kUptimeKey, uptime);
  result.Set(kLogfileKey, logfile_);

  base::ListValue attachments_list;
  for (const auto& attachment : attachments_) {
    attachments_list.Append(attachment);
  }
  result.Set(kAttachmentsKey, std::move(attachments_list));
  result.Set(kSuffixKey, params_.suffix);
  result.Set(kPrevAppNameKey, params_.previous_app_name);
  result.Set(kCurAppNameKey, params_.current_app_name);
  result.Set(kLastAppNameKey, params_.last_app_name);
  result.Set(kReleaseVersionKey, params_.cast_release_version);
  result.Set(kBuildNumberKey, params_.cast_build_number);
  result.Set(kReasonKey, params_.reason);
  result.Set(kStadiaSessionIdKey, params_.stadia_session_id);
  result.Set(kExecNameKey, params_.exec_name);
  result.Set(kSignatureKey, params_.signature);
  result.Set(kExtraInfoKey, params_.extra_info);
  result.Set(kCrashProductNameKey, params_.crash_product_name);
  result.Set(kComments, params_.comments);
  result.Set(kJsEngine, params_.js_engine);
  result.Set(kJsBuildLabel, params_.js_build_label);
  result.Set(kJsExceptionCategory, params_.js_exception_category);
  result.Set(kJsExceptionDetails, params_.js_exception_details);
  result.Set(kJsExceptionSignature, params_.js_exception_signature);
  result.Set(kJsErrorAppKey, params_.js_error_app);
  result.Set(kPreviousLogFileKey, params_.previous_logfile);
  result.Set(kBackgroundAppsKey, params_.background_apps);
  result.Set(kServerUrl, params_.server_url);

  return base::Value(std::move(result));
}

bool DumpInfo::ParseEntry(const base::Value* entry) {
  valid_ = false;

  if (!entry)
    return false;

  const base::DictValue* dict = entry->GetIfDict();
  if (!dict)
    return false;

  // Extract required fields.
  std::string dump_time;
  ASSIGN_OR_RETURN(dump_time, dict->FindStr(kDumpTimeKey), false);
  if (!SetDumpTimeFromString(dump_time))
    return false;

  ASSIGN_OR_RETURN(crashed_process_dump_, dict->FindStr(kDumpKey), false);

  std::string uptime;
  ASSIGN_OR_RETURN(uptime, dict->FindStr(kUptimeKey), false);
  errno = 0;
  params_.process_uptime = UNSAFE_TODO(strtoull(uptime.c_str(), nullptr, 0));
  if (errno != 0)
    return false;

  ASSIGN_OR_RETURN(logfile_, dict->FindStr(kLogfileKey), false);
  size_t num_params = kNumRequiredParams;

  // Extract all other optional fields.
  const base::ListValue* attachments_list = dict->FindList(kAttachmentsKey);
  if (attachments_list) {
    ++num_params;
    for (const auto& attachment : *attachments_list) {
      attachments_.emplace_back(attachment.GetStr());
    }
  }

  // The process name is allowed, but not stored.
  if (dict->FindStr(kNameKey)) {
    ++num_params;
  }
  for (const auto& [key, member] : kOptionalStringParams) {
    if (std::optional<std::string_view> value = dict->FindStr(key)) {
      params_.*member = *value;
      ++num_params;
    }
  }

  // Disallow extraneous params
  if (dict->size() != num_params) {
    LOG(ERROR) << "Failed to parse DumpInfo: missing required fields";
    return false;
  }

  valid_ = true;
  return true;
}

bool DumpInfo::SetDumpTimeFromString(const std::string& timestr) {
  if (base::Time::FromString(timestr.c_str(), &dump_time_)) {
    return true;
  }

  LOG(INFO) << "Failed to convert dump time invalid";
  return false;
}

}  // namespace chromecast
