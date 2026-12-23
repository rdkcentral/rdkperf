#include <atomic>
#include <dlfcn.h>
#include <mutex>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#include "../rdkperf-proxy.h"

namespace
{
enum eLogLevel
{
    eTrace,
    eWarning,
    eError
};

constexpr size_t LOG_MESSAGE_SIZE = 4096;

void* g_realLibHandle = nullptr;

using ReportProcessFn = void (*)(pid_t);
using ReportThreadFn = void (*)(pthread_t);
using CloseThreadFn = void (*)(pthread_t);
using CloseProcessFn = void (*)(pid_t);
using StartFn = RDKPerfHandle (*)(const char*);
using StopFn = void (*)(RDKPerfHandle);
using SetThresholdFn = void (*)(RDKPerfHandle, uint32_t);
using TimestampFn = uint64_t (*)();

ReportProcessFn g_reportProcessFn = nullptr;
ReportThreadFn g_reportThreadFn = nullptr;
CloseThreadFn g_closeThreadFn = nullptr;
CloseProcessFn g_closeProcessFn = nullptr;
StartFn g_startFn = nullptr;
StopFn g_stopFn = nullptr;
SetThresholdFn g_setThresholdFn = nullptr;
TimestampFn g_timestampUsFn = nullptr;

// Logs directly; RDKPerfLogging is internal to librdkperf (not a public C symbol), so the proxy doesn't use it.
void proxyLog(eLogLevel level, const char* function, int line, const char* format, ...)
{
    char message[LOG_MESSAGE_SIZE];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    FILE* output = level == eError ? stderr : stdout;
    fprintf(output, "[RDKPerfProxy P %d : T %lX] : %s(%d) : %s", (int)getpid(), (unsigned long)pthread_self(), function, line, message);
    fflush(output);
}

bool isTraceEnabled()
{
    const char* env = getenv("RDKPERF_PROXY_TRACE");
    if (env == nullptr)
    {
        fprintf(stderr,"[rdkperf-proxy] RDKPERF_PROXY_TRACE is not set\n");
        return true;
    }
    proxyLog(eError, __FUNCTION__, __LINE__, "[rdkperf-proxy] RDKPERF_PROXY_TRACE %s \n",env);
    return true;
#if 0    
    return env != nullptr && env[0] != '\0' && strcmp(env, "0") != 0 && strcmp(env, "false") != 0 && strcmp(env, "False") != 0;
#endif    
}

void logProxyTrace(const char* action, const char* detail)
{
    if (!isTraceEnabled())
    {
        return;
    }

    proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] %s: %s\n", action, detail);
}

std::atomic<bool> g_proxyEnabled{false};

void initializeRealLibrary()
{
    fprintf(stderr, "[rdkperf-proxy] init: attempting dlopen(librdkperf.so)\n");
     proxyLog(eError, __FUNCTION__, __LINE__, "[##rdkperf-proxy] attempting dlopen(librdkperf.so)");
    logProxyTrace("load", "attempting dlopen(librdkperf.so)");
    g_realLibHandle = dlopen("librdkperf.so", RTLD_LAZY | RTLD_LOCAL);
    if (g_realLibHandle == nullptr)
    {
        const char* error = dlerror();
        fprintf(stderr, "[rdkperf-proxy] init: dlopen(librdkperf.so) FAILED: %s\n", error ? error : "unknown error");
        proxyLog(eError, __FUNCTION__, __LINE__, "[rdkperf-proxy] load: failed to dlopen librdkperf.so: %s\n", error ? error : "unknown error");
        g_proxyEnabled.store(false, std::memory_order_release);
        return;
    }

    fprintf(stderr, "[rdkperf-proxy] init: dlopen(librdkperf.so) succeeded\n");
    logProxyTrace("load", "dlopen(librdkperf.so) succeeded");

    auto resolve = [&](const char* symbolName) -> void* {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] resolve: looking up %s\n", symbolName);
        }
        dlerror();
        void* symbol = dlsym(g_realLibHandle, symbolName);
        const char* error = dlerror();
        if (error != nullptr)
        {
            fprintf(stderr, "[rdkperf-proxy] init: symbol resolve failed for %s: %s\n", symbolName, error);
            if (isTraceEnabled())
            {
                proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] resolve: failed to resolve %s: %s\n", symbolName, error);
            }
            return nullptr;
        }

        fprintf(stderr, "[rdkperf-proxy] init: symbol resolved: %s -> %p\n", symbolName, symbol);
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] resolve: resolved %s successfully\n", symbolName);
        }
        return symbol;
    };

    void* reportProcess = resolve("RDKPerf_ReportProcess");
    void* reportThread = resolve("RDKPerf_ReportThread");
    void* closeThread = resolve("RDKPerf_CloseThread");
    void* closeProcess = resolve("RDKPerf_CloseProcess");
    void* start = resolve("RDKPerfStart");
    void* stop = resolve("RDKPerfStop");
    void* setThreshold = resolve("RDKPerfSetThreshold");
    void* timestampUs = resolve("RDKPerf_TimeStampUS");

    if (reportProcess == nullptr || reportThread == nullptr || closeThread == nullptr || closeProcess == nullptr ||
        start == nullptr || stop == nullptr || setThreshold == nullptr || timestampUs == nullptr)
    {
        if (isTraceEnabled())
        {
            proxyLog(eError, __FUNCTION__, __LINE__, "[rdkperf-proxy] init: one or more symbols were missing; proxy will no-op all calls\n");
        }
        dlclose(g_realLibHandle);
        g_realLibHandle = nullptr;
        g_reportProcessFn = nullptr;
        g_reportThreadFn = nullptr;
        g_closeThreadFn = nullptr;
        g_closeProcessFn = nullptr;
        g_startFn = nullptr;
        g_stopFn = nullptr;
        g_setThresholdFn = nullptr;
        g_timestampUsFn = nullptr;
        g_proxyEnabled.store(false, std::memory_order_release);
        return;
    }

    g_reportProcessFn = reinterpret_cast<ReportProcessFn>(reportProcess);
    g_reportThreadFn = reinterpret_cast<ReportThreadFn>(reportThread);
    g_closeThreadFn = reinterpret_cast<CloseThreadFn>(closeThread);
    g_closeProcessFn = reinterpret_cast<CloseProcessFn>(closeProcess);
    g_startFn = reinterpret_cast<StartFn>(start);
    g_stopFn = reinterpret_cast<StopFn>(stop);
    g_setThresholdFn = reinterpret_cast<SetThresholdFn>(setThreshold);
    g_timestampUsFn = reinterpret_cast<TimestampFn>(timestampUs);

    g_proxyEnabled.store(true, std::memory_order_release);
    logProxyTrace("load", "real rdkperf library fully resolved and active");
}

