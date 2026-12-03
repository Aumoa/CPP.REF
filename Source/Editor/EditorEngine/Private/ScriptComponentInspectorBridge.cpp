#include "ScriptComponentInspectorBridge.h"

#include <bit>
#include <stdexcept>

namespace libe
{
    namespace
    {
        enum class ScriptFieldKind
        {
            Boolean,
            Integer,
            Float,
            Text,
        };

        template<class T>
        void DrawBits(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const String& label, const SharedRef<InspectorScriptValue>& value)
        {
            TypedPropertyHandle<T> field(
                [value]() -> std::optional<T>
                {
                    const auto bits = value->ReadBits();
                    if constexpr (std::same_as<T, bool>)
                    {
                        return bits != 0;
                    }
                    else
                    {
                        return std::bit_cast<T>(bits);
                    }
                },
                [value](const T& current)
                {
                    if constexpr (std::same_as<T, bool>)
                    {
                        value->WriteBits(current ? 1 : 0);
                    }
                    else
                    {
                        value->WriteBits(std::bit_cast<int>(current));
                    }
                });
            field.Label = label;
            drawers.BuildValue(view, field);
        }
    }

    int InspectorScriptValue::ReadBits()
    {
        return 0;
    }

    void InspectorScriptValue::WriteBits(int)
    {
    }

    void InspectorScriptValue::ReadText()
    {
    }

    void InspectorScriptValue::WriteText(const ScriptText&)
    {
    }

    void InspectorScriptValue::SubmitText(const ScriptText& text)
    {
        if (!m_textResult)
        {
            throw std::logic_error("Inspector text can only be submitted during a read.");
        }
        *m_textResult = text.Value;
    }

    String InspectorScriptValue::GetText()
    {
        String result;
        struct Reset
        {
            String*& Slot;

            ~Reset()
            {
                Slot = nullptr;
            }
        };

        m_textResult = &result;
        const Reset reset
        {
            .Slot = m_textResult,
        };
        ReadText();
        return result;
    }

    struct ScriptComponentInspectorBridge::BuildContext
    {
        PropertiesEditor& View;
        const PropertyDrawerRegistry& Drawers;
        const WeakPtr<Component>& Target;
        const NativeComponentInspector* NativeInspector;
    };

    struct ScriptComponentInspectorBridge::StateContext
    {
        SharedPtr<Object> Target;
        SharedPtr<InspectorScriptState> First;
        SharedPtr<InspectorScriptState> Second;
    };

    void InspectorScriptState::Restore()
    {
    }

    bool InspectorScriptState::Matches()
    {
        return false;
    }

    SharedPtr<InspectorScriptState> ScriptComponentInspectorBridge::CaptureState(Object& target)
    {
        StateContext context
        {
            .Target = target.AsRef(),
        };
        Transfer(context, StateOperation::Capture);
        return context.First;
    }

    void ScriptComponentInspectorBridge::RestoreState(Object& target, const SharedPtr<InspectorScriptState>& state)
    {
        if (state)
        {
            StateContext context
            {
                .Target = target.AsRef(),
                .First = state,
            };
            Transfer(context, StateOperation::Restore);
        }
    }

    bool ScriptComponentInspectorBridge::StatesEqual(const SharedPtr<InspectorScriptState>& first,
        const SharedPtr<InspectorScriptState>& second)
    {
        if (!first || !second)
        {
            return first == second;
        }
        StateContext context
        {
            .First = first,
            .Second = second,
        };
        return Transfer(context, StateOperation::Compare);
    }

    bool ScriptComponentInspectorBridge::Transfer(StateContext& context, StateOperation operation)
    {
        if (m_stateContext)
        {
            throw std::logic_error("Cannot enter a second Inspector state transfer.");
        }
        struct Reset
        {
            StateContext*& Context;
            ~Reset()
            {
                Context = nullptr;
            }
        };
        m_stateContext = &context;
        const Reset reset
        {
            .Context = m_stateContext,
        };
        switch (operation)
        {
        case StateOperation::Capture:
            CaptureEditState();
            return true;
        case StateOperation::Restore:
            context.First->Restore();
            return true;
        case StateOperation::Compare:
            return context.First->Matches();
        }
        return false;
    }

