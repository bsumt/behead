export module FileManager;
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

    bool contains();
    
    std::optional<File> get(Path path);

    Hash getHash(Path path);

    std::vector<File> findDeps(File file);

    // compiles a .cpp or .cppm into .build/<name>.o
    // a module is compiled from its BMI, so precompile() must have run first
    std::expected<void, CompileError> build(const File& file) {
      auto source = std::filesystem::path(file.absPath.toFullPathString());
      auto input = (file.fileType == FileType::Module) ? bmiPathFor(source) : source;
      auto object = buildDir / source.stem().concat(".o");

      std::filesystem::create_directories(buildDir);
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

      std::filesystem::create_directories(cacheDir);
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

  private:
    static constexpr int SUCCESS = 0;
    inline static FileManager* instance = nullptr;
    HashingStrategy hashingStrat;

    std::filesystem::path projectRoot = std::filesystem::current_path();
    std::filesystem::path cacheDir = projectRoot / ".cache";
    std::filesystem::path buildDir = projectRoot / ".build";

    std::string compiler = "/opt/homebrew/opt/llvm/bin/clang++";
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

    // runs `compiler compileFlags... args...` and returns the compiler's exit code:
    // SUCCESS (0) if it compiled, the compiler's non-zero exit code if it didn't,
    // or -1 if the command couldn't be run or was killed by a signal
    int runCompiler(const std::vector<std::string>& args) const {
      auto command = quote(compiler);
      for (const auto& flag : compileFlags)
        command += " " + quote(flag);
      for (const auto& arg : args)
        command += " " + quote(arg);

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
