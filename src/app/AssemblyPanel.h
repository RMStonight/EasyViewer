#pragma once

#include "core/ImportResult.h"
#include "cad/StepPreview.h"
#include <QSet>
#include <QWidget>

class QLineEdit;
class QPlainTextEdit;
class QSortFilterProxyModel;
class QToolButton;
class QTreeView;

namespace rcv {

class AssemblyPanel final : public QWidget {
    Q_OBJECT
public:
    explicit AssemblyPanel(QWidget* parent = nullptr);
    void setDocument(DocumentPtr document);
    void adoptSldprtIndex(DocumentPtr document);
    void setPreview(StepPreviewPtr frame);
    void adoptPreviewState(const AssemblyPanel& source);
    void selectFromView(const QSet<int>& nodeIndices);
    void hideSelected();
    void isolate();
    void restoreIsolation();
    void showAll();
    void toggleTransparent();
    void focusSelected();
    QSet<int> selectedLeaves() const { return selected_; }
    QSet<int> hidden() const;
    QSet<int> transparent() const;

signals:
    void selectionRequested(QSet<int> leaves, bool userPick);
    void displayChanged();
    void focusRequested(QSet<int> leaves);
    void hint(QString msg);
    void prioritize(int row);

private:
    class Model;
    Model* model_;
    QSortFilterProxyModel* proxy_;
    QTreeView* tree_;
    QLineEdit* search_;
    QPlainTextEdit* details_;
    QToolButton *isolate_, *restore_, *showAll_;
    QSet<int> rows_, selected_;
    bool syncing_ = false;

    void syncTree();
    void updateDetails();
    void applyDisplay();
    void contextMenu(QPoint pos);
};

} // namespace rcv
