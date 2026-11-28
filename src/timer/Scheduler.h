#pragma once

#include <extdll.h>
#include <meta_api.h>

#include <functional>
#include <utility>
#include <vector>

struct ScheduledFunction_internal
{
    std::function<void()> func;
    float                 delay;
    int                   callCount;
    int                   maxCalls; // infinite if < 0
    float                 lastCall;
    unsigned int          scheduleId;
};

class ScheduledFunction
{
public:
    unsigned int scheduleId = 0;

    ScheduledFunction() = default;
    explicit ScheduledFunction(unsigned int id) : scheduleId(id)
    {
    }

    bool HasBeenRemoved() const;
};

class Scheduler
{
public:
    std::vector<ScheduledFunction_internal> functions;

    template <typename F, typename... Args>
    ScheduledFunction SetTimeout(F&& func, float delay, Args&&... args)
    {
        return Schedule(std::bind(std::forward<F>(func), std::forward<Args>(args)...), delay, 1);
    }

    template <typename F, typename... Args>
    ScheduledFunction SetInterval(F&& func, float delay, int maxCalls, Args&&... args)
    {
        return Schedule(std::bind(std::forward<F>(func), std::forward<Args>(args)...), delay, maxCalls);
    }

    void Think();
    void RemoveTimer(ScheduledFunction schedule);

private:
    ScheduledFunction Schedule(std::function<void()> callback, float delay, int maxCalls);

    unsigned int m_nextScheduleId = 1;
};

extern Scheduler g_Scheduler;
