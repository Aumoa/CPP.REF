#include "SharedRef.h"
#include "WeakPtr.h"
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <type_traits>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    template<class Action>
    void RequireInvalidAccess(Action&& action)
    {
        try
        {
            action();
        }
        catch (const std::runtime_error&)
        {
            return;
        }

        throw std::runtime_error("Expected invalid object access to throw.");
    }

    class Value : public libe::Object
    {
    public:
        explicit Value(int& destroyed) noexcept
            : m_destroyed(destroyed)
        {
        }

        virtual ~Value() noexcept override
        {
            ++m_destroyed;
        }

        int Read() const noexcept
        {
            return 42;
        }

        void DestroyInCall(bool& continued, int& destroyed)
        {
            Require(Destroy(), "First self-destruction must invalidate.");
            Require(!Destroy(), "Repeated destruction during a borrow is harmless.");
            Require(destroyed == 0, "An active call must pin physical lifetime.");
            continued = Read() == 42;
        }

        void ReleaseInCall(libe::SharedPtr<Value>& owner, int& destroyed)
        {
            owner.Reset();
            Require(destroyed == 0, "Last strong release must preserve an active call.");
            Require(Read() == 42, "Call must remain usable after last release.");
        }

        void ReplaceRefInCall(libe::SharedRef<Value>& owner, libe::SharedRef<Value> replacement, int& destroyed)
        {
            owner = replacement;
            Require(destroyed == 0, "Replacing the last SharedRef must preserve an active call.");
            Require(Read() == 42, "A reference call remains usable after replacing its owner.");
        }

        void DestroyAndThrow()
        {
            Destroy();
            throw std::logic_error("user callback");
        }

    private:
        int& m_destroyed;
    };

    class Side
    {
    public:
        virtual ~Side() = default;
        int Padding = 9;
    };

    class Derived final : public Side, public virtual Value
    {
    public:
        explicit Derived(int& destroyed) noexcept
            : Value(destroyed)
        {
        }
    };

    class SelfWeak final : public libe::Object
    {
    public:
        explicit SelfWeak(int& destroyed) noexcept
            : m_destroyed(destroyed)
        {
        }

        virtual ~SelfWeak() noexcept override
        {
            Require(Weak.IsExpired(), "Destruction must invalidate before derived cleanup.");
            Require(!Weak.Lock(), "A destructor must not resurrect its object.");
            ++m_destroyed;
        }

        libe::WeakPtr<SelfWeak> Weak;

    private:
        int& m_destroyed;
    };

    class BorrowHolder final : public Value
    {
    public:
        explicit BorrowHolder(int& destroyed) noexcept
            : Value(destroyed)
        {
        }

        std::optional<libe::ObjectBorrow<Value>> Call;
    };

    class Throwing final : public Value
    {
    public:
        explicit Throwing(int& destroyed)
            : Value(destroyed)
        {
            throw std::logic_error("construction failed");
        }
    };

    void CheckOwnership()
    {
        static_assert(std::is_same_v<decltype(libe::MakeShared<Value>(std::declval<int&>())), libe::SharedRef<Value>>);
        static_assert(!std::is_constructible_v<libe::SharedPtr<Value>, Value*>);
        static_assert(!std::is_copy_constructible_v<libe::ObjectBorrow<Value>>);
        int destroyed = 0;
        libe::WeakPtr<Value> weak;
        {
            libe::SharedPtr<Value> first = libe::MakeShared<Value>(destroyed);
            Require(first.GetStrongCount() == 1, "Initial strong count.");
            Require(first->GetReferencer() != nullptr, "Object must know its control block.");
            weak = first;
            Require(first->GetReferencer()->GetWeakCount() == 1, "Weak handles do not add strong ownership.");
            {
                auto copy = first;
                auto locked = weak.Lock();
                Require(first.GetStrongCount() == 3, "Copy and Lock retain strong ownership.");
                auto moved = std::move(copy);
                Require(!copy && moved.Get() == first.Get(), "Move transfers ownership.");
                first = first;
                first = std::move(first);
                Require(first.GetStrongCount() == 3, "Self-assignment preserves ownership.");
                copy = moved;
                copy.Reset();
            }
            Require(first.GetStrongCount() == 1 && destroyed == 0, "Intermediate releases preserve object.");
        }
        Require(destroyed == 1 && weak.IsExpired() && !weak.Lock(), "Last release destroys exactly once.");
        auto copiedWeak = weak;
        auto movedWeak = std::move(copiedWeak);
        Require(copiedWeak.IsExpired() && movedWeak.IsExpired(), "Expired weak copies and moves remain expired.");
        weak = weak;
        weak = std::move(weak);
        movedWeak.Reset();
        weak.Reset();

        libe::SharedPtr<Value> empty;
        Require(empty == nullptr && empty.Get() == nullptr && empty.GetStrongCount() == 0, "Empty pointer state.");
        Require(!empty.Destroy(), "Destroying an empty pointer is harmless.");
        RequireInvalidAccess([&empty]()
        {
            empty->Read();
        });
    }

    void CheckSharedRefs()
    {
        using Ref = libe::SharedRef<Value>;
        static_assert(!std::is_default_constructible_v<Ref>);
        static_assert(!std::is_constructible_v<Ref, std::nullptr_t>);
        static_assert(!std::is_constructible_v<Ref, Value*>);
        static_assert(std::is_constructible_v<Ref, libe::SharedPtr<Value>>);
        static_assert(!std::is_convertible_v<libe::SharedPtr<Value>, Ref>);
        static_assert(!std::is_convertible_v<Ref, bool>);
        static_assert(!std::is_convertible_v<libe::SharedPtr<Value>, bool>);
        static_assert(!std::is_assignable_v<Ref&, std::nullptr_t>);
        static_assert(!std::is_assignable_v<Ref&, libe::SharedPtr<Value>>);
        static_assert(std::is_nothrow_move_constructible_v<Ref>);
        static_assert(std::is_convertible_v<Ref, libe::SharedPtr<Value>>);
        static_assert(std::is_convertible_v<libe::SharedRef<Derived>, Ref>);
        static_assert(!std::is_convertible_v<Ref, libe::SharedRef<Derived>>);
        static_assert(!std::is_convertible_v<libe::SharedRef<const Value>, Ref>);
        static_assert(sizeof(Ref) == sizeof(libe::SharedPtr<Value>));

        int destroyed = 0;
        libe::WeakPtr<Value> weak;
        {
            libe::SharedPtr<Value> pointer = libe::MakeShared<Value>(destroyed);
            auto reference = pointer.AsRef();
            Require(reference.GetStrongCount() == 2 && reference.Get() == pointer.Get(), "AsRef shares existing ownership.");
            auto copy = reference;
            auto moved = std::move(reference);
            Require(reference && moved && reference.GetStrongCount() == 4, "Moving SharedRef preserves its source.");
            libe::SharedRef<const Value> readOnly = moved;
            libe::SharedPtr<Value> nullable = moved;
            Require(nullable.Get() == moved.Get() && moved.GetStrongCount() == 6, "SharedRef converts implicitly to SharedPtr.");
            nullable.Reset();
            pointer.Reset();
            copy = copy;
            copy = std::move(copy);
            Require(copy.GetStrongCount() == 4 && readOnly->Read() == 42, "Self-assignment preserves all reference owners.");
            weak = moved;
            Require(moved->GetReferencer()->GetWeakCount() == 1 && weak.Lock().Get() == moved.Get(),
                "WeakPtr accepts SharedRef without adding permanent strong ownership.");
            Require((*moved).Read() == 42, "Reference dereference exposes a borrowed view.");
        }
        Require(destroyed == 1 && weak.IsExpired(), "Last SharedRef release destroys once.");

        libe::SharedPtr<Value> empty;
        RequireInvalidAccess([&]()
        {
            (void)empty.AsRef();
        });
        Require(empty.GetStrongCount() == 0, "Failed AsRef must not acquire ownership.");

        int firstDestroyed = 0;
        int secondDestroyed = 0;
        {
            auto first = libe::MakeShared<Value>(firstDestroyed);
            auto second = libe::MakeShared<Value>(secondDestroyed);
            auto* firstObject = first.Get();
            auto* secondObject = second.Get();
            first.Swap(second);
            Require(first.Get() == secondObject && second.Get() == firstObject, "Swap never empties a reference.");
            first = second;
            Require(secondDestroyed == 1 && first.GetStrongCount() == 2, "Assignment releases the previous object.");
        }
        Require(firstDestroyed == 1 && secondDestroyed == 1, "Reassigned references release exactly once.");
    }

    void CheckSharedRefInvalidationAndCalls()
    {
        int destroyed = 0;
        auto derived = libe::MakeShared<Derived>(destroyed);
        libe::SharedRef<Value> base = derived;
        libe::SharedRef<const Value> readOnly = std::move(base);
        libe::SharedPtr<Value> nullable = derived;
        libe::WeakPtr<const Value> weak = derived;
        Require(base && readOnly.Get() == static_cast<Value*>(derived.Get()), "Reference conversion adjusts virtual bases and preserves source.");
        {
            auto borrow = base.Borrow();
            Require(libe::Object::Destroy(derived) && !derived.Destroy(), "SharedRef supports explicit and repeated destruction.");
            Require(!base && !readOnly && weak.IsExpired() && destroyed == 0, "Destroy invalidates reference views while a borrow pins lifetime.");
            RequireInvalidAccess([&]()
            {
                (void)nullable.AsRef();
            });
            Require(nullable.GetStrongCount() == 4, "Failed AsRef of an invalidated pointer does not retain.");
            RequireInvalidAccess([&]()
            {
                (void)base->Read();
            });
            RequireInvalidAccess([&]()
            {
                (void)*base;
            });
            RequireInvalidAccess([&]()
            {
                (void)base.Borrow();
            });
            Require(borrow->Read() == 42, "Existing reference borrows finish after logical destruction.");
        }
        Require(destroyed == 1 && base.Get() == nullptr, "Final borrow releases physical lifetime.");
        auto invalidCopy = derived;
        libe::SharedRef<Value> invalidBase = std::move(derived);
        libe::SharedPtr<const Value> invalidPointer = derived;
        libe::WeakPtr<Value> invalidWeak = derived;
        Require(!invalidCopy && !invalidBase && !invalidPointer && !invalidWeak.Lock(),
            "Copies and base conversions of destroyed references never inspect freed virtual-base data.");

        int selfDestroyed = 0;
        bool continued = false;
        auto self = libe::MakeShared<Value>(selfDestroyed);
        self->DestroyInCall(continued, selfDestroyed);
        Require(continued && selfDestroyed == 1 && !self, "SharedRef arrow pins a self-destroying call.");

        int replacedDestroyed = 0;
        int replacementDestroyed = 0;
        {
            auto owner = libe::MakeShared<Value>(replacedDestroyed);
            auto replacement = libe::MakeShared<Value>(replacementDestroyed);
            owner->ReplaceRefInCall(owner, replacement, replacedDestroyed);
            Require(replacedDestroyed == 1 && owner.Get() == replacement.Get(), "Reference arrow survives replacing its own last owner.");
        }
        Require(replacementDestroyed == 1, "Replacement ownership releases once.");

        int throwingDestroyed = 0;
        auto throwing = libe::MakeShared<Value>(throwingDestroyed);
        try
        {
            throwing->DestroyAndThrow();
            throw std::runtime_error("Expected a user exception.");
        }
        catch (const std::logic_error&)
        {
        }
        Require(throwingDestroyed == 1 && !throwing, "Reference arrow releases its borrow on exception unwinding.");
    }

    void CheckForcedDestructionAndConversion()
    {
        int destroyed = 0;
        libe::SharedPtr<Derived> derived = libe::MakeShared<Derived>(destroyed);
        libe::SharedPtr<Value> base = derived;
        libe::SharedPtr<const Value> readOnly = base;
        libe::WeakPtr<Derived> weakDerived = derived;
        libe::WeakPtr<Value> weakBase = weakDerived;
        libe::WeakPtr<const Value> weakConst = std::move(weakBase);
        Require(base.Get() == static_cast<Value*>(derived.Get()), "Multiple/virtual inheritance pointer adjustment.");
        Require(readOnly->Read() == 42 && weakConst.Lock()->Read() == 42, "Const views and converted weak locks.");
        Require(libe::Object::Destroy(derived), "First forced destruction succeeds.");
        Require(destroyed == 1 && !base && !readOnly && weakDerived.IsExpired(), "All views invalidate immediately.");
        Require(!base.Destroy() && !weakConst.Lock(), "Repeated Destroy and weak resurrection fail harmlessly.");
        RequireInvalidAccess([&base]()
        {
            base->Read();
        });
        RequireInvalidAccess([&base]()
        {
            (void)*base;
        });
        RequireInvalidAccess([&base]()
        {
            auto borrow = base.Borrow();
        });
        // Converting an expired virtual-base view must never inspect freed memory.
        libe::SharedPtr<Value> expiredBase = derived;
        libe::SharedPtr<const Value> expiredMove = std::move(derived);
        libe::WeakPtr<Value> expiredWeak = weakDerived;
        libe::WeakPtr<const Value> expiredWeakMove = std::move(weakDerived);
        Require(!expiredBase && !expiredMove && !expiredWeak.Lock() && !expiredWeakMove.Lock(), "Expired conversions.");
        Require(base.GetStrongCount() == 4, "Invalid strong handles retain their control block until released.");
    }

    void CheckCastsAndIdentity()
    {
        int destroyed = 0;
        libe::SharedPtr<Derived> derived = libe::MakeShared<Derived>(destroyed);
        libe::SharedPtr<Value> base = derived;
        auto cast = libe::dynamic_pointer_cast<Derived>(base);
        auto readOnly = libe::dynamic_pointer_cast<const Derived>(base);
        Require(cast.Get() == derived.Get() && readOnly.Get() == derived.Get() &&
            base == derived && cast == readOnly && derived.GetStrongCount() == 4,
            "RTTI casts preserve multiple/virtual-base adjustment and shared identity.");
        Require(!libe::dynamic_pointer_cast<SelfWeak>(base) && derived.GetStrongCount() == 4,
            "Failed casts do not retain the control block.");
        libe::SharedPtr<Value> empty;
        Require(!libe::dynamic_pointer_cast<Derived>(empty) && empty == libe::SharedPtr<Value>(), "Empty conversion and identity.");

        libe::WeakPtr<Value> weak = base;
        derived.Destroy();
        Require(destroyed == 1 && !libe::dynamic_pointer_cast<Derived>(base) && !libe::dynamic_pointer_cast<const Derived>(readOnly) &&
            weak.IsExpired() && !weak.Lock() && base == derived && base != empty && base == nullptr,
            "Invalid references retain identity but cannot inspect freed RTTI or resurrect objects.");
        libe::SharedPtr<Derived> replacement = libe::MakeShared<Derived>(destroyed);
        Require(replacement != derived && !derived && replacement.GetStrongCount() == 1,
            "New ownership groups never compare equal to retained invalid references.");
    }

    class EarlyReference final : public Value
    {
    public:
        EarlyReference(int& destroyed, bool& rejected)
            : Value(destroyed)
        {
            try
            {
                (void)AsRef();
            }
            catch (const std::logic_error&)
            {
                rejected = true;
            }
        }
    };

    void CheckObjectReferencesAndConversions()
    {
        using namespace libe;
        static_assert(std::is_same_v<decltype(std::declval<Derived&>().AsRef()), SharedRef<Derived>>);
        static_assert(std::is_same_v<decltype(std::declval<const Derived&>().AsRef()), SharedRef<const Derived>>);
        static_assert(std::is_same_v<decltype(std::declval<Object&>().AsRef()), SharedRef<Object>>);
        static_assert(std::is_constructible_v<SharedPtr<Value>, WeakPtr<Derived>>);
        static_assert(!std::is_convertible_v<WeakPtr<Derived>, SharedPtr<Value>>);
        static_assert(std::is_convertible_v<SharedRef<Derived>, SharedPtr<const Value>>);
        static_assert(!std::is_convertible_v<SharedRef<const Derived>, SharedPtr<Value>>);

        int destroyed = 0;
        libe::SharedPtr<Derived> pointer = MakeShared<Derived>(destroyed);
        auto reference = pointer->AsRef();
        Require(reference == pointer && reference.GetStrongCount() == 2, "Object.AsRef reuses its existing ownership group.");
        {
            auto readOnly = std::as_const(*pointer).AsRef();
            auto nullable = reference.AsPtr();
            SharedPtr<const Value> implicit = reference;
            auto explicitRef = static_cast<SharedRef<Value>>(pointer);
            Require(readOnly == pointer && nullable == pointer && implicit == reference && explicitRef == reference &&
                pointer.GetStrongCount() == 6, "Const/base, explicit nonempty and implicit nullable conversions retain once.");
            WeakPtr<Derived> weak = reference;
            SharedPtr<Value> promoted(weak);
            Require(promoted == pointer && pointer.GetStrongCount() == 7, "Explicit weak promotion preserves adjusted ownership.");
        }
        Require(pointer.GetStrongCount() == 2, "Temporary conversion owners release exactly once.");
        {
            auto call = pointer.Borrow();
            pointer.Destroy();
            RequireInvalidAccess([&]()
            {
                (void)call->AsRef();
            });
            auto invalid = reference.AsPtr();
            Require(!invalid && invalid == reference && reference.GetStrongCount() == 3,
                "AsPtr preserves an invalid reference's group without resurrecting it.");
        }
        Require(destroyed == 1, "Object self references do not prevent explicit destruction.");
        WeakPtr<Value> expired = reference;
        try
        {
            SharedPtr<Value> rejected(expired);
            throw std::runtime_error("Expected expired weak promotion to fail.");
        }
        catch (const std::bad_weak_ptr&)
        {
        }
        int legacyDestroyed = 0;
        Value legacy(legacyDestroyed);
        try
        {
            (void)legacy.AsRef();
            throw std::runtime_error("Expected unmanaged self-reference to fail.");
        }
        catch (const std::logic_error&)
        {
        }
        bool earlyRejected = false;
        libe::SharedPtr<EarlyReference> early = MakeShared<EarlyReference>(legacyDestroyed, earlyRejected);
        Require(earlyRejected && early->AsRef() == early, "Self retention is available after, not during, construction.");
    }

    void CheckPointerCastOwnership()
    {
        using namespace libe;
        using std::static_pointer_cast;
        using std::dynamic_pointer_cast;

        int destroyed = 0;
        libe::SharedPtr<Derived> derived = MakeShared<Derived>(destroyed);
        auto base = static_pointer_cast<Value>(derived);
        auto reference = derived->AsRef();
        auto baseReference = static_pointer_cast<Value>(reference);
        auto adjusted = dynamic_pointer_cast<Derived>(baseReference);
        Require(base == derived && baseReference == reference && reference == derived && adjusted.Get() == derived.Get() &&
            derived.GetStrongCount() == 5, "ADL casts preserve Ref/Ptr groups and virtual/multiple-base adjustment.");
        auto moved = dynamic_pointer_cast<Derived>(std::move(base));
        Require(base.GetStrongCount() == 0 && moved == derived && derived.GetStrongCount() == 5,
            "Successful rvalue pointer casts transfer ownership without another retain.");
        auto mismatch = dynamic_pointer_cast<SelfWeak>(std::move(moved));
        Require(!mismatch && moved == derived && derived.GetStrongCount() == 5,
            "Failed rvalue dynamic casts leave the source unchanged.");
        auto movedUp = static_pointer_cast<Value>(std::move(moved));
        Require(moved.GetStrongCount() == 0 && movedUp == derived && derived.GetStrongCount() == 5,
            "Rvalue static casts transfer their source ownership.");
        auto referenceCopy = static_pointer_cast<const Value>(std::move(baseReference));
        Require(baseReference && referenceCopy == reference && derived.GetStrongCount() == 6,
            "Casting a Ref keeps its source nonempty, including rvalues.");
        derived.Destroy();
        auto invalidUp = static_pointer_cast<const Value>(reference);
        auto invalidMove = static_pointer_cast<const Value>(std::move(movedUp));
        Require(destroyed == 1 && !invalidUp && !invalidMove && invalidMove == derived &&
            movedUp.GetStrongCount() == 0 && !dynamic_pointer_cast<Derived>(reference) &&
            !dynamic_pointer_cast<const Derived>(invalidMove), "Invalid casts never inspect freed virtual-base RTTI or resurrect objects.");

        int simpleDestroyed = 0;
        libe::SharedPtr<BorrowHolder> simple = MakeShared<BorrowHolder>(simpleDestroyed);
        SharedPtr<Value> simpleBase = simple;
        Require(static_pointer_cast<BorrowHolder>(simpleBase) == simple,
            "Explicit static downcasts are available when the language permits them.");
        auto standard = std::make_shared<int>(42);
        Require(*static_pointer_cast<const int>(standard) == 42,
            "The same unqualified cast spelling continues to select std overloads for std pointers.");
    }

    void CheckBorrows()
    {
        int destroyed = 0;
        bool continued = false;
        libe::SharedPtr<Value> object = libe::MakeShared<Value>(destroyed);
        libe::WeakPtr<Value> weak = object;
        object->DestroyInCall(continued, destroyed);
        Require(continued && destroyed == 1 && weak.IsExpired(), "Arrow proxy pins a self-destroying call.");

        destroyed = 0;
        object = libe::MakeShared<Value>(destroyed);
        object->ReleaseInCall(object, destroyed);
        Require(!object && destroyed == 1, "Arrow proxy survives resetting the calling strong handle.");

        destroyed = 0;
        object = libe::MakeShared<Value>(destroyed);
        {
            auto first = object.Borrow();
            auto second = object.Borrow();
            auto moved = std::move(first);
            Require(object.Destroy() && destroyed == 0, "All nested borrows delay destruction.");
            object.Reset();
            Require(second->Read() == 42 && moved->Read() == 42, "Existing borrows may finish after invalidation.");
        }
        Require(destroyed == 1, "Final borrow releases physical object and control block.");

        destroyed = 0;
        object = libe::MakeShared<Value>(destroyed);
        try
        {
            object->DestroyAndThrow();
            throw std::runtime_error("Expected a user exception.");
        }
        catch (const std::logic_error&)
        {
        }
        Require(destroyed == 1 && !object, "Exception unwinding releases call borrow.");
    }

    void CheckReentrantBorrowAssignment()
    {
        int holderDestroyed = 0;
        int valueDestroyed = 0;
        {
            libe::SharedPtr<BorrowHolder> holder = libe::MakeShared<BorrowHolder>(holderDestroyed);
            libe::SharedPtr<Value> base = holder;
            libe::SharedPtr<Value> value = libe::MakeShared<Value>(valueDestroyed);
            holder->Call.emplace(value.Borrow());
            auto& incoming = *holder->Call;
            auto outgoing = base.Borrow();
            holder.Destroy();
            holder.Reset();
            base.Reset();
            value.Destroy();
            value.Reset();
            Require(holderDestroyed == 0 && valueDestroyed == 0, "Both objects are pinned by borrows.");
            outgoing = std::move(incoming);
            Require(holderDestroyed == 1 && valueDestroyed == 0, "Move assignment detaches its source before cleanup.");
            Require(outgoing->Read() == 42, "The incoming physical lifetime pin survives source-owner destruction.");
        }
        Require(valueDestroyed == 1, "Moved borrow releases exactly once.");
    }

    void CheckConstructionAndCleanup()
    {
        int destroyed = 0;
        {
            libe::SharedPtr<SelfWeak> selfWeak = libe::MakeShared<SelfWeak>(destroyed);
            selfWeak->Weak = selfWeak;
        }
        Require(destroyed == 1, "Releasing a self-weak member must not reclaim an executing control block.");
        try
        {
            libe::SharedPtr<Throwing> throwing = libe::MakeShared<Throwing>(destroyed);
            throw std::runtime_error("Expected construction failure.");
        }
        catch (const std::logic_error&)
        {
        }
        Require(destroyed == 2, "Failed construction unwinds the base once.");

        Value detached(destroyed);
        Require(detached.GetReferencer() == nullptr, "Legacy stack ownership remains independent.");
        try
        {
            detached.Destroy();
            throw std::runtime_error("Legacy objects must not be reference-destroyed.");
        }
        catch (const std::logic_error&)
        {
        }
    }
}

