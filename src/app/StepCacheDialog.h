#pragma once

#include <QDialog>
#include <memory>

class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTreeWidget;

namespace rcv {
class StepCache;

class StepCacheDialog final : public QDialog {
    Q_OBJECT
public:
    static std::shared_ptr<StepCache> fromSettings();
    StepCacheDialog(std::shared_ptr<StepCache>, QWidget* parent);
    void chooseDirectory(const QString& parent);
    void refresh();

private:
    std::shared_ptr<StepCache> cache_;
    QLineEdit* directory_;
    QSpinBox* quota_;
    QPushButton *apply_, *reset_;
    QTreeWidget* list_;
    QLabel *summary_, *empty_;
    QProgressBar* usage_;
    QPushButton *remove_, *clear_;
    void configure(const QString& path, qint64 quota);
    void openDirectory();
    void erase(bool all);
};
}
