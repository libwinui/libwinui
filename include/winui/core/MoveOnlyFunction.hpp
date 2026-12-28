// SPDX-License-Identifier: MIT
// What ui::Callback is built on where the standard library has no std::move_only_function (libc++).
#pragma once

#include "winui/Macros.hpp"

#ifndef LIBWINUI_IMPORTED

#ifndef LIBWINUI_MODULE
#include <concepts>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

#include <cstddef>
#endif

namespace ui::detail
{

// `Const` is the signature's: such a function calls its target as a const object.
template <bool Const, typename R, typename... Args>
class MoveOnlyFunctionBase
{
    template <typename F>
    using Target = std::conditional_t<Const, const F, F>;

    template <typename F>
    static constexpr bool Callable = std::is_invocable_r_v<R, Target<F>, Args...> &&
                                     std::is_invocable_r_v<R, Target<F>&, Args...>;

public:
    MoveOnlyFunctionBase() noexcept = default;
    MoveOnlyFunctionBase(std::nullptr_t) noexcept
    {
    } // NOLINT(google-explicit-constructor)

    template <typename F>
        requires(!std::derived_from<std::remove_cvref_t<F>, MoveOnlyFunctionBase>) &&
                std::constructible_from<std::decay_t<F>, F> && Callable<std::decay_t<F>>
    MoveOnlyFunctionBase(F&& target) // NOLINT(google-explicit-constructor)
    {
        using T = std::decay_t<F>;
        if constexpr (std::is_pointer_v<T> || std::is_member_pointer_v<T>)
        {
            if (target == nullptr)
            {
                return;
            }
        }
        if constexpr (IsLocal<T>)
        {
            ::new (static_cast<void*>(m_storage.local)) T(std::forward<F>(target));
        }
        else
        {
            m_storage.heap = new T(std::forward<F>(target));
        }
        m_invoke = &invoke<T>;
        m_manage = &manage<T>;
    }

    MoveOnlyFunctionBase(MoveOnlyFunctionBase&& other) noexcept
    {
        take(other);
    }

    MoveOnlyFunctionBase& operator=(MoveOnlyFunctionBase&& other) noexcept
    {
        if (this != &other)
        {
            // The old target goes last, since its destructor may reach this function.
            MoveOnlyFunctionBase old(std::move(*this));
            take(other);
        }
        return *this;
    }

    MoveOnlyFunctionBase& operator=(std::nullptr_t) noexcept
    {
        const MoveOnlyFunctionBase old(std::move(*this));
        return *this;
    }

    template <typename F>
        requires std::constructible_from<MoveOnlyFunctionBase, F>
    MoveOnlyFunctionBase& operator=(F&& target)
    {
        return *this = MoveOnlyFunctionBase(std::forward<F>(target));
    }

    ~MoveOnlyFunctionBase()
    {
        if (m_manage != nullptr)
        {
            m_manage(m_storage, nullptr);
        }
    }

    explicit operator bool() const noexcept
    {
        return m_invoke != nullptr;
    }

    R operator()(Args... args)
        requires(!Const)
    {
        return m_invoke(m_storage, std::forward<Args>(args)...);
    }

    R operator()(Args... args) const
        requires Const
    {
        return m_invoke(m_storage, std::forward<Args>(args)...);
    }

    void swap(MoveOnlyFunctionBase& other) noexcept
    {
        MoveOnlyFunctionBase mine(std::move(*this));
        take(other);
        other.take(mine);
    }

    friend void swap(MoveOnlyFunctionBase& a, MoveOnlyFunctionBase& b) noexcept
    {
        a.swap(b);
    }

    friend bool operator==(const MoveOnlyFunctionBase& function, std::nullptr_t) noexcept
    {
        return !function;
    }

private:
    // A target of up to three pointers is kept in place.
    union Storage
    {
        void* heap = nullptr;
        alignas(void*) std::byte local[3 * sizeof(void*)];
    };

    template <typename T>
    static constexpr bool IsLocal = sizeof(T) <= sizeof(Storage) && alignof(T) <= alignof(Storage) &&
                                    std::is_nothrow_move_constructible_v<T>;

    template <typename T>
    static T* target_of(const Storage& storage) noexcept
    {
        if constexpr (IsLocal<T>)
        {
            return std::launder(static_cast<T*>(static_cast<void*>(const_cast<std::byte*>(storage.local))));
        }
        else
        {
            return static_cast<T*>(storage.heap);
        }
    }

    template <typename T>
    static R invoke(const Storage& storage, Args&&... args)
    {
        Target<T>& target = *target_of<T>(storage);
        if constexpr (std::is_void_v<R>)
        {
            std::invoke(target, std::forward<Args>(args)...);
        }
        else
        {
            return std::invoke(target, std::forward<Args>(args)...);
        }
    }

    // Moves the target to `to`, or destroys it when that is null.
    template <typename T>
    static void manage(Storage& from, Storage* to) noexcept
    {
        T* target = target_of<T>(from);
        if constexpr (IsLocal<T>)
        {
            if (to != nullptr)
            {
                ::new (static_cast<void*>(to->local)) T(std::move(*target));
            }
            std::destroy_at(target);
        }
        else if (to != nullptr)
        {
            to->heap = target;
        }
        else
        {
            delete target;
        }
    }

    // For an empty function only.
    void take(MoveOnlyFunctionBase& other) noexcept
    {
        if (other.m_manage != nullptr)
        {
            other.m_manage(other.m_storage, &m_storage);
        }
        m_invoke = std::exchange(other.m_invoke, nullptr);
        m_manage = std::exchange(other.m_manage, nullptr);
    }

    Storage m_storage;
    R (*m_invoke)(const Storage&, Args&&...)      = nullptr;
    void (*m_manage)(Storage&, Storage*) noexcept = nullptr;
};

template <typename Sig>
class MoveOnlyFunction;

template <typename R, typename... Args>
class MoveOnlyFunction<R(Args...)> : public MoveOnlyFunctionBase<false, R, Args...>
{
    using Base = MoveOnlyFunctionBase<false, R, Args...>;

public:
    using Base::Base;
    using Base::operator=;
    MoveOnlyFunction() noexcept = default;
};

template <typename R, typename... Args>
class MoveOnlyFunction<R(Args...) const> : public MoveOnlyFunctionBase<true, R, Args...>
{
    using Base = MoveOnlyFunctionBase<true, R, Args...>;

public:
    using Base::Base;
    using Base::operator=;
    MoveOnlyFunction() noexcept = default;
};

#ifdef __cpp_lib_move_only_function
template <typename Sig>
using CallbackBase = std::move_only_function<Sig>;
#else
template <typename Sig>
using CallbackBase = MoveOnlyFunction<Sig>;
#endif

} // namespace ui::detail

#endif // LIBWINUI_IMPORTED