#if defined(LIBE_TEST_SUITE)
int RunObjectLifetimeTests(int argc, char** argv)
#else
int main(int argc, char** argv)
#endif
{
    if (argc > 1)
    {
        std::set_terminate([]()
        {
            std::_Exit(91);
        });
        int destroyed = 0;
        libe::SharedPtr<Value> object = libe::MakeShared<Value>(destroyed);
        libe::WeakPtr<Value> weak = object;
        auto reference = object.AsRef();
        const std::string_view mode(argv[1]);
        std::thread worker([&]()
        {
            // MSVC keeps terminate handlers per thread.
            std::set_terminate([]()
            {
                std::_Exit(91);
            });
            if (mode == "--foreign-release")
            {
                object.Reset();
            }
            else if (mode == "--foreign-lock")
            {
                (void)weak.Lock();
            }
            else if (mode == "--foreign-ref-access")
            {
                (void)reference.IsValid();
            }
            else if (mode == "--foreign-ref-copy")
            {
                auto copy = reference;
            }
            else
            {
                (void)object.IsValid();
            }
        });
        worker.join();
        return 1;
    }

    try
    {
        CheckOwnership();
        CheckSharedRefs();
        CheckSharedRefInvalidationAndCalls();
        CheckForcedDestructionAndConversion();
        CheckCastsAndIdentity();
        CheckObjectReferencesAndConversions();
        CheckPointerCastOwnership();
        CheckBorrows();
        CheckReentrantBorrowAssignment();
        CheckConstructionAndCleanup();
        std::cout << "Object reference lifetime checks passed.\n";
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
    return 0;
}
