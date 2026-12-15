// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/spellcheck/browser/spellcheck_platform.h"

#import <AppKit/AppKit.h>
#include <stddef.h>

#include <algorithm>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/utf_ostream_operators.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "components/spellcheck/common/spellcheck_result.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class SpellcheckPlatformMacTest: public testing::Test {
 public:
  SpellcheckPlatformMacTest()
      : callback_(base::BindOnce(&SpellcheckPlatformMacTest::CompletionCallback,
                                 base::Unretained(this))),
        callback_finished_(false) {}

  void WaitForCallback() { loop_.Run(); }

  std::vector<SpellCheckResult> results_;
  spellcheck_platform::TextCheckCompleteCallback callback_;
  bool callback_finished_;

 private:
  void QuitMessageLoop() {
    ASSERT_TRUE(
        task_environment_.GetMainThreadTaskRunner()->BelongsToCurrentThread());
    loop_.Quit();
  }

  void CompletionCallback(const std::vector<SpellCheckResult>& results) {
    results_ = results;
    callback_finished_ = true;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, base::BindOnce(&SpellcheckPlatformMacTest::QuitMessageLoop,
                                  base::Unretained(this)));
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
  spellcheck_platform::ScopedEnglishLanguageForTest scoped_language_;
  base::RunLoop loop_;
};

// Tests that words are properly ignored. Currently only enabled on OS X as it
// is the only platform to support ignoring words. Note that in this test, we
// supply a non-zero doc_tag, in order to test that ignored words are matched to
// the correct document.
TEST_F(SpellcheckPlatformMacTest, IgnoreWords_EN_US) {
  const char* kTestCases[] = {
    "teh",
    "morblier",
    "watre",
    "noooen",
  };

  for (const char* test_case : kTestCases) {
    const std::u16string word(base::ASCIIToUTF16(test_case));
    const int doc_tag = spellcheck_platform::GetDocumentTag();

    // The word should show up as misspelled.
    EXPECT_FALSE(spellcheck_platform::CheckSpelling(word, doc_tag)) << word;

    // Ignore the word.
    spellcheck_platform::IgnoreWord(nullptr, word);

    // The word should now show up as correctly spelled.
    EXPECT_TRUE(spellcheck_platform::CheckSpelling(word, doc_tag)) << word;

    // Close the docuemnt. Any words that we had previously ignored should no
    // longer be ignored and thus should show up as misspelled.
    spellcheck_platform::CloseDocumentWithTag(doc_tag);

    // The word should now show be spelled wrong again
    EXPECT_FALSE(spellcheck_platform::CheckSpelling(word, doc_tag)) << word;
  }
}  // Test IgnoreWords_EN_US

