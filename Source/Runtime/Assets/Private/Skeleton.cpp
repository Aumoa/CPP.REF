#include "Skeleton.h"
#include <stdexcept>
#include <utility>

namespace libe
{
    Skeleton::Skeleton(std::string guid, std::u8string name, std::vector<SkeletonNode> nodes)
        : Asset(std::move(guid))
        , m_name(std::move(name))
        , m_nodes(std::move(nodes))
    {
        if (m_nodes.empty() || m_nodes.front().Parent != -1)
        {
            throw std::runtime_error("The skeleton requires a root node.");
        }

        m_referenceToModel.reserve(m_nodes.size());
        for (const auto& node : m_nodes)
        {
            const auto local = node.LocalPose.GetMatrix();
            if (m_referenceToModel.empty())
            {
                m_referenceToModel.push_back(local);
                continue;
            }
            if (node.Parent < 0 || std::cmp_greater_equal(node.Parent, m_referenceToModel.size()))
            {
                throw std::runtime_error("Skeleton nodes must follow their parents.");
            }
            m_referenceToModel.push_back(local * m_referenceToModel[node.Parent]);
        }
    }

    std::u8string_view Skeleton::GetName() const noexcept
    {
        return m_name;
    }

    std::span<const SkeletonNode> Skeleton::GetNodes() const noexcept
    {
        return m_nodes;
    }

    std::span<const Matrix4x4f> Skeleton::GetReferenceToModel() const noexcept
    {
        return m_referenceToModel;
    }

    void Skeleton::BuildModelPose(std::span<const Transformf> localPose, std::span<Matrix4x4f> modelPose) const
    {
        check(localPose.size() == m_nodes.size() && modelPose.size() == m_nodes.size());
        modelPose[0] = localPose[0].GetMatrix();
        for (std::size_t index = 1; index < m_nodes.size(); ++index)
        {
            modelPose[index] = localPose[index].GetMatrix() * modelPose[m_nodes[index].Parent];
        }
    }
}
