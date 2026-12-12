
# What is behead?

- a compiler driver with a mini build system that only supports headerless C++ projects 
- a strict 'no #include' rule

# Why?

- header files make a codebase harder to understand in general
    - people dont adhere to the "use header for declarations, cpp for implementation" rule and it makes it harder to read code
    - LSP outlines (i.e. in clangd) make it easy to see the interface anyway
- easier to refactor; dont have to edit both the header and the cpp file
- faster subsequent compile times 
    - no huge include preambles to compile
    - cached moddule builds

# Architecture

- uses clang-scan-deps to find the dependencies of each TU

- Scheduler
    - responsible for ordering and processing BuildTask in dependency order
    - builds the dependency DAG and ordering first, by taking the entry points and scanning
        - then enqueues the source node tasks in the DAG
    - its a priority queue; module build tasks are more urgent than link tasks
        - this is because a module build can block whereas a link doesnt until the final compiler command
    - first line of response when calling `bh entry1.cpp entry2.cpp`
    - once the queue is empty, link everything `clang++ a.o b.o c.o -o program`

- BuildTask
    - given a path, check if its a module or an entry point
        - if module, check if we have in cache, and return that, else invoke the compiler
            - `clang++ example.cppm --precompile -o .cache/example.pcm`
        - if entry point, could we also cache it?
        - then we call `clang++ -c example.cpp -o .build/example.o` or `example.cppm`
    - two types; precompile (output .pcm) or object file (output .o)

- FileManager
    - responsible for reading/writing to disk, apart from .cache
    - query any stuff in project files that arent in `.cache`
        - file hashes of contents
        - is it a valid TU (needs to have no #include)

- CacheManager
    - responsible for reading from and writing to the disk cache
        - would probably handle compiler invocations
    - has a record of all the modules we have in the cache at the moment
    - records can become invalidated and they would reflect in memory but not on disk (we just have a table in here)

- CachedModule
    - includes the hash of the cppm file contents
    - file path of the cppm
    - file path of the cached cppm in BMI

- HashStrategy
    - a plain text content hash
    - (extension) a heurstic that ignores comments


# Flow

- when building a project, there may be one or more entry point files
- ideally you should be able to go `bh entry1.cpp entry2.cpp` and not have to worry about the module deps
    - modules are cached in `.cache`
- then on a rebuild, the hashes of the existing files are compared with the cached ones
    - if they differ, then rebuild and recache that file
    - ideally we have some heuristic here too for file comments

- we wanna support parallel builds
    - workers take things from the scheduler queue
    - sleep if cant process the compile command yet (deps not processed yet)
    
# AI usage

im trying to actually learn so AI will only be used for boilerplate code or looking up language documentation
