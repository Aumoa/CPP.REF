#include "ObjectBinding.h"
#include "Log.h"
#include "NativeTypeBinding.h"
#include "TaskBinding.h"
#include <atomic>
#include <exception>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <unordered_map>

namespace libe
{
    namespace
    {
        // Independent of owner-thread object state. Copy both views in Core before returning to C#.
        void WriteLog(uint32_t level, const char16_t* text, uint32_t length,
            const char16_t* name, uint32_t nameLength) noexcept
        {
            const std::u16string_view message(text, length);
            const std::u16string_view category(name, nameLength);
            switch (level)
            {
            case 0:
                Log::Info(message, category);
                break;
            case 1:
                Log::Warning(message, category);
                break;
            case 2:
                Log::Error(message, category);
                break;
            }
        }

        struct Lease
        {
            SharedPtr<Object> Value;
            std::exception_ptr Error;
            std::string Message;
            Lease* Next = nullptr;
            std::unique_ptr<bindings::NativeTask> Task = nullptr;
        };

        struct BindingState
        {
            NativeObjectFactoryLookup Lookup = nullptr;
            NativeObjectMethodLookup Methods = nullptr;
            std::unordered_set<NativeManagedPeer*> Peers;
            std::unordered_map<std::u16string, std::shared_ptr<const ManagedTypeInfo>> ManagedTypes;
            std::thread::id Owner;
            std::unordered_set<Lease*> Leases;
            std::atomic<Lease*> Pending = nullptr;
            std::shared_ptr<std::atomic<bool>> TaskSignals;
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
            try
            {
                state.TaskSignals = std::make_shared<std::atomic<bool>>(false);
            }
            catch (...)
            {
                return 1;
            }
            state.Owner = std::this_thread::get_id();
            state.IsActive = true;
            state.IsClosing = false;
            return 0;
        }

        int32_t ReadTask(void* handle, uint32_t* output, void** error) noexcept
        {
            constexpr int32_t kPending = 3;
            constexpr int32_t kCanceled = 4;
            int32_t result = 0;
            const auto status = Invoke(error, [&]
            {
                const auto& task = *static_cast<Lease*>(handle)->Task;
                switch (task.GetStatus())
                {
                case TaskStatus::Pending:
                    result = kPending;
                    break;
                case TaskStatus::Canceled:
                    result = kCanceled;
                    break;
                default:
                    task.Read(output);
                    break;
                }
            });
            return status == 0 ? result : status;
        }

        int32_t TakeTaskSignals() noexcept
        {
            return IsOwner() && State().TaskSignals->exchange(false, std::memory_order_acq_rel) ? 1 : 0;
        }

        int32_t CreateCancellation(void** source, void** error) noexcept
        {
            *source = nullptr;
            return Invoke(error, [&]
            {
                *source = new CancellationTokenSource();
            });
        }

        void Cancel(void* source) noexcept
        {
            static_cast<CancellationTokenSource*>(source)->Cancel();
        }

