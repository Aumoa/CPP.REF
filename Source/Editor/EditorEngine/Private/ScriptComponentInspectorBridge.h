#pragma once

#include "NativeComponentInspector.h"
#include "ScriptText.h"
#include "ScriptComponentInspectorBridge.generated.h"

namespace libe
{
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
        BuildContext& RequireContext() const;
        BuildContext* m_context = nullptr;
    };
}
