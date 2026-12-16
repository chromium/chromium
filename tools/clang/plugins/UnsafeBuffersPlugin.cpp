// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>

#include "DiagnosticConsumer.h"
#include "Util.h"
#include "clang/AST/ASTConsumer.h"
#include "clang/AST/Decl.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendAction.h"
#include "clang/Frontend/FrontendPluginRegistry.h"
#include "clang/Lex/Pragma.h"
#include "clang/Lex/Preprocessor.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/MemoryBuffer.h"

namespace chrome_checker {

enum Disposition {
  kSkip = 0,  // Do not check for any unsafe operations.
  kSkipLibc,  // Check for unsafe buffers but not unsafe libc calls.
  kCheck,     // Check for both unsafe buffers and unsafe libc calls.
};

// Stores whether the filename (key) should be checked for errors.
// If the filename is not present, the choice is up to the plugin to
// determine from the path prefixes control file.
llvm::StringMap<Disposition> g_checked_files_cache;

namespace {

bool ContainsBackslash(const llvm::SmallVector<char>& path) {
  return std::find(path.begin(), path.end(), '\\') != path.end();
}

}  // namespace

class UnsafeBuffersConfig {
 public:
  bool LoadFromPath(std::string path) {
    // Parse the contents of the path suppression file.
    //
    // The file format is as follows:
    // * `#` introduces a comment until the end of the line.
    // * Empty lines are ignored.
    // * Active lines consist of a one-character command followed by data.
    // * A line beginning with a `.` lists diagnostics to enable. These
    //   are comma-separated and currently allow: `buffers`, `libc`, and
    //   `unique_ptr`.
    // * A line beginning with a `$` gives the path from this file to
    //   the source tree root. Path prefixes in this file are interpreted
    //   relative to this value (default is that this file is in the root).
    // * A line beginning with ''@' is silently ignored (reserved for
    //   rolling in future features without breakage).
    // * Every other line is a path prefix from the source tree root using
    //   unix-style delimiters:
    //   * Each line either removes a path from checks or adds a path to checks.
    //   * If the line starts with `+` paths matching the line will be added.
    //   * If the line starts with `-` paths matching the line will removed.
    //   * Other starting characters are not allowed.
    //   * Paths naming directories match the entire sub-directory. For instance
    //     `+a/b/` will match the file at `//a/b/c.h` but will *not* match
    //     `//other/a/b/c.h`.
    //   * Paths naming files match the single file and look like `+a/b/c.h`.
    //   * Trailing slashes for directories are recommended, but not enforced.
    //   * The longest (most specific) match takes precedence.
    //   * Files that do not match any of the prefixes file will be checked.
    //   * Duplicate prefixes are not allowed and produce compilation errors.
    //
    // Example:
    // ```
    // # A file of path prefixes.
    // # Matches anything under the directory //foo/bar, opting them into
    // # checks.
    // +foo/bar/
    // # Avoids checks in the //my directory.
    // -my/
    // # Matches a specific file at //my/file.cc, overriding the `-my/` above
    // # for this one file.
    // +my/file.cc
    // ```
    //
    if (auto buffer_or_error = llvm::MemoryBuffer::getFileAsStream(path)) {
      buffer_ = std::move(buffer_or_error.get());
    } else {
      llvm::errs() << "[unsafe-buffers] Error reading file: '"
                   << buffer_or_error.getError().message() << "'\n";
      return false;
    }

    llvm::replace(path, '\\', '/');
    path_to_source_root_.assign(path.begin(), path.end());
    llvm::sys::path::remove_filename(path_to_source_root_,
                                     llvm::sys::path::Style::posix);
    if (!path_to_source_root_.empty() && path_to_source_root_.back() != '/') {
      path_to_source_root_.append(1, '/');
    }

    llvm::StringRef string = buffer_->getBuffer();
    while (!string.empty()) {
      auto [line, remainder] = string.split('\n');
      string = remainder;
      auto [active, comment] = line.split('#');
      active = active.trim();
      if (active.empty()) {
        continue;
      }
      char symbol = active[0u];
      llvm::StringRef operand = active.substr(1u);
      if (symbol == '.') {
        // A "dot" line contains directives to enable.
        if (operand.contains("buffers")) {
          check_buffers = true;
        }
        if (operand.contains("libc")) {
          check_libc_calls = true;
        }
        if (operand.contains("unique_ptr")) {
          check_unique_ptr = true;
        }
        if (operand.contains("container")) {
          check_container = true;
        }
        continue;
      }
      if (symbol == '$') {
        // A "dollar" line contains path adjustment to find source root.
        path_to_source_root_.append(operand.begin(), operand.end());
        llvm::sys::path::remove_dots(path_to_source_root_, true,
                                     llvm::sys::path::Style::posix);
        path_to_source_root_.append(1, '/');
        continue;
      }
      if (symbol == '@') {
        // Reserved for future expansion, file inclusion.
        continue;
      }
      if (symbol != '+' && symbol != '-') {
        llvm::errs() << "[unsafe-buffers] Invalid line in paths file, must "
                     << "start with +/-: '" << line << "'\n";
        return false;
      }
      llvm::StringRef prefix = operand.rtrim('/');
      if (prefix.empty()) {
        llvm::errs() << "[unsafe-buffers] Invalid line in paths file, path "
                     << "must immediately follow +/-: '" << line << "'\n";
        return false;
      }
      auto [ignore, was_inserted] = prefix_map_.insert({prefix, symbol});
      if (!was_inserted) {
        llvm::errs() << "[unsafe-buffers] Duplicate entry in paths file "
                        "for '"
                     << line << "'\n";
        return false;
      }
    }
    if (ContainsBackslash(path_to_source_root_)) {
      llvm::errs()
          << "[unsafe-buffers] Fatal plugin error, bad path format, see "
          << __FILE__ << ":" << __LINE__ << "\n";
      return false;
    }
    return true;
  }

