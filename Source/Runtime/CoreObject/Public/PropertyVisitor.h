#pragma once

#include <string_view>
#include <typeindex>

namespace libe
{
    // Editor-only traversal of stable, in-place fields. A visitor borrows each address from its Object.
    class PropertyVisitor
    {
    public:
        virtual ~PropertyVisitor() = default;

        template<class T>
        void Field(std::string_view name, T& value)
        {
            if constexpr (requires { value.VisitProperties(*this); })
            {
                if (BeginRecord(name))
                {
                    value.VisitProperties(*this);
                    EndRecord();
                }
            }
            else
            {
                Visit(name, typeid(T), &value);
            }
        }

    protected:
        virtual bool BeginRecord(std::string_view name) = 0;
        virtual void EndRecord() = 0;
        virtual void Visit(std::string_view name, std::type_index type, void* value) = 0;
    };
}
