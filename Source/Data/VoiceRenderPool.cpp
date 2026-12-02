#include "VoiceRenderPool.h"
#include "AppPaths.h"

#if JUCE_INTEL
 #include <immintrin.h>
#elif JUCE_ARM && JUCE_MSVC
 #include <intrin.h>
#endif

namespace
{
// One pause of a busy-wait: lets the other hardware thread of the core run and saves power, without
// giving the time slice away the way yielding to the scheduler would
inline void cpuRelax() noexcept
{
   #if JUCE_INTEL
    _mm_pause();
   #elif JUCE_ARM && JUCE_MSVC
    __yield();
   #elif JUCE_ARM
    __asm__ __volatile__ ("yield");
   #endif
}

// The floating-point control register (rounding, flush-to-zero), copied from the audio thread to the
// workers. JUCE keeps its own accessors private.
inline intptr_t getFpMode() noexcept
{
   #if JUCE_INTEL
    return (intptr_t) _mm_getcsr();
   #elif JUCE_ARM && JUCE_64BIT && (JUCE_CLANG || JUCE_GCC)
    uint64_t fpcr = 0;
    __asm__ __volatile__ ("mrs %0, fpcr" : "=r" (fpcr));
    return (intptr_t) fpcr;
   #else
    return 0;
   #endif
}

inline void setFpMode(intptr_t mode) noexcept
{
   #if JUCE_INTEL
    _mm_setcsr((unsigned int) mode);
   #elif JUCE_ARM && JUCE_64BIT && (JUCE_CLANG || JUCE_GCC)
    __asm__ __volatile__ ("msr fpcr, %0" : : "r" ((uint64_t) mode));
   #else
    juce::ignoreUnused(mode);   // elsewhere workers keep their own mode; flush-to-zero is set below
   #endif
}

constexpr uint64_t taskBits = 16;
constexpr uint64_t taskMask = (1u << taskBits) - 1;
} // namespace

class VoiceRenderPool::Worker final : public juce::Thread
{
public:
    Worker(VoiceRenderPool& owner, int index)
        : juce::Thread("SKIFT voices " + juce::String(index + 1)), pool(owner)
    {
    }

    void run() override
    {
        juce::ScopedNoDenormals noDenormals;   // as processBlock; replaced by the audio thread's own mode per task
        juce::WorkgroupToken token;   // leaves the workgroup when the thread ends
        int joinedWorkgroupVersion = 0;
        pool.workerLoop(token, joinedWorkgroupVersion);
    }

private:
    VoiceRenderPool& pool;
};

std::atomic<bool>& VoiceRenderPool::wanted() noexcept
{
    static std::atomic<bool> setting { false };
    return setting;
}

void VoiceRenderPool::loadSettingOnce()
{
    static const bool loaded = []
    {
        if (const auto xml = juce::parseXML(AppPaths::uiSettingsFile()); xml != nullptr)
            wanted().store(xml->getIntAttribute("multiCoreVoices", 0) != 0, std::memory_order_relaxed);
        return true;
    }();
    juce::ignoreUnused(loaded);
}

int VoiceRenderPool::defaultWorkerCount(int maxTasks) noexcept
{
    return juce::jlimit(0, juce::jmin(maxWorkers, maxTasks - 1), juce::SystemStats::getNumPhysicalCpus() - 1);
}

VoiceRenderPool::VoiceRenderPool() = default;

VoiceRenderPool::~VoiceRenderPool()
{
    stop();
}

void VoiceRenderPool::start(int workerCount, int blockSize, double sampleRate)
{
    const juce::ScopedLock sl(startStopLock);
    stop();

    const int count = juce::jlimit(0, maxWorkers, workerCount);
    const auto options = juce::Thread::RealtimeOptions {}
        .withApproximateAudioProcessingTime(juce::jmax(1, blockSize), sampleRate > 0.0 ? sampleRate : 44100.0);

    for (int index = 0; index < count; ++index)
    {
        auto worker = std::make_unique<Worker>(*this, index);
        if (! worker->startRealtimeThread(options) && ! worker->startThread(juce::Thread::Priority::highest))
            break;   // keep the workers that did start
        workers[(size_t) index] = std::move(worker);
        numWorkers = index + 1;
    }

    if (numWorkers > 0)
        accepting.store(true, std::memory_order_seq_cst);
}