  Disposition ShouldCheck(llvm::StringRef cmp_filename) {
    // Remove any leading ./ prefix.
    while (cmp_filename.consume_front("./")) {
      continue;
    }

    // Resolve the ../../ prefixes.
    llvm::StringRef path_to_source_ref(path_to_source_root_.data(),
                                       path_to_source_root_.size());
    if (!cmp_filename.consume_front(path_to_source_ref)) {
      llvm::errs() << "[unsafe-buffers] file '" << cmp_filename
                   << "' bad test against path '" << path_to_source_ref
                   << "'\n";
      return kSkip;
    }

    // Find the longest prefix match.
    while (!cmp_filename.empty()) {
      auto it = prefix_map_.find(cmp_filename);
      if (it != prefix_map_.end()) {
        return it->second == '+' ? kCheck : kSkip;
      }
      cmp_filename = llvm::sys::path::parent_path(
          cmp_filename, llvm::sys::path::Style::posix);
    }

    return kCheck;
  }

  bool check_buffers = true;
  bool check_libc_calls = false;
  bool check_unique_ptr = false;
  bool check_container = false;

 private:
  // `buffer` owns the memory for the strings in `prefix_map_`.
  std::unique_ptr<llvm::MemoryBuffer> buffer_;
  std::map<llvm::StringRef, char> prefix_map_;
  llvm::SmallVector<char> path_to_source_root_;
};

class UnsafeBuffersDiagnosticConsumer
    : public chrome_checker::ForwardingDiagnosticConsumer {
 public:
  UnsafeBuffersDiagnosticConsumer(clang::DiagnosticsEngine* engine,
                                  clang::DiagnosticConsumer* next,
                                  clang::CompilerInstance* instance,
                                  UnsafeBuffersConfig config)
      : chrome_checker::ForwardingDiagnosticConsumer(next),
        engine_(engine),
        instance_(instance),
        unsafe_buffers_config_(std::move(config)),
        diag_note_link_(engine_->getCustomDiagID(
            clang::DiagnosticsEngine::Level::Note,
            "See //docs/unsafe_buffers.md for help.")) {}

  void HandleDiagnostic(clang::DiagnosticsEngine::Level level,
                        const clang::Diagnostic& diag) override {
    const unsigned diag_id = diag.getID();

    if (inside_handle_diagnostic_) {
      // Avoid handling the diagnostics which we emit in here.
      return PassthroughDiagnostic(level, diag);
    }

    // Drop the note saying "pass -fsafe-buffer-usage-suggestions to receive
    // code hardening suggestions" since that's not simple for Chrome devs to
    // do anyway. We can provide a GN variable in the future and point to that
    // if needed, or just turn it on always in this plugin, if desired.
    if (diag_id == clang::diag::note_safe_buffer_usage_suggestions_disabled) {
      return;
    }

    if (level == clang::DiagnosticsEngine::Level::Note) {
      if (last_warning_suppressed_) {
        return;
      }
    }

    const bool is_buffers_note =
        diag_id == clang::diag::note_unsafe_buffer_operation ||
        diag_id == clang::diag::note_unsafe_buffer_variable_fixit_group ||
        diag_id == clang::diag::note_unsafe_buffer_variable_fixit_together ||
        diag_id == clang::diag::note_safe_buffer_debug_mode;

    const bool is_buffers_diagnostic =
        diag_id == clang::diag::warn_unsafe_buffer_variable ||
        diag_id == clang::diag::warn_unsafe_buffer_operation;

    const bool is_libc_diagnostic =
        diag_id == clang::diag::warn_unsafe_buffer_libc_call ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_numeric_conversion ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_string_manipulation ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_string_examination ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_memory ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_io ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_printf ||
        diag_id == clang::diag::warn_unsafe_buffer_libc_call_scanf ||
        diag_id == clang::diag::warn_unsafe_buffer_format_attr_call ||
        diag_id == clang::diag::note_unsafe_buffer_printf_call;

    const bool is_unique_ptr_diagnostic =
        diag_id ==
        clang::diag::warn_unsafe_buffer_usage_unique_ptr_array_access;

    const bool is_container_diagnostic =
        diag_id == clang::diag::warn_unsafe_buffer_usage_in_container;

    const bool ignore_diagnostic =
        (is_buffers_note && !unsafe_buffers_config_.check_buffers) ||
        (is_buffers_diagnostic && !unsafe_buffers_config_.check_buffers) ||
        (is_libc_diagnostic && !unsafe_buffers_config_.check_libc_calls) ||
        (is_unique_ptr_diagnostic &&
         !unsafe_buffers_config_.check_unique_ptr) ||
        (is_container_diagnostic && !unsafe_buffers_config_.check_container);

    if (ignore_diagnostic) {
      if (level != clang::DiagnosticsEngine::Level::Note) {
        last_warning_suppressed_ = true;
      }
      return;
    }

    const bool handle_diagnostic =
        (is_buffers_note && unsafe_buffers_config_.check_buffers) ||
        (is_buffers_diagnostic && unsafe_buffers_config_.check_buffers) ||
        (is_libc_diagnostic && unsafe_buffers_config_.check_libc_calls) ||
        (is_unique_ptr_diagnostic && unsafe_buffers_config_.check_unique_ptr) ||
        (is_container_diagnostic && unsafe_buffers_config_.check_container);

    if (!handle_diagnostic) {
      if (level != clang::DiagnosticsEngine::Level::Note) {
        last_warning_suppressed_ = false;
      }
      return PassthroughDiagnostic(level, diag);
    }

    const clang::SourceManager& sm = instance_->getSourceManager();
    const clang::SourceLocation loc = diag.getLocation();

    // -Wunsage-buffer-usage errors are omitted conditionally based on what file
    // they are coming from.
    auto disposition = FileHasSafeBuffersWarnings(sm, loc);
    if (disposition == kSkip) {
      if (level != clang::DiagnosticsEngine::Level::Note) {
        last_warning_suppressed_ = true;
      }
      return;
    }

    if (level != clang::DiagnosticsEngine::Level::Note) {
      last_warning_suppressed_ = false;
    }

    if (is_libc_diagnostic) {
      if (disposition == kSkipLibc || IsIgnoredLibcFunction(diag)) {
        if (level != clang::DiagnosticsEngine::Level::Note) {
          last_warning_suppressed_ = true;
        }
        return;
      }
    }

    // Note that we promote from Remark directly to Error, rather than to
    // Warning, as -Werror will not get applied to whatever we choose here.
    const auto elevated_level =
        (is_buffers_diagnostic || is_libc_diagnostic ||
         is_unique_ptr_diagnostic || is_container_diagnostic)
            ? (engine_->getWarningsAsErrors()
                   ? clang::DiagnosticsEngine::Level::Error
                   : clang::DiagnosticsEngine::Level::Warning)
            : clang::DiagnosticsEngine::Level::Note;

    // Elevate the Remark to a Warning, and pass along its Notes without
    // changing them. Otherwise, do nothing, and the Remark (and its notes)
    // will not be displayed.
    //
    // We don't count warnings/errors in this DiagnosticConsumer, so we don't
    // call up to the base class here. Instead, whenever we pass through to
    // the `next_` DiagnosticConsumer, we record its counts.
    //
    // Construct the StoredDiagnostic before Clear() or we get bad data from
    // `diag`.
    auto stored = clang::StoredDiagnostic(elevated_level, diag);
    inside_handle_diagnostic_ = true;
    engine_->Report(stored);
    if (elevated_level != clang::DiagnosticsEngine::Level::Note) {
      // For each warning, we inject our own Note as well, pointing to docs.
      engine_->Report(loc, diag_note_link_);
    }
    inside_handle_diagnostic_ = false;
  }

  // Depending on where the diagnostic is coming from, we may ignore it or
  // cause it to generate a warning.
  Disposition FileHasSafeBuffersWarnings(const clang::SourceManager& sm,
                                         clang::SourceLocation loc) {
    // ClassifySourceLocation() does not report kMacro as the location unless it
    // happens to be inside a scratch buffer, which not all macro use does. For
    // the unsafe-buffers warning, we want the SourceLocation where the macro is
    // expanded to always be the decider about whether to fire a warning or not.
    //
    // The reason we do this is that the expansion site should be wrapped in
    // UNSAFE_BUFFERS() if the unsafety is warranted. It can be done inside the
    // macro itself too (in which case the warning will not fire), but the
    // finest control is always at each expansion site.
    while (loc.isMacroID()) {
      loc = sm.getExpansionLoc(loc);
    }

    // TODO(crbug.com/40284755): Expand this diagnostic to more code. It should
    // include everything except kSystem eventually.
    LocationClassification loc_class =
        ClassifySourceLocation(instance_->getHeaderSearchOpts(), sm, loc);
    switch (loc_class) {
      case LocationClassification::kSystem:
        return kSkip;
      case LocationClassification::kGenerated:
        return kSkip;
      case LocationClassification::kThirdParty:
      case LocationClassification::kChromiumThirdParty:
      case LocationClassification::kFirstParty:
      case LocationClassification::kBlink:
      case LocationClassification::kMacro:
        break;
    }

    // We default to everything opting into checks (except categories that early
    // out above) unless it is removed by the paths control file or by pragma.

    // TODO(danakj): It would be an optimization to find a way to avoid creating
    // a std::string here.
    std::string filename = GetFilename(sm, loc, FilenameLocationType::kExactLoc,
                                       FilenamesFollowPresumed::kNo);

    // Avoid searching `unsafe_buffers_config_` more than once for a file.
    auto cache_it = g_checked_files_cache.find(filename);
    if (cache_it != g_checked_files_cache.end()) {
      return cache_it->second;
    }

    llvm::StringRef cmp_filename = filename;

    // If the path is absolute, drop the prefix up to the current working
    // directory. Some mac machines are passing absolute paths to source files,
    // but it's the absolute path to the build directory (the current working
    // directory here) then a relative path from there.
    llvm::SmallVector<char> cwd;
    if (llvm::sys::fs::current_path(cwd).value() == 0) {
      if (cmp_filename.consume_front(llvm::StringRef(cwd.data(), cwd.size()))) {
        cmp_filename.consume_front("/");
      }
    }

    // Check and cache results.
    Disposition should_check = unsafe_buffers_config_.ShouldCheck(cmp_filename);
    g_checked_files_cache.insert({filename, should_check});
    return should_check;
  }

 private:
  bool IsIgnoredLibcFunction(const clang::Diagnostic& diag) const {
    // The unsafe libc calls warning is a wee bit overzealous about
    // functions which might result in a OOB read only.
    if (diag.getNumArgs() < 1) {
      return false;
    }
    if (diag.getArgKind(0) !=
        clang::DiagnosticsEngine::ArgumentKind::ak_nameddecl) {
      return false;
    }
    auto* decl = reinterpret_cast<clang::NamedDecl*>(diag.getRawArg(0));
    llvm::StringRef name = decl->getName();
    return name == "strlen" || name == "wcslen" || name == "atoi" ||
           name == "atof";
  }

  // Used to prevent recursing into HandleDiagnostic() when we're emitting a
  // diagnostic from that function.
  bool inside_handle_diagnostic_ = false;
  // Used to suppress notes that belong to a suppressed warning.
  bool last_warning_suppressed_ = false;
  clang::DiagnosticsEngine* engine_;
  clang::CompilerInstance* instance_;
  UnsafeBuffersConfig unsafe_buffers_config_;
  unsigned diag_note_link_;
};

class UnsafeBuffersASTConsumer : public clang::ASTConsumer {
 public:
  UnsafeBuffersASTConsumer(clang::CompilerInstance* instance,
                           UnsafeBuffersConfig path_file_config)
      : instance_(instance) {
    // Replace the DiagnosticConsumer with our own that sniffs diagnostics and
    // can omit them.
    clang::DiagnosticsEngine& engine = instance_->getDiagnostics();
    old_client_ = engine.getClient();
    old_owned_client_ = engine.takeClient();
    auto* consumer = new UnsafeBuffersDiagnosticConsumer(
        &engine, old_client_, instance_, std::move(path_file_config));
    engine.setClient(consumer, /*owned=*/true);

    // If the main source file is excluded, disable -Wunsafe-buffer-usage for
    // the entire TU so Clang Sema skips the analysis rather than emitting and
    // discarding warnings. Skip synthetic buffers (e.g. module builds) that
    // have no backing FileEntry.
    const clang::SourceManager& sm = instance_->getSourceManager();
    clang::FileID main_fid = sm.getMainFileID();
    if (main_fid.isValid() && sm.getFileEntryRefForID(main_fid) &&
        consumer->FileHasSafeBuffersWarnings(
            sm, sm.getLocForStartOfFile(main_fid)) == kSkip) {
      engine.setSeverityForGroup(clang::diag::Flavor::WarningOrError,
                                 "unsafe-buffer-usage",
                                 clang::diag::Severity::Ignored);
    }
  }

