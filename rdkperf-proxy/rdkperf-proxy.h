#ifndef __RDK_PERF_PROXY_H__
#define __RDK_PERF_PROXY_H__

#include <pthread.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void* RDKPerfHandle;

void rdkperf_proxy_ReportProcess(pid_t pID);
void rdkperf_proxy_ReportThread(pthread_t tID);
void rdkperf_proxy_CloseThread(pthread_t tID);
void rdkperf_proxy_CloseProcess(pid_t pID);

RDKPerfHandle rdkperf_proxy_Start(const char* szName);
void rdkperf_proxy_Stop(RDKPerfHandle hPerf);
void rdkperf_proxy_SetThreshold(RDKPerfHandle hPerf, uint32_t nThresholdInUS);
uint64_t rdkperf_proxy_timestamp_us(void);

/* Compatibility aliases to keep modules readable during migration. */
#define RDKPerf_ReportProcess rdkperf_proxy_ReportProcess
#define RDKPerf_ReportThread rdkperf_proxy_ReportThread
#define RDKPerf_CloseThread rdkperf_proxy_CloseThread
#define RDKPerf_CloseProcess rdkperf_proxy_CloseProcess
#define RDKPerfStart rdkperf_proxy_Start
#define RDKPerfStop rdkperf_proxy_Stop
#define RDKPerfSetThreshold rdkperf_proxy_SetThreshold
#define RDKPerf_TimeStampUS rdkperf_proxy_timestamp_us

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus

class RDKPerfProxy
{
public:
    explicit RDKPerfProxy(const char* szName)
        : m_handle(rdkperf_proxy_Start(szName))
    {
    }

    RDKPerfProxy(const char* szName, uint32_t nThresholdInUS)
        : m_handle(rdkperf_proxy_Start(szName))
    {
        if (m_handle != nullptr)
        {
            rdkperf_proxy_SetThreshold(m_handle, nThresholdInUS);
        }
    }

    ~RDKPerfProxy()
    {
        if (m_handle != nullptr)
        {
            rdkperf_proxy_Stop(m_handle);
        }
    }

    void SetThreshold(uint32_t nThresholdInUS)
    {
        if (m_handle != nullptr)
        {
            rdkperf_proxy_SetThreshold(m_handle, nThresholdInUS);
        }
    }

    void SetThreshhold(uint32_t nThresholdInUS)
    {
        SetThreshold(nThresholdInUS);
    }

private:
    RDKPerfHandle m_handle;
};

class RDKPerfProxyInProc : public RDKPerfProxy
{
public:
    explicit RDKPerfProxyInProc(const char* szName)
        : RDKPerfProxy(szName)
    {
    }

    RDKPerfProxyInProc(const char* szName, uint32_t nThresholdInUS)
        : RDKPerfProxy(szName, nThresholdInUS)
    {
    }
};

class RDKPerfProxyRemote : public RDKPerfProxy
{
public:
    explicit RDKPerfProxyRemote(const char* szName)
        : RDKPerfProxy(szName)
    {
    }

    RDKPerfProxyRemote(const char* szName, uint32_t nThresholdInUS)
        : RDKPerfProxy(szName, nThresholdInUS)
    {
    }
};

class RDKPerfProxyEmpty
{
public:
    RDKPerfProxyEmpty(const char* szName, uint32_t nThresholdInUS)
    {
        (void)szName;
        (void)nThresholdInUS;
    }

    RDKPerfProxyEmpty(const char* szName)
    {
        (void)szName;
    }

    ~RDKPerfProxyEmpty() = default;

    void SetThreshold(uint32_t nThresholdInUS)
    {
        (void)nThresholdInUS;
    }

    void SetThreshhold(uint32_t nThresholdInUS)
    {
        SetThreshold(nThresholdInUS);
    }
};

#ifdef NO_PERF
#define RDKPerf RDKPerfProxyEmpty
#else
#ifdef PERF_REMOTE
#define RDKPerf RDKPerfProxyRemote
#else
#define RDKPerf RDKPerfProxyInProc
#endif
#endif

#endif /* __cplusplus */

#endif /* __RDK_PERF_PROXY_H__ */
