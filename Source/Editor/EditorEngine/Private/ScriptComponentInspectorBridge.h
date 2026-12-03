#pragma once

#include "NativeComponentInspector.h"
#include "ScriptText.h"
#include "ScriptComponentInspectorBridge.generated.h"

namespace libe
{
    LIBECLASS()
    class InspectorScriptState : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        virtual void Restore(bool redo);
        LIBEFUNCTION()
        virtual void CreateDelta();
    };

    LIBECLASS()
    class InspectorScriptValue : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        virtual int ReadBits();
        LIBEFUNCTION()
        virtual void WriteBits(int bits);
        LIBEFUNCTION()
        virtual void ReadText();
        LIBEFUNCTION()
        virtual void WriteText(const ScriptText& text);
        LIBEFUNCTION()
        void SubmitText(const ScriptText& text);
        String GetText();

    private:
        String* m_textResult = nullptr;
    };

    // The generated virtual callback only runs while the native builder is borrowed.
    LIBECLASS()
    class ScriptComponentInspectorBridge : public Object
    {
        GENERATED_BODY()

    public:
        SharedPtr<InspectorScriptState> CaptureState(Object& target);
        void RestoreState(Object& target, const SharedPtr<InspectorScriptState>& state, bool redo = false);
        SharedPtr<InspectorScriptState> CreateDelta(
            const SharedPtr<InspectorScriptState>& before, const SharedPtr<InspectorScriptState>& after);

        LIBEFUNCTION()
        virtual void CaptureEditState();
        LIBEFUNCTION()
        SharedPtr<Object> GetEditTarget() const;
        LIBEFUNCTION()
        SharedPtr<InspectorScriptState> GetComparisonState() const;
        LIBEFUNCTION()
        void SubmitEditState(const SharedRef<InspectorScriptState>& state);

        bool Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& target, const NativeComponentInspector* nativeInspector);

        LIBEFUNCTION()
        virtual bool BuildInspector();
        LIBEFUNCTION()
        SharedPtr<Component> GetTarget() const;
        LIBEFUNCTION()
        void DrawNativeInspector();
        LIBEFUNCTION()
        void AddHeading(const ScriptText& label);
        LIBEFUNCTION()
        void AddField(const ScriptText& label, int kind, const SharedRef<InspectorScriptValue>& value);

    private:
        struct BuildContext;
        struct StateContext;
        enum class StateOperation
        {
            Capture,
            Restore,
            Diff,
        };
        void Transfer(StateContext& context, StateOperation operation);
        StateContext& RequireStateContext() const;
        BuildContext& RequireContext() const;
        BuildContext* m_context = nullptr;
        StateContext* m_stateContext = nullptr;
    };
}
