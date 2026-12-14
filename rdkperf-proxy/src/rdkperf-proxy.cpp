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
#include "rdk_perf_logging.h"

namespace
{
void* g_realLibHandle = nullptr;

using ReportProcessFn = void (*)(pid_t);
using ReportThreadFn = void (*)(pthread_t);
using CloseThreadFn = void (*)(pthread_t);
using CloseProcessFn = void (*)(pid_t);
using StartFn = RDKPerfHandle (*)(const char*);
using StopFn = void (*)(RDKPerfHandle);
using SetThresholdFn = void (*)(RDKPerfHandle, uint32_t);
using TimestampFn = uint64_t (*)();
using LoggingFn = void (*)(eLogLevel, const char*, int, const char*, ...);

ReportProcessFn g_reportProcessFn = nullptr;
ReportThreadFn g_reportThreadFn = nullptr;
CloseThreadFn g_closeThreadFn = nullptr;
CloseProcessFn g_closeProcessFn = nullptr;
StartFn g_startFn = nullptr;
StopFn g_stopFn = nullptr;
SetThresholdFn g_setThresholdFn = nullptr;
TimestampFn g_timestampUsFn = nullptr;
LoggingFn g_loggingFn = nullptr;

extern "C" void RDKPerfLogging(eLogLevel level, const char* function, int line, const char* format, ...)
{
    char message[LOG_MESSAGE_SIZE];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    if (g_loggingFn != nullptr)
    {
        g_loggingFn(level, function, line, "%s", message);
        return;
    }

    char prefixed[LOG_MESSAGE_SIZE];
    snprintf(prefixed, sizeof(prefixed), "[rdkperf-proxy] : %s(%d) : %s", function ? function : "", line, message);
    FILE* output = level == eError ? stderr : stdout;
    fputs(prefixed, output);
    fflush(output);
}

bool isTraceEnabled()
{
    const char* env = getenv("RDKPERF_PROXY_TRACE");
    return env != nullptr && env[0] != '\0' && strcmp(env, "0") != 0 && strcmp(env, "false") != 0 && strcmp(env, "False") != 0;
}

void logProxyTrace(const char* action, const char* detail)
{
    if (!isTraceEnabled())
    {
        return;
    }

    LOG(eTrace, "[rdkperf-proxy] %s: %s\n", action, detail);
}

std::atomic<bool> g_proxyEnabled{false};

void initializeRealLibrary()
{
    logProxyTrace("load", "attempting dlopen(librdkperf.so)");
    g_realLibHandle = dlopen("librdkperf.so", RTLD_LAZY | RTLD_LOCAL);
    if (g_realLibHandle == nullptr)
    {
        const char* error = dlerror();
        if (isTraceEnabled())
        {
            LOG(eError, "[rdkperf-proxy] load: failed to dlopen librdkperf.so: %s\n", error ? error : "unknown error");
        }
        g_loggingFn = nullptr;
        g_proxyEnabled.store(false, std::memory_order_release);
        return;
    }

    logProxyTrace("load", "dlopen(librdkperf.so) succeeded");

    auto resolve = [&](const char* symbolName) -> void* {
        if (isTraceEnabled())
        {
            LOG(eTrace, "[rdkperf-proxy] resolve: looking up %s\n", symbolName);
        }
        dlerror();
        void* symbol = dlsym(g_realLibHandle, symbolName);
        const char* error = dlerror();
        if (error != nullptr)
        {
            if (isTraceEnabled())
            {
                LOG(eTrace, "[rdkperf-proxy] resolve: failed to resolve %s: %s\n", symbolName, error);
            }
            return nullptr;
        }

        if (isTraceEnabled())
        {
            LOG(eTrace, "[rdkperf-proxy] resolve: resolved %s successfully\n", symbolName);
        }
        return symbol;
    };

    void* logging = resolve("RDKPerfLogging");
    g_loggingFn = logging != nullptr ? reinterpret_cast<LoggingFn>(logging) : nullptr;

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
            LOG(eError, "[rdkperf-proxy] init: one or more symbols were missing; proxy will no-op all calls\n");
        }
        dlclose(g_realLibHandle);
        g_realLibHandle = nullptr;
        g_loggingFn = nullptr;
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerf_ReportProcess(pid=%d) because real library is unavailable\n", (int)pID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerf_ReportProcess(pid=%d)\n", (int)pID);
    }
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerf_ReportProcess(pid=%d)\n", (int)pID);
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerf_ReportThread(tid=%lu) because real library is unavailable\n", (unsigned long)tID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerf_ReportThread(tid=%lu)\n", (unsigned long)tID);
    }
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerf_ReportThread(tid=%lu)\n", (unsigned long)tID);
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerf_CloseThread(tid=%lu) because real library is unavailable\n", (unsigned long)tID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerf_CloseThread(tid=%lu)\n", (unsigned long)tID);
    }
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerf_CloseThread(tid=%lu)\n", (unsigned long)tID);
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerf_CloseProcess(pid=%d) because real library is unavailable\n", (int)pID);
        }
        return;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerf_CloseProcess(pid=%d)\n", (int)pID);
    }
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerf_CloseProcess(pid=%d)\n", (int)pID);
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerfStart(name=%s) because real library is unavailable\n", szName ? szName : "<null>");
        }
        return nullptr;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerfStart(name=%s)\n", szName ? szName : "<null>");
    }
    RDKPerfHandle handle = g_startFn(szName);
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerfStart(name=%s) => handle=%p\n", szName ? szName : "<null>", handle);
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerfStop(handle=%p) because real library is unavailable\n", hPerf);
        }
        return;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerfStop(handle=%p)\n", hPerf);
    }
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerfStop(handle=%p)\n", hPerf);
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
            LOG(eTrace, "[rdkperf-proxy] no-op: RDKPerfSetThreshold(handle=%p, threshold=%u us) because real library is unavailable\n", hPerf, nThresholdInUS);
        }
        return;
    }

    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] call: RDKPerfSetThreshold(handle=%p, threshold=%u us)\n", hPerf, nThresholdInUS);
    }
    if (isTraceEnabled())
    {
        LOG(eTrace, "[rdkperf-proxy] forwarding: RDKPerfSetThreshold(handle=%p, threshold=%u us)\n", hPerf, nThresholdInUS);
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