void initResolvedFunctions()
{
    static std::once_flag g_initOnce;
    std::call_once(g_initOnce, initializeRealLibrary);
}
} // namespace

extern "C" {

void rdkperf_proxy_ReportProcess(pid_t pID)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerf_ReportProcess(pid=%d) because real library is unavailable\n", (int)pID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerf_ReportProcess(pid=%d)\n", (int)pID);
    }
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerf_ReportProcess(pid=%d)\n", (int)pID);
    }
    g_reportProcessFn(pID);
}

void rdkperf_proxy_ReportThread(pthread_t tID)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerf_ReportThread(tid=%lu) because real library is unavailable\n", (unsigned long)tID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerf_ReportThread(tid=%lu)\n", (unsigned long)tID);
    }
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerf_ReportThread(tid=%lu)\n", (unsigned long)tID);
    }
    g_reportThreadFn(tID);
}

void rdkperf_proxy_CloseThread(pthread_t tID)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerf_CloseThread(tid=%lu) because real library is unavailable\n", (unsigned long)tID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerf_CloseThread(tid=%lu)\n", (unsigned long)tID);
    }
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerf_CloseThread(tid=%lu)\n", (unsigned long)tID);
    }
    g_closeThreadFn(tID);
}

void rdkperf_proxy_CloseProcess(pid_t pID)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerf_CloseProcess(pid=%d) because real library is unavailable\n", (int)pID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerf_CloseProcess(pid=%d)\n", (int)pID);
    }
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerf_CloseProcess(pid=%d)\n", (int)pID);
    }
    g_closeProcessFn(pID);
}

RDKPerfHandle rdkperf_proxy_Start(const char* szName)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerfStart(name=%s) because real library is unavailable\n", szName ? szName : "<null>");
        }
        return nullptr;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerfStart(name=%s)\n", szName ? szName : "<null>");
    }
    RDKPerfHandle handle = g_startFn(szName);
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerfStart(name=%s) => handle=%p\n", szName ? szName : "<null>", handle);
    }
    return handle;
}

void rdkperf_proxy_Stop(RDKPerfHandle hPerf)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerfStop(handle=%p) because real library is unavailable\n", hPerf);
        }
        return;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerfStop(handle=%p)\n", hPerf);
    }
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerfStop(handle=%p)\n", hPerf);
    }
    g_stopFn(hPerf);
}

void rdkperf_proxy_SetThreshold(RDKPerfHandle hPerf, uint32_t nThresholdInUS)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        if (isTraceEnabled())
        {
            proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] no-op: RDKPerfSetThreshold(handle=%p, threshold=%u us) because real library is unavailable\n", hPerf, nThresholdInUS);
        }
        return;
    }

    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] call: RDKPerfSetThreshold(handle=%p, threshold=%u us)\n", hPerf, nThresholdInUS);
    }
    if (isTraceEnabled())
    {
        proxyLog(eTrace, __FUNCTION__, __LINE__, "[rdkperf-proxy] forwarding: RDKPerfSetThreshold(handle=%p, threshold=%u us)\n", hPerf, nThresholdInUS);
    }
    g_setThresholdFn(hPerf, nThresholdInUS);
}

