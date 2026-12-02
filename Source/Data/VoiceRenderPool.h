#pragma once

#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <memory>
#include <semaphore>

// Runs the voices of one render call on a few worker threads, with the audio thread doing its share
// (issue #6). The audio thread publishes a job, wakes the workers and takes tasks itself; whichever thread
// is free takes the next task. It then waits only for tasks a worker has already taken and is running.
// The audio thread never allocates, locks or sleeps: the workers and everything they use are set up in
// start(), the job is handed over through atomics, and waking a worker only signals a semaphore.
// A worker runs with the audio thread's floating-point mode, so denormals are flushed the same way.
class VoiceRenderPool final
{
public:
    using Task = void (*)(void* context, int taskIndex);

    // The user's MULTI-CORE VOICES setting, shared by every SKIFT in the process and kept in
    // ui_settings.xml. Off by default: hosts that spread plugins over cores can do better without it.
    static std::atomic<bool>& wanted() noexcept;
    static void loadSettingOnce();

    // Worker threads to start on this machine: one fewer than the physical cores, as the audio thread
    // renders too, and never more than the voices that could use them
    static int defaultWorkerCount(int maxTasks) noexcept;

    VoiceRenderPool();
    ~VoiceRenderPool();

    // Not on the audio thread. start() restarts the workers when they are already running.
    void start(int numWorkers, int blockSize, double sampleRate);
    void stop();
    bool isRunning() const noexcept { return accepting.load(std::memory_order_relaxed); }

    // Audio thread: runs task(context, i) for every i below count, on the workers and on this thread, and
    // returns once all have finished. Returns false, having run nothing, when the pool is not running.
    bool run(int count, Task task, void* context) noexcept;

    // Audio thread (AudioProcessor::audioWorkgroupContextChanged): the workers join the host's workgroup,
    // so macOS schedules them for the audio deadline. Copying the workgroup retains it, which may allocate;
    // hosts call this when playback starts, not on every block.
    void setWorkgroup(const juce::AudioWorkgroup& workgroup) noexcept;

    // How much has been rendered side by side since the pool was made: jobs run() took, and the tasks of
    // those a worker thread rendered. MultiCoreCheck uses them to show the split really happened.
    uint64_t getJobsRun() const noexcept { return jobsRun.load(std::memory_order_relaxed); }
    uint64_t getTasksOnWorkers() const noexcept { return tasksOnWorkers.load(std::memory_order_relaxed); }

private:
    class Worker;
    static constexpr int maxWorkers = 15;

    bool claimTask(uint32_t generation, int& taskIndex) noexcept;
    void runClaimedTasks(uint32_t generation, bool onWorker) noexcept;
    void workerLoop(juce::WorkgroupToken& token, int& joinedWorkgroupVersion);

    juce::CriticalSection startStopLock;
    std::array<std::unique_ptr<Worker>, maxWorkers> workers;
    int numWorkers { 0 };

    // Running: run() is allowed (accepting) and how many audio threads are inside it (runners)
    std::atomic<bool> accepting { false };
    std::atomic<int> runners { 0 };
    std::atomic<bool> exiting { false };
    std::counting_semaphore<> wakeWorkers { 0 };

    // The job: generation (bits 32-63), task count (16-31) and the next task to take (0-15). The plain
    // fields are written before the generation is published and stay unchanged until every task is done.
    std::atomic<uint64_t> jobState { 0 };
    std::atomic<int> tasksDone { 0 };
    uint32_t generation { 0 };
    Task jobTask { nullptr };
    void* jobContext { nullptr };
    intptr_t jobFpStatus { 0 };

    juce::SpinLock workgroupLock;
    juce::AudioWorkgroup workgroup;
    std::atomic<int> workgroupVersion { 0 };

    std::atomic<uint64_t> jobsRun { 0 };
    std::atomic<uint64_t> tasksOnWorkers { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VoiceRenderPool)
};
