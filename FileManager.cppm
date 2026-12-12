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

  std::string toFullPathString();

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

    void build(File file);

    void precompile(File file);
    
  private:
    inline static FileManager* instance = nullptr;
    HashingStrategy hashingStrat;

    FileManager() 
    {}
};
