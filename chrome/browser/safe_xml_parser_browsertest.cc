// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_fuzztest_support.h"
#include "services/data_decoder/public/cpp/data_decoder.h"
#include "services/data_decoder/public/mojom/xml_parser.mojom.h"

namespace {

// Fuzzes XML parsing through a real, sandboxed utility process. Non-fuzz
// coverage of DataDecoder::ParseXmlIsolated lives in
// services/data_decoder/public/cpp/data_decoder_unittest.cc.
class SafeXmlParserFixture : public BrowserFuzzTest<InProcessBrowserTest> {
 public:
  SafeXmlParserFixture() = default;
  void ParseXML(std::string xml_content) {
    base::RunLoop run_loop;
    data_decoder::DataDecoder::ParseXmlIsolated(
        xml_content,
        data_decoder::mojom::XmlParser::WhitespaceBehavior::kIgnore,
        base::BindOnce(&SafeXmlParserFixture::ParsingDone,
                       base::Unretained(this), run_loop.QuitClosure()));
    run_loop.Run();
  }
  void ParsingDone(base::OnceClosure quit_loop_closure,
                   data_decoder::DataDecoder::ValueOrError result) {
    base::ScopedClosureRunner runner(std::move(quit_loop_closure));
  }
};

}  // namespace

FUZZ_TEST_F(SafeXmlParserFixture, ParseXML);
