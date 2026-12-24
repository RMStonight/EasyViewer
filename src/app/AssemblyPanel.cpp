#include "app/AssemblyPanel.h"
#include "cad/StepImport.h"
#include "core/Visibility.h"

#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QScopedValueRollback>
#include <QSortFilterProxyModel>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <utility>

namespace rcv {

// The source index refers directly to the occurrence, never its shared definition.
class AssemblyPanel::Model final : public QAbstractItemModel {
public:
    explicit Model(AssemblyPanel* panel) : QAbstractItemModel(panel), panel_(panel) {}

    Visibility state;
    DocumentPtr document;

    void reset(DocumentPtr doc) {
        beginResetModel();
        document = std::move(doc);
        QVector<int> parents;
        if (document) {
            parents.reserve(document->nodes.size());
            for (const auto& node : document->nodes)
                parents.append(node.parent);
        }
        state.reset(parents);
        endResetModel();
    }

    static int id(const QModelIndex& idx) {
        return idx.isValid() ? static_cast<int>(idx.internalId()) : -1;
    }
    QModelIndex at(int i) const {
        return i < 0 ? QModelIndex{} : createIndex(state.row(i).position, 0, quintptr(i));
    }
    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override {
        if (!hasIndex(row, column, parent)) return {};
        return at(state.children(id(parent)).at(row));
    }
    QModelIndex parent(const QModelIndex& idx) const override {
        return idx.isValid() ? at(state.row(id(idx)).parent) : QModelIndex{};
    }
    int columnCount(const QModelIndex&) const override { return 1; }
    int rowCount(const QModelIndex& parent) const override {
        return static_cast<int>(state.children(id(parent)).size());
    }
    QString path(int i) const {
        QStringList names;
        for (int n = i; n >= 0; n = state.row(n).parent)
            names.prepend(document->nodes[n].name);
        return names.join("  /  ") + tr("  ·  实例 #%1").arg(i + 1);
    }
    QVariant data(const QModelIndex& idx, int role) const override {
        if (!idx.isValid()) return {};
        const int i = id(idx);
        const auto& node = document->nodes[i];
        switch (role) {
        case Qt::UserRole: return i;
        case Qt::UserRole + 1: return node.name + " #" + QString::number(i + 1);
        case Qt::CheckStateRole: return state.row(i).check;
        case Qt::ToolTipRole: {
            QString access;
            if (document->recovery && !node.shape.IsNull()) {
                switch (document->stepAccess(node)) {
                case StepAccess::Full: access = tr("<br>可在原始几何上精确测量。"); break;
                case StepAccess::Local: access = tr("<br>仅已核验的局部几何可测，无法测量此项的整体外形。"); break;
                case StepAccess::Preview: access = tr("<br>仅供预览，不能精确测量或构造辅助几何。"); break;
                }
            } else if (node.geometryOmitted) {
                access = tr("<br>部分几何缺失或仅供预览，无法测量此项的整体外形。");
            }
            return "<p>" + path(i).toHtmlEscaped() + "<br>" + node.id.toHtmlEscaped() + access + "</p>";
        }
        case Qt::DisplayRole:
            return (document->recovery && !node.shape.IsNull() && document->stepAccess(node) == StepAccess::Preview
                    ? tr("[仅预览] ") : node.geometryOmitted
                    ? (document->sourceFormat == "X_T" ? tr("[部分还原] ") : tr("[缺失几何] ")) : QString{})
                + node.name + "  #" + QString::number(i + 1)
                + (state.transparent().contains(i) ? tr("  ·  65% 透明") : QString{});
        default: return {};
        }
    }
    Qt::ItemFlags flags(const QModelIndex& idx) const override {
        if (!idx.isValid()) return Qt::NoItemFlags;
        auto flags = Qt::ItemIsEnabled | Qt::ItemIsUserCheckable;
        if (state.row(id(idx)).check != Qt::Unchecked)
            flags |= Qt::ItemIsSelectable;
        return flags;
    }
    bool setData(const QModelIndex& idx, const QVariant& value, int role) override {
        if (!idx.isValid() || role != Qt::CheckStateRole) return false;
        state.setVisible({id(idx)}, value.toInt() == Qt::Checked);
        panel_->applyDisplay();
        return true;
    }
    void refresh(int parent = -1) {
        const auto& children = state.children(parent);
        if (children.isEmpty()) return;
        emit dataChanged(at(children.first()), at(children.last()),
                         {Qt::CheckStateRole, Qt::DisplayRole});
        for (int i : children)
            refresh(i);
    }

private:
    AssemblyPanel* panel_;
};

AssemblyPanel::AssemblyPanel(QWidget* parent)
    : QWidget(parent), model_(new Model(this)), proxy_(new QSortFilterProxyModel(this)),
      tree_(new QTreeView(this)), search_(new QLineEdit(this)), details_(new QPlainTextEdit(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 8);
    search_->setObjectName("assemblySearch");
    search_->setPlaceholderText(tr("搜索零件名称或 #序号"));
    search_->setClearButtonEnabled(true);
    layout->addWidget(search_);
    proxy_->setSourceModel(model_);
    proxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    proxy_->setRecursiveFilteringEnabled(true);
    proxy_->setAutoAcceptChildRows(true);
    proxy_->setFilterRole(Qt::UserRole + 1);
    tree_->setObjectName("assemblyTree");
    tree_->setModel(proxy_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(tree_, 1);
    auto* buttons = new QHBoxLayout;
    const auto button = [&](const QString& label, auto action) {
        auto* b = new QToolButton(this);
        b->setText(label);
        connect(b, &QToolButton::clicked, this, action);
        buttons->addWidget(b);
        return b;
    };
    isolate_ = button(tr("隔离"), &AssemblyPanel::isolate);
    restore_ = button(tr("恢复隔离"), &AssemblyPanel::restoreIsolation);
    showAll_ = button(tr("显示全部"), &AssemblyPanel::showAll);
    buttons->addStretch();
    layout->addLayout(buttons);
    details_->setObjectName("assemblyDetails");
    details_->setReadOnly(true);
    details_->setFocusPolicy(Qt::NoFocus);
    details_->setFrameStyle(QFrame::NoFrame);
    details_->setFixedHeight(fontMetrics().lineSpacing() * 4 + 12);
    layout->addWidget(details_);

    connect(tree_, &QTreeView::customContextMenuRequested, this, &AssemblyPanel::contextMenu);
    connect(tree_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (syncing_) return;
        rows_.clear();
        for (const auto& idx : tree_->selectionModel()->selectedRows())
            rows_.insert(idx.data(Qt::UserRole).toInt());
        selected_ = model_->state.leaves(rows_) - hidden();
        updateDetails();
        emit selectionRequested(selected_,true);
    });
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) {
        QScopedValueRollback guard(syncing_, true);
        proxy_->setFilterFixedString(text.trimmed());
        if (text.trimmed().isEmpty()) tree_->expandToDepth(0);
        else tree_->expandAll();
        syncTree();
    });
    updateDetails();
}

