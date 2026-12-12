
import Scheduler;
import FileManager;
import std;


int main(int argc, char** argv) {
  auto& fileMgr = FileManager::getInstance();

  auto entryPoints = std::vector<File>();
  // validate that each file being compiled is an entry point (not a module)
  for (auto i = 0; i < argc; i++) {
    auto file = fileMgr.get(Path(argv[i]));
    if (not file) {
      std::cout << "yeah " << argv[i] << " isnt a valid path buddy\n";
      return 0;
    } else if (file->fileType != FileType::CPP) {
      std::cout << "bruh " << argv[i] << " is not a cpp file\n";
      entryPoints.push_back(std::move(*file));
    }
  }

  auto scheduler = Scheduler(entryPoints);
  scheduler.run();
}
