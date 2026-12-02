// A non-owning reference to a callable, for callback parameters that are only called during
// the call they are passed to. Unlike std::function it never copies or allocates, and it
// costs one small call thunk per lambda instead of a std::function vtable (__func with
// clone/destroy/target and their unwind entries). Do not keep one past that call.
#pragma once

#include <memory>
#include <type_traits>
#include <utility>

template <class Sig>
class FnRef;

template <class R, class... Args>
class FnRef<R(Args...)> {
public:
    template <class F, class = std::enable_if_t<!std::is_same_v<std::decay_t<F>, FnRef>>>
    FnRef(F &&f) noexcept  // NOLINT(google-explicit-constructor): used like std::function
        : obj_(const_cast<void *>(static_cast<const void *>(std::addressof(f)))),
          call_([](void *obj, Args... args) -> R {
              return (*static_cast<std::remove_reference_t<F> *>(obj))(
                  std::forward<Args>(args)...);
          }) {}

    R operator()(Args... args) const { return call_(obj_, std::forward<Args>(args)...); }

private:
    void *obj_;
    R (*call_)(void *, Args...);
};