void AssemblyPanel::setDocument(DocumentPtr document) {
    QScopedValueRollback guard(syncing_, true);
    selected_.clear();
    rows_.clear();
    search_->clear();
    model_->reset(std::move(document));
    tree_->expandToDepth(0);
    updateDetails();
}

QSet<int> AssemblyPanel::hidden() const { return model_->state.hidden(); }
QSet<int> AssemblyPanel::transparent() const { return model_->state.transparent(); }

void AssemblyPanel::selectFromView(const QSet<int>& indices) {
    const auto leaves = model_->state.leaves(indices) - hidden();
    if (leaves == selected_) return;
    rows_ = selected_ = leaves;
    syncTree();
    updateDetails();
}

void AssemblyPanel::syncTree() {
    QScopedValueRollback guard(syncing_, true);
    QItemSelection selection;
    for (int i : std::as_const(rows_)) {
        const auto idx = proxy_->mapFromSource(model_->at(i));
        if (idx.isValid()) selection.select(idx, idx);
    }
    auto* current = tree_->selectionModel();
    current->select(selection, QItemSelectionModel::ClearAndSelect);
    const auto first = selection.isEmpty() ? QModelIndex{} : QModelIndex(selection.first().topLeft());
    current->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
    if (first.isValid()) tree_->scrollTo(first);
}

