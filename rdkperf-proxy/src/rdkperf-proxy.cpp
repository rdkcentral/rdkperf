#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

#include "../rdkperf-proxy.h"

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

ReportProcessFn g_reportProcessFn = nullptr;
ReportThreadFn g_reportThreadFn = nullptr;
CloseThreadFn g_closeThreadFn = nullptr;
CloseProcessFn g_closeProcessFn = nullptr;
StartFn g_startFn = nullptr;
StopFn g_stopFn = nullptr;
SetThresholdFn g_setThresholdFn = nullptr;
TimestampFn g_timestampUsFn = nullptr;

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

    fprintf(stderr, "[rdkperf-proxy] %s: %s\n", action, detail);
}

void loadRealLibrary()
{
    if (g_realLibHandle != nullptr)
    {
        logProxyTrace("load", "librdkperf.so already loaded");
        return;
    }

    logProxyTrace("load", "attempting dlopen(librdkperf.so)");
    g_realLibHandle = dlopen("librdkperf.so", RTLD_LAZY | RTLD_LOCAL);
    if (g_realLibHandle == nullptr)
    {
        const char* error = dlerror();
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] load: failed to dlopen librdkperf.so: %s\n", error ? error : "unknown error");
        }
        return;
    }

    logProxyTrace("load", "dlopen(librdkperf.so) succeeded");
}

template <typename T>
T resolveSymbol(const char* symbolName)
{
    loadRealLibrary();

    if (g_realLibHandle == nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] resolve: skipping %s because librdkperf.so is unavailable\n", symbolName);
        }
        return nullptr;
    }

    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] resolve: looking up %s\n", symbolName);
    }
    dlerror();
    void* symbol = dlsym(g_realLibHandle, symbolName);
    const char* error = dlerror();
    if (error != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] resolve: failed to resolve %s: %s\n", symbolName, error);
        }
        return nullptr;
    }

    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] resolve: resolved %s successfully\n", symbolName);
    }
    return reinterpret_cast<T>(symbol);
}

void initResolvedFunctions()
{
    if (g_reportProcessFn != nullptr || g_reportThreadFn != nullptr || g_closeThreadFn != nullptr ||
        g_closeProcessFn != nullptr || g_startFn != nullptr || g_stopFn != nullptr || g_setThresholdFn != nullptr ||
        g_timestampUsFn != nullptr)
    {
        return;
    }

    g_reportProcessFn = resolveSymbol<ReportProcessFn>("RDKPerf_ReportProcess");
    g_reportThreadFn = resolveSymbol<ReportThreadFn>("RDKPerf_ReportThread");
    g_closeThreadFn = resolveSymbol<CloseThreadFn>("RDKPerf_CloseThread");
    g_closeProcessFn = resolveSymbol<CloseProcessFn>("RDKPerf_CloseProcess");
    g_startFn = resolveSymbol<StartFn>("RDKPerfStart");
    g_stopFn = resolveSymbol<StopFn>("RDKPerfStop");
    g_setThresholdFn = resolveSymbol<SetThresholdFn>("RDKPerfSetThreshold");
    g_timestampUsFn = resolveSymbol<TimestampFn>("RDKPerf_TimeStampUS");
}
} // namespace

extern "C" {

void rdkperf_proxy_ReportProcess(pid_t pID)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerf_ReportProcess(pid=%d)\n", (int)pID);
    }
    if (g_reportProcessFn != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerf_ReportProcess(pid=%d)\n", (int)pID);
        }
        g_reportProcessFn(pID);
    }
    else if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerf_ReportProcess(pid=%d) because real symbol is unavailable\n", (int)pID);
    }
}

void rdkperf_proxy_ReportThread(pthread_t tID)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerf_ReportThread(tid=%lu)\n", (unsigned long)tID);
    }
    if (g_reportThreadFn != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerf_ReportThread(tid=%lu)\n", (unsigned long)tID);
        }
        g_reportThreadFn(tID);
    }
    else if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerf_ReportThread(tid=%lu) because real symbol is unavailable\n", (unsigned long)tID);
    }
}

void rdkperf_proxy_CloseThread(pthread_t tID)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerf_CloseThread(tid=%lu)\n", (unsigned long)tID);
    }
    if (g_closeThreadFn != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerf_CloseThread(tid=%lu)\n", (unsigned long)tID);
        }
        g_closeThreadFn(tID);
    }
    else if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerf_CloseThread(tid=%lu) because real symbol is unavailable\n", (unsigned long)tID);
    }
}

void rdkperf_proxy_CloseProcess(pid_t pID)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerf_CloseProcess(pid=%d)\n", (int)pID);
    }
    if (g_closeProcessFn != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerf_CloseProcess(pid=%d)\n", (int)pID);
        }
        g_closeProcessFn(pID);
    }
    else if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerf_CloseProcess(pid=%d) because real symbol is unavailable\n", (int)pID);
    }
}

RDKPerfHandle rdkperf_proxy_Start(const char* szName)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerfStart(name=%s)\n", szName ? szName : "<null>");
    }
    if (g_startFn != nullptr)
    {
        RDKPerfHandle handle = g_startFn(szName);
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerfStart(name=%s) => handle=%p\n", szName ? szName : "<null>", handle);
        }
        return handle;
    }

    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerfStart(name=%s) because real symbol is unavailable\n", szName ? szName : "<null>");
    }
    return nullptr;
}

void rdkperf_proxy_Stop(RDKPerfHandle hPerf)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerfStop(handle=%p)\n", hPerf);
    }
    if (g_stopFn != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerfStop(handle=%p)\n", hPerf);
        }
        g_stopFn(hPerf);
    }
    else if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerfStop(handle=%p) because real symbol is unavailable\n", hPerf);
    }
}

void rdkperf_proxy_SetThreshold(RDKPerfHandle hPerf, uint32_t nThresholdInUS)
{
    initResolvedFunctions();
    if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] call: RDKPerfSetThreshold(handle=%p, threshold=%u us)\n", hPerf, nThresholdInUS);
    }
    if (g_setThresholdFn != nullptr)
    {
        if (isTraceEnabled())
        {
            fprintf(stderr, "[rdkperf-proxy] forwarding: RDKPerfSetThreshold(handle=%p, threshold=%u us)\n", hPerf, nThresholdInUS);
        }
        g_setThresholdFn(hPerf, nThresholdInUS);
    }
    else if (isTraceEnabled())
    {
        fprintf(stderr, "[rdkperf-proxy] no-op: RDKPerfSetThreshold(handle=%p, threshold=%u us) because real symbol is unavailable\n", hPerf, nThresholdInUS);
    }
}

uint64_t rdkperf_proxy_timestamp_us(void)
{
    initResolvedFunctions();
    if (g_timestampUsFn != nullptr)
    {
        return g_timestampUsFn();
    }

    struct timeval now;
    if (gettimeofday(&now, NULL) != 0)
    {
        return 0;
    }

    return (uint64_t)now.tv_sec * UINT64_C(1000000) + (uint64_t)now.tv_usec;
}

} // extern "C"
