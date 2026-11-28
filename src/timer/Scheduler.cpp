#include "timer/Scheduler.h"

#include <cstddef>

Scheduler g_Scheduler;

ScheduledFunction Scheduler::Schedule(std::function<void()> callback, float delay, int maxCalls)
{
    const unsigned int id = m_nextScheduleId++;
    functions.push_back(ScheduledFunction_internal{
        std::move(callback),
        delay,
        0,
        maxCalls,
        g_engfuncs.pfnTime(),
        id,
    });
    return ScheduledFunction(id);
}

void Scheduler::Think()
{
    const float                        now = g_engfuncs.pfnTime();
    std::vector<std::function<void()>> funcsToCall;

    for (std::size_t i = 0; i < functions.size();)
    {
        ScheduledFunction_internal& func = functions[i];
        if (now - func.lastCall < func.delay)
        {
            ++i;
            continue;
        }

        // Wait to call function in case it adds or removes schedules during Think().
        funcsToCall.push_back(func.func);
        func.lastCall = now;
        ++func.callCount;

        if (func.maxCalls >= 0 && func.callCount >= func.maxCalls)
        {
            functions.erase(functions.begin() + static_cast<std::ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }

    for (auto& callback : funcsToCall)
    {
        callback();
    }
}

void Scheduler::RemoveTimer(ScheduledFunction sched)
{
    for (std::size_t i = 0; i < functions.size(); ++i)
    {
        if (functions[i].scheduleId == sched.scheduleId)
        {
            functions.erase(functions.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

bool ScheduledFunction::HasBeenRemoved() const
{
    for (const auto& entry : g_Scheduler.functions)
    {
        if (entry.scheduleId == scheduleId)
            return false;
    }
    return true;
}