        void ReleaseCancellation(void* source) noexcept
        {
            delete static_cast<CancellationTokenSource*>(source);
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

        int32_t CreateManaged(const char16_t* name, uint32_t length,
            const char16_t* managedName, uint32_t managedLength, const char16_t* assemblyName, uint32_t assemblyLength,
            const NativeManagedCallbacks* callbacks,
            void** result, void** error) noexcept
        {
            *result = nullptr;
            return Invoke(error, [&]
            {
                const auto* factory = State().Lookup(std::u16string_view(name, length));
                if (factory == nullptr || factory->CreateManaged == nullptr)
                {
                    throw std::invalid_argument("This native class does not support managed virtual overrides.");
                }
                const std::u16string_view fullName(managedName, managedLength);
                const std::u16string_view assembly(assemblyName, assemblyLength);
                std::u16string identity(fullName);
                identity.append(u", ");
                identity.append(assembly);
                auto& types = State().ManagedTypes;
                auto entry = types.find(identity);
                if (entry == types.end())
                {
                    auto metadata = std::make_shared<const ManagedTypeInfo>(String(fullName), String(assembly));
                    entry = types.emplace(std::move(identity), std::move(metadata)).first;
                }
                const auto managedType = entry->second;

                auto lease = std::make_unique<Lease>();
                lease->Value = factory->CreateManaged();
                auto* peer = dynamic_cast<NativeManagedPeer*>(lease->Value.Get());
                // Store before attachment: a successful attachment transfers the callback context.
                auto* stored = Store(std::move(lease));
                try
                {
                    peer->Attach(*stored->Value, *callbacks, managedType);
                    *result = stored;
                }
                catch (...)
                {
                    State().Leases.erase(stored);
                    delete stored;
                    throw;
                }
            });
        }

        void* ManagedError(void* handle) noexcept
        {
            try
            {
                std::rethrow_exception(static_cast<Lease*>(handle)->Error);
            }
            catch (const ManagedException& error)
            {
                return error.GetToken();
            }
            catch (...)
            {
                return nullptr;
            }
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

        int32_t GetInfo(void* handle, const char16_t* expectedName, uint32_t expectedLength,
            NativeObjectInfo* result, void** error) noexcept
        {
            return Invoke(error, [&]
            {
                const auto& object = static_cast<Lease*>(handle)->Value;
                const auto borrow = object.Borrow();
                const auto& type = *borrow->GetType();
                const auto& name = type.GetFullName();
                if (expectedLength != 0)
                {
                    const std::u16string_view expected(expectedName, expectedLength);
                    if (name.View() != expected)
                    {
                        const auto* expectedFactory = State().Lookup(expected);
                        if (expectedFactory == nullptr || !expectedFactory->GetType()->IsAssignableFrom(type))
                        {
                            throw std::invalid_argument("The native object is incompatible with its generated managed wrapper.");
                        }
                    }
                }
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
            state.TaskSignals.reset();
            while (!state.Peers.empty())
            {
                (*state.Peers.begin())->Detach();
            }
            Collect();
            while (!state.Leases.empty())
            {
                const auto entry = state.Leases.begin();
                auto* const lease = *entry;
                state.Leases.erase(entry);
                delete lease;
            }
            state.Pending = nullptr;
            state.ManagedTypes.clear();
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

    namespace bindings
    {
        std::weak_ptr<std::atomic<bool>> GetTaskSignals() noexcept
        {
            return State().TaskSignals;
        }

        void* StoreBindingTask(std::unique_ptr<NativeTask> task)
        {
            auto lease = std::make_unique<Lease>();
            lease->Task = std::move(task);
            return Store(std::move(lease));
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

    NativeManagedPeer::~NativeManagedPeer() noexcept
    {
        Detach();
    }

    void NativeManagedPeer::Attach(Object& object, NativeManagedCallbacks callbacks,
        std::shared_ptr<const ManagedTypeInfo> managedType)
    {
        State().Peers.insert(this);
        object.m_managedType = std::move(managedType);
        m_callbacks = callbacks;
        m_referencer = object.m_referencer;
        m_referencer->m_lifetimeContext = this;
        m_referencer->m_lifetimeObserver = +[](void* context, std::size_t count) noexcept
        {
            auto& peer = *static_cast<NativeManagedPeer*>(context);
            peer.m_callbacks.Lifetime(peer.m_callbacks.Context, count);
        };
        m_referencer->NotifyLifetime();
    }

    void NativeManagedPeer::Detach() noexcept
    {
        if (m_referencer != nullptr)
        {
            m_referencer->m_lifetimeObserver = nullptr;
            m_referencer = nullptr;
            State().Peers.erase(this);
            m_callbacks.Release(m_callbacks.Context);
            m_callbacks = NativeManagedCallbacks();
        }
    }

    bool NativeManagedPeer::HasManagedPeer() const noexcept
    {
        return m_referencer != nullptr;
    }

    void NativeManagedPeer::InvokeManaged(std::u16string_view method, std::span<const uint32_t> arguments, std::span<uint32_t> result) const
    {
        void* error = nullptr;
        const auto callbacks = m_callbacks;
        const auto status = callbacks.Invoke(callbacks.Context, method.data(), static_cast<uint32_t>(method.size()),
            arguments.data(), static_cast<uint32_t>(arguments.size()), result.data(), static_cast<uint32_t>(result.size()), &error);
        if (status != 0)
        {
            if (error == nullptr)
            {
                throw std::runtime_error("Managed callback failed without an error token.");
            }
            if (auto* native = callbacks.NativeError(error))
            {
                const auto failure = static_cast<Lease*>(native)->Error;
                callbacks.ReleaseError(error);
                std::rethrow_exception(failure);
            }
            try
            {
                throw ManagedException(error, callbacks.ReleaseError);
            }
            catch (const std::bad_alloc&)
            {
                callbacks.ReleaseError(error);
                throw;
            }
        }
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
                sizeof(NativeObjectApi), 12, Start, Create, IsAlive, Destroy, Release, Collect, Stop, ErrorMessage,
                ResolveMethod, InvokeMethod, GetInfo, ResolveType, CreateManaged, ManagedError, ReadTask, TakeTaskSignals,
                CreateCancellation, Cancel, ReleaseCancellation, WriteLog,
            };
            return &api;
        }
        catch (...)
        {
            return nullptr;
        }
    }
}
