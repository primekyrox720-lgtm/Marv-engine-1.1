#include "EditorScene.h"

#include <algorithm>
#include <utility>

namespace marv::editor {

NodeId EditorScene::createNode(const std::string& name, NodeId parent) {
    if (parent != 0 && nodes_.find(parent) == nodes_.end()) return 0;

    SceneNode node;
    node.id = nextId_++;
    if (node.id == 0) node.id = nextId_++; // reserve zero for "no parent"
    node.name = name.empty() ? "Entity" : name;
    node.parent = parent;

    const NodeId id = node.id;
    nodes_.emplace(id, std::move(node));
    insertionOrder_.push_back(id);
    return id;
}

bool EditorScene::isDescendantOf(NodeId candidate, NodeId ancestor) const {
    const SceneNode* current = find(candidate);
    while (current && current->parent != 0) {
        if (current->parent == ancestor) return true;
        current = find(current->parent);
    }
    return false;
}

bool EditorScene::removeNode(NodeId id) {
    if (nodes_.find(id) == nodes_.end()) return false;

    std::vector<NodeId> pending{id};
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto children = childrenOf(pending[i]);
        pending.insert(pending.end(), children.begin(), children.end());
    }

    for (NodeId doomed : pending) nodes_.erase(doomed);
    insertionOrder_.erase(
        std::remove_if(insertionOrder_.begin(), insertionOrder_.end(),
                       [&pending](NodeId value) {
                           return std::find(pending.begin(), pending.end(), value) != pending.end();
                       }),
        insertionOrder_.end());
    return true;
}

bool EditorScene::reparentNode(NodeId id, NodeId newParent) {
    SceneNode* node = find(id);
    if (!node || (newParent != 0 && !find(newParent))) return false;
    if (id == newParent || (newParent != 0 && isDescendantOf(newParent, id))) return false;
    node->parent = newParent;
    return true;
}

bool EditorScene::renameNode(NodeId id, const std::string& name) {
    SceneNode* node = find(id);
    if (!node || name.empty()) return false;
    node->name = name;
    return true;
}

bool EditorScene::setTransform(NodeId id, const Transform& transform) {
    SceneNode* node = find(id);
    if (!node) return false;
    node->transform = transform;
    return true;
}

bool EditorScene::setModelAsset(NodeId id, const std::string& projectRelativePath) {
    SceneNode* node = find(id);
    if (!node) return false;
    node->modelAsset = projectRelativePath;
    return true;
}

bool EditorScene::setVisible(NodeId id, bool visible) {
    SceneNode* node = find(id);
    if (!node) return false;
    node->visible = visible;
    return true;
}

bool EditorScene::setLocked(NodeId id, bool locked) {
    SceneNode* node = find(id);
    if (!node) return false;
    node->locked = locked;
    return true;
}

const SceneNode* EditorScene::find(NodeId id) const {
    const auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

SceneNode* EditorScene::find(NodeId id) {
    const auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

std::vector<NodeId> EditorScene::roots() const {
    std::vector<NodeId> result;
    for (NodeId id : insertionOrder_) {
        const SceneNode* node = find(id);
        if (node && node->parent == 0) result.push_back(id);
    }
    return result;
}

std::vector<NodeId> EditorScene::childrenOf(NodeId parent) const {
    std::vector<NodeId> result;
    for (NodeId id : insertionOrder_) {
        const SceneNode* node = find(id);
        if (node && node->parent == parent) result.push_back(id);
    }
    return result;
}

void EditorScene::clear() {
    nodes_.clear();
    insertionOrder_.clear();
    nextId_ = 1;
}

} // namespace marv::editor