    ScriptComponentInspectorBridge::StateContext& ScriptComponentInspectorBridge::RequireStateContext() const
    {
        if (!m_stateContext)
        {
            throw std::logic_error("No active Inspector state transfer.");
        }
        return *m_stateContext;
    }

    void ScriptComponentInspectorBridge::CaptureEditState()
    {
    }

    SharedPtr<Object> ScriptComponentInspectorBridge::GetEditTarget() const
    {
        return RequireStateContext().Target;
    }

    SharedPtr<InspectorScriptState> ScriptComponentInspectorBridge::GetComparisonState() const
    {
        return RequireStateContext().Second;
    }

    void ScriptComponentInspectorBridge::SubmitEditState(const SharedRef<InspectorScriptState>& state)
    {
        RequireStateContext().First = state;
    }

    bool ScriptComponentInspectorBridge::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
        const WeakPtr<Component>& target, const NativeComponentInspector* nativeInspector)
    {
        if (m_context)
        {
            throw std::logic_error("Cannot build an Inspector inside another component Inspector callback.");
        }

        BuildContext context
        {
            .View = view,
            .Drawers = drawers,
            .Target = target,
            .NativeInspector = nativeInspector,
        };
        struct Reset
        {
            BuildContext*& Context;

            ~Reset()
            {
                Context = nullptr;
            }
        };

        m_context = &context;
        const Reset reset
        {
            .Context = m_context,
        };
        return BuildInspector();
    }

    ScriptComponentInspectorBridge::BuildContext& ScriptComponentInspectorBridge::RequireContext() const
    {
        if (!m_context)
        {
            throw std::logic_error("Inspector layout is only valid during Build.");
        }
        return *m_context;
    }

    bool ScriptComponentInspectorBridge::BuildInspector()
    {
        return false;
    }

    SharedPtr<Component> ScriptComponentInspectorBridge::GetTarget() const
    {
        return RequireContext().Target.Lock();
    }

    void ScriptComponentInspectorBridge::DrawNativeInspector()
    {
        const auto& context = RequireContext();
        if (context.NativeInspector)
        {
            context.NativeInspector->Build(context.View, context.Drawers, context.Target);
        }
        else
        {
            NativeComponentInspector::DrawDefault(context.View, context.Drawers, context.Target);
        }
    }

    void ScriptComponentInspectorBridge::AddHeading(const ScriptText& label)
    {
        RequireContext().View.AddHeading(label.Value);
    }

    void ScriptComponentInspectorBridge::AddField(const ScriptText& label, int kind,
        const SharedRef<InspectorScriptValue>& value)
    {
        const auto& context = RequireContext();
        switch (static_cast<ScriptFieldKind>(kind))
        {
        case ScriptFieldKind::Boolean:
            DrawBits<bool>(context.View, context.Drawers, label.Value, value);
            return;
        case ScriptFieldKind::Integer:
            DrawBits<int>(context.View, context.Drawers, label.Value, value);
            return;
        case ScriptFieldKind::Float:
            DrawBits<float>(context.View, context.Drawers, label.Value, value);
            return;
        case ScriptFieldKind::Text:
        {
            TypedPropertyHandle<String> field(
                [value]
                {
                    return value->GetText();
                },
                [value](const String& text)
                {
                    value->WriteText(ScriptText
                    {
                        .Value = text,
                    });
                });
            field.Label = label.Value;
            context.Drawers.BuildValue(context.View, field);
            return;
        }
        }
        throw std::invalid_argument("Invalid Inspector field kind.");
    }
}
