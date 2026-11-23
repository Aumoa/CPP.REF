#include "ObjectBinding.h"
#include "NativeTypeBinding.h"
#include <atomic>
#include <exception>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>

namespace libe
{
    namespace
    {
        struct Lease
        {
            SharedPtr<Object> Value;
            std::exception_ptr Error;
            std::string Message;
            Lease* Next = nullptr;
        };

        struct BindingState
        {
            NativeObjectFactoryLookup Lookup = nullptr;
            NativeObjectMethodLookup Methods = nullptr;
            std::thread::id Owner;
            std::unordered_set<Lease*> Leases;
            std::atomic<Lease*> Pending = nullptr;
            bool IsActive = false;
            bool IsCollecting = false;
            bool IsClosing = false;
        };

        BindingState& State()
        {
            static BindingState state;
            return state;
        }

        bool IsOwner() noexcept
        {
            return State().IsActive && State().Owner == std::this_thread::get_id();
        }

        Lease* Store(std::unique_ptr<Lease> lease)
        {
            State().Leases.insert(lease.get());
            return lease.release();
        }

        template<class Action>
        int32_t Invoke(void** error, Action&& action) noexcept
        {
            *error = nullptr;
            if (!IsOwner() || State().IsClosing)
            {
                return 2;
            }
            try
            {
                action();
                return 0;
            }
            catch (...)
            {
                try
                {
                    const auto failure = std::current_exception();
                    std::string message = "Unknown native exception.";
                    try
                    {
                        std::rethrow_exception(failure);
                    }
                    catch (const std::exception& exception)
                    {
                        message = exception.what();
                    }
                    catch (...)
                    {
                    }
                    auto lease = std::make_unique<Lease>();
                    lease->Error = failure;
                    lease->Message = std::move(message);
                    *error = Store(std::move(lease));
                }
                catch (...)
                {
                    // Reporting allocation failure must never escape the ABI either.
                }
                return 1;
            }
        }

        int32_t Start() noexcept
        {
            auto& state = State();
            if (state.IsActive || state.Lookup == nullptr)
            {
                return 2;
            }
            state.Owner = std::this_thread::get_id();
            state.IsActive = true;
            state.IsClosing = false;
            return 0;
        }

        int32_t Create(const char16_t* name, uint32_t length, void** result, void** error) noexcept
        {
            *result = nullptr;
            return Invoke(error, [&]
            {
                if (name == nullptr || length == 0)
                {
                    throw std::invalid_argument("A native class name is required.");
                }
                const auto* factory = State().Lookup(std::u16string_view(name, length));
                if (factory == nullptr)
                {
                    throw std::invalid_argument("No generated native constructor binding exists for this class.");
                }
                auto lease = std::make_unique<Lease>();
                lease->Value = factory->Create();
                *result = Store(std::move(lease));
            });
        }

        int32_t IsAlive(void* handle, int32_t* result, void** error) noexcept
        {
            *result = 0;
            return Invoke(error, [&]
            {
                *result = static_cast<Lease*>(handle)->Value.IsValid() ? 1 : 0;
            });
        }

        int32_t Destroy(void* handle, int32_t* result, void** error) noexcept
        {
            *result = 0;
            return Invoke(error, [&]
            {
                *result = static_cast<Lease*>(handle)->Value.Destroy() ? 1 : 0;
            });
        }

        int32_t ResolveMethod(const char16_t* name, uint32_t length,
            const NativeObjectMethod** result, void** error) noexcept
        {
            *result = nullptr;
            return Invoke(error, [&]
            {
                *result = State().Methods(std::u16string_view(name, length));
            });
        }

        int32_t InvokeMethod(void* handle, const NativeObjectMethod* method,
            const uint32_t* arguments, uint32_t* result, void** error) noexcept
        {
            return Invoke(error, [&]
            {
                const auto borrow = static_cast<Lease*>(handle)->Value.Borrow();
                method->Invoke(*borrow, arguments, result);
            });
        }