void VoiceRenderPool::stop()
{
    const juce::ScopedLock sl(startStopLock);

    // run() announces itself in `runners` before it checks `accepting`, and this clears `accepting` before
    // it reads `runners`: once both have happened, no run() is inside and none can start
    accepting.store(false, std::memory_order_seq_cst);
    while (runners.load(std::memory_order_seq_cst) != 0)
        juce::Thread::yield();

    if (numWorkers == 0)
        return;

    exiting.store(true, std::memory_order_release);
    wakeWorkers.release(numWorkers);
    for (int index = 0; index < numWorkers; ++index)
    {
        workers[(size_t) index]->stopThread(5000);
        workers[(size_t) index].reset();
    }
    numWorkers = 0;

    while (wakeWorkers.try_acquire())
        ;
    exiting.store(false, std::memory_order_release);
}

bool VoiceRenderPool::run(int count, Task task, void* context) noexcept
{
    if (count <= 0)
        return true;

    runners.fetch_add(1, std::memory_order_seq_cst);
    if (! accepting.load(std::memory_order_seq_cst) || (uint64_t) count > taskMask)
    {
        runners.fetch_sub(1, std::memory_order_release);
        return false;
    }

    // Every task of the previous job has finished, so nothing reads these while they change
    jobTask = task;
    jobContext = context;
    jobFpStatus = getFpMode();
    tasksDone.store(0, std::memory_order_relaxed);
    ++generation;
    jobState.store(((uint64_t) generation << 32) | ((uint64_t) count << taskBits), std::memory_order_release);

    if (const int toWake = juce::jmin(numWorkers, count - 1); toWake > 0)
        wakeWorkers.release(toWake);

    runClaimedTasks(generation, false);

    // Only tasks a worker has taken and is running are left
    while (tasksDone.load(std::memory_order_acquire) < count)
        cpuRelax();

    jobsRun.fetch_add(1, std::memory_order_relaxed);
    runners.fetch_sub(1, std::memory_order_release);
    return true;
}

bool VoiceRenderPool::claimTask(uint32_t jobGeneration, int& taskIndex) noexcept
{
    auto state = jobState.load(std::memory_order_acquire);
    for (;;)
    {
        const auto next = state & taskMask;
        const auto count = (state >> taskBits) & taskMask;
        if ((uint32_t) (state >> 32) != jobGeneration || next >= count)
            return false;

        if (jobState.compare_exchange_weak(state, state + 1, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            taskIndex = (int) next;
            return true;
        }
    }
}

void VoiceRenderPool::runClaimedTasks(uint32_t jobGeneration, bool onWorker) noexcept
{
    int taskIndex = 0;
    while (claimTask(jobGeneration, taskIndex))
    {
        if (getFpMode() != jobFpStatus)
            setFpMode(jobFpStatus);

        jobTask(jobContext, taskIndex);
        if (onWorker)
            tasksOnWorkers.fetch_add(1, std::memory_order_relaxed);
        tasksDone.fetch_add(1, std::memory_order_release);
    }
}

void VoiceRenderPool::workerLoop(juce::WorkgroupToken& token, int& joinedWorkgroupVersion)
{
    for (;;)
    {
        wakeWorkers.acquire();
        if (exiting.load(std::memory_order_acquire))
            return;

        if (const int version = workgroupVersion.load(std::memory_order_acquire); version != joinedWorkgroupVersion)
        {
            juce::AudioWorkgroup current;
            {
                const juce::SpinLock::ScopedLockType sl(workgroupLock);
                current = workgroup;
            }
            if (current)
                current.join(token);
            else
                token.reset();
            joinedWorkgroupVersion = version;
        }

        runClaimedTasks((uint32_t) (jobState.load(std::memory_order_acquire) >> 32), true);
    }
}

void VoiceRenderPool::setWorkgroup(const juce::AudioWorkgroup& newWorkgroup) noexcept
{
    {
        const juce::SpinLock::ScopedLockType sl(workgroupLock);
        workgroup = newWorkgroup;
    }
    workgroupVersion.fetch_add(1, std::memory_order_release);
}