  ~UnsafeBuffersASTConsumer() {
    // Restore the original DiagnosticConsumer that we replaced with our own.
    clang::DiagnosticsEngine& engine = instance_->getDiagnostics();
    if (old_owned_client_) {
      engine.setClient(old_owned_client_.release(),
                       /*owned=*/true);
    } else {
      engine.setClient(old_client_, /*owned=*/false);
    }
  }

 private:
  clang::CompilerInstance* instance_;
  clang::DiagnosticConsumer* old_client_;
  std::unique_ptr<clang::DiagnosticConsumer> old_owned_client_;
};

class UnsafeBuffersASTAction : public clang::PluginASTAction {
 public:
  std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(
      clang::CompilerInstance& instance,
      llvm::StringRef ref) override {
    assert(!moved_config_);  // This would mean we move the config twice.
    moved_config_ = true;

    // The ASTConsumer can outlive `this`, so we can't give it references to
    // members here and must move the `unsafe_buffers_config_` vector instead.
    return std::make_unique<UnsafeBuffersASTConsumer>(
        &instance, std::move(unsafe_buffers_config_));
  }

  bool ParseArgs(const clang::CompilerInstance& instance,
                 const std::vector<std::string>& args) override {
    bool found_file_arg = false;
    for (const auto& arg : args) {
      // Nothing should follow the unsafe buffers path positional argument.
      if (found_file_arg) {
        llvm::errs()
            << "[unsafe-buffers] Extra argument to unsafe-buffers plugin: '"
            << arg << ". Usage: [SWITCHES] PATH_TO_CHECK_FILE'\n";
        return false;
      }

      // Switches, if any, would go here.

      // Anything not recognized as a switch is the unsafe buffer paths file.
      found_file_arg = true;
      if (!unsafe_buffers_config_.LoadFromPath(arg)) {
        llvm::errs() << "[unsafe-buffers] Failed to load paths from file '"
                     << arg << "'\n";
        return false;
      }
    }
    return true;
  }