TEST_F(SpellcheckPlatformMacTest, SpellCheckSuggestions_EN_US) {
  static const struct {
    const char* input;           // A string to be tested.
    const char* suggested_word;  // A suggested word that should occur.
  } kTestCases[] = {
    // We need to have separate test cases here, since hunspell and the OS X
    // spellchecking service occasionally differ on what they consider a valid
    // suggestion for a given word, although these lists could likely be
    // integrated somewhat. The test cases for non-Mac are in
    // chrome/renderer/spellcheck_unittest.cc
    // These words come from the wikipedia page of the most commonly
    // misspelled words in english.
    // (http://en.wikipedia.org/wiki/Commonly_misspelled_words).
    // However, 10.6 loads multiple dictionaries and enables many non-English
    // dictionaries by default. As a result, we have removed from the list any
    // word that is marked as correct because it is correct in another
    // language.
    {"absense", "absence"},
    {"acceptible", "acceptable"},
    {"accidentaly", "accidentally"},
    {"acheive", "achieve"},
    {"acknowlege", "acknowledge"},
    {"acquaintence", "acquaintance"},
    {"aquire", "acquire"},
    {"aquit", "acquit"},
    {"acrage", "acreage"},
    {"adultary", "adultery"},
    {"advertize", "advertise"},
    {"adviseable", "advisable"},
    {"alchohol", "alcohol"},
    {"alege", "allege"},
    {"allegaince", "allegiance"},
    {"allmost", "almost"},
    // Ideally, this test should pass. It works in firefox, but not in hunspell
    // or OS X.
    // {"alot", "a lot"},
    {"amatuer", "amateur"},
    {"ammend", "amend"},
    {"amung", "among"},
    {"anually", "annually"},
    {"apparant", "apparent"},
    {"artic", "arctic"},
    {"arguement", "argument"},
    {"athiest", "atheist"},
    {"athelete", "athlete"},
    {"avrage", "average"},
    {"awfull", "awful"},
    {"ballance", "balance"},
    {"basicly", "basically"},
    {"becuase", "because"},
    {"becomeing", "becoming"},
    {"befor", "before"},
    {"begining", "beginning"},
    {"beleive", "believe"},
    {"bellweather", "bellwether"},
    {"benifit", "benefit"},
    // This particular spelling correction was removed in OSX 10.10. Replacing
    // it with another spelling correction that also works on older OSes.
    // {"bouy", "buoy"},
    {"bouy", "body"},
    {"briliant", "brilliant"},
    {"burgler", "burglar"},
    {"camoflage", "camouflage"},
    {"carefull", "careful"},
    {"Carribean", "Caribbean"},
    {"catagory", "category"},
    {"cauhgt", "caught"},
    {"cieling", "ceiling"},
    {"cemetary", "cemetery"},
    {"certin", "certain"},
    {"changable", "changeable"},
    {"cheif", "chief"},
    {"citezen", "citizen"},
    {"collaegue", "colleague"},
    {"colum", "column"},
    {"comming", "coming"},
    {"commited", "committed"},
    {"compitition", "competition"},
    {"conceed", "concede"},
    {"congradulate", "congratulate"},
    {"consciencious", "conscientious"},
    {"concious", "conscious"},
    {"concensus", "consensus"},
    {"contraversy", "controversy"},
    {"conveniance", "convenience"},
    {"critecize", "criticize"},
    {"dacquiri", "daiquiri"},
    {"decieve", "deceive"},
    {"dicide", "decide"},
    {"definate", "definite"},
    {"definitly", "definitely"},
    {"desparate", "desperate"},
    {"develope", "develop"},
    {"diffrence", "difference"},
    {"disapear", "disappear"},
    {"disapoint", "disappoint"},
    {"disasterous", "disastrous"},
    {"disipline", "discipline"},
    {"drunkeness", "drunkenness"},
    {"dumbell", "dumbbell"},
    {"easely", "easily"},
    {"eigth", "eight"},
    {"embarass", "embarrass"},
    {"enviroment", "environment"},
    {"equiped", "equipped"},
    {"equiptment", "equipment"},
    {"exagerate", "exaggerate"},
    {"exellent", "excellent"},
    {"exsept", "except"},
    {"exercize", "exercise"},
    {"exilerate", "exhilarate"},
    {"existance", "existence"},
    {"experiance", "experience"},
    {"experament", "experiment"},
    {"explaination", "explanation"},
    {"facinating", "fascinating"},
    {"firey", "fiery"},
    {"finaly", "finally"},
    {"flourescent", "fluorescent"},
    {"foriegn", "foreign"},
    {"fourty", "forty"},
    {"foreward", "forward"},
    {"freind", "friend"},
    {"fundemental", "fundamental"},
    {"guage", "gauge"},
    {"generaly", "generally"},
    {"goverment", "government"},
    {"gratefull", "grateful"},
    {"garantee", "guarantee"},
    {"guidence", "guidance"},
    {"happyness", "happiness"},
    {"harrass", "harass"},
    {"heighth", "height"},
    {"heirarchy", "hierarchy"},
    {"humerous", "humorous"},
    {"hygene", "hygiene"},
    {"hipocrit", "hypocrite"},
    {"idenity", "identity"},
    {"ignorence", "ignorance"},
    {"imaginery", "imaginary"},
    {"immitate", "imitate"},
    {"immitation", "imitation"},
    {"imediately", "immediately"},
    {"incidently", "incidentally"},
    {"independant", "independent"},
    {"indispensible", "indispensable"},
    {"innoculate", "inoculate"},
    {"inteligence", "intelligence"},
    {"intresting", "interesting"},
    {"interuption", "interruption"},
    {"irrelevent", "irrelevant"},
    {"irritible", "irritable"},
    {"jellous", "jealous"},
    {"knowlege", "knowledge"},
    {"labratory", "laboratory"},
    {"lenght", "length"},
    {"liason", "liaison"},
    {"libary", "library"},
    {"lisence", "license"},
    {"lonelyness", "loneliness"},
    {"lieing", "lying"},
    {"maintenence", "maintenance"},
    {"manuever", "maneuver"},
    {"marrige", "marriage"},
    {"mathmatics", "mathematics"},
    {"medcine", "medicine"},
    {"miniture", "miniature"},
    {"minite", "minute"},
    {"mischevous", "mischievous"},
    {"mispell", "misspell"},
    // Maybe this one should pass, as it works in hunspell, but not in firefox.
    // {"misterius", "mysterious"},
    {"naturaly", "naturally"},
    {"neccessary", "necessary"},
    {"neice", "niece"},
    {"nieghbor", "neighbor"},
    {"nieghbour", "neighbor"},
    {"niether", "neither"},
    {"noticable", "noticeable"},
    {"occassion", "occasion"},
    {"occasionaly", "occasionally"},
    {"occurrance", "occurrence"},
    {"occured", "occurred"},
    {"ommision", "omission"},
    {"oppurtunity", "opportunity"},
    {"outragous", "outrageous"},
    {"parrallel", "parallel"},
    {"parliment", "parliament"},
    {"particurly", "particularly"},
    {"passtime", "pastime"},
    {"peculier", "peculiar"},
    {"percieve", "perceive"},
    {"pernament", "permanent"},
    {"perseverence", "perseverance"},
    {"personaly", "personally"},
    {"persaude", "persuade"},
    {"pichure", "picture"},
    {"peice", "piece"},
    {"plagerize", "plagiarize"},
    {"playright", "playwright"},
    {"plesant", "pleasant"},
    {"pollitical", "political"},
    {"posession", "possession"},
    {"potatos", "potatoes"},
    {"practicle", "practical"},
    {"preceed", "precede"},
    {"predjudice", "prejudice"},
    {"presance", "presence"},
    {"privelege", "privilege"},
    // This one should probably work. It does in FF and Hunspell.
    // {"probly", "probably"},
    {"proffesional", "professional"},
    {"promiss", "promise"},
    {"pronounciation", "pronunciation"},
    {"prufe", "proof"},
    {"psycology", "psychology"},
    {"publically", "publicly"},
    {"quanity", "quantity"},
    {"quarentine", "quarantine"},
    {"questionaire", "questionnaire"},
    {"readible", "readable"},
    {"realy", "really"},
    {"recieve", "receive"},
    {"reciept", "receipt"},
    {"reconize", "recognize"},
    {"recomend", "recommend"},
    {"refered", "referred"},
    {"referance", "reference"},
    {"relevent", "relevant"},
    {"religous", "religious"},
    {"repitition", "repetition"},
    {"restarant", "restaurant"},
    {"rythm", "rhythm"},
    {"rediculous", "ridiculous"},
    {"sacrefice", "sacrifice"},
    {"saftey", "safety"},
    {"sissors", "scissors"},
    {"secratary", "secretary"},
    {"seperate", "separate"},
    {"sargent", "sergeant"},
    {"shineing", "shining"},
    {"similer", "similar"},
    {"sinceerly", "sincerely"},
    {"speach", "speech"},
    {"strenght", "strength"},
    {"succesful", "successful"},
    {"supercede", "supersede"},
    {"surelly", "surely"},
    {"suprise", "surprise"},
    {"temperture", "temperature"},
    {"temprary", "temporary"},
    {"tommorrow", "tomorrow"},
    {"tounge", "tongue"},
    {"truely", "truly"},
    {"twelth", "twelfth"},
    {"tyrany", "tyranny"},
    {"underate", "underrate"},
    {"untill", "until"},
    {"unuseual", "unusual"},
    {"upholstry", "upholstery"},
    {"usible", "usable"},
    {"useing", "using"},
    {"usualy", "usually"},
    {"vaccuum", "vacuum"},
    {"vegatarian", "vegetarian"},
    {"vehical", "vehicle"},
    {"visious", "vicious"},
    {"villege", "village"},
    {"wierd", "weird"},
    {"wellcome", "welcome"},
    {"wellfare", "welfare"},
    {"wilfull", "willful"},
    {"withold", "withhold"},
    {"writting", "writing"},
  };

  for (const auto& test_case : kTestCases) {
    const std::u16string word(base::ASCIIToUTF16(test_case.input));
    EXPECT_FALSE(spellcheck_platform::CheckSpelling(word, 0)) << word;

    // Check if the suggested words occur.
    std::vector<std::u16string> suggestions;
    spellcheck_platform::FillSuggestionList(word, &suggestions);
    bool suggested_word_is_present = false;
    const std::u16string suggested_word(
        base::ASCIIToUTF16(test_case.suggested_word));
    for (size_t j = 0; j < suggestions.size(); j++) {
      if (suggestions[j].compare(suggested_word) == 0) {
        suggested_word_is_present = true;
        break;
      }
    }
    EXPECT_TRUE(suggested_word_is_present) << suggested_word;
  }
}

