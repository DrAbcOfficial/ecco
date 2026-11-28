#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>
#include "api/HookDef.h"

namespace
{
template <typename Fn>
class HookList
{
public:
    bool Empty() const { return m_hooks.empty(); }

    void Add(Fn func)
    {
        if (!func)
            return;
        if (m_dispatchDepth > 0)
        {
            m_pendingOps.push_back(PendingOp{PendingOp::Kind::Add, func});
            return;
        }
        m_hooks.push_back(func);
    }

    void Remove(Fn func)
    {
        if (!func)
            return;
        if (m_dispatchDepth > 0)
        {
            m_pendingOps.push_back(PendingOp{PendingOp::Kind::Remove, func});
            return;
        }
        ApplyRemove(func);
    }

    template <typename... Args>
    void Dispatch(Args&&... args)
    {
        // 分发期间增删同类 Hook 延迟至最外层分发结束后按序应用，避免迭代器失效。
        struct DispatchGuard
        {
            HookList* self;
            ~DispatchGuard()
            {
                if (--self->m_dispatchDepth == 0)
                    self->FlushPendingOps();
            }
        };

        ++m_dispatchDepth;
        DispatchGuard guard{this};

        for (Fn hook : m_hooks)
        {
            hook(args...);
        }
    }

private:
    struct PendingOp
    {
        enum class Kind
        {
            Add,
            Remove
        };
        Kind kind;
        Fn   func;
    };

    void ApplyRemove(Fn func)
    {
        m_hooks.erase(std::remove(m_hooks.begin(), m_hooks.end(), func), m_hooks.end());
    }

    void FlushPendingOps()
    {
        if (m_pendingOps.empty())
            return;
        auto ops = std::move(m_pendingOps);
        m_pendingOps.clear();
        for (const auto& op : ops)
        {
            if (op.kind == PendingOp::Kind::Add)
                m_hooks.push_back(op.func);
            else
                ApplyRemove(op.func);
        }
    }

    std::vector<Fn>        m_hooks;
    std::vector<PendingOp> m_pendingOps;
    std::size_t            m_dispatchDepth = 0;
};

HookList<Hook_OnPlayerCreditsChanged> s_hooksOnPlayerCreditsChanged;
HookList<Hook_OnPlayerScoreToCredits> s_hooksOnPlayerScoreToCredits;
HookList<Hook_OnMenuExcuted>          s_hooksOnMenuExcuted;
} // namespace

bool HasPlayerCreditsChangedHooks()
{
    return !s_hooksOnPlayerCreditsChanged.Empty();
}

void Call_OnPlayerCreditsChanged(IPlayerStorageItem* player, int oldCredits, int& credits)
{
    s_hooksOnPlayerCreditsChanged.Dispatch(player, oldCredits, credits);
}

void Call_OnPlayerScoreToCredits(IPlayerStorageItem* player, int score, int& added)
{
    s_hooksOnPlayerScoreToCredits.Dispatch(player, score, added);
}

void Call_OnMenuExcuted(IEccoBaseExcutor* menu, IPlayerStorageItem* player)
{
    s_hooksOnMenuExcuted.Dispatch(menu, player);
}

void AddHook(Hook_Type type, void* func)
{
    switch (type)
    {
        case Hook_Type::ON_PLAYER_CREDITS_CHANGED:
            s_hooksOnPlayerCreditsChanged.Add(reinterpret_cast<Hook_OnPlayerCreditsChanged>(func));
            break;
        case Hook_Type::ON_PLAYER_SCORE_TO_CREDITS:
            s_hooksOnPlayerScoreToCredits.Add(reinterpret_cast<Hook_OnPlayerScoreToCredits>(func));
            break;
        case Hook_Type::ON_MENU_EXCUTE:
            s_hooksOnMenuExcuted.Add(reinterpret_cast<Hook_OnMenuExcuted>(func));
            break;
    }
}

void RemoveHook(Hook_Type type, void* func)
{
    switch (type)
    {
        case Hook_Type::ON_PLAYER_CREDITS_CHANGED:
            s_hooksOnPlayerCreditsChanged.Remove(reinterpret_cast<Hook_OnPlayerCreditsChanged>(func));
            break;
        case Hook_Type::ON_PLAYER_SCORE_TO_CREDITS:
            s_hooksOnPlayerScoreToCredits.Remove(reinterpret_cast<Hook_OnPlayerScoreToCredits>(func));
            break;
        case Hook_Type::ON_MENU_EXCUTE:
            s_hooksOnMenuExcuted.Remove(reinterpret_cast<Hook_OnMenuExcuted>(func));
            break;
    }
}
