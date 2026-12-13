export module FileManager;
import Json;
import std;

export struct Path {
  std::vector<std::string> path;

  Path() {}
  // resolves relativePath against the current working directory and stores the
  // normalised absolute path one component at a time ("/a/./b/../c" -> {"a", "c"})
  Path(std::string relativePath) {
    auto absolute = std::filesystem::absolute(relativePath).lexically_normal();

    for (const auto& component : absolute.relative_path()) {
      // a trailing slash ("/a/b/") yields an empty last component
      if (not component.empty()) {
        path.push_back(component.string());
      }
    }
  }

  Path(const Path& other) {
    path = other.path;
  }

  Path(const Path&& other) {
    path = std::move(other.path);
  }

  Path& operator=(const Path& other) {
    path = other.path;
    return *this;
  }

  Path& operator=(const Path&& other) {
    path = std::move(other.path);
    return *this;
  }

  std::string toFullPathString() const {
    if (path.empty())
      return "/";

    auto full = std::string();
    for (const auto& component : path)
      full += "/" + component;
    return full;
  }

  auto operator<=>(const Path&) const = default;
  bool operator==(const Path&) const = default;

};

export using Hash = std::array<std::byte, 32>;

export struct HashingStrategy {
  // apply sha-256 hash
  Hash operator()(Path path);
};

export enum class FileType {
  CPP = 1, 
  Object = 2,
  Module = 3,
  BMI = 4,
};

export struct File {
  File(FileType fileType, Path path)
    : fileType(fileType)
    , absPath(path)
  {}

  File(const File& other) {
    fileType = other.fileType;
    absPath = std::move(other.absPath);
  }

  FileType fileType;
  Path absPath;

  auto operator<=>(const File& other) const = default;
  bool operator==(const File& other) const = default;
};


export struct CompileError {
  int exitCode;
  std::string msg;
};

export class FileManager {
  public:
    FileManager(const FileManager&) = delete;
    FileManager& operator=(const FileManager&) = delete;

    static FileManager& getInstance() {
      if (not instance) {
        instance = new FileManager();
      }
      return *instance;
    }

    // the file at `path`, typed by its extension (.cpp, .cppm, .o, .pcm)
    std::optional<File> get(Path path) {
      auto fsPath = std::filesystem::path(path.toFullPathString());

      // the error_code overload returns false instead of throwing (e.g. no permission)
      auto ec = std::error_code();
      if (not std::filesystem::is_regular_file(fsPath, ec))
        return std::nullopt;

      auto ext = fsPath.extension();
      if (ext == ".cpp")
        return File(FileType::CPP, std::move(path));
      if (ext == ".cppm")
        return File(FileType::Module, std::move(path));
      if (ext == ".o")
        return File(FileType::Object, std::move(path));
      if (ext == ".pcm")
        return File(FileType::BMI, std::move(path));
      return std::nullopt;
    }

    Hash getHash(Path path);

    // the project modules that `file` imports, found with clang-scan-deps
    std::expected<std::vector<File>, std::string> findDeps(const File& file) {
      auto source = std::filesystem::path(file.absPath.toFullPathString());
      auto scan = scanFile(source);
      if (not scan)
        return std::unexpected(scan.error());

      // a module unit in a .cpp would need precompiling, but only .cppm files get that
      if (file.fileType == FileType::CPP and not (*scan)->provided.empty())
        return std::unexpected(source.string() + " exports a module, so it must be a .cppm");

      auto index = moduleIndex();
      if (not index)
        return std::unexpected(index.error());

      auto deps = std::set<File>();
      for (const auto& name : (*scan)->imported) {
        // prebuilt by -fmodule-file, not part of the project
        if (name == "std" or name == "std.compat")
          continue;

        auto it = (*index)->find(name);
        if (it == std::end(**index))
          return std::unexpected(source.string() + " imports " + name + ", but no .cppm in the project exports it");

        deps.insert(File(FileType::Module, Path(it->second.string())));
      }

      return std::vector<File>(std::begin(deps), std::end(deps));
    }

    // compiles a .cpp or .cppm into .build/<name>.o
    // a module is compiled from its BMI, so precompile() must have run first
    std::expected<void, CompileError> build(const File& file) {
      auto source = std::filesystem::path(file.absPath.toFullPathString());
      auto input = (file.fileType == FileType::Module) ? bmiPathFor(source) : source;
      auto object = buildDir / source.stem().concat(".o");

      auto ec = std::error_code();
      std::filesystem::create_directories(buildDir, ec);
      if (ec)
        return std::unexpected(CompileError{-1, "could not create " + buildDir.string() + ": " + ec.message()});

      auto result = runCompiler({"-c", input.string(), "-o", object.string()});

      if (result != SUCCESS) {
        auto msg = std::string("could not compile ") + source.string();
        auto err = CompileError{result, std::move(msg)};
        return std::unexpected(err);
      }

      return {};
    }