// The OSX spellchecker returns non-spellcheck results when invoked on a
// sentence, specifically an NSTextCheckingTypeOrthography result indicating
// the language used in that sentence. Test that it is filtered out from
// RequestTextCheck results.
TEST_F(SpellcheckPlatformMacTest, SpellCheckIgnoresOrthography)  {
  std::u16string test_string(u"Icland is awesome.");
  spellcheck_platform::RequestTextCheck(nullptr, 0, test_string,
                                        std::move(callback_));
  WaitForCallback();
  EXPECT_TRUE(callback_finished_);
  EXPECT_EQ(1U, results_.size());
}

class SpellcheckPlatformMacAutoDetectTest : public testing::Test {
 protected:
  SpellcheckPlatformMacAutoDetectTest() {
    NSSpellChecker* checker = NSSpellChecker.sharedSpellChecker;
    saved_language_ = [checker.language copy];
    saved_auto_identifies_languages_ = checker.automaticallyIdentifiesLanguages;
    [checker setLanguage:@"en"];
    checker.automaticallyIdentifiesLanguages = YES;
  }

  ~SpellcheckPlatformMacAutoDetectTest() override {
    NSSpellChecker* checker = NSSpellChecker.sharedSpellChecker;
    if (saved_language_) {
      [checker setLanguage:saved_language_];
    }
    checker.automaticallyIdentifiesLanguages = saved_auto_identifies_languages_;
  }