void AssemblyPanel::updateDetails() {
    isolate_->setEnabled(!selected_.isEmpty());
    restore_->setEnabled(model_->state.isolated());
    showAll_->setEnabled(model_->state.isolated() || !hidden().isEmpty());
    QString text = tr("可见 %1 件    已选 %2 件").arg(model_->state.visibleCount()).arg(selected_.size());
    if (model_->state.isolated()) text += tr("    隔离中");
    if (rows_.size() == 1) text += "\n" + model_->path(*rows_.begin());
    details_->setPlainText(text);
}

void AssemblyPanel::applyDisplay() {
    const auto previous = selected_;
    selected_.subtract(hidden());
    // Revealing a hidden child must not silently add it to a selected group.
    if (selected_ != previous || (model_->state.leaves(rows_) - hidden()) != selected_)
        rows_ = selected_;
    {
        QScopedValueRollback guard(syncing_, true);
        model_->refresh();
        syncTree();
    }
    updateDetails();
    emit displayChanged();
    if (selected_ != previous) emit selectionRequested(selected_,false);
    if (!model_->state.visibleCount()) emit hint(tr("全部零件已隐藏，可点「显示全部」恢复。"));
}

void AssemblyPanel::hideSelected() {
    if (selected_.isEmpty()) return;
    model_->state.setVisible(selected_, false);
    applyDisplay();
}
void AssemblyPanel::isolate() {
    if (model_->state.isolate(selected_)) applyDisplay();
    else emit hint(tr("请先选择可见零件。"));
}
void AssemblyPanel::restoreIsolation() {
    if (!model_->state.isolated()) return;
    model_->state.restoreIsolation();
    applyDisplay();
}
void AssemblyPanel::showAll() {
    model_->state.showAll();
    applyDisplay();
}
void AssemblyPanel::toggleTransparent() {
    if (selected_.isEmpty()) return;
    model_->state.toggleTransparent(selected_);
    applyDisplay();
}
void AssemblyPanel::focusSelected() {
    if (!selected_.isEmpty()) emit focusRequested(selected_);
    else emit hint(tr("请先选择可见零件。"));
}

void AssemblyPanel::contextMenu(QPoint pos) {
    const auto idx = tree_->indexAt(pos);
    const bool visible = idx.isValid() && idx.data(Qt::CheckStateRole).toInt() != Qt::Unchecked;
    if (visible && !tree_->selectionModel()->isSelected(idx)) tree_->setCurrentIndex(idx);
    QMenu menu(this);
    if (visible) {
        menu.addAction(tr("定位"), this, &AssemblyPanel::focusSelected);
        menu.addAction(tr("隐藏"), this, &AssemblyPanel::hideSelected);
        menu.addAction(transparent().contains(selected_) ? tr("恢复不透明") : tr("临时透明 65%"),
                       this, &AssemblyPanel::toggleTransparent);
        menu.addAction(tr("隔离"), this, &AssemblyPanel::isolate);
    }
    if (idx.isValid() && idx.data(Qt::CheckStateRole).toInt() != Qt::Checked) {
        const QPersistentModelIndex item(idx);
        menu.addAction(tr("显示"), this, [this, item] {
            if (item.isValid()) proxy_->setData(item, Qt::Checked, Qt::CheckStateRole);
        });
    }
    menu.addAction(tr("恢复隔离"), this, &AssemblyPanel::restoreIsolation)
        ->setEnabled(model_->state.isolated());
    menu.addAction(tr("显示全部"), this, &AssemblyPanel::showAll);
    menu.exec(tree_->viewport()->mapToGlobal(pos));
}

} // namespace rcv
