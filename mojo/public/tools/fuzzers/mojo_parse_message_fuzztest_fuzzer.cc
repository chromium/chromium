// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/message_loop/message_pump_type.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "build/build_config.h"
#include "mojo/core/embedder/embedder.h"
#include "mojo/public/tools/fuzzers/mojo_parse_message_fuzzer_common.h"
#include "mojo/public/tools/fuzzers/suppress_validation_error_logging.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/test_support_android.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/at_exit.h"
#endif  // BUILDFLAG(IS_WIN)

namespace {

std::vector<std::tuple<std::vector<uint8_t>>> ReadMessageCorpus() {
  static constexpr char kMessageCorpusDir[] =
      "mojo/public/tools/fuzzers/message_corpus";

  std::vector<std::tuple<std::string>> files = fuzztest::ReadFilesFromDirectory(
      base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
          .AppendASCII(kMessageCorpusDir)
          .AsUTF8Unsafe());
  std::vector<std::tuple<std::vector<uint8_t>>> seeds;
  seeds.reserve(files.size());
  for (const auto& [contents] : files) {
    seeds.emplace_back(base::ToVector(base::as_byte_span(contents)));
  }
  CHECK(!seeds.empty());
  return seeds;
}

class MojoParseMessageFuzzTest {
 public:
  MojoParseMessageFuzzTest() {
#if BUILDFLAG(IS_ANDROID)
    base::InitAndroidTestMessageLoop();
#endif
    main_thread_task_executor_ =
        std::make_unique<base::SingleThreadTaskExecutor>(
            base::MessagePumpType::UI);
    base::ThreadPoolInstance::CreateAndStartWithDefaultParams(
        "MojoParseMessageFuzzerProcess");
    mojo::core::Init();
  }

  void FuzzMojoParseMessage(base::span<const uint8_t> data) {
    // Pass the data along to run on a TaskExecutor, and wait for it to finish.
    base::RunLoop run_loop;
    main_thread_task_executor_->task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&mojo_parse_message_fuzzer::FuzzMessage, data,
                                  run_loop.QuitClosure()));
    run_loop.Run();
  }

 private:
#if BUILDFLAG(IS_WIN)
  // Windows thread executor has a dependency on AtExitManager.
  base::AtExitManager at_exit_manager_;
#endif  // BUILDFLAG(IS_WIN)

  // TaskExecutor loop to send and handle messages on.
  std::unique_ptr<base::SingleThreadTaskExecutor> main_thread_task_executor_;

  // Suppress mojo validation failure logs.
  mojo::internal::ScopedSuppressValidationErrorLoggingForTests log_suppression_;
};

FUZZ_TEST_F(MojoParseMessageFuzzTest, FuzzMojoParseMessage)
    .WithDomains(fuzztest::Arbitrary<std::vector<uint8_t>>())
    .WithSeeds(ReadMessageCorpus);

}  // namespace