uint64_t rdkperf_proxy_timestamp_us(void)
{
    initResolvedFunctions();
    if (!g_proxyEnabled.load(std::memory_order_acquire))
    {
        struct timeval now;
        if (gettimeofday(&now, NULL) != 0)
        {
            return 0;
        }

        return (uint64_t)now.tv_sec * UINT64_C(1000000) + (uint64_t)now.tv_usec;
    }

    return g_timestampUsFn();
}

} // extern "C"

// Interposes the C++ RDKPerfInProc symbols exported by librdkperf.so so that code built
// against rdk_perf.h is routed through the proxy. The real ctor/dtor are resolved from the
// dlopen'd library and run on the caller's storage, so the real object layout is kept.
// Do not call rdkperf_proxy_Start/Stop from here: librdkperf's RDKPerfStart does
// "new RDKPerfInProc", which would resolve back to these functions and recurse.
namespace
{
using InProcCtor1Fn = void* (*)(void*, const char*);
using InProcCtor2Fn = void* (*)(void*, const char*, uint32_t);
using InProcDtorFn = void* (*)(void*);
using InProcSetThresholdFn = void (*)(void*, uint32_t);

InProcCtor1Fn g_inProcCtor1 = nullptr;
InProcCtor2Fn g_inProcCtor2 = nullptr;
InProcDtorFn g_inProcDtor = nullptr;
InProcSetThresholdFn g_inProcSetThreshold = nullptr;
InProcSetThresholdFn g_inProcSetThreshhold = nullptr;

bool inProcReady()
{
    static std::once_flag once;
    std::call_once(once, []() {
        initResolvedFunctions();
        if (!g_proxyEnabled.load(std::memory_order_acquire) || g_realLibHandle == nullptr)
        {
            return;
        }
        auto ctor1 = reinterpret_cast<InProcCtor1Fn>(dlsym(g_realLibHandle, "_ZN13RDKPerfInProcC1EPKc"));
        auto ctor2 = reinterpret_cast<InProcCtor2Fn>(dlsym(g_realLibHandle, "_ZN13RDKPerfInProcC1EPKcj"));
        auto dtor = reinterpret_cast<InProcDtorFn>(dlsym(g_realLibHandle, "_ZN13RDKPerfInProcD1Ev"));
        auto setThr = reinterpret_cast<InProcSetThresholdFn>(dlsym(g_realLibHandle, "_ZN13RDKPerfInProc12SetThresholdEj"));
        auto setThrr = reinterpret_cast<InProcSetThresholdFn>(dlsym(g_realLibHandle, "_ZN13RDKPerfInProc13SetThreshholdEj"));
        if (ctor1 == nullptr || ctor2 == nullptr || dtor == nullptr || setThr == nullptr || setThrr == nullptr)
        {
            fprintf(stderr, "[rdkperf-proxy] init: RDKPerfInProc symbols missing in librdkperf.so; InProc calls will no-op\n");
            return;
        }
        g_inProcCtor1 = ctor1;
        g_inProcCtor2 = ctor2;
        g_inProcDtor = dtor;
        g_inProcSetThreshold = setThr;
        g_inProcSetThreshhold = setThrr;
        fprintf(stderr, "[rdkperf-proxy] init: RDKPerfInProc forwarding active\n");
    });
    return g_inProcDtor != nullptr;
}
} // namespace

// Same name and signatures as librdkperf's class so the mangled symbols match. Never
// instantiated here (no members); callers allocate the real, larger object.
class RDKPerfInProc
{
public:
    RDKPerfInProc(const char* szName);
    RDKPerfInProc(const char* szName, uint32_t nThresholdInUS);
    ~RDKPerfInProc();
    void SetThreshold(uint32_t nThresholdInUS);
    void SetThreshhold(uint32_t nThresholdInUS);
};

RDKPerfInProc::RDKPerfInProc(const char* szName)
{
    if (inProcReady()) { g_inProcCtor1(this, szName); }
}

RDKPerfInProc::RDKPerfInProc(const char* szName, uint32_t nThresholdInUS)
{
    if (inProcReady()) { g_inProcCtor2(this, szName, nThresholdInUS); }
}

RDKPerfInProc::~RDKPerfInProc()
{
    if (inProcReady()) { g_inProcDtor(this); }
}

void RDKPerfInProc::SetThreshold(uint32_t nThresholdInUS)
{
    if (inProcReady()) { g_inProcSetThreshold(this, nThresholdInUS); }
}

void RDKPerfInProc::SetThreshhold(uint32_t nThresholdInUS)
{
    if (inProcReady()) { g_inProcSetThreshhold(this, nThresholdInUS); }
}

