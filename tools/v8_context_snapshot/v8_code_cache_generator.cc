// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Build-time WebUI code cache generator used when use_v8_context_snapshot is
// false. Compiles JS modules against snapshot_blob.bin using only V8 and gin
// (no Blink).

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/at_exit.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "gin/array_buffer.h"
#include "gin/public/isolate_holder.h"
#include "gin/v8_initializer.h"
#include "third_party/rapidhash/rapidhash.h"
#include "v8/include/v8.h"

namespace {

// Matches blink::CachedMetadataHeader and
// blink::CachedMetadataHandler::kSingleEntryWithTag.
struct CachedMetadataHeader {
  uint32_t marker;
  uint32_t type;
  uint64_t tag;
};
static_assert(sizeof(CachedMetadataHeader) == 16);

// Matches blink::V8CodeCache::TagForBundledCodeCache() and
// blink::HashString24("UTF-8").
uint32_t TagForBundledCodeCache() {
  const auto utf8 = base::byte_span_from_cstring("UTF-8");
  const uint32_t hash =
      static_cast<uint32_t>(rapidhash(utf8.data(), utf8.size()) & 0xffffff);
  CHECK(hash != 0);
  return (v8::ScriptCompiler::CachedDataVersionTag() << 2) + hash;
}

// Compiles a JS module and writes the Blink CachedMetadata-wrapped V8 code
// cache, matching blink::WebBundledCodeCacheGenerator without depending on
// Blink.
bool GenerateModuleCodeCache(v8::Isolate* isolate,
                             const CachedMetadataHeader& header,
                             const base::FilePath& in_path,
                             const base::FilePath& out_path) {
  std::string module_text;
  if (!base::ReadFileToString(in_path, &module_text)) {
    LOG(ERROR) << "Error reading file " << in_path;
    return false;
  }

  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context = v8::Context::New(isolate);
  v8::Context::Scope context_scope(context);
  v8::TryCatch trycatch(isolate);

  v8::Local<v8::String> module_source =
      v8::String::NewFromUtf8(isolate, module_text.data(),
                              v8::NewStringType::kNormal,
                              base::checked_cast<int>(module_text.size()))
          .ToLocalChecked();

  // resource_is_shared_cross_origin must be true to match
  // V8ScriptRunner::CompileModule() for per-isolate compilation cache lookups.
  v8::ScriptOrigin origin(
      v8::String::NewFromUtf8Literal(isolate, "compiled-module"),
      /*resource_line_offset=*/0, /*resource_column_offset=*/0,
      /*resource_is_shared_cross_origin=*/true, /*script_id=*/-1,
      /*source_map_url=*/v8::Local<v8::Value>(), /*resource_is_opaque=*/false,
      /*is_wasm=*/false, /*is_module=*/true);
  v8::ScriptCompiler::Source source(module_source, origin);
  v8::Local<v8::Module> module;
  if (!v8::ScriptCompiler::CompileModule(isolate, &source,
                                         v8::ScriptCompiler::kEagerCompile)
           .ToLocal(&module)) {
    LOG(ERROR) << "Module compilation failed.";
    CHECK(trycatch.HasCaught());
    return false;
  }

  std::unique_ptr<v8::ScriptCompiler::CachedData> cache_data(
      v8::ScriptCompiler::CreateCodeCache(module->GetUnboundModuleScript()));
  CHECK(cache_data && cache_data->data);
  // SAFETY: v8::ScriptCompiler::CachedData only exposes a raw pointer/length
  // pair, and V8 guarantees data has length valid bytes.
  auto cache_bytes = UNSAFE_BUFFERS(base::span(
      cache_data->data, base::checked_cast<size_t>(cache_data->length)));
  auto header_bytes = base::byte_span_from_ref(header);

  std::vector<uint8_t> serialized;
  serialized.reserve(header_bytes.size() + cache_bytes.size());
  serialized.insert(serialized.end(), header_bytes.begin(), header_bytes.end());
  serialized.insert(serialized.end(), cache_bytes.begin(), cache_bytes.end());
  if (!base::WriteFile(out_path, serialized)) {
    LOG(ERROR) << "Failed to write cached metadata to file.";
    return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  base::AtExitManager at_exit;
  v8::V8::SetFlagsFromCommandLine(&argc, argv, /*remove_flags=*/true);
  base::CommandLine::Init(argc, argv);

  const base::CommandLine& cmd = *base::CommandLine::ForCurrentProcess();
  CHECK(cmd.HasSwitch("generate_code_cache"));
  CHECK(!cmd.HasSwitch("context_snapshot"));

  // Initialize an empty feature list before creating the thread pool or gin.
  base::FeatureList::SetInstance(std::make_unique<base::FeatureList>());
  base::SingleThreadTaskExecutor main_thread_task_executor;
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams("CompileBytecode");

#ifdef V8_USE_EXTERNAL_STARTUP_DATA
  // Cross builds pass the target's snapshot explicitly so the code cache embeds
  // the target snapshot's read-only checksum.
  if (cmd.HasSwitch("snapshot_blob")) {
    base::File file(cmd.GetSwitchValuePath("snapshot_blob"),
                    base::File::FLAG_OPEN | base::File::FLAG_READ);
    CHECK(file.IsValid());
    gin::V8Initializer::LoadV8SnapshotFromFile(
        std::move(file), nullptr, gin::V8SnapshotFileType::kDefault);
  } else {
    gin::V8Initializer::LoadV8Snapshot(gin::V8SnapshotFileType::kDefault);
  }
#endif

  // Use --predictable for deterministic output and disallow V8 feature flag
  // overrides to match CodeCacheGenPlatform and runtime WebUI renderers.
  v8::V8::SetFlagsFromString("--predictable");
  gin::IsolateHolder::Initialize(gin::IsolateHolder::kNonStrictMode,
                                 gin::ArrayBufferAllocator::SharedInstance(),
                                 /*reference_table=*/nullptr,
                                 /*js_command_line_flags=*/"",
                                 /*disallow_v8_feature_flag_overrides=*/true);
  gin::IsolateHolder isolate_holder(
      main_thread_task_executor.task_runner(),
      gin::IsolateHolder::IsolateType::kBlinkMainThread);
  v8::Isolate* isolate = isolate_holder.isolate();
  v8::Isolate::Scope isolate_scope(isolate);

  const base::FilePath in_folder = cmd.GetSwitchValuePath("in_folder");
  const base::FilePath out_folder = cmd.GetSwitchValuePath("out_folder");
  const std::vector<std::string> in_files =
      base::SplitString(cmd.GetSwitchValueASCII("in_files"), ",",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  CHECK(!in_folder.empty() && !out_folder.empty() && !in_files.empty());
  const std::string out_suffix = cmd.GetSwitchValueASCII("out_file_suffix");

  const CachedMetadataHeader header = {
      .marker = 3,  // blink::CachedMetadataHandler::kSingleEntryWithTag.
      .type = TagForBundledCodeCache(),
      .tag = 0,
  };
  for (const std::string_view in_file : in_files) {
    if (!GenerateModuleCodeCache(
            isolate, header, in_folder.AppendASCII(in_file),
            out_folder.AppendASCII(base::StrCat({in_file, out_suffix})))) {
      base::Process::TerminateCurrentProcessImmediately(1);
    }
  }
  base::Process::TerminateCurrentProcessImmediately(0);
}
