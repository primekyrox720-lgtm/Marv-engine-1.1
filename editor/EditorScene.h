#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// CPU-side document model for the Android editor. It is deliberately independent
// of Vulkan and Android so it can be tested without creating a graphics device.
namespace marv::editor {

using NodeId = std::uint64_t;

struct Transform {
    std::array<float, 3> position{{0.0f, 0.0f, 0.0f}};
    // Euler angles in radians for the first editor iteration.
    std::array<float, 3> rotation{{0.0f, 0.0f, 0.0f}};
    std::array<float, 3> scale{{1.0f, 1.0f, 1.0f}};
};

struct SceneNode {
    NodeId id = 0;
    std::string name = "Entity";
    NodeId parent = 0; // 0 means root
    Transform transform;
    std::string modelAsset; // project-relative .glb/.gltf path; empty for an empty node
    bool visible = true;
    bool locked = false;
};

class EditorScene {
public:
    NodeId createNode(const std::string& name, NodeId parent = 0);
    bool removeNode(NodeId id); // removes the node and its descendants
    bool reparentNode(NodeId id, NodeId newParent);
    bool renameNode(NodeId id, const std::string& name);
    bool setTransform(NodeId id, const Transform& transform);
    bool setModelAsset(NodeId id, const std::string& projectRelativePath);
    bool setVisible(NodeId id, bool visible);
    bool setLocked(NodeId id, bool locked);

    const SceneNode* find(NodeId id) const;
    SceneNode* find(NodeId id);
    std::vector<NodeId> roots() const;
    std::vector<NodeId> childrenOf(NodeId parent) const;
    std::size_t size() const { return nodes_.size(); }
    bool empty() const { return nodes_.empty(); }
    void clear();

private:
    bool isDescendantOf(NodeId candidate, NodeId ancestor) const;

    NodeId nextId_ = 1;
    std::unordered_map<NodeId, SceneNode> nodes_;
    std::vector<NodeId> insertionOrder_;
};

} // namespace marv::editor
