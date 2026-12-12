
export module Scheduler;

import FileManager;
import Json;
import std;

struct Task {
  std::function<void(void)> action;
};

export class Scheduler {
  public:
    Scheduler(const std::vector<File>& entryPoints) {
      // find the source nodes in the DAG; no dependencies
      // generate the DAG first
      auto& fileMgr = FileManager::getInstance(); 

      auto fileQueue = std::deque<File>(std::begin(entryPoints), std::end(entryPoints));
      auto noDepFiles = std::vector<File>();

      while (not fileQueue.empty()) {
        auto file = fileQueue.front();
        fileQueue.pop_front();

        auto deps = fileMgr.findDeps(file);
        if (deps.empty()) {
          noDepFiles.push_back(file);
        }

        for (const auto& dep : deps) {
          auto it = fileToDependents.find(dep);
          if (it != std::end(fileToDependents)) {
            it->second.push_back(file);
            fileQueue.push_back(dep);
          } else {
            fileToDependents.emplace(dep, std::vector<File>{file});
            numDepsToProcess[file]++;
          }
        }
      }

      // for the files with 0 deps, add them to taskQ
      // file must be a copy because the task takes file by ref
      for (auto file : noDepFiles) {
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

    // creates a task to build the given file
    // will build and precompile a module for .cppm
    // will just build for .cpp
    std::optional<Task> createTaskFromFile(const File& file) {

      if (file.fileType != FileType::Module and file.fileType != FileType::CPP)
        return std::nullopt;

      auto action = [this, &file]() -> void {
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
              if (numDepsToProcess[dependent] > 0) {
                numDepsToProcess[dependent]--;
                continue;
              }
              // no deps left to build/process, so add the dependent to queue as a task
              if (auto maybeTask = createTaskFromFile(dependent))
                taskQ.push(*maybeTask);
            }
          }
          default:
            return;
        }
      };
  
      return Task{std::move(action)};
    }
};


