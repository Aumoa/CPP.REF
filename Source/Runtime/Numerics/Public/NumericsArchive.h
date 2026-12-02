#pragma once

#include "Transform.h"
#include "Color.h"
#include <string>

namespace libe
{
    // Archive is dependent: Numerics remains independent of Core and CoreObject.
    template<class ArchiveType, class T, std::size_t Count>
    void SerializeArchive(ArchiveType& archive, Vector<T, Count>& value)
    {
        for (std::size_t index = 0; index < Count; ++index)
        {
            archive.Field(std::to_string(index), value[index]);
        }
    }

    template<class ArchiveType, class T, std::size_t Rows, std::size_t Columns>
    void SerializeArchive(ArchiveType& archive, Matrix<T, Rows, Columns>& value)
    {
        for (std::size_t row = 0; row < Rows; ++row)
        {
            archive.Field(std::to_string(row), value.Rows[row]);
        }
    }

    template<class ArchiveType, class T>
    void SerializeArchive(ArchiveType& archive, Quaternion<T>& value)
    {
        archive.Field("Imaginary", value.Imaginary);
        archive.Field("W", value.W);
    }

    template<class ArchiveType, class T>
    void SerializeArchive(ArchiveType& archive, Transform<T>& value)
    {
        archive.Field("Position", value.Position);
        archive.Field("Rotation", value.Rotation);
        archive.Field("Scale", value.Scale);
    }

    template<class ArchiveType, class T>
    void SerializeArchive(ArchiveType& archive, Color<T>& value)
    {
        archive.Field("R", value.R);
        archive.Field("G", value.G);
        archive.Field("B", value.B);
        archive.Field("A", value.A);
    }
}