        int32_t GetInfo(void* handle, NativeObjectInfo* result, void** error) noexcept
        {
            return Invoke(error, [&]
            {
                const auto& object = static_cast<Lease*>(handle)->Value;
                const auto borrow = object.Borrow();
                const auto& name = borrow->GetType()->GetFullName();
                const auto* factory = State().Lookup(name.View());
                if (factory == nullptr || factory->ManagedName.empty())
                {
                    throw std::invalid_argument("No managed wrapper mapping exists for the native type.");
                }
                *result = NativeObjectInfo
                {
                    object->GetReferencer(), name.Data(), factory->ManagedName.data(),
                    static_cast<uint32_t>(name.Length()), static_cast<uint32_t>(factory->ManagedName.size()),
                };
            });
        }

        int32_t ResolveType(const char16_t* name, uint32_t length, const Type** result, void** error) noexcept
        {
            *result = nullptr;
            return Invoke(error, [&]
            {
                const std::u16string_view requested(name, length);
                const auto* factory = State().Lookup(requested);
                if (factory == nullptr)
                {
                    throw std::invalid_argument("No registered native type exists in this target.");
                }
                const auto* type = factory->GetType();
                if (type->GetFullName().View() != requested)
                {
                    throw std::invalid_argument("The mapped class requires its own reflection type metadata.");
                }
                *result = bindings::TypeToBoundary(*type);
            });
        }

        // Called at most once per owned lease, including from a CLR finalizer thread.
        // Queue nodes are allocated during Create/error capture, never during Release.
        void Release(void* handle) noexcept
        {
            auto* const lease = static_cast<Lease*>(handle);
            auto& pending = State().Pending;
            auto* head = pending.load();
            do
            {
                lease->Next = head;
            }
            while (!pending.compare_exchange_weak(head, lease));
        }

        int32_t Collect() noexcept
        {
            auto& state = State();
            if (!IsOwner())
            {
                return 2;
            }
            if (state.IsCollecting)
            {
                return 0;
            }
            state.IsCollecting = true;
            auto* lease = state.Pending.exchange(nullptr);
            while (lease != nullptr)
            {
                auto* const next = lease->Next;
                state.Leases.erase(lease);
                delete lease;
                lease = next;
            }
            state.IsCollecting = false;
            return 0;
        }

        int32_t Stop() noexcept
        {
            auto& state = State();
            if (!IsOwner() || state.IsCollecting || state.IsClosing)
            {
                return 2;
            }
            state.IsClosing = true;
            Collect();
            while (!state.Leases.empty())
            {
                const auto entry = state.Leases.begin();
                auto* const lease = *entry;
                state.Leases.erase(entry);
                delete lease;
            }
            state.Pending = nullptr;
            state.IsActive = false;
            return 0;
        }

        const char* ErrorMessage(void* handle, uint32_t* length) noexcept
        {
            auto* const lease = static_cast<Lease*>(handle);
            if (!IsOwner())
            {
                return nullptr;
            }
            *length = static_cast<uint32_t>(lease->Message.size());
            return lease->Message.data();
        }
    }

    SharedPtr<Object> ResolveBindingObject(void* handle)
    {
        if (handle == nullptr)
        {
            return nullptr;
        }
        const auto& object = static_cast<Lease*>(handle)->Value;
        if (!object)
        {
            throw std::runtime_error("The object argument has been destroyed.");
        }
        return object;
    }

    void* RetainBindingObject(const SharedPtr<Object>& object)
    {
        if (!object)
        {
            if (object.GetStrongCount() != 0)
            {
                throw std::runtime_error("Cannot return a destroyed native object.");
            }
            return nullptr;
        }
        auto lease = std::make_unique<Lease>(Lease
        {
            .Value = object,
            .Error = std::exception_ptr(),
            .Message = std::string(),
        });
        return Store(std::move(lease));
    }

    const NativeObjectApi* GetObjectBindingApi(NativeObjectFactoryLookup lookup, NativeObjectMethodLookup methods) noexcept
    {
        try
        {
            auto& state = State();
            if (lookup == nullptr || methods == nullptr ||
                (state.IsActive && (state.Lookup != lookup || state.Methods != methods)))
            {
                return nullptr;
            }
            state.Lookup = lookup;
            state.Methods = methods;
            static const NativeObjectApi api
            {
                sizeof(NativeObjectApi), 7, Start, Create, IsAlive, Destroy, Release, Collect, Stop, ErrorMessage, ResolveMethod, InvokeMethod, GetInfo, ResolveType,
            };
            return &api;
        }
        catch (...)
        {
            return nullptr;
        }
    }
}