    // compiles a .cppm into its BMI, .cache/<name>.pcm
    std::expected<void, CompileError> precompile(const File& file) {
      auto source = std::filesystem::path(file.absPath.toFullPathString());

      auto ec = std::error_code();
      std::filesystem::create_directories(cacheDir, ec);
      if (ec)
        return std::unexpected(CompileError{-1, "could not create " + cacheDir.string() + ": " + ec.message()});

      auto result = runCompiler({
          "--precompile", 
          source.string(), 
          "-o", 
          bmiPathFor(source).string()
          });

      if (result != SUCCESS) {
        auto msg = std::string("could not compile ") + source.string();
        auto err = CompileError{result, std::move(msg)};
        return std::unexpected(err);
      }
      return {};
    }

    // links every .o in .build into the executable `output`
    // the compile flags aren't passed: they only matter when compiling
    std::expected<void, CompileError> link(const std::filesystem::path& output) {
      auto ec = std::error_code();
      auto cantRead = [&] {
        return std::unexpected(CompileError{-1, "could not read " + buildDir.string() + ": " + ec.message()});
      };

      // not a range-for: that advances with ++, which throws. increment(ec) reports in ec
      auto objects = std::vector<std::string>();
      auto it = std::filesystem::directory_iterator(buildDir, ec);
      for (; not ec and it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (it->path().extension() == ".o")
          objects.push_back(it->path().string());
      }
      if (ec)
        return cantRead();
      if (objects.empty())
        return std::unexpected(CompileError{-1, "nothing to link: " + buildDir.string() + " has no .o files"});

      // directory order is unspecified; sorting keeps the command the same every run
      std::ranges::sort(objects);

      auto command = quote(compiler);
      for (const auto& object : objects)
        command += " " + quote(object);
      command += " -o " + quote(output.string());

      auto result = runCommand(command);
      if (result != SUCCESS)
        return std::unexpected(CompileError{result, "could not link " + output.string()});
      return {};
    }

  private:
    static constexpr int SUCCESS = 0;
    inline static FileManager* instance = nullptr;
    HashingStrategy hashingStrat;

    std::filesystem::path projectRoot = std::filesystem::current_path();
    std::filesystem::path cacheDir = projectRoot / ".cache";
    std::filesystem::path buildDir = projectRoot / ".build";

    std::string compiler = "/opt/homebrew/opt/llvm/bin/clang++";
    std::string scanner = "/opt/homebrew/opt/llvm/bin/clang-scan-deps";
    std::vector<std::string> compileFlags = {
      "-std=c++23",
      // libc++'s prebuilt `import std;` module; must be built with the same -std
      "-fmodule-file=std=" + homeDir() + "/.cache/cxx-modules/std23.pcm",
      // where clang looks for imported modules: `import Foo;` loads .cache/Foo.pcm
      "-fprebuilt-module-path=" + cacheDir.string(),
    };

    // -fprebuilt-module-path finds a module by its name, so the BMI must be named
    // after the module. Assumption: each .cppm is named after the module it exports
    // (Foo.cppm contains `export module Foo;`)
    std::filesystem::path bmiPathFor(const std::filesystem::path& source) const {
      return cacheDir / source.stem().concat(".pcm");
    }

    // runs `compiler compileFlags... args...` and returns the compiler's exit code
    // (see runCommand)
    int runCompiler(const std::vector<std::string>& args) const {
      return runCommand(compilerCommand(args));
    }

    // `compiler compileFlags... args...`, quoted for the shell
    std::string compilerCommand(const std::vector<std::string>& args) const {
      auto command = quote(compiler);
      for (const auto& flag : compileFlags)
        command += " " + quote(flag);
      for (const auto& arg : args)
        command += " " + quote(arg);
      return command;
    }

    // runs a shell command and returns its exit code: SUCCESS (0) if it worked,
    // its non-zero exit code if it didn't, or -1 if the command couldn't be run
    // or was killed by a signal
    static int runCommand(const std::string& command) {
      std::cout << command << std::endl;
      // on POSIX std::system returns a wait status, not an exit code:
      // the low 7 bits are the signal that killed the process (0 if it exited
      // normally), and bits 8-15 are the exit code. -1 means it couldn't run
      auto status = std::system(command.c_str());
      auto killedBySignal = (status & 0x7f) != 0;
      if (status == -1 or killedBySignal)
        return -1;
      return (status >> 8) & 0xff;
    }

    // what one source file exports and imports, by module name ("Foo", "Foo:part")
    struct ScanResult {
      std::vector<std::string> provided;
      std::vector<std::string> imported;
    };

    // scan results by source path, so each file is only scanned once
    std::map<std::filesystem::path, ScanResult> scanCache;

    // module name -> the .cppm that exports it; built on first use by moduleIndex()
    std::optional<std::map<std::string, std::filesystem::path>> moduleIndexCache;

