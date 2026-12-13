#pragma once

#include "Actor.h"
#include "Crystal.generated.h"

namespace sample
{
    LIBECLASS()
    class Crystal final : public libe::Actor
    {
        GENERATED_BODY()

    public:
        virtual void BeginPlay() override;
        virtual void Tick(float deltaTime) override;
        virtual void OnPointerPressed(const libe::Vector3f& nearPoint, const libe::Vector3f& farPoint) override;

    private:
        float m_angleRadians = 0;
    };
}
