// SPDX-License-Identifier: MIT
// Copyright (c) 2026 SECURE CODE METADYNAMICS SL

#include "markdown/MdTree.h"

namespace plumamd {

bool isBlock(NodeType type) {
    return type <= NodeType::FrontMatter;
}

namespace {

// Nodes that are visited twice by Walker (they may have children).
bool isContainer(NodeType type) {
    switch (type) {
    case NodeType::CodeBlock:
    case NodeType::FrontMatter:
    case NodeType::HtmlBlock:
    case NodeType::ThematicBreak:
    case NodeType::Text:
    case NodeType::SoftBreak:
    case NodeType::LineBreak:
    case NodeType::Code:
    case NodeType::HtmlInline:
        return false;
    default:
        return true;
    }
}

}  // namespace

int Tree::add(NodeType type) {
    nodes.emplace_back();
    nodes.back().type = type;
    return int(nodes.size()) - 1;
}

void Tree::append(int parent, int child) {
    Node& c = nodes[size_t(child)];
    Node& p = nodes[size_t(parent)];
    c.parent = parent;
    c.next = -1;
    c.prev = p.lastChild;
    if (p.lastChild >= 0)
        nodes[size_t(p.lastChild)].next = child;
    else
        p.firstChild = child;
    p.lastChild = child;
}

void Tree::insertAfter(int sibling, int node) {
    unlink(node);
    Node& s = nodes[size_t(sibling)];
    Node& n = nodes[size_t(node)];
    n.parent = s.parent;
    n.prev = sibling;
    n.next = s.next;
    if (s.next >= 0)
        nodes[size_t(s.next)].prev = node;
    else if (s.parent >= 0)
        nodes[size_t(s.parent)].lastChild = node;
    s.next = node;
}

void Tree::unlink(int node) {
    Node& n = nodes[size_t(node)];
    if (n.prev >= 0)
        nodes[size_t(n.prev)].next = n.next;
    else if (n.parent >= 0)
        nodes[size_t(n.parent)].firstChild = n.next;
    if (n.next >= 0)
        nodes[size_t(n.next)].prev = n.prev;
    else if (n.parent >= 0)
        nodes[size_t(n.parent)].lastChild = n.prev;
    n.parent = n.prev = n.next = -1;
}

bool Walker::next(int& node, bool& entering) {
    if (next_ < 0) return false;
    node = next_;
    entering = nextEntering_;
    const Node& n = tree_[node];
    if (entering && isContainer(n.type)) {
        if (n.firstChild >= 0) {
            next_ = n.firstChild;
            nextEntering_ = true;
        } else {
            nextEntering_ = false;  // visit the same node again, leaving
        }
    } else if (node == root_) {
        next_ = -1;
    } else if (n.next >= 0) {
        next_ = n.next;
        nextEntering_ = true;
    } else {
        next_ = n.parent;
        nextEntering_ = false;
    }
    return true;
}

}  // namespace plumamd
