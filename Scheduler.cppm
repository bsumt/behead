
export module Scheduler;

import FileManager;
import Json;
import std;

struct Task {
  std::function<void(void)> action;
};

export class Scheduler {
  public:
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
        if (auto maybeTask = createTaskFromFile(file))
          taskQ.push(*maybeTask);
      }
    }
    

    void run() {
      while (not taskQ.empty()) {
        auto task = taskQ.front();
        taskQ.pop();
        task.action();
      }
    }

  private:
    std::queue<Task> taskQ;

    // a map from direct dependency to the cpp/cppm files that depend on it
    std::map<File, std::vector<File>> fileToDependents;

    std::map<File, int> numDepsToProcess;

    // detects cyclic dependencies and adds edges to fileToDependents
    Report generateDepGraph(const File& file, VisitMap& visited, std::vector<File>& noDepFiles) {
      visited[file] = VisitState::RecStack;
      auto& fileMgr = FileManager::getInstance();
      
      // Invariant: files returned from findDeps will always be CPP or Module files
      auto deps = fileMgr.findDeps(file);
      numDepsToProcess[file] = deps.size();

      if (deps.empty())
        noDepFiles.push_back(file);

      for (const auto& dep : deps) {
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

    // creates a task to build the given file
    // will build and precompile a module for .cppm
    // will just build for .cpp
    std::optional<Task> createTaskFromFile(const File& file) {
      if (file.fileType != FileType::Module and file.fileType != FileType::CPP)
        return std::nullopt;

      auto action = [this, file]() -> void {
        auto& fileMgr = FileManager::getInstance();
        
        switch (file.fileType) {
          case FileType::Module:
            fileMgr.precompile(file);
            [[fallthrough]];
          case FileType::CPP: {
            fileMgr.build(file);
            
            auto it = fileToDependents.find(file);
            if (it == std::end(fileToDependents)) {
              return;
            }
            for (const auto& dependent : it->second) {
              if (--numDepsToProcess[dependent] > 0) {
                continue;
              }
              // no deps left to build/process, so add the dependent to queue as a task
              if (auto maybeTask = createTaskFromFile(dependent))
                taskQ.push(*maybeTask);
            }
            return;
          }
          default:
            return;
        }
      };
  
      return Task{std::move(action)};
    }
};


