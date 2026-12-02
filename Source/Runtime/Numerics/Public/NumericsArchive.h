#pragma once

#include "Transform.h"
#include "Color.h"
#include <string>
#include <type_traits>

namespace libe
{
    // Archive is dependent: Numerics remains independent of Core and CoreObject.
    template<class ArchiveType, class T, std::size_t Count>
    void SerializeArchive(ArchiveType& archive, Vector<T, Count>& value)
    {
        for (std::size_t index = 0; index < Count; ++index)
        {
            archive.Field(index, value[index]);
        }
    }

    template<class ArchiveType, class T, std::size_t Rows, std::size_t Columns>
    void SerializeArchive(ArchiveType& archive, Matrix<T, Rows, Columns>& value)
    {
        for (std::size_t row = 0; row < Rows; ++row)
        {
            archive.Field(row, value.Rows[row]);
        }
    }

    template<class ArchiveType, class T>
    void SerializeArchive(ArchiveType& archive, Quaternion<T>& value)
    {
        archive.Field(0, value.Imaginary);
        archive.Field(1, value.W);
    }

    template<class ArchiveType, class T>
    void SerializeArchive(ArchiveType& archive, Transform<T>& value)
    {
        archive.Field(0, value.Position);
        archive.Field(1, value.Rotation);
        archive.Field(2, value.Scale);
    }

    template<class ArchiveType, class T>
    void SerializeArchive(ArchiveType& archive, Color<T>& value)
    {
        archive.Field(0, value.R);
        archive.Field(1, value.G);
        archive.Field(2, value.B);
        archive.Field(3, value.A);
    }

    template<class Builder, class T, std::size_t Count>
    void DescribeArchive(Builder& builder, std::type_identity<Vector<T, Count>>)
    {
        builder.Name("libe::Vector");
        for (std::size_t index = 0; index < Count; ++index)
        {
            builder.template Field<T>(std::to_string(index));
        }
    }

    template<class Builder, class T, std::size_t Rows, std::size_t Columns>
    void DescribeArchive(Builder& builder, std::type_identity<Matrix<T, Rows, Columns>>)
    {
        builder.Name("libe::Matrix");
        for (std::size_t row = 0; row < Rows; ++row)
        {
            builder.template Field<Vector<T, Columns>>(std::to_string(row));
        }
    }

    template<class Builder, class T>
    void DescribeArchive(Builder& builder, std::type_identity<Quaternion<T>>)
    {
        builder.Name("libe::Quaternion");
        builder.template Field<Vector3<T>>("Imaginary");
        builder.template Field<T>("W");
    }

    template<class Builder, class T>
    void DescribeArchive(Builder& builder, std::type_identity<Transform<T>>)
    {
        builder.Name("libe::Transform");
        builder.template Field<Vector3<T>>("Position");
        builder.template Field<Quaternion<T>>("Rotation");
        builder.template Field<Vector3<T>>("Scale");
    }

    template<class Builder, class T>
    void DescribeArchive(Builder& builder, std::type_identity<Color<T>>)
    {
        builder.Name("libe::Color");
        builder.template Field<T>("R");
        builder.template Field<T>("G");
        builder.template Field<T>("B");
        builder.template Field<T>("A");
    }

}