 private:
  UnsafeBuffersConfig unsafe_buffers_config_;
  bool moved_config_ = false;
};

class AllowUnsafeBuffersPragmaHandler : public clang::PragmaHandler {
 public:
  static constexpr char kName[] = "allow_unsafe_buffers";

  AllowUnsafeBuffersPragmaHandler() : clang::PragmaHandler(kName) {}

  void HandlePragma(clang::Preprocessor& preprocessor,
                    clang::PragmaIntroducer introducer,
                    clang::Token& token) override {
    // TODO(danakj): It would be an optimization to find a way to avoid creating
    // a std::string here.
    std::string filename = GetFilename(
        preprocessor.getSourceManager(), introducer.Loc,
        FilenameLocationType::kExpansionLoc, FilenamesFollowPresumed::kNo);
    // The pragma opts the file out of checks (overwriting any entry cached for
    // the main file during startup).
    g_checked_files_cache.insert_or_assign(filename, kSkip);
  }
};

class AllowUnsafeLibcPragmaHandler : public clang::PragmaHandler {
 public:
  static constexpr char kName[] = "allow_unsafe_libc_calls";

  AllowUnsafeLibcPragmaHandler() : clang::PragmaHandler(kName) {}

  void HandlePragma(clang::Preprocessor& preprocessor,
                    clang::PragmaIntroducer introducer,
                    clang::Token& token) override {
    // TODO(danakj): It would be an optimization to find a way to avoid creating
    // a std::string here.
    std::string filename = GetFilename(
        preprocessor.getSourceManager(), introducer.Loc,
        FilenameLocationType::kExpansionLoc, FilenamesFollowPresumed::kNo);
    // The pragma opts the file into checks (overwriting any entry cached for
    // the main file during startup).
    g_checked_files_cache.insert_or_assign(filename, kSkipLibc);
  }
};

static clang::FrontendPluginRegistry::Add<UnsafeBuffersASTAction> X1(
    "unsafe-buffers",
    "Disables existing warnings of -Wunsafe-buffer-usage during incremental "
    "rollout");

static clang::PragmaHandlerRegistry::Add<AllowUnsafeBuffersPragmaHandler> X2(
    AllowUnsafeBuffersPragmaHandler::kName,
    "Avoid reporting unsafe-buffer-usage warnings in the file");

static clang::PragmaHandlerRegistry::Add<AllowUnsafeLibcPragmaHandler> X3(
    AllowUnsafeLibcPragmaHandler::kName,
    "Avoid reporting unsafe-libc-call warnings in the file");

}  // namespace chrome_checker
