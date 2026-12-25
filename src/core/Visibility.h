#pragma once

#include <QSet>
#include <QHash>
#include <QVector>
#include <Qt>
#include <optional>

namespace rcv {

// Node indices are local to one document. Store overrides on occurrences only.
class Visibility {
public:
    struct Row {
        int parent = -1;
        int position = 0;
        QVector<int> children;
        Qt::CheckState check = Qt::Checked;
    };

    void reset(const QVector<int>& parents) {
        *this = {};
        rows_.resize(parents.size());
        for (int i = 0; i < parents.size(); ++i) {
            auto& row = rows_[i];
            row.parent = parents[i];
            Q_ASSERT(row.parent >= -1 && row.parent < i);
            auto& siblings = row.parent < 0 ? roots_ : rows_[row.parent].children;
            row.position = static_cast<int>(siblings.size());
            siblings.append(i);
        }
        for (int i = 0; i < rows_.size(); ++i)
            if (rows_[i].children.isEmpty())
                all_.insert(i);
    }

    const Row& row(int i) const { return rows_.at(i); }
    const QVector<int>& children(int i) const { return i < 0 ? roots_ : row(i).children; }
    const QSet<int>& hidden() const { return hidden_; }
    const QSet<int>& transparent() const { return transparent_; }
    bool isolated() const { return snapshot_.has_value(); }
    int visibleCount() const { return static_cast<int>(all_.size() - hidden_.size()); }

    QSet<int> leaves(const QSet<int>& nodes) const {
        QSet<int> result;
        for (int i : nodes) {
            if (i < 0 || i >= rows_.size())
                continue;
            int p = row(i).parent;
            while (p >= 0 && !nodes.contains(p))
                p = row(p).parent;
            if (p < 0)
                appendLeaves(i, result);
        }
        return result;
    }

    void setVisible(const QSet<int>& nodes, bool show) {
        const auto targets = leaves(nodes);
        if (show)
            hidden_.subtract(targets);
        else
            hidden_.unite(targets);
        aggregate();
    }

    bool isolate(const QSet<int>& nodes) {
        const auto targets = leaves(nodes) - hidden_;
        if (targets.isEmpty())
            return false;
        if (!snapshot_)
            snapshot_ = hidden_;
        hidden_ = all_ - targets;
        aggregate();
        return true;
    }

    void restoreIsolation() {
        if (snapshot_) {
            hidden_ = *snapshot_;
            snapshot_.reset();
            aggregate();
        }
    }

    void showAll() {
        snapshot_.reset();
        hidden_.clear();
        aggregate();
    }

    // A preview occurrence may become the parent of several selectable
    // bodies. Move only explicit visibility state, never a provisional pick.
    void inheritHidden(const Visibility& old, const QHash<int,int>& matched) {
        const auto remap = [&](const QSet<int>& source) {
            QSet<int> targets;
            for (int i : source)
                if (auto it = matched.constFind(i); it != matched.cend()) targets.insert(it.value());
            return leaves(targets);
        };
        hidden_ = remap(old.hidden_);
        if (old.snapshot_) snapshot_ = remap(*old.snapshot_);
        aggregate();
    }

    void toggleTransparent(const QSet<int>& nodes) {
        const auto targets = leaves(nodes) - hidden_;
        if (transparent_.contains(targets))
            transparent_.subtract(targets);
        else
            transparent_.unite(targets);
    }

private:
    QVector<int> roots_;
    QVector<Row> rows_;
    QSet<int> all_, hidden_, transparent_;
    std::optional<QSet<int>> snapshot_;

    void appendLeaves(int i, QSet<int>& output) const {
        if (all_.contains(i))
            output.insert(i);
        for (int child : children(i))
            appendLeaves(child, output);
    }

    // Parents precede children, so a reverse pass updates all tri-state checks.
    void aggregate() {
        for (int i = static_cast<int>(rows_.size()) - 1; i >= 0; --i) {
            auto& node = rows_[i];
            if (node.children.isEmpty()) {
                node.check = hidden_.contains(i) ? Qt::Unchecked : Qt::Checked;
                continue;
            }
            node.check = row(node.children.front()).check;
            for (int child : node.children) {
                if (row(child).check != node.check) {
                    node.check = Qt::PartiallyChecked;
                    break;
                }
            }
        }
    }
};

} // namespace rcv