  // Automatic language identification only considers `userPreferredLanguages`.
  bool CanAutoDetectFrench() const {
    auto has_french = [](NSArray<NSString*>* langs) {
      for (NSString* lang in langs) {
        if ([lang isEqualToString:@"fr"] || [lang hasPrefix:@"fr_"] ||
            [lang hasPrefix:@"fr-"]) {
          return true;
        }
      }
      return false;
    };
    NSSpellChecker* checker = NSSpellChecker.sharedSpellChecker;
    return has_french(checker.availableLanguages) &&
           has_french(checker.userPreferredLanguages);
  }

  std::vector<SpellCheckResult> CheckText(int doc_tag,
                                          const std::u16string& text) {
    base::RunLoop loop;
    std::vector<SpellCheckResult> check_results;
    spellcheck_platform::RequestTextCheck(
        nullptr, doc_tag, text,
        base::BindOnce(
            [](std::vector<SpellCheckResult>* output_results,
               base::OnceClosure quit,
               const std::vector<SpellCheckResult>& results) {
              *output_results = results;
              std::move(quit).Run();
            },
            &check_results, loop.QuitClosure()));
    loop.Run();
    return check_results;
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
  NSString* saved_language_ = nil;
  BOOL saved_auto_identifies_languages_ = NO;
};

TEST_F(SpellcheckPlatformMacAutoDetectTest,
       ResolvesSuggestionsOnDemandInDetectedLanguage) {
  if (!CanAutoDetectFrench()) {
    GTEST_SKIP() << "French spellcheck dictionary not active on host";
  }

  int doc_tag = spellcheck_platform::GetDocumentTag();
  base::ScopedClosureRunner close_doc(
      base::BindOnce(&spellcheck_platform::CloseDocumentWithTag, doc_tag));

  // Misspelled French word ("exmple") whose isolated lookup under the fallback
  // English language would return "example" instead of "exemple".
  std::vector<SpellCheckResult> results = CheckText(
      doc_tag, u"Bonjour tout le monde, ceci est un exmple en français.");
  ASSERT_EQ(1U, results.size());
  EXPECT_FALSE(spellcheck_platform::CheckSpelling(u"exmple", doc_tag));
  std::vector<std::u16string> exmple_suggestions;
  spellcheck_platform::FillSuggestionList(u"exmple", &exmple_suggestions);
  EXPECT_TRUE(std::ranges::contains(exmple_suggestions, u"exemple"));
  EXPECT_FALSE(std::ranges::contains(exmple_suggestions, u"example"));

  // Misspelled French word ("methode") that isolated checkSpellingOfString:
  // with a nil language accepts as valid; with "fr" cached, CheckSpelling flags
  // it and FillSuggestionList suggests "méthode".
  results = CheckText(
      doc_tag, u"Nous devons developper une nouvelle methode rapidement.");
  auto methode_it = std::ranges::find_if(
      results, [](const auto& r) { return r.location == 36 && r.length == 7; });
  ASSERT_NE(methode_it, results.end());
  EXPECT_FALSE(spellcheck_platform::CheckSpelling(u"methode", doc_tag));
  std::vector<std::u16string> methode_suggestions;
  spellcheck_platform::FillSuggestionList(u"methode", &methode_suggestions);
  EXPECT_TRUE(std::ranges::contains(methode_suggestions, u"méthode"));

  // Decomposed NFD text in RequestTextCheck matches NFKC-normalized
  // synchronous queries from the renderer's SpellcheckWordIterator.
  std::u16string nfd_sentence = u"Bonjour tout le monde, voici une re";
  nfd_sentence += char16_t{0x0301};
  nfd_sentence += u"ponce en français.";
  results = CheckText(doc_tag, nfd_sentence);
  ASSERT_EQ(1U, results.size());
  EXPECT_FALSE(spellcheck_platform::CheckSpelling(u"réponce", doc_tag));
  std::vector<std::u16string> normalized_word_suggestions;
  spellcheck_platform::FillSuggestionList(u"réponce",
                                          &normalized_word_suggestions);
  EXPECT_TRUE(std::ranges::contains(normalized_word_suggestions, u"réponse"));
}

TEST_F(SpellcheckPlatformMacAutoDetectTest,
       ClosedDocumentTagClearsCachedStateWithoutRepopulating) {
  if (!CanAutoDetectFrench()) {
    GTEST_SKIP() << "French spellcheck dictionary not active on host";
  }

  constexpr char16_t kFrenchSentence[] =
      u"Bonjour tout le monde, ceci est un exmple en français.";
  int doc_tag = spellcheck_platform::GetDocumentTag();
  CheckText(doc_tag, kFrenchSentence);
  EXPECT_FALSE(spellcheck_platform::CheckSpelling(u"exmple", doc_tag));
  std::vector<std::u16string> suggestions;
  spellcheck_platform::FillSuggestionList(u"exmple", &suggestions);
  EXPECT_TRUE(std::ranges::contains(suggestions, u"exemple"));
  EXPECT_FALSE(std::ranges::contains(suggestions, u"example"));

  spellcheck_platform::CloseDocumentWithTag(doc_tag);

  // Closing `doc_tag` clears its cached French entry so suggestions fall back
  // to English, and a late RequestTextCheck on the closed tag still returns
  // results without re-caching `doc_tag`.
  EXPECT_FALSE(spellcheck_platform::CheckSpelling(u"exmple", doc_tag));
  suggestions.clear();
  spellcheck_platform::FillSuggestionList(u"exmple", &suggestions);
  EXPECT_TRUE(std::ranges::contains(suggestions, u"example"));
  EXPECT_FALSE(std::ranges::contains(suggestions, u"exemple"));

  std::vector<SpellCheckResult> results = CheckText(doc_tag, kFrenchSentence);
  EXPECT_FALSE(results.empty());
  EXPECT_FALSE(spellcheck_platform::CheckSpelling(u"exmple", doc_tag));
  suggestions.clear();
  spellcheck_platform::FillSuggestionList(u"exmple", &suggestions);
  EXPECT_TRUE(std::ranges::contains(suggestions, u"example"));
  EXPECT_FALSE(std::ranges::contains(suggestions, u"exemple"));
}

}  // namespace