    // runs clang-scan-deps on one file. clang-scan-deps prints P1689 JSON to stdout:
    //   { "rules": [ { "provides": [ { "logical-name": "A", ... } ],
    //                  "requires": [ { "logical-name": "B" } ] } ] }
    // std::system can't capture stdout, so it's redirected to a file in .cache
    // on success, points into scanCache (never null): std::expected can't hold a reference
    std::expected<const ScanResult*, std::string> scanFile(const std::filesystem::path& source) {
      if (auto it = scanCache.find(source); it != std::end(scanCache))
        return &it->second;

      auto ec = std::error_code();
      std::filesystem::create_directories(cacheDir, ec);
      if (ec)
        return std::unexpected("could not create " + cacheDir.string() + ": " + ec.message());

      auto scannerOutputPath = cacheDir / source.filename().concat(".deps.json");
      auto object = buildDir / source.stem().concat(".o");

      // clang-scan-deps takes the compile command it should scan after `--`
      auto command = quote(scanner) + " -format=p1689 -- "
        + compilerCommand({"-c", source.string(), "-o", object.string()})
        + " > " + quote(scannerOutputPath.string());
      if (runCommand(command) != SUCCESS)
        return std::unexpected("could not scan the dependencies of " + source.string());

      auto in = std::ifstream(scannerOutputPath);
      if (not in)
        return std::unexpected("could not read " + scannerOutputPath.string());
      auto text = std::stringstream();
      text << in.rdbuf();

      // the Json module reports bad input by throwing: json::ParseError for invalid
      // JSON, std::bad_variant_access when a value isn't the type we asked for
      auto result = ScanResult();
      try {
        auto doc = json::parse(text.str());
        if (auto rules = doc.find("rules")) {
          for (const auto& rule : rules->as<json::Array>()) {
            appendLogicalNames(rule, "provides", result.provided);
            appendLogicalNames(rule, "requires", result.imported);
          }
        }
      } catch (const json::ParseError& e) {
        return std::unexpected("invalid JSON in " + scannerOutputPath.string() + ": " + e.what());
      } catch (const std::bad_variant_access&) {
        return std::unexpected("unexpected JSON layout in " + scannerOutputPath.string());
      }

      return &scanCache.emplace(source, std::move(result)).first->second;
    }

    // rule[key] is a list of { "logical-name": ... } objects; a missing key means none
    static void appendLogicalNames(const json::Value& rule, std::string_view key, std::vector<std::string>& out) {
      auto list = rule.find(key);
      if (not list)
        return;
      for (const auto& entry : list->as<json::Array>()) {
        if (auto name = entry.find("logical-name"))
          out.push_back(name->as<std::string>());
      }
    }

    // scans every .cppm under the project root to learn which module each one exports
    // skips hidden directories, which covers .cache, .build and .git
    // on success, points to moduleIndexCache (never null). on an error nothing is
    // cached, so the next call scans again
    std::expected<const std::map<std::string, std::filesystem::path>*, std::string> moduleIndex() {
      if (moduleIndexCache)
        return &*moduleIndexCache;

      // the error_code overloads report problems in ec instead of throwing
      auto ec = std::error_code();
      auto cantRead = [&] {
        return std::unexpected("could not read " + projectRoot.string() + ": " + ec.message());
      };

      auto index = std::map<std::string, std::filesystem::path>();
      auto it = std::filesystem::recursive_directory_iterator(projectRoot, ec);
      if (ec)
        return cantRead();

      for (; it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (ec)
          return cantRead();

        auto path = it->path();
        if (it->is_directory(ec)) {
          if (path.filename().string().starts_with("."))
            it.disable_recursion_pending();
          continue;
        }
        if (path.extension() != ".cppm")
          continue;

        auto scan = scanFile(path);
        if (not scan)
          return std::unexpected(scan.error());

        for (const auto& name : (*scan)->provided) {
          auto [existing, inserted] = index.emplace(name, path);
          if (not inserted)
            return std::unexpected("module " + name + " is exported by both "
              + existing->second.string() + " and " + path.string());
        }
      }
      // increment() sets ec and ends the loop when it fails on the last step
      if (ec)
        return cantRead();

      moduleIndexCache = std::move(index);
      return &*moduleIndexCache;
    }

    // std::system runs the command through the shell, so wrap each argument in
    // single quotes to stop spaces or special characters in paths from splitting it
    // (a ' inside the argument becomes '\'' : close quote, escaped ', reopen quote)
    static std::string quote(std::string_view arg) {
      auto quoted = std::string("'");
      for (char c : arg) {
        if (c == '\'')
          quoted += "'\\''";
        else
          quoted += c;
      }
      return quoted + "'";
    }

    static std::string homeDir() {
      auto home = std::getenv("HOME");
      return home ? home : "";
    }

    FileManager() 
    {}
};
