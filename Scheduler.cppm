
export module Scheduler;

import FileManager;
import Json;
import std;

export class Scheduler {
  public:

    // lower = higher priority
    enum class TaskPriority {
      Precompile = 1,
      Build = 2,
    };

    struct Task {
      TaskPriority priority;
      std::function<void(void)> action;

      std::strong_ordering operator<=>(const Task& other) const {
        return priority <=> other.priority;
      }
    };

    enum class VisitState {
      Unvisited = 0,
      RecStack = 1,
      Visited = 2,
    };

    enum class Report {
      HasCycle,
      Success,
    };

    using VisitMap = std::map<File, VisitState>;

    // copying tasks from taskQ copy `this`
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    Scheduler(const std::vector<File>& entryPoints) {
      auto visited = VisitMap();
      auto noDepFiles = std::vector<File>();

      for (const auto& entryPt : entryPoints) {
        if (visited[entryPt] == VisitState::Visited)
          continue;
        if (generateDepGraph(entryPt, visited, noDepFiles) == Report::HasCycle)
          throw std::runtime_error("the dependency graph has a cycle");
      }

      for (const auto& file : noDepFiles) {
        pushTasks(file);
      }
    }
    

    // runs every task, then links the objects into ./a.out
    void run() {
      while (not taskQ.empty()) {
        auto task = taskQ.top();
        taskQ.pop();
        task.action();
      }

      auto linked = link();
      if (not linked)
        throw std::runtime_error(linked.error().msg);
    }

  private:
    std::priority_queue<Task, std::vector<Task>, std::greater<Task>> taskQ;

    // links everything in .build into ./a.out
    std::expected<void, CompileError> link() {
      return FileManager::getInstance().link("a.out");
    }

    // a map from direct dependency to the cpp/cppm files that depend on it
    std::map<File, std::vector<File>> fileToDependents;

    std::map<File, int> numDepsToProcess;

    // detects cyclic dependencies and adds edges to fileToDependents
    Report generateDepGraph(const File& file, VisitMap& visited, std::vector<File>& noDepFiles) {
      visited[file] = VisitState::RecStack;
      auto& fileMgr = FileManager::getInstance();
      
      // Invariant: files returned from findDeps will always be CPP or Module files
      auto deps = fileMgr.findDeps(file);
      if (not deps)
        throw std::runtime_error(deps.error());

      numDepsToProcess[file] = deps->size();

      if (deps->empty())
        noDepFiles.push_back(file);

      for (const auto& dep : *deps) {
        auto visitState = visited[dep];
        if (visitState == VisitState::RecStack)
          return Report::HasCycle;
        
        fileToDependents[dep].push_back(file);

        if (visitState == VisitState::Visited)
          continue;

        if (generateDepGraph(dep, visited, noDepFiles) == Report::HasCycle)
          return Report::HasCycle;
      }

      visited[file] = VisitState::Visited;
      return Report::Success;
    }

    std::optional<Task> createBuildTask(const File& file) {
      auto action = [file]() -> void {
        auto& fileMgr = FileManager::getInstance();
        auto result = fileMgr.build(file);
        if (not result)
          throw std::runtime_error(result.error().msg);
      };
      
      return Task{TaskPriority::Build, std::move(action)};
    }

    std::optional<Task> createPrecompileTask(const File& file) {
      auto action = [this, file]() -> void {
        auto& fileMgr = FileManager::getInstance();

        auto result = fileMgr.precompile(file);
        if (not result)
          throw std::runtime_error(result.error().msg);

        auto it = fileToDependents.find(file);
        if (it == std::end(fileToDependents)) {
          return;
        }
        for (const auto& dependent : it->second) {
          if (--numDepsToProcess[dependent] > 0) {
            continue;
          }

          // no deps left to build/process, so add the dependent to queue as a task
          pushTasks(dependent);
        }
        return;
      };

      return Task{TaskPriority::Precompile, std::move(action)};
    }

    void pushTasks(const File& file) {
      switch (file.fileType) {
        case FileType::Module:
          if (auto maybeTask = createPrecompileTask(file))
            taskQ.push(std::move(*maybeTask));
          [[fallthrough]];
        case FileType::CPP:
          if (auto maybeTask = createBuildTask(file))
            taskQ.push(std::move(*maybeTask));
          return;
        default:
          return;
      }
    }
};


